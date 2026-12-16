# IDC — Malha LoRa de Telemetria

Rede mesh LoRa para monitoramento de temperatura e umidade em estufa, com sincronização via MQTT para exibição e persistência local.

## Language

### Topologia e Nós

**Master**:
O nó raiz da malha LoRa (`ID 101`) responsável por consolidar as leituras recebidas e sincronizá-las com a Nuvem Local via Wi-Fi/MQTT.
_Avoid_: Dispositivo de sincronia, gateway raiz, servidor LoRa.

**Slave**:
Um nó sensor da malha LoRa que lê temperatura e umidade e transmite pacotes em direção ao Master, diretamente ou por meio de um Pai.
_Avoid_: Nó comum, nó cliente, dispositivo final.

**Pai**:
Um Slave com rota confirmada até o Master — ou o próprio Master — que recebe e encaminha leituras de outros Slaves na árvore mesh.
_Avoid_: Mestre intermediário, nó intermediário, roteador, repetidor pai.

**Nó de Ponta**:
Um Slave configurado para enviar apenas suas próprias leituras, sem encaminhar pacotes de terceiros e com suporte a sono do rádio.
_Avoid_: Nó folha, nó dorminhoco.

### Protocolo de Failover e Rota

**Busca**:
O procedimento iniciado por um Slave sem rota ativa para solicitar candidatos a Pai na vizinhança durante uma janela de escuta.
_Avoid_: SOS, grito de socorro, scan, descoberta.

**Oferta**:
A resposta enviada por um Pai elegível a uma Busca, informando sua distância em saltos (`hb`) até o Master.
_Avoid_: Resposta de socorro, anúncio, beacon.

**Perda de Pai**:
A condição em que um Slave invalida sua rota atual por falta de confirmação (ACK), timeout de contato ou inconsistência de saltos, reiniciando o ciclo de Busca.
_Avoid_: Queda de link, desconexão, nó perdido.

**Failover de Rota**:
O ciclo completo de recuperação de um Slave, da Perda de Pai até a confirmação (ACK) do primeiro envio pelo novo Pai e a chegada da leitura na Nuvem Local.
_Avoid_: Troca de mestre, reconexão simples, migração.

### Nuvem e Validação

**Nuvem Local**:
A pilha composta por broker MQTT (Mosquitto), Node-RED e banco SQLite que recebe, exibe no dashboard e persiste as leituras enviadas pelo Master.
_Avoid_: Backend, servidor de histórico, nuvem.
