# 0001 — Instrumentação de failover via flag de compilação sem alterar o protocolo

Para medir buscas, novo Pai e tempos de recuperação em bancada física sem quebrar a malha em produção nem o dashboard existente, decidimos instrumentar `codigos/slave/` e `codigos/master/` apenas sob `#ifdef MODO_TESTE_FAILOVER`, emitindo eventos estruturados no Serial (`[TESTE_FAILOVER]`) e aceitando comandos Serial de controle de bancada (`SILENCE_ON`, `SILENCE_OFF`, `FORCE_DROP`).

## Considered Options

- **Expandir `SlotTelemetria` (25 bytes) e o payload MQTT**: permitiria levar `meuPaiID` e `tentativas_busca` até o Node-RED, mas alteraria o formato de rádio nos dois firmwares, o contrato MQTT e o schema SQLite.
- **Não alterar o firmware**: evitaria qualquer compilação extra, mas impediria contar rodadas de `Busca` sem `Oferta` e obrigaria a induzir falhas apenas fisicamente.

## Consequences

O protocolo LoRa (25 bytes) e o contrato MQTT/Node-RED permanecem 100% compatíveis com a versão de produção. Em contrapartida, a correlação de `novo_pai_id` e timestamps em bancada depende do coletor Serial (`bancada_collector.py`) conectado via USB aos nós em teste.
