#include "mesh_sim.h"

#include <algorithm>
#include <cstring>
#include <iomanip>
#include <locale>
#include <sstream>

namespace MeshSim {

static uint64_t calcularAirtimeMs(size_t bytes, uint8_t sf) {
  if (sf >= 10) {
    return 350ULL + static_cast<uint64_t>(bytes) * 9ULL;
  }
  return 50ULL + static_cast<uint64_t>(bytes);
}

static uint32_t sortearIntervalo(std::mt19937& rng, uint32_t minVal,
                                 uint32_t maxExclusivo) {
  if (maxExclusivo <= minVal) return minVal;
  std::uniform_int_distribution<uint32_t> dist(minVal, maxExclusivo - 1);
  return dist(rng);
}

int MasterSim::indiceNo(uint16_t nodeId) const {
  for (int i = 0; i < totalNos; ++i) {
    if (nos[i].id == nodeId) return i;
  }
  return -1;
}

bool MasterSim::receberPacote(const uint8_t* payload, uint16_t size,
                              int16_t rssi, uint64_t agoraMs, std::mt19937& rng,
                              std::vector<PacoteTx>& filaTx) {
  if (enviandoRespostaAuxiliar) return false;
  if (payload == nullptr || size < sizeof(SlotTelemetria) ||
      size > 6 * sizeof(SlotTelemetria) || size % sizeof(SlotTelemetria) != 0) {
    return false;
  }

  const int quantidade = static_cast<int>(size / sizeof(SlotTelemetria));
  const auto* slots = reinterpret_cast<const SlotTelemetria*>(payload);
  const auto& primeiro = slots[0];
  const uint16_t remetente = primeiro.idOrigem;
  if (!ProtocoloMesh::idValido(remetente) || remetente == id) {
    return false;
  }

  SlotTelemetria resposta = {};
  resposta.idOrigem = id;
  resposta.idDestinatario = remetente;

  if (quantidade == 1 && primeiro.valoresPinos[0] == ProtocoloMesh::Busca &&
      primeiro.idDestinatario == 0 && primeiro.hb == 0 &&
      primeiro.medida == 0 &&
      decodificarUint24(primeiro.tempoDesdeUltimaMudanca) == 0 &&
      dispositivoOnline && primeiro.revisaoOrigem > 0 &&
      primeiro.revisaoOrigem <= UINT32_MAX) {
    ProtocoloMesh::marcar(resposta.valoresPinos, ProtocoloMesh::Oferta);
    resposta.revisaoOrigem = primeiro.revisaoOrigem;
    const unsigned long espera = sortearIntervalo(
        rng, 70,
        static_cast<uint32_t>(ProtocoloMesh::limiteSorteioOfertaMs(loraSF)));
    ofertaAgendada.agendar(resposta, static_cast<unsigned long>(agoraMs),
                           espera);
    return true;
  }

  const uint32_t numero = ProtocoloMesh::sequencia(primeiro.valoresPinos);
  if (primeiro.valoresPinos[0] != ProtocoloMesh::Dados || numero == 0 ||
      primeiro.idDestinatario != id || primeiro.hb != 1) {
    return false;
  }

  if (!cacheRecepcao.repetido(remetente, numero)) {
    if (!ProtocoloMesh::aceitarBloco(
            slots, quantidade, id, MAX_NOS_BASE - totalNos,
            [this](uint16_t nodeId) { return indiceNo(nodeId) >= 0; })) {
      return false;
    }
    for (int i = 0; i < quantidade; ++i) {
      const int existente = indiceNo(slots[i].idOrigem);
      if (existente >= 0 &&
          slots[i].revisaoOrigem <= nos[existente].revisaoOrigem) {
        continue;
      }
      const uint32_t latencia =
          decodificarUint24(slots[i].tempoDesdeUltimaMudanca);
      const uint32_t medida = slots[i].medida;

      if (existente >= 0) {
        nos[existente].medida = medida;
        nos[existente].hb = slots[i].hb;
        nos[existente].rssi = rssi;
        nos[existente].latenciaSeg = latencia;
        nos[existente].ultimoContatoMs = agoraMs;
        nos[existente].revisaoOrigem = slots[i].revisaoOrigem;
      } else if (totalNos < MAX_NOS_BASE) {
        nos[totalNos].id = slots[i].idOrigem;
        nos[totalNos].medida = medida;
        nos[totalNos].hb = slots[i].hb;
        nos[totalNos].rssi = rssi;
        nos[totalNos].latenciaSeg = latencia;
        nos[totalNos].ultimoContatoMs = agoraMs;
        nos[totalNos].revisaoOrigem = slots[i].revisaoOrigem;
        totalNos++;
      }

      if (MedidaSensor::valida(medida)) {
        LeituraMaster leitura;
        leitura.id = slots[i].idOrigem;
        leitura.temperatura = MedidaSensor::temperatura(medida);
        leitura.umidade = MedidaSensor::umidade(medida);
        leitura.rssi = rssi;
        leitura.hb = slots[i].hb;
        leitura.revisao = slots[i].revisaoOrigem;
        leitura.remetente_id = remetente;
        leitura.t_ms = agoraMs;
        leituras.push_back(leitura);
        if (aoReceberLeitura) aoReceberLeitura(leitura);
      }
    }
    cacheRecepcao.registrar(remetente, numero);
  }

  ProtocoloMesh::marcar(resposta.valoresPinos, ProtocoloMesh::Ack, numero);
  const uint64_t atrasoAck = sortearIntervalo(rng, 10, 60);
  enviandoRespostaAuxiliar = true;

  PacoteTx tx;
  tx.origemId = id;
  tx.bytes.resize(sizeof(resposta));
  std::memcpy(tx.bytes.data(), &resposta, sizeof(resposta));
  tx.envioInicioMs = agoraMs + atrasoAck;
  tx.envioFimMs = tx.envioInicioMs + calcularAirtimeMs(sizeof(resposta), loraSF);
  tx.ehDados = false;
  filaTx.push_back(std::move(tx));
  return true;
}

void MasterSim::processarOferta(uint64_t agoraMs,
                                std::vector<PacoteTx>& filaTx) {
  if (enviandoRespostaAuxiliar ||
      !ofertaAgendada.pronta(static_cast<unsigned long>(agoraMs), loraSF)) {
    return;
  }
  SlotTelemetria resposta = ofertaAgendada.pacote;
  ofertaAgendada.cancelar();
  enviandoRespostaAuxiliar = true;

  PacoteTx tx;
  tx.origemId = id;
  tx.bytes.resize(sizeof(resposta));
  std::memcpy(tx.bytes.data(), &resposta, sizeof(resposta));
  tx.envioInicioMs = agoraMs;
  tx.envioFimMs = agoraMs + calcularAirtimeMs(sizeof(resposta), loraSF);
  tx.ehDados = false;
  filaTx.push_back(std::move(tx));
}

void MasterSim::aoTerminarTx() { enviandoRespostaAuxiliar = false; }

SlaveSim::SlaveSim(uint16_t nodeId) : id(nodeId) {
  std::memset(&baseDispositivos[0], 0, sizeof(SlotTelemetria));
  baseDispositivos[0].idOrigem = id;
  baseDispositivos[0].medida = MedidaSensor::semLeitura();
}

int SlaveSim::indiceFilho(uint16_t childId) const {
  for (int i = 1; i < nosRegistradosNaBase; ++i) {
    if (baseDispositivos[i].idOrigem == childId) return i;
  }
  return -1;
}

int SlaveSim::ordemFalha(uint16_t paiId) const {
  for (int i = 0; i < totalPaisPerdidos; ++i) {
    if (paisPerdidos[i] == paiId) return i;
  }
  return -1;
}

void SlaveSim::perderPai(uint64_t agoraMs, std::mt19937& rng) {
  const uint16_t paiPerdido = meuPaiID;
  if (paiPerdido != SEM_PAI) {
    int posicao = ordemFalha(paiPerdido);
    if (posicao < 0) {
      posicao = totalPaisPerdidos < MAX_NOS_BASE ? totalPaisPerdidos++ : 0;
    }
    for (int i = posicao; i + 1 < totalPaisPerdidos; ++i) {
      paisPerdidos[i] = paisPerdidos[i + 1];
    }
    paisPerdidos[totalPaisPerdidos - 1] = paiPerdido;
  }
  ofertaAgendada.cancelar();
  dispositivoOnline = false;
  paiRespondendo = false;
  baseDispositivos[0].hb = 0;
  meuPaiID = SEM_PAI;
  slotsEmVoo = 0;
  aguardandoAck = false;
  transmissaoEmAndamento = false;
  estadoMeshAtual = MESH_AGUARDANDO;
  cronometroProximoEnvioSeg = sortearIntervalo(rng, 2, 6);
  if (aoPerderPai && paiPerdido != SEM_PAI) {
    aoPerderPai(paiPerdido, agoraMs);
  }
}

void SlaveSim::concluirBusca(uint64_t agoraMs, std::mt19937& rng) {
  if (melhorPaiID == SEM_PAI) {
    estadoMeshAtual = MESH_AGUARDANDO;
    cronometroProximoEnvioSeg = sortearIntervalo(rng, 4, 10);
    return;
  }
  meuPaiID = melhorPaiID;
  baseDispositivos[0].hb = static_cast<uint8_t>(melhorPaiHB + 1);
  dispositivoOnline = true;
  paiRespondendo = false;  // So anuncia rota depois do primeiro ACK
  estadoMeshAtual = MESH_TRANSMITINDO;
  transmissaoEmAndamento = true;
  indiceBaseEnvioAtual = 0;
  ultimoEnvioPacoteMs = agoraMs;
  esperaBlocoMs = 0;
}

void SlaveSim::confirmarBloco(uint64_t agoraMs) {
  for (int s = 1; s < slotsEmVoo; ++s) {
    int i = indiceFilho(blocoEmVoo.slots[s].idOrigem);
    if (i >= 0 && versoesFilhos[i] == versoesEmVoo[s]) {
      versoesFilhos[i] = 0;
    }
  }
  slotsEmVoo = 0;
  aguardandoAck = false;
  ultimoEnvioPacoteMs = agoraMs;
  esperaBlocoMs = INTERVALO_BLOCOS_MS;
  if (indiceBaseEnvioAtual >= nosRegistradosNaBase) {
    transmissaoEmAndamento = false;
    estadoMeshAtual = MESH_RECEBENDO;
  }
}

void SlaveSim::dispararProximoBlocoBase(uint64_t agoraMs, std::mt19937& rng,
                                        std::vector<PacoteTx>& filaTx) {
  if (slotsEmVoo == 0) {
    if (amostraOrigem == UINT32_MAX) {
      epocaOrigem++;
      amostraOrigem = 0;
    }
    baseDispositivos[0].idOrigem = id;
    baseDispositivos[0].revisaoOrigem =
        (static_cast<uint64_t>(epocaOrigem) << 32) | (++amostraOrigem);
    baseDispositivos[0].medida =
        sensorValido ? MedidaSensor::codificar(temperatura, umidade)
                     : MedidaSensor::semLeitura();
    codificarUint24(0, baseDispositivos[0].tempoDesdeUltimaMudanca);
    baseDispositivos[0].idDestinatario = meuPaiID;

    blocoEmVoo.slots[0] = baseDispositivos[0];
    uint32_t numero = rng();
    if (numero == 0) numero = 1;
    ProtocoloMesh::marcar(blocoEmVoo.slots[0].valoresPinos,
                          ProtocoloMesh::Dados, numero);
    tentativasBloco = 0;
    slotsEmVoo = 1;
    if (indiceBaseEnvioAtual == 0) indiceBaseEnvioAtual = 1;

    while (indiceBaseEnvioAtual < nosRegistradosNaBase && slotsEmVoo < 6) {
      const int i = indiceBaseEnvioAtual++;
      if (versoesFilhos[i] == 0) continue;
      SlotTelemetria slot = baseDispositivos[i];
      uint32_t idadeFilho = decodificarUint24(slot.tempoDesdeUltimaMudanca);
      uint32_t atraso = static_cast<uint32_t>(
          (agoraMs - instanteRecebimentoFilhoMs[i]) / 1000ULL);
      codificarUint24(idadeFilho + atraso, slot.tempoDesdeUltimaMudanca);
      slot.idDestinatario = meuPaiID;
      std::memset(slot.valoresPinos, 0, sizeof(slot.valoresPinos));
      versoesEmVoo[slotsEmVoo] = versoesFilhos[i];
      blocoEmVoo.slots[slotsEmVoo++] = slot;
    }
  }

  ++tentativasBloco;
  aguardandoAck = false;
  transmitindoDados = true;

  const size_t tamBytes = static_cast<size_t>(slotsEmVoo) * sizeof(SlotTelemetria);
  PacoteTx tx;
  tx.origemId = id;
  tx.bytes.resize(tamBytes);
  std::memcpy(tx.bytes.data(), &blocoEmVoo, tamBytes);
  tx.envioInicioMs = agoraMs;
  tx.envioFimMs = agoraMs + calcularAirtimeMs(tamBytes, loraSF);
  tx.ehDados = true;
  filaTx.push_back(std::move(tx));
}

void SlaveSim::processarEnvioPendente(uint64_t agoraMs, std::mt19937& rng,
                                      std::vector<PacoteTx>& filaTx) {
  if (estadoMeshAtual != MESH_TRANSMITINDO || !transmissaoEmAndamento ||
      transmitindoDados || enviandoRespostaAuxiliar ||
      agoraMs - ultimoEnvioPacoteMs < esperaBlocoMs) {
    return;
  }

  if (aguardandoAck && tentativasBloco >= MAX_TENTATIVAS_BLOCO) {
    perderPai(agoraMs, rng);
    return;
  }
  dispararProximoBlocoBase(agoraMs, rng, filaTx);
}

void SlaveSim::processarOferta(uint64_t agoraMs, std::vector<PacoteTx>& filaTx) {
  if (!paiRespondendo || transmitindoDados || enviandoRespostaAuxiliar ||
      aguardandoAck ||
      !ofertaAgendada.pronta(static_cast<unsigned long>(agoraMs), loraSF)) {
    return;
  }
  SlotTelemetria resposta = ofertaAgendada.pacote;
  ofertaAgendada.cancelar();
  enviandoRespostaAuxiliar = true;

  PacoteTx tx;
  tx.origemId = id;
  tx.bytes.resize(sizeof(resposta));
  std::memcpy(tx.bytes.data(), &resposta, sizeof(resposta));
  tx.envioInicioMs = agoraMs;
  tx.envioFimMs = agoraMs + calcularAirtimeMs(sizeof(resposta), loraSF);
  tx.ehDados = false;
  filaTx.push_back(std::move(tx));
}

void SlaveSim::processar(uint64_t agoraMs, std::mt19937& rng,
                         std::vector<PacoteTx>& filaTx) {
  if (!ativo) return;
  baseDispositivos[0].idOrigem = id;

  if (dispositivoOnline && !transmissaoEmAndamento &&
      !enviandoRespostaAuxiliar &&
      agoraMs - ultimoContatoPaiMs >= timeoutPaiMs) {
    perderPai(agoraMs, rng);
  }

  if (estadoMeshAtual == MESH_BUSCANDO && !enviandoRespostaAuxiliar &&
      agoraMs - inicioJanelaBuscaMs >= ProtocoloMesh::janelaBuscaMs(loraSF)) {
    concluirBusca(agoraMs, rng);
  }

  processarEnvioPendente(agoraMs, rng, filaTx);
  processarOferta(agoraMs, filaTx);

  if (agoraMs - ultimoIncrementoUptimeMs >= 1000ULL) {
    ultimoIncrementoUptimeMs = agoraMs;

    if ((estadoMeshAtual == MESH_AGUARDANDO ||
         estadoMeshAtual == MESH_RECEBENDO) &&
        cronometroProximoEnvioSeg > 0) {
      cronometroProximoEnvioSeg--;
    } else if ((estadoMeshAtual == MESH_AGUARDANDO ||
                estadoMeshAtual == MESH_RECEBENDO) &&
               cronometroProximoEnvioSeg == 0 && !enviandoRespostaAuxiliar &&
               epocaOrigem != 0) {
      cronometroProximoEnvioSeg = tempoCicloMs / 1000UL;

      if (meuPaiID != SEM_PAI) {
        estadoMeshAtual = MESH_TRANSMITINDO;
        transmissaoEmAndamento = true;
        indiceBaseEnvioAtual = 0;
        ultimoEnvioPacoteMs = agoraMs;
        esperaBlocoMs = 0;
      } else {
        estadoMeshAtual = MESH_BUSCANDO;
        inicioJanelaBuscaMs = agoraMs;
        melhorPaiID = SEM_PAI;
        melhorPaiHB = 255;
        melhorPaiRSSI = -150;

        SlotTelemetria grito = {};
        grito.idOrigem = id;
        grito.idDestinatario = 0;
        grito.hb = 0;
        numeroBusca = rng();
        if (numeroBusca == 0) numeroBusca = 1;
        grito.revisaoOrigem = numeroBusca;
        ProtocoloMesh::marcar(grito.valoresPinos, ProtocoloMesh::Busca);

        enviandoRespostaAuxiliar = true;
        PacoteTx tx;
        tx.origemId = id;
        tx.bytes.resize(sizeof(grito));
        std::memcpy(tx.bytes.data(), &grito, sizeof(grito));
        tx.envioInicioMs = agoraMs;
        tx.envioFimMs = agoraMs + calcularAirtimeMs(sizeof(grito), loraSF);
        tx.ehDados = false;
        filaTx.push_back(std::move(tx));

        if (aoIniciarBusca) {
          aoIniciarBusca(numeroBusca, agoraMs);
        }
      }
    }
  }
}

bool SlaveSim::receberPacote(const uint8_t* payload, uint16_t size,
                             int16_t rssi, uint64_t agoraMs, std::mt19937& rng,
                             std::vector<PacoteTx>& filaTx) {
  if (!ativo) return false;
  if (transmitindoDados || enviandoRespostaAuxiliar) return false;
  if (payload == nullptr || size < sizeof(SlotTelemetria) ||
      size > sizeof(PacoteSeisSlots) || size % sizeof(SlotTelemetria) != 0) {
    return false;
  }

  if (size == sizeof(SlotTelemetria)) {
    SlotTelemetria singleSlot = {};
    std::memcpy(&singleSlot, payload, sizeof(SlotTelemetria));
    const uint32_t tempoEstrategico =
        decodificarUint24(singleSlot.tempoDesdeUltimaMudanca);

    // Como Pai: pedido de Busca
    if (singleSlot.valoresPinos[0] == ProtocoloMesh::Busca &&
        singleSlot.idDestinatario == 0 &&
        ProtocoloMesh::idValido(singleSlot.idOrigem) &&
        singleSlot.idOrigem != id && singleSlot.hb == 0 &&
        singleSlot.medida == 0 && tempoEstrategico == 0 &&
        singleSlot.revisaoOrigem > 0 &&
        singleSlot.revisaoOrigem <= UINT32_MAX) {
      if (pontaComSono || meuPaiID == SEM_PAI || !paiRespondendo) {
        return false;
      }
      if (dispositivoOnline &&
          (nosRegistradosNaBase < MAX_NOS_BASE ||
           indiceFilho(singleSlot.idOrigem) >= 0)) {
        SlotTelemetria resposta = {};
        resposta.idOrigem = id;
        resposta.idDestinatario = singleSlot.idOrigem;
        ProtocoloMesh::marcar(resposta.valoresPinos, ProtocoloMesh::Oferta,
                              meuPaiID);
        resposta.revisaoOrigem = singleSlot.revisaoOrigem;
        resposta.hb = baseDispositivos[0].hb;

        const unsigned long espera = sortearIntervalo(
            rng, 70,
            static_cast<uint32_t>(
                ProtocoloMesh::limiteSorteioOfertaMs(loraSF)));
        ofertaAgendada.agendar(resposta, static_cast<unsigned long>(agoraMs),
                               espera);
        return true;
      }
      return false;
    }

    // Como Filho Buscador: Oferta recebida
    if (estadoMeshAtual == MESH_BUSCANDO) {
      if (singleSlot.valoresPinos[0] == ProtocoloMesh::Oferta &&
          singleSlot.idDestinatario == id &&
          ProtocoloMesh::idValido(singleSlot.idOrigem) &&
          singleSlot.idOrigem != id &&
          ProtocoloMesh::sequencia(singleSlot.valoresPinos) != id &&
          singleSlot.hb < 254 && numeroBusca != 0 &&
          singleSlot.revisaoOrigem == numeroBusca &&
          agoraMs - inicioJanelaBuscaMs < ProtocoloMesh::janelaBuscaMs(loraSF) &&
          singleSlot.medida == 0 && tempoEstrategico == 0 &&
          rssi >= rssiMinimo) {
        const int falhaCandidato = ordemFalha(singleSlot.idOrigem);
        const int falhaMelhor = ordemFalha(melhorPaiID);
        const bool priorizarRSSI = (criterioConexao == "RSSI");
        const bool melhorMetrica =
            priorizarRSSI
                ? (rssi > melhorPaiRSSI ||
                   (rssi == melhorPaiRSSI && singleSlot.hb < melhorPaiHB))
                : (singleSlot.hb < melhorPaiHB ||
                   (singleSlot.hb == melhorPaiHB && rssi > melhorPaiRSSI));
        if (melhorPaiID == SEM_PAI || falhaCandidato < falhaMelhor ||
            (falhaCandidato == falhaMelhor && melhorMetrica)) {
          melhorPaiID = singleSlot.idOrigem;
          melhorPaiHB = singleSlot.hb;
          melhorPaiRSSI = rssi;
          return true;
        }
      }
      return false;
    }

    // ACK recebido do pai
    if (singleSlot.valoresPinos[0] == ProtocoloMesh::Ack) {
      if (aguardandoAck && slotsEmVoo > 0 && dispositivoOnline &&
          singleSlot.idDestinatario == id && singleSlot.idOrigem == meuPaiID &&
          singleSlot.medida == 0 && tempoEstrategico == 0 &&
          singleSlot.revisaoOrigem == 0 &&
          ProtocoloMesh::sequencia(singleSlot.valoresPinos) ==
              ProtocoloMesh::sequencia(blocoEmVoo.slots[0].valoresPinos)) {
        if (singleSlot.hb + 1 != baseDispositivos[0].hb) {
          perderPai(agoraMs, rng);
          return true;
        }
        const bool primeiraConfirmacao = !paiRespondendo;
        if (primeiraConfirmacao) {
          totalPaisPerdidos = 0;
        }
        paiRespondendo = true;
        ultimoContatoPaiMs = agoraMs;
        ++totalAcksPai;
        confirmarBloco(agoraMs);
        if (primeiraConfirmacao && aoConfirmarRota) {
          aoConfirmarRota(meuPaiID, baseDispositivos[0].hb, agoraMs);
        }
        return true;
      }
      return false;
    }
  }

  // Bloco de dados de um filho
  const int quantidade = static_cast<int>(size / sizeof(SlotTelemetria));
  const auto* slots = reinterpret_cast<const SlotTelemetria*>(payload);
  const uint16_t remetente = slots[0].idOrigem;
  const uint32_t numero = ProtocoloMesh::sequencia(slots[0].valoresPinos);
  if (slots[0].valoresPinos[0] != ProtocoloMesh::Dados || numero == 0 ||
      slots[0].idDestinatario != id || !ProtocoloMesh::idValido(remetente) ||
      remetente == id || remetente == meuPaiID || pontaComSono ||
      !dispositivoOnline || meuPaiID == SEM_PAI || !paiRespondendo ||
      slots[0].hb != baseDispositivos[0].hb + 1) {
    return false;
  }

  if (!cacheRecepcao.repetido(remetente, numero)) {
    if (!ProtocoloMesh::aceitarBloco(
            slots, quantidade, id, MAX_NOS_BASE - nosRegistradosNaBase,
            [this](uint16_t childId) { return indiceFilho(childId) >= 0; },
            true)) {
      return false;
    }
    for (int s = 0; s < quantidade; ++s) {
      if (slots[s].idOrigem == id) continue;
      int i = indiceFilho(slots[s].idOrigem);
      if (i >= 0 && slots[s].revisaoOrigem <= baseDispositivos[i].revisaoOrigem) {
        continue;
      }
      if (i < 0) i = nosRegistradosNaBase++;
      baseDispositivos[i] = slots[s];
      instanteRecebimentoFilhoMs[i] = timestampUltimoContatoMs[i] = agoraMs;
      if (++ultimaVersaoFilho == 0) ++ultimaVersaoFilho;
      versoesFilhos[i] = ultimaVersaoFilho;
    }
    cacheRecepcao.registrar(remetente, numero);
  }

  SlotTelemetria ack = {};
  ack.idOrigem = id;
  ack.idDestinatario = remetente;
  ack.hb = baseDispositivos[0].hb;
  ProtocoloMesh::marcar(ack.valoresPinos, ProtocoloMesh::Ack, numero);
  const uint64_t atrasoAck = sortearIntervalo(rng, 10, 60);
  enviandoRespostaAuxiliar = true;

  PacoteTx tx;
  tx.origemId = id;
  tx.bytes.resize(sizeof(ack));
  std::memcpy(tx.bytes.data(), &ack, sizeof(ack));
  tx.envioInicioMs = agoraMs + atrasoAck;
  tx.envioFimMs = tx.envioInicioMs + calcularAirtimeMs(sizeof(ack), loraSF);
  tx.ehDados = false;
  filaTx.push_back(std::move(tx));
  return true;
}

void SlaveSim::aoTerminarTx(uint64_t agoraMs, std::mt19937& rng) {
  if (transmitindoDados) {
    transmitindoDados = false;
    aguardandoAck = true;
    ultimoEnvioPacoteMs = agoraMs;
    esperaBlocoMs = sortearIntervalo(rng, 3500, loraSF >= 10 ? 15001 : 5001);
  }
  enviandoRespostaAuxiliar = false;
}

RedeLoRaSim::RedeLoRaSim(uint32_t seed, uint8_t sf, double taxaPerda)
    : loraSF(sf), taxaPerdaPacote(taxaPerda), rng(seed) {
  master.loraSF = sf;
}

SlaveSim& RedeLoRaSim::adicionarSlave(uint16_t id, float temp, float umid) {
  SlaveSim s(id);
  s.loraSF = loraSF;
  s.temperatura = temp;
  s.umidade = umid;
  slaves.push_back(std::move(s));
  return slaves.back();
}

SlaveSim* RedeLoRaSim::buscarSlave(uint16_t id) {
  for (auto& s : slaves) {
    if (s.id == id) return &s;
  }
  return nullptr;
}

void RedeLoRaSim::definirEnlace(uint16_t a, uint16_t b, int16_t rssi,
                                bool ativo) {
  enlaces[{a, b}] = Enlace{ativo, rssi};
  enlaces[{b, a}] = Enlace{ativo, rssi};
}

void RedeLoRaSim::alterarEnlace(uint16_t a, uint16_t b, bool ativo,
                                int16_t rssi) {
  definirEnlace(a, b, rssi, ativo);
}

void RedeLoRaSim::desativarNo(uint16_t id) {
  if (id == MASTER_ID) {
    master.dispositivoOnline = false;
    return;
  }
  if (auto* s = buscarSlave(id)) {
    s->ativo = false;
    s->ofertaAgendada.cancelar();
  }
}

void RedeLoRaSim::ativarNo(uint16_t id) {
  if (id == MASTER_ID) {
    master.dispositivoOnline = true;
    return;
  }
  if (auto* s = buscarSlave(id)) {
    s->ativo = true;
  }
}

void RedeLoRaSim::alterarHbNo(uint16_t id, uint8_t novoHb) {
  if (auto* s = buscarSlave(id)) {
    s->definirHb(novoHb);
  }
}

bool RedeLoRaSim::pacotePerdido() {
  if (taxaPerdaPacote <= 0.0) return false;
  if (taxaPerdaPacote >= 1.0) return true;
  std::uniform_real_distribution<double> dist(0.0, 1.0);
  return dist(rng) < taxaPerdaPacote;
}

void RedeLoRaSim::finalizarTxOrigem(uint16_t origemId) {
  if (origemId == MASTER_ID) {
    master.aoTerminarTx();
    return;
  }
  if (auto* s = buscarSlave(origemId)) {
    s->aoTerminarTx(agoraMs, rng);
  }
}

void RedeLoRaSim::entregarPacote(const PacoteTx& tx) {
  if (tx.bytes.empty()) return;

  if (tx.origemId != MASTER_ID && master.dispositivoOnline) {
    auto it = enlaces.find({tx.origemId, MASTER_ID});
    if (it != enlaces.end() && it->second.ativo && !pacotePerdido()) {
      master.receberPacote(tx.bytes.data(),
                           static_cast<uint16_t>(tx.bytes.size()),
                           it->second.rssi, agoraMs, rng, pacotesEmVoo);
    }
  }

  for (auto& s : slaves) {
    if (s.id == tx.origemId || !s.ativo) continue;
    auto it = enlaces.find({tx.origemId, s.id});
    if (it != enlaces.end() && it->second.ativo && !pacotePerdido()) {
      s.receberPacote(tx.bytes.data(), static_cast<uint16_t>(tx.bytes.size()),
                      it->second.rssi, agoraMs, rng, pacotesEmVoo);
    }
  }
}

void RedeLoRaSim::avancarMs(uint64_t duracaoMs, uint64_t passoMs) {
  if (passoMs == 0) passoMs = 10;
  const uint64_t alvoMs = agoraMs + duracaoMs;
  while (agoraMs < alvoMs) {
    const uint64_t delta = std::min(passoMs, alvoMs - agoraMs);
    agoraMs += delta;

    std::vector<PacoteTx> concluidos;
    auto it = pacotesEmVoo.begin();
    while (it != pacotesEmVoo.end()) {
      if (it->envioFimMs <= agoraMs) {
        concluidos.push_back(std::move(*it));
        it = pacotesEmVoo.erase(it);
      } else {
        ++it;
      }
    }

    for (const auto& tx : concluidos) {
      finalizarTxOrigem(tx.origemId);
      entregarPacote(tx);
    }

    master.processarOferta(agoraMs, pacotesEmVoo);
    for (auto& s : slaves) {
      s.processar(agoraMs, rng, pacotesEmVoo);
    }
  }
}

bool RedeLoRaSim::avancarAte(uint64_t maxDuracaoMs,
                             const std::function<bool()>& condicao,
                             uint64_t passoMs) {
  if (condicao()) return true;
  if (passoMs == 0) passoMs = 10;
  const uint64_t limiteMs = agoraMs + maxDuracaoMs;
  while (agoraMs < limiteMs) {
    avancarMs(std::min(passoMs, limiteMs - agoraMs), passoMs);
    if (condicao()) return true;
  }
  return condicao();
}

void RedeLoRaSim::iniciarRastreamentoFailover(uint16_t noAlvoId,
                                              RegistroFailover& reg) {
  auto* alvo = buscarSlave(noAlvoId);
  if (!alvo) return;

  alvo->aoPerderPai = [&reg](uint16_t paiPerdido, uint64_t tMs) {
    if (reg.falha_iniciada && !reg.perda_registrada) {
      reg.pai_anterior_id = paiPerdido;
      reg.t1_perda_ms = tMs;
      reg.perda_registrada = true;
      reg.tempo_deteccao_ms = tMs - reg.t0_falha_ms;
    }
  };

  alvo->aoIniciarBusca = [&reg](uint32_t /*numBusca*/, uint64_t tMs) {
    if (reg.falha_iniciada && reg.perda_registrada && !reg.reconectado) {
      reg.tentativas_busca++;
      if (reg.t2_primeira_busca_ms == 0) {
        reg.t2_primeira_busca_ms = tMs;
      }
    }
  };

  alvo->aoConfirmarRota = [&reg](uint16_t novoPai, uint8_t novoHb,
                                 uint64_t tMs) {
    if (reg.falha_iniciada && reg.perda_registrada && !reg.reconectado) {
      reg.novo_pai_id = novoPai;
      reg.novo_hb = novoHb;
      reg.t3_confirmacao_ms = tMs;
      reg.tempo_reconexao_ms = tMs - reg.t1_perda_ms;
      reg.tempo_total_ms = tMs - reg.t0_falha_ms;
      reg.reconectado = true;
      if (reg.confirmado_master) {
        reg.sucesso = true;
      }
    }
  };

  master.aoReceberLeitura = [noAlvoId, &reg](const LeituraMaster& leitura) {
    if (leitura.id == noAlvoId && reg.falha_iniciada && reg.perda_registrada &&
        !reg.confirmado_master && leitura.revisao > reg.revisao_pre_falha) {
      reg.confirmado_master = true;
      reg.t_master_ms = leitura.t_ms;
      reg.ultima_temperatura = leitura.temperatura;
      reg.ultima_umidade = leitura.umidade;
      reg.ultimo_rssi = leitura.rssi;
      reg.ultima_revisao = leitura.revisao;
      if (reg.reconectado) {
        reg.sucesso = true;
      }
    }
  };
}

void RedeLoRaSim::marcarFalha(uint16_t noAlvoId, RegistroFailover& reg) {
  auto* alvo = buscarSlave(noAlvoId);
  if (!alvo) return;
  reg.falha_iniciada = true;
  reg.t0_falha_ms = agoraMs;
  reg.pai_anterior_id = alvo->meuPaiID;
  reg.revisao_pre_falha = alvo->baseDispositivos[0].revisaoOrigem;
  // Dispara ciclo de envio em breve para detectar a falha sem esperar 60s
  // ociosos de ciclo normal, preservando as 3 tentativas de bloco reais.
  if (alvo->estadoMeshAtual == MESH_RECEBENDO &&
      alvo->cronometroProximoEnvioSeg > 2) {
    alvo->cronometroProximoEnvioSeg = 2;
  }
}

static void ajustarCicloRapido(RedeLoRaSim& rede, uint32_t cicloMs) {
  for (auto& s : rede.slaves) {
    s.tempoCicloMs = cicloMs;
  }
}

static ResultadoCenario rodarFailoverSimples(const ParametrosSimulacao& params) {
  ResultadoCenario res;
  res.nome = "failover_simples_2_para_2";
  res.params = params;

  RedeLoRaSim rede(params.seed, params.sf, params.taxa_perda);
  rede.adicionarSlave(201, 24.0f, 58.0f).criterioConexao = params.criterio;
  rede.adicionarSlave(202, 24.2f, 59.0f).criterioConexao = params.criterio;
  rede.adicionarSlave(301, 26.5f, 62.0f).criterioConexao = params.criterio;
  ajustarCicloRapido(rede, 20000);

  // Topologia: Master(101) <-> 201, 202; Filho(301) <-> 201 (-65), 202 (-82)
  rede.definirEnlace(MASTER_ID, 201, -68);
  rede.definirEnlace(MASTER_ID, 202, -70);
  rede.definirEnlace(201, 301, -65);
  rede.definirEnlace(202, 301, -82);

  // Fase 1: estabiliza 201 e 202 primeiro, depois 301 conecta em 201
  rede.buscarSlave(301)->cronometroProximoEnvioSeg = 22;
  rede.avancarAte(120000, [&]() {
    auto* p1 = rede.buscarSlave(201);
    auto* p2 = rede.buscarSlave(202);
    auto* f = rede.buscarSlave(301);
    return p1->paiRespondendo && p2->paiRespondendo && f->paiRespondendo &&
           f->meuPaiID == 201 && f->hb() == 2;
  });

  rede.iniciarRastreamentoFailover(301, res.failover);
  rede.marcarFalha(301, res.failover);
  rede.desativarNo(201);

  rede.avancarAte(240000, [&]() { return res.failover.sucesso; });
  return res;
}

static ResultadoCenario rodarFailoverDiretoMaster(
    const ParametrosSimulacao& params) {
  ResultadoCenario res;
  res.nome = "failover_direto_master_2_para_1";
  res.params = params;

  RedeLoRaSim rede(params.seed, params.sf, params.taxa_perda);
  rede.adicionarSlave(201, 24.0f, 58.0f).criterioConexao = "RSSI";
  rede.adicionarSlave(301, 27.1f, 64.0f).criterioConexao = "RSSI";
  ajustarCicloRapido(rede, 20000);

  // Filho(301) ve 201 (-60 dBm) mais forte que Master (-92 dBm)
  rede.definirEnlace(MASTER_ID, 201, -65);
  rede.definirEnlace(201, 301, -60);
  rede.definirEnlace(MASTER_ID, 301, -92);

  rede.buscarSlave(301)->cronometroProximoEnvioSeg = 20;
  rede.avancarAte(120000, [&]() {
    auto* p1 = rede.buscarSlave(201);
    auto* f = rede.buscarSlave(301);
    return p1->paiRespondendo && f->paiRespondendo && f->meuPaiID == 201 &&
           f->hb() == 2;
  });

  rede.iniciarRastreamentoFailover(301, res.failover);
  rede.marcarFalha(301, res.failover);
  rede.desativarNo(201);

  rede.avancarAte(240000, [&]() { return res.failover.sucesso; });
  return res;
}

static ResultadoCenario rodarFailoverMultihop(
    const ParametrosSimulacao& params) {
  ResultadoCenario res;
  res.nome = "failover_multihop_2_para_3";
  res.params = params;

  RedeLoRaSim rede(params.seed, params.sf, params.taxa_perda);
  rede.adicionarSlave(201, 23.5f, 55.0f).criterioConexao = "RSSI";
  rede.adicionarSlave(202, 24.0f, 56.0f).criterioConexao = "RSSI";
  rede.adicionarSlave(203, 24.5f, 57.0f).criterioConexao = "RSSI";
  rede.adicionarSlave(301, 28.0f, 66.0f).criterioConexao = "RSSI";
  ajustarCicloRapido(rede, 20000);

  // Master(101) <-> 201, 202
  // 202 <-> 203 (hb=2)
  // 301 <-> 201 (-62) e 203 (-80)
  rede.definirEnlace(MASTER_ID, 201, -66);
  rede.definirEnlace(MASTER_ID, 202, -68);
  rede.definirEnlace(202, 203, -70);
  rede.definirEnlace(201, 301, -62);
  rede.definirEnlace(203, 301, -80);

  rede.buscarSlave(203)->cronometroProximoEnvioSeg = 20;
  rede.buscarSlave(301)->cronometroProximoEnvioSeg = 42;

  rede.avancarAte(180000, [&]() {
    auto* p1 = rede.buscarSlave(201);
    auto* r1 = rede.buscarSlave(202);
    auto* r2 = rede.buscarSlave(203);
    auto* f = rede.buscarSlave(301);
    return p1->paiRespondendo && r1->paiRespondendo && r2->paiRespondendo &&
           r2->hb() == 2 && f->paiRespondendo && f->meuPaiID == 201 &&
           f->hb() == 2;
  });

  rede.iniciarRastreamentoFailover(301, res.failover);
  rede.marcarFalha(301, res.failover);
  rede.desativarNo(201);

  rede.avancarAte(300000, [&]() { return res.failover.sucesso; });
  return res;
}

static ResultadoCenario rodarMultiplasBuscasZonaMorta(
    const ParametrosSimulacao& params) {
  ResultadoCenario res;
  res.nome = "multiplas_buscas_zona_morta";
  res.params = params;

  RedeLoRaSim rede(params.seed, params.sf, params.taxa_perda);
  rede.adicionarSlave(201, 24.0f, 58.0f).criterioConexao = params.criterio;
  rede.adicionarSlave(202, 24.1f, 58.5f).criterioConexao = params.criterio;
  rede.adicionarSlave(301, 26.8f, 61.5f).criterioConexao = params.criterio;
  ajustarCicloRapido(rede, 20000);

  rede.definirEnlace(MASTER_ID, 201, -66);
  rede.definirEnlace(MASTER_ID, 202, -68);
  rede.definirEnlace(201, 301, -64);
  // Link com 202 inicia desativado (zona morta quando 201 cair)
  rede.definirEnlace(202, 301, -78, false);

  rede.buscarSlave(301)->cronometroProximoEnvioSeg = 20;
  rede.avancarAte(120000, [&]() {
    auto* p1 = rede.buscarSlave(201);
    auto* p2 = rede.buscarSlave(202);
    auto* f = rede.buscarSlave(301);
    return p1->paiRespondendo && p2->paiRespondendo && f->paiRespondendo &&
           f->meuPaiID == 201 && f->hb() == 2;
  });

  rede.iniciarRastreamentoFailover(301, res.failover);
  rede.marcarFalha(301, res.failover);
  rede.desativarNo(201);

  // Mantem zona morta ate o filho concluir ao menos 2 tentativas de busca sem
  // oferta (a 2a busca acontece apos a 1a janela expirar + backoff)
  rede.avancarAte(180000, [&]() { return res.failover.tentativas_busca >= 2; });
  // Libera link com 202 apos a 2a busca iniciar (ou durante ela), permitindo
  // reconexao na 2a ou 3a busca
  rede.avancarMs(ProtocoloMesh::janelaBuscaMs(params.sf) + 500);
  rede.alterarEnlace(202, 301, true, -78);

  rede.avancarAte(240000, [&]() { return res.failover.sucesso; });
  return res;
}

static ResultadoCenario rodarFalhaCascataPaisPerdidos(
    const ParametrosSimulacao& params) {
  ResultadoCenario res;
  res.nome = "falha_cascata_pais_perdidos";
  res.params = params;

  RedeLoRaSim rede(params.seed, params.sf, params.taxa_perda);
  rede.adicionarSlave(201, 24.0f, 57.0f).criterioConexao = params.criterio;
  rede.adicionarSlave(202, 24.1f, 57.5f).criterioConexao = params.criterio;
  rede.adicionarSlave(203, 24.2f, 58.0f).criterioConexao = params.criterio;
  rede.adicionarSlave(301, 27.4f, 63.0f).criterioConexao = params.criterio;
  ajustarCicloRapido(rede, 20000);

  // 201 mais forte (-60), 202 medio (-72), 203 mais fraco (-88)
  rede.definirEnlace(MASTER_ID, 201, -66);
  rede.definirEnlace(MASTER_ID, 202, -68);
  rede.definirEnlace(MASTER_ID, 203, -70);
  rede.definirEnlace(201, 301, -60);
  rede.definirEnlace(202, 301, -72);
  rede.definirEnlace(203, 301, -88);

  rede.buscarSlave(301)->cronometroProximoEnvioSeg = 22;
  rede.avancarAte(120000, [&]() {
    auto* p1 = rede.buscarSlave(201);
    auto* p2 = rede.buscarSlave(202);
    auto* p3 = rede.buscarSlave(203);
    auto* f = rede.buscarSlave(301);
    return p1->paiRespondendo && p2->paiRespondendo && p3->paiRespondendo &&
           f->paiRespondendo && f->meuPaiID == 201 && f->hb() == 2;
  });

  rede.iniciarRastreamentoFailover(301, res.failover);
  rede.marcarFalha(301, res.failover);
  rede.desativarNo(201);

  // Aguarda 301 eleger 202 apos perder 201, e entao derruba 202 e religa 201.
  // Na busca seguinte, 201 (-60) e 203 (-88) ofertam; paisPerdidos[] deve
  // rebaixar 201 e fazer 301 escolher 203 (nao tentado).
  bool cascataInjetada = false;
  rede.avancarAte(360000, [&]() {
    if (!cascataInjetada) {
      auto* f = rede.buscarSlave(301);
      if (f->meuPaiID == 202 && !f->paiRespondendo) {
        rede.desativarNo(202);
        rede.ativarNo(201);
        cascataInjetada = true;
      }
    }
    return res.failover.sucesso;
  });

  res.observacao =
      "Cascata 201->202->203 validando paisPerdidos[] contra retorno de 201";
  return res;
}

static ResultadoCenario rodarPerdaPorMudancaHb(
    const ParametrosSimulacao& params) {
  ResultadoCenario res;
  res.nome = "perda_por_mudanca_hb";
  res.params = params;

  RedeLoRaSim rede(params.seed, params.sf, params.taxa_perda);
  rede.adicionarSlave(201, 24.0f, 58.0f).criterioConexao = params.criterio;
  rede.adicionarSlave(202, 24.3f, 59.0f).criterioConexao = params.criterio;
  rede.adicionarSlave(301, 26.9f, 60.5f).criterioConexao = params.criterio;
  ajustarCicloRapido(rede, 20000);

  rede.definirEnlace(MASTER_ID, 201, -66);
  rede.definirEnlace(MASTER_ID, 202, -68);
  rede.definirEnlace(201, 301, -62);
  rede.definirEnlace(202, 301, -80);

  rede.buscarSlave(301)->cronometroProximoEnvioSeg = 20;
  rede.avancarAte(120000, [&]() {
    auto* p1 = rede.buscarSlave(201);
    auto* p2 = rede.buscarSlave(202);
    auto* f = rede.buscarSlave(301);
    return p1->paiRespondendo && p2->paiRespondendo && f->paiRespondendo &&
           f->meuPaiID == 201 && f->hb() == 2;
  });

  rede.iniciarRastreamentoFailover(301, res.failover);
  rede.marcarFalha(301, res.failover);
  // Altera HB do pai 201 de 1 para 2, invalidando o enlace com 301 (hb=2)
  rede.alterarHbNo(201, 2);

  rede.avancarAte(240000, [&]() { return res.failover.sucesso; });
  return res;
}

static ResultadoCenario rodarBateriaEstatistica(
    const ParametrosSimulacao& params) {
  ResultadoCenario res;
  res.nome = "bateria_estatistica";
  res.params = params;
  res.tem_estatisticas = true;

  const int totalRodadas = params.rodadas > 0 ? params.rodadas : 10;
  res.stats.rodadas = totalRodadas;

  std::vector<uint64_t> temposTotais;
  double somaDet = 0.0;
  double somaRec = 0.0;
  double somaTot = 0.0;
  double somaBuscas = 0.0;

  for (int i = 0; i < totalRodadas; ++i) {
    ParametrosSimulacao pr = params;
    pr.seed = params.seed + static_cast<uint32_t>(i);
    auto r = rodarFailoverSimples(pr);
    res.rodadas_detalhe.push_back(r.failover);
    if (r.failover.sucesso) {
      res.stats.sucessos++;
      somaDet += static_cast<double>(r.failover.tempo_deteccao_ms);
      somaRec += static_cast<double>(r.failover.tempo_reconexao_ms);
      somaTot += static_cast<double>(r.failover.tempo_total_ms);
      somaBuscas += static_cast<double>(r.failover.tentativas_busca);
      temposTotais.push_back(r.failover.tempo_total_ms);
    }
  }

  if (totalRodadas > 0) {
    res.stats.taxa_sucesso =
        static_cast<double>(res.stats.sucessos) / totalRodadas;
  }
  if (!temposTotais.empty()) {
    const double n = static_cast<double>(temposTotais.size());
    res.stats.tempo_deteccao_medio_ms = somaDet / n;
    res.stats.tempo_reconexao_medio_ms = somaRec / n;
    res.stats.tempo_total_medio_ms = somaTot / n;
    res.stats.buscas_media = somaBuscas / n;

    std::sort(temposTotais.begin(), temposTotais.end());
    size_t idx95 = static_cast<size_t>(
        std::ceil(0.95 * static_cast<double>(temposTotais.size())));
    if (idx95 == 0) idx95 = 1;
    if (idx95 > temposTotais.size()) idx95 = temposTotais.size();
    res.stats.tempo_total_p95_ms = temposTotais[idx95 - 1];
  }
  if (!res.rodadas_detalhe.empty()) {
    res.failover = res.rodadas_detalhe.front();
  }
  return res;
}

std::vector<std::string> listarCenarios() {
  return {
      "failover_simples_2_para_2",
      "failover_direto_master_2_para_1",
      "failover_multihop_2_para_3",
      "multiplas_buscas_zona_morta",
      "falha_cascata_pais_perdidos",
      "perda_por_mudanca_hb",
      "bateria_estatistica",
  };
}

ResultadoCenario executarCenario(const std::string& nome,
                                 const ParametrosSimulacao& params) {
  if (nome == "failover_simples_2_para_2") return rodarFailoverSimples(params);
  if (nome == "failover_direto_master_2_para_1")
    return rodarFailoverDiretoMaster(params);
  if (nome == "failover_multihop_2_para_3")
    return rodarFailoverMultihop(params);
  if (nome == "multiplas_buscas_zona_morta")
    return rodarMultiplasBuscasZonaMorta(params);
  if (nome == "falha_cascata_pais_perdidos")
    return rodarFalhaCascataPaisPerdidos(params);
  if (nome == "perda_por_mudanca_hb") return rodarPerdaPorMudancaHb(params);
  if (nome == "bateria_estatistica") return rodarBateriaEstatistica(params);

  ResultadoCenario res;
  res.nome = nome;
  res.params = params;
  res.observacao = "Cenario desconhecido";
  return res;
}

static std::string escaparJson(const std::string& s) {
  std::string out;
  out.reserve(s.size() + 4);
  for (char c : s) {
    switch (c) {
      case '"': out += "\\\""; break;
      case '\\': out += "\\\\"; break;
      case '\n': out += "\\n"; break;
      case '\r': out += "\\r"; break;
      case '\t': out += "\\t"; break;
      default: out.push_back(c); break;
    }
  }
  return out;
}

static void escreverFailoverJson(std::ostringstream& oss,
                                 const RegistroFailover& f) {
  oss << "{"
      << "\"tentativas_busca\":" << f.tentativas_busca << ","
      << "\"pai_anterior_id\":" << f.pai_anterior_id << ","
      << "\"novo_pai_id\":" << f.novo_pai_id << ","
      << "\"novo_hb\":" << static_cast<unsigned>(f.novo_hb) << ","
      << "\"t0_falha_ms\":" << f.t0_falha_ms << ","
      << "\"t1_perda_ms\":" << f.t1_perda_ms << ","
      << "\"t2_primeira_busca_ms\":" << f.t2_primeira_busca_ms << ","
      << "\"t3_confirmacao_ms\":" << f.t3_confirmacao_ms << ","
      << "\"tempo_deteccao_ms\":" << f.tempo_deteccao_ms << ","
      << "\"tempo_reconexao_ms\":" << f.tempo_reconexao_ms << ","
      << "\"tempo_total_ms\":" << f.tempo_total_ms << ","
      << "\"confirmado_master\":" << (f.confirmado_master ? "true" : "false")
      << ","
      << "\"t_master_ms\":" << f.t_master_ms << ","
      << "\"ultima_temperatura\":" << std::fixed << std::setprecision(1)
      << f.ultima_temperatura << ","
      << "\"ultima_umidade\":" << std::fixed << std::setprecision(1)
      << f.ultima_umidade << ","
      << "\"ultimo_rssi\":" << f.ultimo_rssi << ","
      << "\"ultima_revisao\":" << f.ultima_revisao << ","
      << "\"sucesso\":" << (f.sucesso ? "true" : "false") << "}";
}

std::string serializarResultadoJson(const ResultadoCenario& res) {
  std::ostringstream oss;
  oss.imbue(std::locale::classic());
  oss << "{"
      << "\"nome\":\"" << escaparJson(res.nome) << "\","
      << "\"params\":{"
      << "\"seed\":" << res.params.seed << ","
      << "\"taxa_perda\":" << std::fixed << std::setprecision(3)
      << res.params.taxa_perda << ","
      << "\"sf\":" << static_cast<unsigned>(res.params.sf) << ","
      << "\"rodadas\":" << res.params.rodadas << ","
      << "\"criterio\":\"" << escaparJson(res.params.criterio) << "\""
      << "},"
      << "\"failover\":";
  escreverFailoverJson(oss, res.failover);

  if (res.tem_estatisticas) {
    oss << ",\"estatisticas\":{"
        << "\"rodadas\":" << res.stats.rodadas << ","
        << "\"sucessos\":" << res.stats.sucessos << ","
        << "\"taxa_sucesso\":" << std::fixed << std::setprecision(4)
        << res.stats.taxa_sucesso << ","
        << "\"tempo_deteccao_medio_ms\":" << std::fixed << std::setprecision(1)
        << res.stats.tempo_deteccao_medio_ms << ","
        << "\"tempo_reconexao_medio_ms\":" << std::fixed << std::setprecision(1)
        << res.stats.tempo_reconexao_medio_ms << ","
        << "\"tempo_total_medio_ms\":" << std::fixed << std::setprecision(1)
        << res.stats.tempo_total_medio_ms << ","
        << "\"tempo_total_p95_ms\":" << res.stats.tempo_total_p95_ms << ","
        << "\"buscas_media\":" << std::fixed << std::setprecision(2)
        << res.stats.buscas_media << "},"
        << "\"rodadas_detalhe\":[";
    for (size_t i = 0; i < res.rodadas_detalhe.size(); ++i) {
      if (i > 0) oss << ",";
      escreverFailoverJson(oss, res.rodadas_detalhe[i]);
    }
    oss << "]";
  }

  if (!res.observacao.empty()) {
    oss << ",\"observacao\":\"" << escaparJson(res.observacao) << "\"";
  }
  oss << "}";
  return oss.str();
}

std::string serializarListaResultadosJson(
    const std::vector<ResultadoCenario>& resultados) {
  std::ostringstream oss;
  oss.imbue(std::locale::classic());
  oss << "{\"cenarios\":[";
  for (size_t i = 0; i < resultados.size(); ++i) {
    if (i > 0) oss << ",";
    oss << serializarResultadoJson(resultados[i]);
  }
  oss << "]}";
  return oss.str();
}

}  // namespace MeshSim
