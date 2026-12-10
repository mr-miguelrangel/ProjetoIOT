#include "led_status.h"
#include "interface_portal.h"  // modoConfiguracaoAtivo, pontaComSono, modoCampoAtivo, limiteTempDht
#include "mesh_lora.h"         // lora_mesh_tem_rota(), lora_mesh_total_acks()
#include "sensor_dht.h"

namespace {
// --- Tempos ---
constexpr uint32_t TESTE_LAMPADA_MS     = 1000;
constexpr uint32_t CARENCIA_SENSOR_MS   = 5000;  // A 1ª leitura do DHT11 sai ~2 s após o boot.
constexpr uint32_t INTERVALO_MEDICAO_MS = 2000;  // USB, bateria e temperatura do chip.
constexpr uint32_t ESPERA_DIVISOR_MS    = 10;    // Divisor da bateria estabilizar antes de ler.

// --- Medições ---
constexpr float FATOR_USB          = 1.68f;  // (68k + 100k) / 100k
constexpr float FATOR_BATERIA      = 4.9f;   // (390k + 100k) / 100k
constexpr float USB_LIMITE_V       = 4.5f;
constexpr float BATERIA_BAIXA_V    = 3.5f;
constexpr float BATERIA_CRITICA_V  = 3.3f;
constexpr float HISTERESE_V        = 0.05f;  // Evita o LED trocar de estado no limite.
constexpr float CHIP_LIMITE_C      = 80.0f;
constexpr uint32_t DIVISOR_LIGADO_MV = 300;  // No GPIO1: abaixo disso o divisor está desligado.

uint32_t inicioMs = 0;
bool testeLampada = true;

bool  usbPresente = false;
float tensaoUsb = 0.0f;
float tensaoBateria = NAN;
float temperaturaChip = NAN;
bool  bateriaBaixa = false;
bool  bateriaCritica = false;

int     polaridadeCtrl = -1;         // Nível que liga o divisor (-1 = ainda não descoberto).
uint8_t polaridadeTeste = HIGH;      // Tentativa atual enquanto não descobre.
bool    medindoBateria = false;
uint32_t ultimaMedicaoMs = 0;
uint32_t inicioDivisorMs = 0;
bool    primeiraMedicao = true;

uint32_t acksVistos = 0;
uint32_t fimPiscadaAckMs = 0;
uint8_t  motivosFalhaAnteriores = 0;

uint32_t lerMilivolts(uint8_t pino) {
  uint32_t soma = 0;
  for (int i = 0; i < 8; ++i) soma += analogReadMilliVolts(pino);
  return soma / 8;
}

void atualizarFaixasBateria() {
  if (isnan(tensaoBateria)) return;
  if (bateriaBaixa) bateriaBaixa = tensaoBateria < BATERIA_BAIXA_V + HISTERESE_V;
  else              bateriaBaixa = tensaoBateria < BATERIA_BAIXA_V;
  if (bateriaCritica) bateriaCritica = tensaoBateria < BATERIA_CRITICA_V + HISTERESE_V;
  else                bateriaCritica = tensaoBateria < BATERIA_CRITICA_V;
}

// Mede USB e temperatura do chip; a bateria é lida em duas passadas do loop
// (liga o divisor, espera ~10 ms sem travar e lê), para não usar delay().
void medir(uint32_t agora) {
  if (medindoBateria) {
    if (agora - inicioDivisorMs < ESPERA_DIVISOR_MS) return;
    const uint8_t usada = polaridadeCtrl >= 0 ? (uint8_t)polaridadeCtrl : polaridadeTeste;
    const uint32_t mv = lerMilivolts(BATERIA_ADC_PIN);
    digitalWrite(BATERIA_CTRL_PIN, usada == HIGH ? LOW : HIGH);  // Desliga o divisor.
    medindoBateria = false;
    if (polaridadeCtrl < 0) {
      if (mv < DIVISOR_LIGADO_MV) {
        polaridadeTeste = usada == HIGH ? LOW : HIGH;  // Tenta a outra polaridade na próxima.
        return;
      }
      polaridadeCtrl = usada;
      Serial.printf("[ENERGIA] Divisor da bateria liga com GPIO%d em %s.\n",
                    BATERIA_CTRL_PIN, usada == HIGH ? "HIGH" : "LOW");
    }
    tensaoBateria = mv * FATOR_BATERIA / 1000.0f;
    atualizarFaixasBateria();
    return;
  }

  if (!primeiraMedicao && agora - ultimaMedicaoMs < INTERVALO_MEDICAO_MS) return;
  primeiraMedicao = false;
  ultimaMedicaoMs = agora;

  tensaoUsb = lerMilivolts(USB_DETECCAO_PIN) * FATOR_USB / 1000.0f;
  const bool usb = tensaoUsb > USB_LIMITE_V;
  if (usb != usbPresente && !modoCampoAtivo) {
    Serial.printf("[ENERGIA] %s (pino 5V: %.2f V).\n", usb ? "USB conectado" : "Sem USB, na bateria", tensaoUsb);
  }
  usbPresente = usb;
  temperaturaChip = temperatureRead();

  digitalWrite(BATERIA_CTRL_PIN, polaridadeCtrl >= 0 ? (uint8_t)polaridadeCtrl : polaridadeTeste);
  inicioDivisorMs = agora;
  medindoBateria = true;
}

// Aceso nas primeiras `piscadas` janelas de cada período (cada janela = aceso + apagado ms).
bool piscando(uint32_t agora, uint32_t periodo, uint8_t piscadas, uint32_t aceso, uint32_t apagado) {
  const uint32_t fase = (agora - inicioMs) % periodo;
  const uint32_t janela = aceso + apagado;
  if (fase >= piscadas * janela) return false;
  return fase % janela < aceso;
}

void escrever(uint8_t pino, bool aceso) {
  digitalWrite(pino, aceso ? HIGH : LOW);  // Ativo em nível alto (LED ligado ao GND).
}

enum MotivoFalha : uint8_t {
  FALHA_SENSOR = 1, FALHA_TEMPERATURA = 2, FALHA_CHIP = 4, FALHA_BATERIA = 8
};
}  // namespace

void led_status_inicializar() {
  const uint8_t leds[] = {LED_CONEXAO_PIN, LED_ALIMENTACAO_PIN, LED_FALHA_PIN};
  for (uint8_t pino : leds) {
    pinMode(pino, OUTPUT);
    escrever(pino, true);  // Teste de lâmpada: os três acesos.
  }
  pinMode(BATERIA_CTRL_PIN, OUTPUT);
  // O ADC já usa a atenuação de 11 dB por padrão (até ~3,1 V): cobre os 2,98 V do USB.
  inicioMs = millis();
  testeLampada = true;
}

void led_status_processar() {
  const uint32_t agora = millis();
  medir(agora);

  if (testeLampada) {
    if (agora - inicioMs < TESTE_LAMPADA_MS) return;  // Continuam acesos até completar 1 s.
    testeLampada = false;
  }

  const uint32_t curta = pontaComSono ? 40 : 100;
  const uint32_t lenta = pontaComSono ? 40 : 500;

  // --- Azul: conexão ---
  const uint32_t acks = lora_mesh_total_acks();
  if (acks != acksVistos) {
    acksVistos = acks;
    fimPiscadaAckMs = agora + (pontaComSono ? 40 : 150);
  }
  bool azul;
  if (modoConfiguracaoAtivo)     azul = true;
  else if (lora_mesh_tem_rota()) azul = piscando(agora, 5000, 1, curta, 0) || (int32_t)(fimPiscadaAckMs - agora) > 0;
  else                           azul = piscando(agora, 5000, 2, curta, 200);
  escrever(LED_CONEXAO_PIN, azul);

  // --- Verde: alimentação ---
  bool verde;
  if (usbPresente)       verde = true;
  else if (bateriaBaixa) verde = piscando(agora, 1000, 1, curta, 0);
  else                   verde = piscando(agora, 3000, 1, lenta, 0);
  escrever(LED_ALIMENTACAO_PIN, verde);

  // --- Vermelho: falha ---
  const float temperatura = sensor_temperatura();
  uint8_t motivos = 0;
  if (sensor_ultima_falhou() || (!sensor_tem_leitura() && agora - inicioMs >= CARENCIA_SENSOR_MS))
    motivos |= FALHA_SENSOR;
  if (!isnan(temperatura) && temperatura > limiteTempDht) motivos |= FALHA_TEMPERATURA;
  if (!isnan(temperaturaChip) && temperaturaChip > CHIP_LIMITE_C) motivos |= FALHA_CHIP;
  if (!usbPresente && bateriaCritica) motivos |= FALHA_BATERIA;
  if (motivos != motivosFalhaAnteriores && !modoCampoAtivo) {
    if (!motivos) {
      Serial.println("[LED] Sem falhas.");
    } else {
      Serial.printf("[LED] Falha:%s%s%s%s\n",
                    motivos & FALHA_SENSOR ? " DHT11 sem leitura;" : "",
                    motivos & FALHA_TEMPERATURA ? " temperatura acima do limite;" : "",
                    motivos & FALHA_CHIP ? " chip acima de 80 C;" : "",
                    motivos & FALHA_BATERIA ? " bateria critica;" : "");
    }
  }
  motivosFalhaAnteriores = motivos;
  escrever(LED_FALHA_PIN, motivos && piscando(agora, 200, 1, pontaComSono ? 40 : 100, 0));
}

bool  led_status_usb()              { return usbPresente; }
float led_status_tensao_usb()       { return tensaoUsb; }
float led_status_tensao_bateria()   { return tensaoBateria; }
float led_status_temperatura_chip() { return temperaturaChip; }
