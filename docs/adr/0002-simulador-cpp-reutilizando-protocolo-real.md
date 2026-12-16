# 0002 — Simulador C++ nativo reutilizando o protocolo real do firmware

Para testar extensivamente o Failover de Rota (múltiplas topologias, falhas em cascata e baterias estatísticas sob perda de pacotes) sem divergir do firmware embarcado, decidimos implementar o núcleo de simulação em C++ nativo compilado com `g++`, incluindo diretamente `codigos/slave/protocolo_mesh.h` e `codigos/slave/medida_sensor.h` e espelhando a máquina de estados de `mesh_lora.cpp`.

## Considered Options

- **Simulador 100% em Python**: mais rápido para prototipar, porém duplicaria as regras de `aceitarBloco`, `OfertaAgendada`, `CacheRecepcao`, `paisPerdidos[]` e eleição por `RSSI`/`Saltos`, criando risco de divergência silenciosa em relação ao código das placas Heltec V3.

## Consequences

Bugs reais na lógica de protocolo ou nos limites temporais (`janelaBuscaMs`, `MAX_TENTATIVAS_BLOCO`, `paisPerdidos[]`) são detectados diretamente pelos testes unitários e de cobertura ciclomática em C++. O pipeline de execução passa a exigir `g++` disponível localmente para compilar o binário de teste antes da orquestração em Python.
