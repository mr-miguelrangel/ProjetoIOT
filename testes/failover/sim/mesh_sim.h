#pragma once
#include <cstdint>
#include <functional>
#include <map>
#include <random>
#include <string>
#include <utility>
#include <vector>

#include "../../../codigos/slave/medida_sensor.h"
#include "../../../codigos/slave/protocolo_mesh.h"

namespace MeshSim {

constexpr uint16_t MASTER_ID = 101;
constexpr uint16_t SEM_PAI = 65535;
constexpr int MAX_NOS_BASE = 100;
constexpr uint8_t MAX_TENTATIVAS_BLOCO = 3;
constexpr unsigned long INTERVALO_BLOCOS_MS = 10000;

struct __attribute__((__packed__)) SlotTelemetria {
  uint16_t idOrigem;
  uint16_t idDestinatario;
  uint32_t medida;
  uint8_t valoresPinos[5];
  uint8_t hb;
  uint8_t tempoDesdeUltimaMudanca[3];
  uint64_t revisaoOrigem;
};
static_assert(sizeof(SlotTelemetria) == 25, "Formato de slot LoRa inesperado");

struct __attribute__((__packed__)) PacoteSeisSlots {
  SlotTelemetria slots[6];
};

inline void codificarUint24(uint32_t valor, uint8_t* destino) {
  destino[0] = static_cast<uint8_t>(valor & 0xFF);
  destino[1] = static_cast<uint8_t>((valor >> 8) & 0xFF);
  destino[2] = static_cast<uint8_t>((valor >> 16) & 0xFF);
}

inline uint32_t decodificarUint24(const uint8_t* origem) {
  return (static_cast<uint32_t>(origem[2]) << 16) |
         (static_cast<uint32_t>(origem[1]) << 8) |
         static_cast<uint32_t>(origem[0]);
}

struct LeituraMaster {
  uint16_t id = 0;
  float temperatura = 0.0f;
  float umidade = 0.0f;
  int16_t rssi = 0;
  uint8_t hb = 0;
  uint64_t revisao = 0;
  uint16_t remetente_id = 0;
  uint64_t t_ms = 0;
};

struct PacoteTx {
  uint16_t origemId = 0;
  std::vector<uint8_t> bytes;
  uint64_t envioInicioMs = 0;
  uint64_t envioFimMs = 0;
  bool ehDados = false;
};

struct MasterSim {
  uint16_t id = MASTER_ID;
  uint8_t hb = 0;
  uint8_t loraSF = 7;
  bool dispositivoOnline = true;
  bool enviandoRespostaAuxiliar = false;

  ProtocoloMesh::CacheRecepcao cacheRecepcao;
  ProtocoloMesh::OfertaAgendada<SlotTelemetria> ofertaAgendada;

  struct NodeInfo {
    uint16_t id = 0;
    uint32_t medida = 0;
    uint8_t hb = 0;
    int16_t rssi = 0;
    uint32_t latenciaSeg = 0;
    uint64_t ultimoContatoMs = 0;
    uint64_t revisaoOrigem = 0;
  };
  NodeInfo nos[MAX_NOS_BASE] = {};
  int totalNos = 0;

  std::vector<LeituraMaster> leituras;
  std::function<void(const LeituraMaster&)> aoReceberLeitura;

  int indiceNo(uint16_t nodeId) const;
  bool receberPacote(const uint8_t* payload, uint16_t size, int16_t rssi,
                     uint64_t agoraMs, std::mt19937& rng,
                     std::vector<PacoteTx>& filaTx);
  void processarOferta(uint64_t agoraMs, std::vector<PacoteTx>& filaTx);
  void aoTerminarTx();
};

enum EstadoRadioMesh {
  MESH_AGUARDANDO,
  MESH_BUSCANDO,
  MESH_TRANSMITINDO,
  MESH_RECEBENDO
};

struct SlaveSim {
  uint16_t id = 0;
  uint16_t meuPaiID = SEM_PAI;
  bool paiRespondendo = false;
  bool dispositivoOnline = false;
  bool ativo = true;
  bool pontaComSono = false;
  uint8_t loraSF = 7;
  std::string criterioConexao = "RSSI";  // "RSSI" ou "Saltos"
  int16_t rssiMinimo = -120;
  uint32_t timeoutPaiMs = 180000;
  uint32_t tempoCicloMs = 60000;

  // Sensor simulado
  float temperatura = 25.0f;
  float umidade = 60.0f;
  bool sensorValido = true;

  // Estado interno fiel ao mesh_lora.cpp
  EstadoRadioMesh estadoMeshAtual = MESH_AGUARDANDO;
  uint32_t numeroBusca = 0;
  uint32_t epocaOrigem = 1;
  uint32_t amostraOrigem = 0;
  uint64_t inicioJanelaBuscaMs = 0;
  uint64_t ultimoContatoPaiMs = 0;
  uint64_t ultimoIncrementoUptimeMs = 0;
  uint64_t ultimoEnvioPacoteMs = 0;
  uint64_t esperaBlocoMs = 0;
  uint32_t cronometroProximoEnvioSeg = 2;
  uint32_t totalAcksPai = 0;

  uint16_t melhorPaiID = SEM_PAI;
  uint8_t melhorPaiHB = 255;
  int16_t melhorPaiRSSI = -150;

  uint16_t paisPerdidos[MAX_NOS_BASE] = {};
  int totalPaisPerdidos = 0;

  SlotTelemetria baseDispositivos[MAX_NOS_BASE] = {};
  uint64_t instanteRecebimentoFilhoMs[MAX_NOS_BASE] = {};
  uint64_t timestampUltimoContatoMs[MAX_NOS_BASE] = {};
  uint32_t versoesFilhos[MAX_NOS_BASE] = {};
  uint32_t ultimaVersaoFilho = 0;
  int nosRegistradosNaBase = 1;

  int indiceBaseEnvioAtual = 0;
  bool transmissaoEmAndamento = false;
  PacoteSeisSlots blocoEmVoo = {};
  uint32_t versoesEmVoo[6] = {};
  int slotsEmVoo = 0;
  uint8_t tentativasBloco = 0;
  bool transmitindoDados = false;
  bool aguardandoAck = false;
  bool enviandoRespostaAuxiliar = false;

  ProtocoloMesh::OfertaAgendada<SlotTelemetria> ofertaAgendada;
  ProtocoloMesh::CacheRecepcao cacheRecepcao;

  // Callbacks de telemetria de failover
  std::function<void(uint16_t paiPerdido, uint64_t agoraMs)> aoPerderPai;
  std::function<void(uint32_t numBusca, uint64_t agoraMs)> aoIniciarBusca;
  std::function<void(uint16_t novoPai, uint8_t novoHb, uint64_t agoraMs)>
      aoConfirmarRota;

  explicit SlaveSim(uint16_t nodeId = 0);

  uint8_t hb() const { return baseDispositivos[0].hb; }
  void definirHb(uint8_t novoHb) { baseDispositivos[0].hb = novoHb; }

  int indiceFilho(uint16_t childId) const;
  int ordemFalha(uint16_t paiId) const;
  void perderPai(uint64_t agoraMs, std::mt19937& rng);
  void concluirBusca(uint64_t agoraMs, std::mt19937& rng);
  void confirmarBloco(uint64_t agoraMs);
  void dispararProximoBlocoBase(uint64_t agoraMs, std::mt19937& rng,
                                std::vector<PacoteTx>& filaTx);
  void processarEnvioPendente(uint64_t agoraMs, std::mt19937& rng,
                              std::vector<PacoteTx>& filaTx);
  void processarOferta(uint64_t agoraMs, std::vector<PacoteTx>& filaTx);
  void processar(uint64_t agoraMs, std::mt19937& rng,
                 std::vector<PacoteTx>& filaTx);
  bool receberPacote(const uint8_t* payload, uint16_t size, int16_t rssi,
                     uint64_t agoraMs, std::mt19937& rng,
                     std::vector<PacoteTx>& filaTx);
  void aoTerminarTx(uint64_t agoraMs, std::mt19937& rng);
};

struct Enlace {
  bool ativo = false;
  int16_t rssi = -120;
};

struct RegistroFailover {
  int tentativas_busca = 0;
  uint16_t pai_anterior_id = SEM_PAI;
  uint16_t novo_pai_id = SEM_PAI;
  uint8_t novo_hb = 0;
  uint64_t t0_falha_ms = 0;
  uint64_t t1_perda_ms = 0;
  uint64_t t2_primeira_busca_ms = 0;
  uint64_t t3_confirmacao_ms = 0;
  uint64_t tempo_deteccao_ms = 0;
  uint64_t tempo_reconexao_ms = 0;
  uint64_t tempo_total_ms = 0;
  bool confirmado_master = false;
  uint64_t t_master_ms = 0;
  float ultima_temperatura = 0.0f;
  float ultima_umidade = 0.0f;
  int16_t ultimo_rssi = 0;
  uint64_t ultima_revisao = 0;
  bool sucesso = false;

  // Auxiliares internos de rastreamento
  bool falha_iniciada = false;
  bool perda_registrada = false;
  bool reconectado = false;
  uint64_t revisao_pre_falha = 0;
};

struct ParametrosSimulacao {
  uint32_t seed = 42;
  double taxa_perda = 0.0;
  uint8_t sf = 7;
  int rodadas = 10;
  std::string criterio = "RSSI";
};

struct ResumoEstatistico {
  int rodadas = 0;
  int sucessos = 0;
  double taxa_sucesso = 0.0;
  double tempo_deteccao_medio_ms = 0.0;
  double tempo_reconexao_medio_ms = 0.0;
  double tempo_total_medio_ms = 0.0;
  uint64_t tempo_total_p95_ms = 0;
  double buscas_media = 0.0;
};

struct ResultadoCenario {
  std::string nome;
  ParametrosSimulacao params;
  RegistroFailover failover;
  bool tem_estatisticas = false;
  ResumoEstatistico stats;
  std::vector<RegistroFailover> rodadas_detalhe;
  std::string observacao;
};

class RedeLoRaSim {
 public:
  MasterSim master;
  std::vector<SlaveSim> slaves;
  uint64_t agoraMs = 0;
  uint8_t loraSF = 7;
  double taxaPerdaPacote = 0.0;
  std::mt19937 rng;
  std::map<std::pair<uint16_t, uint16_t>, Enlace> enlaces;
  std::vector<PacoteTx> pacotesEmVoo;

  explicit RedeLoRaSim(uint32_t seed = 42, uint8_t sf = 7,
                       double taxaPerda = 0.0);

  SlaveSim& adicionarSlave(uint16_t id, float temp = 25.0f, float umid = 60.0f);
  SlaveSim* buscarSlave(uint16_t id);

  void definirEnlace(uint16_t a, uint16_t b, int16_t rssi, bool ativo = true);
  void alterarEnlace(uint16_t a, uint16_t b, bool ativo, int16_t rssi);
  void desativarNo(uint16_t id);
  void ativarNo(uint16_t id);
  void alterarHbNo(uint16_t id, uint8_t novoHb);

  void avancarMs(uint64_t duracaoMs, uint64_t passoMs = 10);
  bool avancarAte(uint64_t maxDuracaoMs,
                  const std::function<bool()>& condicao,
                  uint64_t passoMs = 10);

  void iniciarRastreamentoFailover(uint16_t noAlvoId, RegistroFailover& reg);
  void marcarFalha(uint16_t noAlvoId, RegistroFailover& reg);

 private:
  void entregarPacote(const PacoteTx& tx);
  bool pacotePerdido();
  void finalizarTxOrigem(uint16_t origemId);
};

std::vector<std::string> listarCenarios();
ResultadoCenario executarCenario(const std::string& nome,
                                 const ParametrosSimulacao& params = {});
std::string serializarResultadoJson(const ResultadoCenario& res);
std::string serializarListaResultadosJson(
    const std::vector<ResultadoCenario>& resultados);

}  // namespace MeshSim
