# Rotina de Teste de Failover de Rota — Malha LoRa IDC

Suíte automatizada para testar extensivamente a **Perda de Pai**, a **Busca** por um novo Pai, a medição de tempos de recuperação, a confirmação de entrega até a **Nuvem Local** (Master → Mosquitto MQTT → Node-RED → SQLite) e a exportação automatizada de dados e relatório.

## 1. Pré-requisitos

- `g++` (suporte a C++17)
- `python3` (3.10+, apenas biblioteca padrão para simulação; `pyserial` para bancada física)
- Docker + Docker Compose (para a Nuvem Local do `compose.yml`)
- `google-chrome` (para gerar o PDF a partir do relatório)

## 2. Procedimento A — Execução Extensiva Automatizada (Simulação + Nuvem Local Real)

1. Suba a Nuvem Local na raiz do repositório:
   ```sh
   docker compose up -d --build
   ```
2. Execute a suíte completa em um único comando:
   ```sh
   python3 testes/failover/run_failover_suite.py
   ```
3. O orquestrador executa automaticamente:
   - Compilação do simulador C++17 (`testes/failover/sim/`) reutilizando `codigos/slave/protocolo_mesh.h` e `codigos/slave/medida_sensor.h`;
   - Suíte de testes unitários e cobertura ciclomática em C++ (`test_mesh_sim`);
   - 6 cenários determinísticos de Failover de Rota + bateria estatística de 30 rodadas (`SF7`/`SF10` × `0%`/`10%`/`20%` de perda de pacotes);
   - Publicação de cada leitura pós-failover no Mosquitto (`idc/sensores/no<ID>/leituras`) e validação da persistência no banco SQLite (`nodered/historico.db`);
   - Publicação do resumo consolidado no tópico MQTT `idc/testes/failover`;
   - Geração automática de `resultados/resultados_failover.csv`, `resultados/resultados_failover.json`, gráficos `.svg` e relatório final em `docs/relatorio/Relatorio_Teste_Failover.{md,pdf}`.

## 3. Procedimento B — Validação em Bancada Física (Placas Heltec WiFi LoRa 32 V3)

1. **Instrumentação do firmware:** compile `codigos/slave/slave.ino` e `codigos/master/master.ino` com a flag `-DMODO_TESTE_FAILOVER` (ou adicione `#define MODO_TESTE_FAILOVER` no topo dos sketches durante o ensaio). O pacote LoRa de 25 bytes e o contrato MQTT permanecem inalterados.
2. **Montagem da topologia mínima:**
   - **Master (`ID 101`)** conectado ao Wi-Fi e apontando para o broker Mosquitto do computador;
   - **Pai P1 (Slave `ID 2`)** e **Pai P2 (Slave `ID 3`)** posicionados a 1 salto do Master;
   - **Slave Alvo (`ID 1`)** inicialmente conectado ao Pai P1 (`HB = 2`).
3. **Execução e indução de falha:**
   - *Automática em mesa (via comando Serial):*
     ```sh
     python3 testes/failover/bancada_collector.py \
       --slave-port /dev/ttyUSB0 \
       --pai-port /dev/ttyUSB1 \
       --master-port /dev/ttyUSB2 \
       --duracao 180 \
       --induzir-falha 25
     ```
     O coletor envia `SILENCE_ON` ao Pai P1 aos 25 s (simulando saída da zona de comunicação), captura os eventos JSON `[TESTE_FAILOVER]` (`PERDA_PAI`, `BUSCA_INICIADA`, `ROTA_CONFIRMADA`, `MASTER_RX`, `MASTER_MQTT_PUB`), valida a gravação no `nodered/historico.db` e restaura `SILENCE_OFF` ao final.
   - *Física (desligamento ou afastamento):* rode sem `--pai-port`/`--induzir-falha` e desligue ou afaste o Pai P1 até que o Slave Alvo dispare `perderPai()` e migre para o Pai P2.
   - *Processamento offline de log Serial:*
     ```sh
     python3 testes/failover/bancada_collector.py --from-log captura_serial.log
     ```

## 4. Testes do Pipeline Python

```sh
python3 -m unittest discover -s testes/failover -p "test_*.py" -v
```
