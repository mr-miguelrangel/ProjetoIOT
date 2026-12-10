#pragma once
#include <Arduino.h>

// LEDs de status e medição de alimentação da PCI do Slave (ver pci/README.md).
// Os três LEDs acendem em nível ALTO (HIGH = aceso): GPIO -> resistor -> LED -> GND.
//
//   Azul     (conexão):     portal aberto = aceso fixo; sem rota = 2 piscadas a cada 5 s;
//                           com rota = 1 piscada a cada 5 s + 1 piscada a cada ACK do pai.
//   Verde    (alimentação): USB = aceso fixo; bateria = 1 piscada lenta a cada 3 s;
//                           bateria baixa (< 3,5 V) = 1 piscada rápida a cada 1 s.
//   Vermelho (falha):       pisca rápido (100/100 ms) enquanto houver falha: DHT11 sem leitura,
//                           temperatura acima do limite do portal, chip acima de 80 °C ou
//                           bateria crítica (< 3,3 V sem USB). Sem falha = apagado.
//
// Nada aqui usa delay(): tudo por millis(), para não travar o rádio nem o sensor.
// No modo "ponta com sono" as piscadas ficam curtas (~40 ms) para economizar bateria.

#define LED_CONEXAO_PIN     4   // Azul     (pino 15 da J3)
#define LED_ALIMENTACAO_PIN 5   // Verde    (pino 16 da J3)
#define LED_FALHA_PIN       6   // Vermelho (pino 17 da J3)

#define USB_DETECCAO_PIN    2   // ADC1: pino 5V da Heltec por divisor 68k/100k
#define BATERIA_ADC_PIN     1   // ADC1: divisor interno da Heltec (390k/100k)
#define BATERIA_CTRL_PIN    37  // Liga o divisor da bateria (ADC_Ctrl). A polaridade muda
                                // conforme a revisão da placa e é descoberta sozinha no boot.

void led_status_inicializar();       // No setup: pinos + teste de lâmpada (os 3 acesos por 1 s).
void led_status_processar();         // No loop, sempre (inclusive com o portal aberto).

bool  led_status_usb();              // USB presente?
float led_status_tensao_usb();       // Tensão no pino 5V (V).
float led_status_tensao_bateria();   // Tensão da bateria (V); NAN enquanto não foi medida.
float led_status_temperatura_chip(); // Temperatura interna do ESP32 (°C); NAN antes da 1ª medição.
