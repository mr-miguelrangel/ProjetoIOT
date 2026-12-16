# Relatório de Teste de Failover de Rota — Malha LoRa IDC

**Projeto:** Estufa LoRa Mesh (ICT/Unifesp) · **Data:** 2026-12-16 10:28:24 · **Testes C++ (TDD + Ciclomática):** 32/32 PASS · **Execuções totais:** 36

## 1. Objetivo e Mapeamento de Domínio

Este relatório documenta o procedimento, o código automatizado e os resultados obtidos na validação extensiva do **Failover de Rota** quando um nó **Slave** perde seu **Pai** intermediário e precisa eleger um novo caminho até o **Master** (`ID 101`) e sincronizar leituras com a **Nuvem Local** (Mosquitto MQTT → Node-RED → SQLite).

| Termo do Enunciado | Termo no Firmware / `CONTEXT.md` | Papel na Malha |
|---|---|---|
| Mestre intermediário | **Pai** (`meuPaiID`) / Repetidor | Slave online com rota confirmada que encaminha blocos |
| Nó perdido | **Slave** em **Perda de Pai** | Nó que invalida rota após 3 falhas de ACK, timeout ou mudança de `hb` |
| Busca de novo mestre | **Busca** / **Oferta** (`0xB7`/`0xC7`) | Janela de 10 s (SF<10) ou 14 s (SF≥10) com eleição por `RSSI`/`Saltos` |
| Sincronia com a nuvem | **Master** (`ID 101`) → **Nuvem Local** | Publicação MQTT em `idc/sensores/no<ID>/leituras` e gravação no SQLite |

## 2. Arquitetura da Rotina de Teste e Instrumentação

A estratégia combina **simulação C++17 nativa fiel ao protocolo** com **validação real na Nuvem Local (Docker)** e **coletor de bancada física** para placas Heltec WiFi LoRa 32 V3:

- **Núcleo C++ (`testes/failover/sim/`)**: inclui diretamente `codigos/slave/protocolo_mesh.h` e `codigos/slave/medida_sensor.h` (slot exato de 25 bytes), espelhando `perderPai()`, `paisPerdidos[]`, `MAX_TENTATIVAS_BLOCO = 3`, `janelaBuscaMs(sf)` e `CacheRecepcao`.
- **Instrumentação leve no firmware (`#ifdef MODO_TESTE_FAILOVER`)**: adicionada em `codigos/slave/mesh_lora.cpp` e `codigos/master/master.ino` sem alterar o pacote de 25 bytes nem o contrato MQTT. Emite eventos JSON `[TESTE_FAILOVER]` no Serial (`PERDA_PAI`, `BUSCA_INICIADA`, `ROTA_CONFIRMADA`, `MASTER_RX`, `MASTER_MQTT_PUB`) e aceita comandos `SILENCE_ON`, `SILENCE_OFF`, `FORCE_DROP` e `STATUS`.
- **Orquestrador e Entrega Automatizada (`testes/failover/run_failover_suite.py`)**: compila e roda os testes TDD, executa os 7 cenários, publica as leituras pós-failover no Mosquitto, verifica a persistência no SQLite (`nodered/historico.db`), publica resumo em `idc/testes/failover` e exporta CSV, JSON, gráficos SVG e este relatório.

## 3. Procedimento de Execução (Simulação e Bancada Física)

1. **Nuvem Local:** subir Mosquitto e Node-RED com `docker compose up -d --build`.
2. **Bateria Automatizada (Simulação + Nuvem):** executar `python3 testes/failover/run_failover_suite.py`.
3. **Bancada Física (Heltec V3):** compilar Master e Slaves com `-DMODO_TESTE_FAILOVER`, posicionar topologia `Slave → Pai P1 → Master` com `Pai P2` alternativo, iniciar `python3 testes/failover/bancada_collector.py --slave-port /dev/ttyUSB0 --pai-port /dev/ttyUSB1 --master-port /dev/ttyUSB2 --induzir-falha 20` (ou desligar/afastar fisicamente `P1`) e conferir o CSV/JSON gerado automaticamente.

## 4. Resultados dos Cenários Determinísticos (1 a 6)

Métricas rastreadas por ciclo: `tentativas_busca` (Req. 1), `novo_pai_id` e `novo_hb` (Req. 2), `tempo_deteccao_ms` (`t1-t0`), `tempo_reconexao_ms` (`t3-t1`, da Perda de Pai até o 1º ACK do novo Pai), `tempo_total_ms` (`t3-t0`) (Req. 3) e confirmação ponta a ponta `Master / MQTT / SQLite` (Req. 4).

| Cenário | Pai Ant. → Novo Pai (HB) | Buscas | Detecção (ms) | Reconexão (ms) | Total (ms) | Nuvem (Master/MQTT/SQLite) |
|---|---|---:|---:|---:|---:|---|
| `failover_simples_2_para_2` | 201 → **202** (HB=2) | 2 | 15840 | 31170 | 47010 | OK / OK / OK (#66) |
| `failover_direto_master_2_para_1` | 201 → **101** (HB=1) | 1 | 14630 | 13350 | 27980 | OK / OK / OK (#67) |
| `failover_multihop_2_para_3` | 201 → **203** (HB=3) | 1 | 15060 | 15970 | 31030 | OK / OK / OK (#68) |
| `multiplas_buscas_zona_morta` | 201 → **202** (HB=2) | 3 | 14860 | 48110 | 62970 | OK / OK / OK (#69) |
| `falha_cascata_pais_perdidos` | 201 → **203** (HB=2) | 2 | 16450 | 42520 | 58970 | OK / OK / OK (#70) |
| `perda_por_mudanca_hb` | 201 → **202** (HB=2) | 1 | 15600 | 15430 | 31030 | OK / OK / OK (#71) |

![Tempos por cenário](../../testes/failover/resultados/grafico_tempos_cenarios.svg)

## 5. Bateria Estatística sob Perda de Pacotes e Spreading Factor (Cenário 7)

Foram executadas 30 rodadas controladas variando `SF7` (janela de busca 10 s) e `SF10` (janela de busca 14 s) com taxas de perda de pacote LoRa de 0%, 10% e 20%, validando cada leitura pós-failover no SQLite:

| Grupo | Rodadas | Sucesso (%) | Buscas (média) | Reconexão Média (ms) | Mediana (ms) | P95 (ms) | SQLite (%) |
|---|---:|---:|---:|---:|---:|---:|---:|
| SF7 / 0% | 5 | 100.0% | 1.00 | 14584 | 15020 | 15668 | 100.0% |
| SF7 / 10% | 5 | 100.0% | 1.20 | 18858 | 14930 | 30148 | 100.0% |
| SF7 / 20% | 5 | 80.0% | 2.50 | 47885 | 47280 | 74000 | 80.0% |
| SF10 / 0% | 5 | 100.0% | 1.00 | 20852 | 19510 | 25140 | 100.0% |
| SF10 / 10% | 5 | 80.0% | 1.00 | 19065 | 19075 | 20166 | 80.0% |
| SF10 / 20% | 5 | 80.0% | 1.50 | 46642 | 37780 | 75930 | 80.0% |

![Bateria estatística](../../testes/failover/resultados/grafico_bateria_estatistica.svg)

## 6. Análise Técnica e Conclusão

- **Taxa global de recuperação:** **91.7%** (33/36 ciclos) com **91.7%** (33/36) das leituras pós-failover persistidas no SQLite da Nuvem Local.
- **Comportamento de busca e prevenção de loop:** o histórico `paisPerdidos[]` impediu reconexão imediata a pais recém-falhos na falha em cascata, e a validação de `hb` no ACK forçou reeleição imediata quando a profundidade da árvore mudou.
- **Impacto do SF e perda de pacotes:** em `SF7` sem perda, a reconexão estabiliza em ~13–15 s (2–5 s de espera aleatória + 10 s de janela de busca + TX/ACK). Em `SF10` ou sob 20% de perda, a janela de 14 s e eventuais retransmissões elevam o P95, mantendo recuperação determinística sem intervenção manual.
- **Artefatos entregues automaticamente:** `testes/failover/resultados/resultados_failover.csv`, `resultados_failover.json`, gráficos `.svg`, resumo publicado em `idc/testes/failover` e este relatório em MD/PDF.
