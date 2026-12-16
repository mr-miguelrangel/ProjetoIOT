#include "mesh_sim.h"
#include "test_framework.h"

#include <cstring>
#include <random>

using namespace MeshSim;

int main() {
  describe("Slice 1: ProtocoloMesh, SlotTelemetria e MasterSim", []() {
    it("SlotTelemetria tem exatamente 25 bytes e codifica/decodifica MedidaSensor",
       []() {
         EXPECT_EQ(sizeof(SlotTelemetria), size_t(25));
         uint32_t m = MedidaSensor::codificar(24.5f, 61.2f);
         EXPECT_TRUE(MedidaSensor::valida(m));
         EXPECT_EQ(int(std::lround(MedidaSensor::temperatura(m) * 10.0f)), 245);
         EXPECT_EQ(int(std::lround(MedidaSensor::umidade(m) * 10.0f)), 612);
       });

    it("MasterSim aceita bloco de dados valido (hb=1), registra leitura e envia ACK",
       []() {
         MasterSim master;
         std::mt19937 rng(42);
         std::vector<PacoteTx> filaTx;

         SlotTelemetria slot = {};
         slot.idOrigem = 201;
         slot.idDestinatario = MASTER_ID;
         slot.medida = MedidaSensor::codificar(26.3f, 55.0f);
         ProtocoloMesh::marcar(slot.valoresPinos, ProtocoloMesh::Dados, 777);
         slot.hb = 1;
         slot.revisaoOrigem = (uint64_t(1) << 32) | 1;

         bool ok = master.receberPacote(
             reinterpret_cast<const uint8_t*>(&slot), sizeof(slot), -72, 1000,
             rng, filaTx);
         EXPECT_TRUE(ok);
         EXPECT_EQ(master.leituras.size(), size_t(1));
         EXPECT_EQ(master.leituras[0].id, uint16_t(201));
         EXPECT_EQ(master.leituras[0].hb, uint8_t(1));
         EXPECT_EQ(master.leituras[0].rssi, int16_t(-72));
         EXPECT_EQ(master.leituras[0].remetente_id, uint16_t(201));
         EXPECT_EQ(filaTx.size(), size_t(1));

         SlotTelemetria ack = {};
         std::memcpy(&ack, filaTx[0].bytes.data(), sizeof(ack));
         EXPECT_EQ(ack.valoresPinos[0], ProtocoloMesh::Ack);
         EXPECT_EQ(ProtocoloMesh::sequencia(ack.valoresPinos), uint32_t(777));
         EXPECT_EQ(ack.idOrigem, MASTER_ID);
         EXPECT_EQ(ack.idDestinatario, uint16_t(201));
         EXPECT_EQ(ack.hb, uint8_t(0));
       });

    it("MasterSim agenda Oferta ao receber Busca valida", []() {
      MasterSim master;
      master.loraSF = 7;
      std::mt19937 rng(42);
      std::vector<PacoteTx> filaTx;

      SlotTelemetria busca = {};
      busca.idOrigem = 201;
      busca.idDestinatario = 0;
      busca.hb = 0;
      busca.revisaoOrigem = 99;
      ProtocoloMesh::marcar(busca.valoresPinos, ProtocoloMesh::Busca);

      bool ok = master.receberPacote(reinterpret_cast<const uint8_t*>(&busca),
                                     sizeof(busca), -70, 1000, rng, filaTx);
      EXPECT_TRUE(ok);
      EXPECT_EQ(filaTx.size(), size_t(0));
      master.processarOferta(1000 + 2000, filaTx);
      EXPECT_EQ(filaTx.size(), size_t(1));

      SlotTelemetria oferta = {};
      std::memcpy(&oferta, filaTx[0].bytes.data(), sizeof(oferta));
      EXPECT_EQ(oferta.valoresPinos[0], ProtocoloMesh::Oferta);
      EXPECT_EQ(oferta.idOrigem, MASTER_ID);
      EXPECT_EQ(oferta.idDestinatario, uint16_t(201));
      EXPECT_EQ(oferta.hb, uint8_t(0));
      EXPECT_EQ(oferta.revisaoOrigem, uint64_t(99));
    });
  });

  describe("Slice 2: SlaveSim eleicao, paisPerdidos e perderPai", []() {
    it("criterio RSSI prioriza sinal mais forte; criterio Saltos prioriza menor HB",
       []() {
         std::mt19937 rng(7);
         std::vector<PacoteTx> filaTx;

         auto montarOferta = [](uint16_t origem, uint16_t dest, uint16_t paiDoPai,
                                uint8_t hb, uint32_t numBusca) {
           SlotTelemetria o = {};
           o.idOrigem = origem;
           o.idDestinatario = dest;
           o.hb = hb;
           o.revisaoOrigem = numBusca;
           ProtocoloMesh::marcar(o.valoresPinos, ProtocoloMesh::Oferta,
                                 paiDoPai);
           return o;
         };

         // Criterio RSSI: 202 (hb=2, rssi=-60) vence 201 (hb=1, rssi=-85)
         SlaveSim sRssi(301);
         sRssi.criterioConexao = "RSSI";
         sRssi.estadoMeshAtual = MESH_BUSCANDO;
         sRssi.numeroBusca = 55;
         sRssi.inicioJanelaBuscaMs = 1000;

         auto o1 = montarOferta(201, 301, 101, 1, 55);
         auto o2 = montarOferta(202, 301, 201, 2, 55);
         sRssi.receberPacote(reinterpret_cast<const uint8_t*>(&o1), sizeof(o1),
                             -85, 1200, rng, filaTx);
         sRssi.receberPacote(reinterpret_cast<const uint8_t*>(&o2), sizeof(o2),
                             -60, 1300, rng, filaTx);
         sRssi.concluirBusca(12000, rng);
         EXPECT_EQ(sRssi.meuPaiID, uint16_t(202));
         EXPECT_EQ(sRssi.hb(), uint8_t(3));

         // Criterio Saltos: 201 (hb=1, rssi=-85) vence 202 (hb=2, rssi=-60)
         SlaveSim sSaltos(301);
         sSaltos.criterioConexao = "Saltos";
         sSaltos.estadoMeshAtual = MESH_BUSCANDO;
         sSaltos.numeroBusca = 56;
         sSaltos.inicioJanelaBuscaMs = 1000;

         auto o3 = montarOferta(201, 301, 101, 1, 56);
         auto o4 = montarOferta(202, 301, 201, 2, 56);
         sSaltos.receberPacote(reinterpret_cast<const uint8_t*>(&o3),
                               sizeof(o3), -85, 1200, rng, filaTx);
         sSaltos.receberPacote(reinterpret_cast<const uint8_t*>(&o4),
                               sizeof(o4), -60, 1300, rng, filaTx);
         sSaltos.concluirBusca(12000, rng);
         EXPECT_EQ(sSaltos.meuPaiID, uint16_t(201));
         EXPECT_EQ(sSaltos.hb(), uint8_t(2));
       });

    it("paisPerdidos rebaixa pai falho em favor de candidato ainda nao tentado",
       []() {
         std::mt19937 rng(9);
         std::vector<PacoteTx> filaTx;

         SlaveSim s(301);
         s.criterioConexao = "RSSI";
         s.meuPaiID = 201;
         s.dispositivoOnline = true;
         s.paiRespondendo = true;
         s.definirHb(2);
         s.perderPai(5000, rng);

         EXPECT_EQ(s.meuPaiID, SEM_PAI);
         EXPECT_FALSE(s.dispositivoOnline);
         EXPECT_EQ(s.ordemFalha(201), 0);

         s.estadoMeshAtual = MESH_BUSCANDO;
         s.numeroBusca = 77;
         s.inicioJanelaBuscaMs = 6000;

         SlotTelemetria oFalho = {};
         oFalho.idOrigem = 201;
         oFalho.idDestinatario = 301;
         oFalho.hb = 1;
         oFalho.revisaoOrigem = 77;
         ProtocoloMesh::marcar(oFalho.valoresPinos, ProtocoloMesh::Oferta, 101);

         SlotTelemetria oNovo = {};
         oNovo.idOrigem = 202;
         oNovo.idDestinatario = 301;
         oNovo.hb = 1;
         oNovo.revisaoOrigem = 77;
         ProtocoloMesh::marcar(oNovo.valoresPinos, ProtocoloMesh::Oferta, 101);

         // Mesmo com RSSI muito melhor (-50 vs -90), 201 perdeu e cede para 202
         s.receberPacote(reinterpret_cast<const uint8_t*>(&oFalho),
                         sizeof(oFalho), -50, 6200, rng, filaTx);
         s.receberPacote(reinterpret_cast<const uint8_t*>(&oNovo),
                         sizeof(oNovo), -90, 6300, rng, filaTx);
         s.concluirBusca(17000, rng);
         EXPECT_EQ(s.meuPaiID, uint16_t(202));
         EXPECT_EQ(s.hb(), uint8_t(2));
       });

    it("perderPai dispara imediatamente ao receber ACK com hb incompativel",
       []() {
         std::mt19937 rng(11);
         std::vector<PacoteTx> filaTx;

         SlaveSim s(301);
         s.meuPaiID = 201;
         s.dispositivoOnline = true;
         s.paiRespondendo = true;
         s.definirHb(2);
         s.aguardandoAck = true;
         s.slotsEmVoo = 1;
         ProtocoloMesh::marcar(s.blocoEmVoo.slots[0].valoresPinos,
                               ProtocoloMesh::Dados, 1234);

         SlotTelemetria ack = {};
         ack.idOrigem = 201;
         ack.idDestinatario = 301;
         ack.hb = 2;  // incompativel: 2 + 1 != 2
         ProtocoloMesh::marcar(ack.valoresPinos, ProtocoloMesh::Ack, 1234);

         s.receberPacote(reinterpret_cast<const uint8_t*>(&ack), sizeof(ack),
                         -70, 8000, rng, filaTx);
         EXPECT_EQ(s.meuPaiID, SEM_PAI);
         EXPECT_FALSE(s.dispositivoOnline);
         EXPECT_FALSE(s.paiRespondendo);
         EXPECT_EQ(s.ordemFalha(201), 0);
       });
  });

  describe("Slice 3: RedeLoRaSim e cenarios 1, 2 e 3", []() {
    it("Cenario 1 (failover_simples_2_para_2): troca de PaiA(201) para PaiB(202) mantendo hb=2 e confirma no Master",
       []() {
         ParametrosSimulacao p;
         p.seed = 42;
         p.sf = 7;
         p.taxa_perda = 0.0;
         auto res = executarCenario("failover_simples_2_para_2", p);
         EXPECT_TRUE(res.failover.sucesso);
         EXPECT_EQ(res.failover.pai_anterior_id, uint16_t(201));
         EXPECT_EQ(res.failover.novo_pai_id, uint16_t(202));
         EXPECT_EQ(res.failover.novo_hb, uint8_t(2));
         EXPECT_TRUE(res.failover.confirmado_master);
         EXPECT_GE(res.failover.tentativas_busca, 1);
         EXPECT_GE(res.failover.tempo_total_ms, res.failover.tempo_deteccao_ms);
       });

    it("Cenario 2 (failover_direto_master_2_para_1): promove filho de hb=2 para conexao direta ao Master(101, hb=1)",
       []() {
         ParametrosSimulacao p;
         p.seed = 42;
         p.sf = 7;
         auto res = executarCenario("failover_direto_master_2_para_1", p);
         EXPECT_TRUE(res.failover.sucesso);
         EXPECT_EQ(res.failover.pai_anterior_id, uint16_t(201));
         EXPECT_EQ(res.failover.novo_pai_id, MASTER_ID);
         EXPECT_EQ(res.failover.novo_hb, uint8_t(1));
         EXPECT_TRUE(res.failover.confirmado_master);
       });

    it("Cenario 3 (failover_multihop_2_para_3): reconecta via Relay2(203) com hb=3 e entrega telemetria ao Master",
       []() {
         ParametrosSimulacao p;
         p.seed = 42;
         p.sf = 7;
         auto res = executarCenario("failover_multihop_2_para_3", p);
         EXPECT_TRUE(res.failover.sucesso);
         EXPECT_EQ(res.failover.pai_anterior_id, uint16_t(201));
         EXPECT_EQ(res.failover.novo_pai_id, uint16_t(203));
         EXPECT_EQ(res.failover.novo_hb, uint8_t(3));
         EXPECT_TRUE(res.failover.confirmado_master);
       });
  });

  describe("Slice 4: Cenarios 4, 5, 6 e 7 (zona morta, cascata, hb e bateria)",
           []() {
             it("Cenario 4 (multiplas_buscas_zona_morta): executa >= 2 buscas em zona morta antes de reconectar",
                []() {
                  ParametrosSimulacao p;
                  p.seed = 42;
                  p.sf = 7;
                  auto res = executarCenario("multiplas_buscas_zona_morta", p);
                  EXPECT_TRUE(res.failover.sucesso);
                  EXPECT_GE(res.failover.tentativas_busca, 2);
                  EXPECT_EQ(res.failover.novo_pai_id, uint16_t(202));
                  EXPECT_EQ(res.failover.novo_hb, uint8_t(2));
                  EXPECT_TRUE(res.failover.confirmado_master);
                });

             it("Cenario 5 (falha_cascata_pais_perdidos): ignora pais falhos (201 e 202) e escolhe 203 nao tentado",
                []() {
                  ParametrosSimulacao p;
                  p.seed = 42;
                  p.sf = 7;
                  auto res = executarCenario("falha_cascata_pais_perdidos", p);
                  EXPECT_TRUE(res.failover.sucesso);
                  EXPECT_EQ(res.failover.novo_pai_id, uint16_t(203));
                  EXPECT_TRUE(res.failover.confirmado_master);
                  EXPECT_GE(res.failover.tentativas_busca, 2);
                });

             it("Cenario 6 (perda_por_mudanca_hb): mudanca de hb do pai dispara perderPai e reconexao",
                []() {
                  ParametrosSimulacao p;
                  p.seed = 42;
                  p.sf = 7;
                  auto res = executarCenario("perda_por_mudanca_hb", p);
                  EXPECT_TRUE(res.failover.sucesso);
                  EXPECT_EQ(res.failover.pai_anterior_id, uint16_t(201));
                  EXPECT_EQ(res.failover.novo_pai_id, uint16_t(202));
                  EXPECT_EQ(res.failover.novo_hb, uint8_t(2));
                  EXPECT_TRUE(res.failover.confirmado_master);
                });

             it("Cenario 7 (bateria_estatistica): roda N rodadas com perda e calcula metricas agregadas",
                []() {
                  ParametrosSimulacao p;
                  p.seed = 100;
                  p.sf = 7;
                  p.taxa_perda = 0.1;
                  p.rodadas = 5;
                  auto res = executarCenario("bateria_estatistica", p);
                  EXPECT_TRUE(res.tem_estatisticas);
                  EXPECT_EQ(res.stats.rodadas, 5);
                  EXPECT_EQ(res.rodadas_detalhe.size(), size_t(5));
                  EXPECT_GE(res.stats.sucessos, 4);
                  EXPECT_GE(res.stats.tempo_total_p95_ms, uint64_t(1));
                });
           });

  describe("Slice 5: Serializacao JSON para CLI sim_runner", []() {
    it("serializa ResultadoCenario com campos obrigatorios de failover", []() {
      ParametrosSimulacao p;
      p.seed = 42;
      auto res = executarCenario("failover_simples_2_para_2", p);
      std::string json = serializarResultadoJson(res);
      EXPECT_NE(json.find("\"nome\":\"failover_simples_2_para_2\""),
                std::string::npos);
      EXPECT_NE(json.find("\"sucesso\":true"), std::string::npos);
      EXPECT_NE(json.find("\"confirmado_master\":true"), std::string::npos);
      EXPECT_NE(json.find("\"novo_pai_id\":202"), std::string::npos);
    });
  });

  describe("[Cyclomatic Coverage] ProtocoloMesh", [&]() {
    it("idValido verifica fronteiras 0, 1, 65534 e 65535", []() {
      EXPECT_FALSE(ProtocoloMesh::idValido(0));
      EXPECT_TRUE(ProtocoloMesh::idValido(1));
      EXPECT_TRUE(ProtocoloMesh::idValido(65534));
      EXPECT_FALSE(ProtocoloMesh::idValido(65535));
    });

    it("janelaBuscaMs e limiteSorteioOfertaMs alternam exatamente em sf=9 vs sf=10",
       []() {
         EXPECT_EQ(ProtocoloMesh::janelaBuscaMs(7), 10000UL);
         EXPECT_EQ(ProtocoloMesh::janelaBuscaMs(9), 10000UL);
         EXPECT_EQ(ProtocoloMesh::janelaBuscaMs(10), 14000UL);
         EXPECT_EQ(ProtocoloMesh::janelaBuscaMs(12), 14000UL);

         EXPECT_EQ(ProtocoloMesh::limiteSorteioOfertaMs(7), 1401L);
         EXPECT_EQ(ProtocoloMesh::limiteSorteioOfertaMs(9), 1401L);
         EXPECT_EQ(ProtocoloMesh::limiteSorteioOfertaMs(10), 8501L);
         EXPECT_EQ(ProtocoloMesh::limiteSorteioOfertaMs(12), 8501L);
       });

    it("OfertaAgendada::pronta valida antes do prazo, no limite exato e expiracao (sf=9 e sf=10)",
       []() {
         SlotTelemetria oferta1 = {};
         oferta1.idOrigem = 201;
         oferta1.idDestinatario = 301;

         SlotTelemetria oferta2 = {};
         oferta2.idOrigem = 202;
         oferta2.idDestinatario = 302;

         // sf=9: prazo de expiracao = 2400ms
         ProtocoloMesh::OfertaAgendada<SlotTelemetria> ag9;
         ag9.agendar(oferta1, 1000UL, 500UL);
         // Segunda chamada com oferta ja pendente deve ser ignorada
         ag9.agendar(oferta2, 1000UL, 100UL);
         EXPECT_EQ(ag9.pacote.idDestinatario, uint16_t(301));

         EXPECT_FALSE(ag9.pronta(1499UL, 9));  // espera - 1
         EXPECT_TRUE(ag9.pronta(1500UL, 9));   // espera exata
         EXPECT_TRUE(ag9.pronta(3400UL, 9));   // inicio + 2400 (limite exato)
         EXPECT_FALSE(ag9.pronta(3401UL, 9));  // inicio + 2401 (expirada -> cancela)
         EXPECT_EQ(ag9.pacote.idDestinatario, uint16_t(0));

         // sf=10: prazo de expiracao = 9500ms
         ProtocoloMesh::OfertaAgendada<SlotTelemetria> ag10;
         ag10.agendar(oferta1, 2000UL, 1000UL);
         EXPECT_FALSE(ag10.pronta(2999UL, 10));
         EXPECT_TRUE(ag10.pronta(3000UL, 10));
         EXPECT_TRUE(ag10.pronta(11500UL, 10));   // inicio + 9500 (limite exato)
         EXPECT_FALSE(ag10.pronta(11501UL, 10));  // inicio + 9501 (expirada)
         EXPECT_EQ(ag10.pacote.idDestinatario, uint16_t(0));
       });

    it("aceitarBloco valida origem invalida, destinatario, revisao, reflexo, duplicata e vagas",
       []() {
         auto criarSlot = [](uint16_t orig, uint16_t dest, uint64_t rev) {
           SlotTelemetria s = {};
           s.idOrigem = orig;
           s.idDestinatario = dest;
           s.revisaoOrigem = rev;
           return s;
         };
         auto nenhumConhecido = [](uint16_t) { return false; };
         auto conhece201 = [](uint16_t id) { return id == 201; };
         const uint64_t revValida = (uint64_t(1) << 32) | 1ULL;

         // Origem invalida (0 e 65535)
         SlotTelemetria s0 = criarSlot(0, 101, revValida);
         SlotTelemetria s65535 = criarSlot(65535, 101, revValida);
         EXPECT_FALSE(ProtocoloMesh::aceitarBloco(&s0, 1, 101, 5, nenhumConhecido));
         EXPECT_FALSE(ProtocoloMesh::aceitarBloco(&s65535, 1, 101, 5, nenhumConhecido));

         // Destinatario divergente
         SlotTelemetria sDest = criarSlot(201, 999, revValida);
         EXPECT_FALSE(ProtocoloMesh::aceitarBloco(&sDest, 1, 101, 5, nenhumConhecido));

         // Revisao 0, epoca 0 ou amostra 0
         SlotTelemetria sRev0 = criarSlot(201, 101, 0ULL);
         SlotTelemetria sEpoca0 = criarSlot(201, 101, 5ULL);
         SlotTelemetria sAmostra0 = criarSlot(201, 101, uint64_t(1) << 32);
         EXPECT_FALSE(ProtocoloMesh::aceitarBloco(&sRev0, 1, 101, 5, nenhumConhecido));
         EXPECT_FALSE(ProtocoloMesh::aceitarBloco(&sEpoca0, 1, 101, 5, nenhumConhecido));
         EXPECT_FALSE(ProtocoloMesh::aceitarBloco(&sAmostra0, 1, 101, 5, nenhumConhecido));

         // Reflexo negado vs permitido (e sem consumir vaga)
         SlotTelemetria sReflexo = criarSlot(101, 101, revValida);
         EXPECT_FALSE(ProtocoloMesh::aceitarBloco(&sReflexo, 1, 101, 0, nenhumConhecido, false));
         EXPECT_TRUE(ProtocoloMesh::aceitarBloco(&sReflexo, 1, 101, 0, nenhumConhecido, true));

         // Origem duplicada no mesmo bloco
         SlotTelemetria dup[2] = {
             criarSlot(201, 101, revValida),
             criarSlot(201, 101, revValida + 1),
         };
         EXPECT_FALSE(ProtocoloMesh::aceitarBloco(dup, 2, 101, 5, nenhumConhecido));

         // Vagas esgotadas vs no conhecido vs limite exato de vagas
         SlotTelemetria s201 = criarSlot(201, 101, revValida);
         EXPECT_FALSE(ProtocoloMesh::aceitarBloco(&s201, 1, 101, 0, nenhumConhecido));
         EXPECT_TRUE(ProtocoloMesh::aceitarBloco(&s201, 1, 101, 0, conhece201));

         SlotTelemetria doisNovos[2] = {
             criarSlot(201, 101, revValida),
             criarSlot(202, 101, revValida),
         };
         EXPECT_FALSE(ProtocoloMesh::aceitarBloco(doisNovos, 2, 101, 1, nenhumConhecido));
         EXPECT_TRUE(ProtocoloMesh::aceitarBloco(doisNovos, 2, 101, 2, nenhumConhecido));
         EXPECT_TRUE(ProtocoloMesh::aceitarBloco(doisNovos, 2, 101, 1, conhece201));
       });

    it("CacheRecepcao cobre novo, repetido, atualizacao de numero e wrap-around de 100 entradas",
       []() {
         ProtocoloMesh::CacheRecepcao cache;
         EXPECT_FALSE(cache.repetido(10, 1));

         cache.registrar(10, 1);
         EXPECT_TRUE(cache.repetido(10, 1));
         EXPECT_FALSE(cache.repetido(10, 2));

         // Atualiza numero da mesma origem sem consumir nova entrada
         cache.registrar(10, 2);
         EXPECT_FALSE(cache.repetido(10, 1));
         EXPECT_TRUE(cache.repetido(10, 2));
         EXPECT_EQ(cache.proxima, 1U);

         // Preenche entradas restantes ate 100 (origens 101..199 -> 99 novas + origem 10 = 100)
         for (uint16_t id = 101; id <= 199; ++id) {
           cache.registrar(id, 500U + id);
         }
         EXPECT_EQ(cache.proxima, 0U);  // deu a volta exata no buffer de 100
         EXPECT_TRUE(cache.repetido(10, 2));
         EXPECT_TRUE(cache.repetido(101, 601U));
         EXPECT_TRUE(cache.repetido(199, 699U));

         // 101a entrada sobrescreve a posicao 0 (origem 10)
         cache.registrar(200, 700U);
         EXPECT_EQ(cache.proxima, 1U);
         EXPECT_FALSE(cache.repetido(10, 2));
         EXPECT_TRUE(cache.repetido(101, 601U));
         EXPECT_TRUE(cache.repetido(200, 700U));
       });
  });

  describe("[Cyclomatic Coverage] MasterSim::receberPacote", [&]() {
    it("rejeita payloads invalidos, ocupado, remetente invalido, offline e hb != 1",
       []() {
         MasterSim master;
         std::mt19937 rng(1);
         std::vector<PacoteTx> filaTx;

         SlotTelemetria slot = {};
         slot.idOrigem = 201;
         slot.idDestinatario = MASTER_ID;
         slot.medida = MedidaSensor::codificar(25.0f, 50.0f);
         slot.hb = 1;
         slot.revisaoOrigem = (uint64_t(1) << 32) | 1ULL;
         ProtocoloMesh::marcar(slot.valoresPinos, ProtocoloMesh::Dados, 10);

         // Payload nulo ou tamanhos fora de [25..150] multiplos de 25
         EXPECT_FALSE(master.receberPacote(nullptr, sizeof(slot), -70, 1000, rng, filaTx));
         EXPECT_FALSE(master.receberPacote(reinterpret_cast<const uint8_t*>(&slot), 24, -70, 1000, rng, filaTx));
         EXPECT_FALSE(master.receberPacote(reinterpret_cast<const uint8_t*>(&slot), 26, -70, 1000, rng, filaTx));
         EXPECT_FALSE(master.receberPacote(reinterpret_cast<const uint8_t*>(&slot), 175, -70, 1000, rng, filaTx));

         // Master ocupado enviando resposta auxiliar
         master.enviandoRespostaAuxiliar = true;
         EXPECT_FALSE(master.receberPacote(reinterpret_cast<const uint8_t*>(&slot), sizeof(slot), -70, 1000, rng, filaTx));
         master.enviandoRespostaAuxiliar = false;

         // Remetente invalido (0, 65535, proprio MASTER_ID)
         slot.idOrigem = 0;
         EXPECT_FALSE(master.receberPacote(reinterpret_cast<const uint8_t*>(&slot), sizeof(slot), -70, 1000, rng, filaTx));
         slot.idOrigem = 65535;
         EXPECT_FALSE(master.receberPacote(reinterpret_cast<const uint8_t*>(&slot), sizeof(slot), -70, 1000, rng, filaTx));
         slot.idOrigem = MASTER_ID;
         EXPECT_FALSE(master.receberPacote(reinterpret_cast<const uint8_t*>(&slot), sizeof(slot), -70, 1000, rng, filaTx));

         // Dados com hb != 1 (ex: hb=2)
         slot.idOrigem = 201;
         slot.hb = 2;
         EXPECT_FALSE(master.receberPacote(reinterpret_cast<const uint8_t*>(&slot), sizeof(slot), -70, 1000, rng, filaTx));

         // Busca com Master offline
         SlotTelemetria busca = {};
         busca.idOrigem = 201;
         busca.revisaoOrigem = 7;
         ProtocoloMesh::marcar(busca.valoresPinos, ProtocoloMesh::Busca);
         master.dispositivoOnline = false;
         EXPECT_FALSE(master.receberPacote(reinterpret_cast<const uint8_t*>(&busca), sizeof(busca), -70, 1000, rng, filaTx));
         EXPECT_EQ(filaTx.size(), size_t(0));
       });

    it("reenvia ACK sem duplicar leitura para bloco repetido e ignora revisao antiga",
       []() {
         MasterSim master;
         std::mt19937 rng(2);
         std::vector<PacoteTx> filaTx;

         SlotTelemetria slot = {};
         slot.idOrigem = 201;
         slot.idDestinatario = MASTER_ID;
         slot.medida = MedidaSensor::codificar(25.0f, 50.0f);
         slot.hb = 1;
         slot.revisaoOrigem = (uint64_t(1) << 32) | 5ULL;
         ProtocoloMesh::marcar(slot.valoresPinos, ProtocoloMesh::Dados, 100);

         EXPECT_TRUE(master.receberPacote(reinterpret_cast<const uint8_t*>(&slot), sizeof(slot), -70, 1000, rng, filaTx));
         master.aoTerminarTx();
         EXPECT_EQ(master.leituras.size(), size_t(1));
         EXPECT_EQ(filaTx.size(), size_t(1));

         // Mesmo remetente + mesmo numero de sequencia -> ACK repetido, sem nova leitura
         EXPECT_TRUE(master.receberPacote(reinterpret_cast<const uint8_t*>(&slot), sizeof(slot), -70, 1200, rng, filaTx));
         master.aoTerminarTx();
         EXPECT_EQ(master.leituras.size(), size_t(1));
         EXPECT_EQ(filaTx.size(), size_t(2));

         // Novo numero de sequencia, mas revisao menor/igual -> nao registra leitura
         ProtocoloMesh::marcar(slot.valoresPinos, ProtocoloMesh::Dados, 101);
         slot.revisaoOrigem = (uint64_t(1) << 32) | 4ULL;
         EXPECT_TRUE(master.receberPacote(reinterpret_cast<const uint8_t*>(&slot), sizeof(slot), -70, 1400, rng, filaTx));
         master.aoTerminarTx();
         EXPECT_EQ(master.leituras.size(), size_t(1));
         EXPECT_EQ(filaTx.size(), size_t(3));
       });
  });

  describe("[Cyclomatic Coverage] SlaveSim / Ofertas e Eleicao", [&]() {
    auto montarOferta = [](uint16_t origem, uint16_t dest, uint16_t paiDoPai,
                           uint8_t hb, uint32_t numBusca) {
      SlotTelemetria o = {};
      o.idOrigem = origem;
      o.idDestinatario = dest;
      o.hb = hb;
      o.revisaoOrigem = numBusca;
      ProtocoloMesh::marcar(o.valoresPinos, ProtocoloMesh::Oferta, paiDoPai);
      return o;
    };

    it("rejeita oferta com rssi < rssiMinimo e aceita exatamente em rssi == rssiMinimo",
       [&]() {
         std::mt19937 rng(3);
         std::vector<PacoteTx> filaTx;
         SlaveSim s(301);
         s.rssiMinimo = -115;
         s.estadoMeshAtual = MESH_BUSCANDO;
         s.numeroBusca = 10;
         s.inicioJanelaBuscaMs = 1000;

         auto oFraca = montarOferta(201, 301, 101, 1, 10);
         auto oLimite = montarOferta(202, 301, 101, 1, 10);

         EXPECT_FALSE(s.receberPacote(reinterpret_cast<const uint8_t*>(&oFraca),
                                      sizeof(oFraca), -116, 1200, rng, filaTx));
         EXPECT_EQ(s.melhorPaiID, SEM_PAI);

         EXPECT_TRUE(s.receberPacote(reinterpret_cast<const uint8_t*>(&oLimite),
                                     sizeof(oLimite), -115, 1300, rng, filaTx));
         EXPECT_EQ(s.melhorPaiID, uint16_t(202));
       });

    it("rejeita oferta com hb >= 254 e aceita exatamente em hb == 253", [&]() {
      std::mt19937 rng(4);
      std::vector<PacoteTx> filaTx;
      SlaveSim s(301);
      s.estadoMeshAtual = MESH_BUSCANDO;
      s.numeroBusca = 20;
      s.inicioJanelaBuscaMs = 1000;

      auto o254 = montarOferta(201, 301, 101, 254, 20);
      auto o255 = montarOferta(202, 301, 101, 255, 20);
      auto o253 = montarOferta(203, 301, 101, 253, 20);

      EXPECT_FALSE(s.receberPacote(reinterpret_cast<const uint8_t*>(&o254),
                                   sizeof(o254), -70, 1100, rng, filaTx));
      EXPECT_FALSE(s.receberPacote(reinterpret_cast<const uint8_t*>(&o255),
                                   sizeof(o255), -70, 1200, rng, filaTx));
      EXPECT_TRUE(s.receberPacote(reinterpret_cast<const uint8_t*>(&o253),
                                  sizeof(o253), -70, 1300, rng, filaTx));
      s.concluirBusca(12000, rng);
      EXPECT_EQ(s.meuPaiID, uint16_t(203));
      EXPECT_EQ(s.hb(), uint8_t(254));
    });

    it("rejeita oferta com sequencia(valoresPinos) == MEU_ID (anti-loop)", [&]() {
      std::mt19937 rng(5);
      std::vector<PacoteTx> filaTx;
      SlaveSim s(301);
      s.estadoMeshAtual = MESH_BUSCANDO;
      s.numeroBusca = 30;
      s.inicioJanelaBuscaMs = 1000;

      // 201 tem como pai o proprio 301 -> loop
      auto oLoop = montarOferta(201, 301, 301, 2, 30);
      EXPECT_FALSE(s.receberPacote(reinterpret_cast<const uint8_t*>(&oLoop),
                                   sizeof(oLoop), -50, 1200, rng, filaTx));
      EXPECT_EQ(s.melhorPaiID, SEM_PAI);
    });

    it("rejeita oferta fora de janelaBuscaMs ou com revisaoOrigem != numeroBusca",
       [&]() {
         std::mt19937 rng(6);
         std::vector<PacoteTx> filaTx;
         SlaveSim s(301);
         s.loraSF = 7;  // janela = 10000ms
         s.estadoMeshAtual = MESH_BUSCANDO;
         s.numeroBusca = 40;
         s.inicioJanelaBuscaMs = 1000;

         // revisaoOrigem divergente
         auto oRevErrada = montarOferta(201, 301, 101, 1, 41);
         EXPECT_FALSE(s.receberPacote(reinterpret_cast<const uint8_t*>(&oRevErrada),
                                      sizeof(oRevErrada), -60, 1200, rng, filaTx));

         // Exatamente no limite expirado: agora - inicio == 10000
         auto oForaJanela = montarOferta(201, 301, 101, 1, 40);
         EXPECT_FALSE(s.receberPacote(reinterpret_cast<const uint8_t*>(&oForaJanela),
                                      sizeof(oForaJanela), -60, 11000, rng, filaTx));

         // Ultimo ms valido: agora - inicio == 9999
         EXPECT_TRUE(s.receberPacote(reinterpret_cast<const uint8_t*>(&oForaJanela),
                                     sizeof(oForaJanela), -60, 10999, rng, filaTx));
         EXPECT_EQ(s.melhorPaiID, uint16_t(201));
       });

    it("paisPerdidos desempata pelo mais antigo quando todos falharam e por metrica secundaria",
       [&]() {
         std::mt19937 rng(7);
         std::vector<PacoteTx> filaTx;

         // 1) Todos os candidatos falharam: 201 falhou antes de 202 -> 201 vence mesmo com RSSI pior
         SlaveSim sTodos(301);
         sTodos.criterioConexao = "RSSI";
         sTodos.meuPaiID = 201;
         sTodos.perderPai(1000, rng);
         sTodos.meuPaiID = 202;
         sTodos.perderPai(2000, rng);
         EXPECT_EQ(sTodos.ordemFalha(201), 0);
         EXPECT_EQ(sTodos.ordemFalha(202), 1);

         sTodos.estadoMeshAtual = MESH_BUSCANDO;
         sTodos.numeroBusca = 50;
         sTodos.inicioJanelaBuscaMs = 3000;
         auto o202 = montarOferta(202, 301, 101, 1, 50);
         auto o201 = montarOferta(201, 301, 101, 1, 50);
         sTodos.receberPacote(reinterpret_cast<const uint8_t*>(&o202), sizeof(o202),
                              -50, 3100, rng, filaTx);
         sTodos.receberPacote(reinterpret_cast<const uint8_t*>(&o201), sizeof(o201),
                              -95, 3200, rng, filaTx);
         EXPECT_EQ(sTodos.melhorPaiID, uint16_t(201));

         // 2) Desempate secundario em criterio RSSI: RSSI igual -> vence menor hb
         SlaveSim sTieRssi(301);
         sTieRssi.criterioConexao = "RSSI";
         sTieRssi.estadoMeshAtual = MESH_BUSCANDO;
         sTieRssi.numeroBusca = 51;
         sTieRssi.inicioJanelaBuscaMs = 4000;
         auto oHb2 = montarOferta(201, 301, 101, 2, 51);
         auto oHb1 = montarOferta(202, 301, 101, 1, 51);
         sTieRssi.receberPacote(reinterpret_cast<const uint8_t*>(&oHb2), sizeof(oHb2),
                                -75, 4100, rng, filaTx);
         sTieRssi.receberPacote(reinterpret_cast<const uint8_t*>(&oHb1), sizeof(oHb1),
                                -75, 4200, rng, filaTx);
         EXPECT_EQ(sTieRssi.melhorPaiID, uint16_t(202));

         // 3) Desempate secundario em criterio Saltos: hb igual -> vence maior RSSI
         SlaveSim sTieSaltos(301);
         sTieSaltos.criterioConexao = "Saltos";
         sTieSaltos.estadoMeshAtual = MESH_BUSCANDO;
         sTieSaltos.numeroBusca = 52;
         sTieSaltos.inicioJanelaBuscaMs = 5000;
         auto oFraco = montarOferta(201, 301, 101, 1, 52);
         auto oForte = montarOferta(202, 301, 101, 1, 52);
         sTieSaltos.receberPacote(reinterpret_cast<const uint8_t*>(&oFraco), sizeof(oFraco),
                                  -88, 5100, rng, filaTx);
         sTieSaltos.receberPacote(reinterpret_cast<const uint8_t*>(&oForte), sizeof(oForte),
                                  -62, 5200, rng, filaTx);
         EXPECT_EQ(sTieSaltos.melhorPaiID, uint16_t(202));
       });
  });

  describe("[Cyclomatic Coverage] SlaveSim / Papel de Pai e Silenciamento", [&]() {
    it("ignora Busca e nao adota filhos quando pontaComSono, inativo/silenciado ou !paiRespondendo",
       []() {
         std::mt19937 rng(8);
         std::vector<PacoteTx> filaTx;

         SlotTelemetria busca = {};
         busca.idOrigem = 301;
         busca.idDestinatario = 0;
         busca.revisaoOrigem = 99;
         ProtocoloMesh::marcar(busca.valoresPinos, ProtocoloMesh::Busca);

         SlotTelemetria dados = {};
         dados.idOrigem = 301;
         dados.idDestinatario = 201;
         dados.hb = 2;
         dados.medida = MedidaSensor::codificar(25.0f, 60.0f);
         dados.revisaoOrigem = (uint64_t(1) << 32) | 1ULL;
         ProtocoloMesh::marcar(dados.valoresPinos, ProtocoloMesh::Dados, 123);

         auto criarPaiBase = []() {
           SlaveSim p(201);
           p.meuPaiID = MASTER_ID;
           p.definirHb(1);
           p.dispositivoOnline = true;
           p.paiRespondendo = true;
           p.ativo = true;
           p.pontaComSono = false;
           return p;
         };

         // 1) pontaComSono == true
         SlaveSim pSono = criarPaiBase();
         pSono.pontaComSono = true;
         EXPECT_FALSE(pSono.receberPacote(reinterpret_cast<const uint8_t*>(&busca),
                                          sizeof(busca), -70, 1000, rng, filaTx));
         EXPECT_FALSE(pSono.receberPacote(reinterpret_cast<const uint8_t*>(&dados),
                                          sizeof(dados), -70, 1100, rng, filaTx));
         EXPECT_EQ(pSono.nosRegistradosNaBase, 1);

         // 2) ativo == false (silenciado/desativado)
         SlaveSim pSil = criarPaiBase();
         pSil.ativo = false;
         EXPECT_FALSE(pSil.receberPacote(reinterpret_cast<const uint8_t*>(&busca),
                                         sizeof(busca), -70, 1000, rng, filaTx));
         EXPECT_FALSE(pSil.receberPacote(reinterpret_cast<const uint8_t*>(&dados),
                                         sizeof(dados), -70, 1100, rng, filaTx));
         EXPECT_EQ(pSil.nosRegistradosNaBase, 1);

         // 3) !paiRespondendo
         SlaveSim pSemAck = criarPaiBase();
         pSemAck.paiRespondendo = false;
         EXPECT_FALSE(pSemAck.receberPacote(reinterpret_cast<const uint8_t*>(&busca),
                                            sizeof(busca), -70, 1000, rng, filaTx));
         EXPECT_FALSE(pSemAck.receberPacote(reinterpret_cast<const uint8_t*>(&dados),
                                            sizeof(dados), -70, 1100, rng, filaTx));
         EXPECT_EQ(pSemAck.nosRegistradosNaBase, 1);

         // Controle positivo: pai ativo, acordado e com paiRespondendo aceita Busca e Dados
         SlaveSim pOk = criarPaiBase();
         EXPECT_TRUE(pOk.receberPacote(reinterpret_cast<const uint8_t*>(&busca),
                                       sizeof(busca), -70, 1000, rng, filaTx));
         EXPECT_EQ(pOk.ofertaAgendada.pacote.idDestinatario, uint16_t(301));
         EXPECT_TRUE(pOk.receberPacote(reinterpret_cast<const uint8_t*>(&dados),
                                       sizeof(dados), -70, 1100, rng, filaTx));
         EXPECT_EQ(pOk.nosRegistradosNaBase, 2);
         EXPECT_EQ(pOk.indiceFilho(301), 1);
       });
  });

  describe("[Cyclomatic Coverage] SlaveSim / Timeout e Tentativas de Bloco", [&]() {
    it("perderPai por timeoutPaiMs dispara exatamente em t - ultimoContato >= timeoutPaiMs",
       []() {
         std::mt19937 rng(9);
         std::vector<PacoteTx> filaTx;

         SlaveSim s(301);
         s.meuPaiID = 201;
         s.definirHb(2);
         s.dispositivoOnline = true;
         s.paiRespondendo = true;
         s.estadoMeshAtual = MESH_RECEBENDO;
         s.timeoutPaiMs = 180000;
         s.ultimoContatoPaiMs = 10000;
         s.ultimoIncrementoUptimeMs = 189999;

         // t - ultimoContato = 179999 (< timeoutPaiMs) -> mantem pai
         s.processar(189999, rng, filaTx);
         EXPECT_EQ(s.meuPaiID, uint16_t(201));
         EXPECT_TRUE(s.dispositivoOnline);

         // t - ultimoContato = 180000 (== timeoutPaiMs) -> perde pai
         s.processar(190000, rng, filaTx);
         EXPECT_EQ(s.meuPaiID, SEM_PAI);
         EXPECT_FALSE(s.dispositivoOnline);
         EXPECT_EQ(s.ordemFalha(201), 0);
       });

    it("MAX_TENTATIVAS_BLOCO mantem pai nas tentativas 1 e 2 e perde exatamente apos a 3a sem ACK",
       []() {
         std::mt19937 rng(10);
         std::vector<PacoteTx> filaTx;

         SlaveSim s(301);
         s.meuPaiID = 201;
         s.definirHb(2);
         s.dispositivoOnline = true;
         s.paiRespondendo = true;
         s.estadoMeshAtual = MESH_TRANSMITINDO;
         s.transmissaoEmAndamento = true;
         s.ultimoEnvioPacoteMs = 0;
         s.esperaBlocoMs = 0;

         uint64_t t = 1000;
         // Tentativa 1
         s.processarEnvioPendente(t, rng, filaTx);
         EXPECT_EQ(s.tentativasBloco, uint8_t(1));
         EXPECT_EQ(s.meuPaiID, uint16_t(201));
         t += 100;
         s.aoTerminarTx(t, rng);
         EXPECT_TRUE(s.aguardandoAck);

         // Tentativa 2 (apos esperaBlocoMs, sem ACK -> mantem pai)
         t += s.esperaBlocoMs;
         s.processarEnvioPendente(t, rng, filaTx);
         EXPECT_EQ(s.tentativasBloco, uint8_t(2));
         EXPECT_EQ(s.meuPaiID, uint16_t(201));
         t += 100;
         s.aoTerminarTx(t, rng);

         // Tentativa 3 (apos esperaBlocoMs, sem ACK -> mantem pai durante envio)
         t += s.esperaBlocoMs;
         s.processarEnvioPendente(t, rng, filaTx);
         EXPECT_EQ(s.tentativasBloco, uint8_t(3));
         EXPECT_EQ(s.meuPaiID, uint16_t(201));
         t += 100;
         s.aoTerminarTx(t, rng);

         // Timeout da 3a tentativa sem ACK -> perderPai dispara exatamente aqui
         t += s.esperaBlocoMs;
         s.processarEnvioPendente(t, rng, filaTx);
         EXPECT_EQ(s.meuPaiID, SEM_PAI);
         EXPECT_FALSE(s.dispositivoOnline);
         EXPECT_FALSE(s.transmissaoEmAndamento);
         EXPECT_EQ(s.ordemFalha(201), 0);
       });
  });

  describe("[Cyclomatic Coverage] Cenarios / Bateria Estatistica e Borda", [&]() {
    it("bateria_estatistica com taxa_perda=1.0 termina sem loop infinito e com 0 sucessos",
       []() {
         ParametrosSimulacao p;
         p.seed = 77;
         p.sf = 7;
         p.taxa_perda = 1.0;
         p.rodadas = 2;
         auto res = executarCenario("bateria_estatistica", p);
         EXPECT_TRUE(res.tem_estatisticas);
         EXPECT_EQ(res.stats.rodadas, 2);
         EXPECT_EQ(res.stats.sucessos, 0);
         EXPECT_EQ(res.stats.taxa_sucesso, 0.0);
         EXPECT_EQ(res.stats.tempo_total_p95_ms, uint64_t(0));
         EXPECT_FALSE(res.failover.sucesso);
       });

    it("bateria_estatistica com rodadas=0 aplica fallback seguro para 10 rodadas",
       []() {
         ParametrosSimulacao p;
         p.seed = 88;
         p.sf = 7;
         p.taxa_perda = 0.0;
         p.rodadas = 0;
         auto res = executarCenario("bateria_estatistica", p);
         EXPECT_TRUE(res.tem_estatisticas);
         EXPECT_EQ(res.stats.rodadas, 10);
         EXPECT_EQ(res.rodadas_detalhe.size(), size_t(10));
         EXPECT_EQ(res.stats.sucessos, 10);
         EXPECT_EQ(res.stats.taxa_sucesso, 1.0);
       });

    it("executarCenario com nome desconhecido retorna falha segura com observacao",
       []() {
         auto res = executarCenario("cenario_que_nao_existe");
         EXPECT_FALSE(res.failover.sucesso);
         EXPECT_EQ(res.observacao, std::string("Cenario desconhecido"));
       });
  });

  return TestFramework::summarizeAndExitCode();
}
