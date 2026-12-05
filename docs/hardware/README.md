# Hardware do nó sensor (Slave v3)

Placa de circuito impresso do nó sensor da estufa: Heltec WiFi LoRa 32 (V3) encaixada em barras fêmea, DHT11, três LEDs de estado e detecção de USB. Projeto original no EasyEDA, convertido para o KiCad 10, onde foram feitas as verificações (ERC e DRC) e gerados os arquivos de fabricação.

Projeto da placa: Gustavo Guardia dos Santos Prado. Conversão para o KiCad, verificações e documentação: Guilherme de Almeida Ferracini.

![Esquemático](imagens/esquematico.png)

## Placa

| Item | Valor |
|---|---|
| Dimensões | 48,4 × 35 mm |
| Camadas | 1 (cobre só na face de baixo), sem vias |
| Trilhas | 1,0 mm; plano de GND contínuo na face de baixo |
| Fabricação | Transferência de toner em FR4 de face simples e corrosão com percloreto de ferro (em aula, 01/12/2026) |
| Recomendações do professor | Afastamento de 1 mm entre trilhas e entre trilha e plano de terra; barras fêmea como soquete da Heltec |

| Arte da face de cobre | Corrosão em aula | Placa corroída | Vista 3D (face de baixo) |
|---|---|---|---|
| ![](imagens/pcb_corrosao.png) | ![](imagens/pcb_corrosao_foto.jpg) | ![](imagens/pcb_corroida_foto.jpg) | ![](imagens/pcb_3d_fundo.png) |

## Pinos usados da Heltec V3

| Sinal | GPIO | Observação |
|---|---|---|
| DHT11 DATA | 42 | Pull-up de 10 kΩ (R1). Na montagem em protoboard era o GPIO 4. |
| LED azul (conexão) | 4 | Resistor de 68 Ω (R2) |
| LED verde (alimentação) | 5 | Resistor de 68 Ω (R3) |
| LED vermelho (falha) | 6 | Resistor de 270 Ω (R4) |
| Detecção de USB | 2 (ADC1) | Divisor 100 kΩ / 68 kΩ: 5,0 V → 2,98 V |
| Tensão da bateria | 1 (habilitado pelo 37) | Divisor interno da Heltec |

## Verificações

- **ERC:** nenhum erro de conexão. O relatório lista 1 erro e 56 avisos, todos da conversão EasyEDA → KiCad: o erro é o símbolo de GND sem `PWR_FLAG` (a alimentação vem da própria Heltec), e os avisos são de bibliotecas e footprints da importação, mais um nome duplicado de rede (+3V3/GND) que não existe no projeto original. Ver `relatorios/ERC.rpt`.
- **DRC** (afastamento de 1 mm recomendado pelo professor): 0 pads desconectados. Os pontos abaixo de 1 mm vêm, na maior parte, dos próprios componentes (passo de 2,54 mm dos pinos e pads 0805); os demais ficam entre 0,65 e 0,95 mm, dentro da margem para a corrosão. Os avisos são de serigrafia. Ver `relatorios/DRC.rpt`.
- **Pós-fabricação (03/12/2026):** inspeção visual e teste de continuidade sem curto entre 3V3, 5V e GND.

## Pastas

| Pasta | Conteúdo |
|---|---|
| `kicad/` | Projeto KiCad 10 (`.kicad_pro`, `.kicad_sch`, `.kicad_pcb`) |
| `relatorios/` | `ERC.rpt` e `DRC.rpt` |
| `fabricacao/` | `placa_slave-B_Cu.pdf` (A4, 1:1, preto e branco, para a transferência de toner), Gerbers, furação (`.drl`), `.gbrjob`, BOM (`.csv`) e esquemático em PDF. Os Gerbers e a furação só servem para fabricar a placa numa empresa; na corrosão em aula foi usado só o PDF. |
| `imagens/` | Esquemático, arte de corrosão, vistas 3D, fotos da corrosão, da placa e da impressão 3D, e modelo do encapsulamento |
| `encapsulamento/` | Caixa impressa em 3D: berço e tampa (`.stl`) |

## Lista de materiais

| Ref. | Qtd. | Componente |
|---|---|---|
| U1 | 1 | Heltec WiFi LoRa 32 V3 em 2 barras fêmea 1×18 (2,54 mm) |
| J1 | 1 | Conector 1×4 (2,54 mm) para o DHT11 |
| R1 | 1 | 10 kΩ, 0805 |
| R2, R3 | 2 | 68 Ω, 0805 |
| R4 | 1 | 270 Ω, 0805 |
| R5 | 1 | 68 kΩ, 0805 |
| R6 | 1 | 100 kΩ, 0805 |
| C1, C2 | 2 | 100 nF, 0805 |
| D1, D2, D3 | 3 | LED 3 mm azul, verde e vermelho |
| TP1–TP5 | 5 | Pontos de teste: GND, 3V3, 5V, VBUS_SENSE, DHT_DATA |

## Encapsulamento

| Modelo 3D (berço e tampa) | Impressão 3D |
|---|---|
| ![](imagens/encapsulamento_3d.png) | ![](imagens/encapsulamento_impressao_foto.jpg) |
