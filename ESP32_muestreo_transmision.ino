/*
  ESP32 - SOLO MUESTREO Y TRANSMISION WIFI
  Mantenedor de Piscinas - Grupo 8

  GPIO34: salida analogica modulo pH
  GPIO35: salida analogica modulo turbiedad
  Muestreo y envio cada 5 segundos por HTTP POST.

  Instalar: ninguna biblioteca adicional (WiFi.h y HTTPClient.h vienen
  con el paquete ESP32 de Arduino).
*/

#include <WiFi.h>
#include <HTTPClient.h>

// -------- CONFIGURAR ESTOS DATOS --------
const char* WIFI_SSID = "NOMBRE_DE_TU_WIFI";
const char* WIFI_PASSWORD = "CLAVE_DE_TU_WIFI";

// URL que entregara Render al publicar la aplicacion:
const char* SERVER_URL = "https://TU-APP.onrender.com/api/measurements";

// Debe coincidir exactamente con API_TOKEN configurado en Render:
const char* API_TOKEN = "CAMBIAR_POR_UN_TOKEN_LARGO";

// Pines de sensores ya definidos en el proyecto:
constexpr int PIN_PH = 34;
constexpr int PIN_TURB = 35;

constexpr unsigned long SAMPLE_INTERVAL_MS = 5000;

// -------- CALIBRACION: AJUSTAR CON TUS PRUEBAS --------
// Reutiliza aqui la calibracion real de tu modulo pH.
constexpr float PH_VOLTAGE_AT_PH7 = 2.50f;
constexpr float PH_SLOPE = -5.70f;

// Ajustar con lecturas ADC de agua clara y muestra turbia.
constexpr int TURB_ADC_CLEAR = 3000;
constexpr int TURB_ADC_DIRTY = 1200;

unsigned long lastSample = 0;

float readVoltageAverage(int pin) {
  uint32_t sum = 0;
  const int samples = 20;
  for (int i = 0; i < samples; i++) {
    sum += analogReadMilliVolts(pin);
    delay(3);
  }
  return (sum / (float)samples) / 1000.0f;
}

int readRawAverage(int pin) {
  uint32_t sum = 0;
  const int samples = 20;
  for (int i = 0; i < samples; i++) {
    sum += analogRead(pin);
    delay(3);
  }
  return sum / samples;
}

float calculatePH(float voltage) {
  float ph = 7.0f + (voltage - PH_VOLTAGE_AT_PH7) * PH_SLOPE;
  return constrain(ph, 0.0f, 14.0f);
}

float calculateTurbidity(int raw) {
  float denominator = (float)(TURB_ADC_CLEAR - TURB_ADC_DIRTY);
  if (abs((int)denominator) < 10) return 0.0f;
  float percent = 100.0f * (TURB_ADC_CLEAR - raw) / denominator;
  return constrain(percent, 0.0f, 100.0f);
}

void connectWiFi() {
  if (WiFi.status() == WL_CONNECTED) return;

  WiFi.mode(WIFI_STA);
  WiFi.begin(WIFI_SSID, WIFI_PASSWORD);

  Serial.print("Conectando a WiFi");
  unsigned long start = millis();

  while (WiFi.status() != WL_CONNECTED && millis() - start < 20000) {
    delay(400);
    Serial.print(".");
  }

  if (WiFi.status() == WL_CONNECTED) {
    Serial.println("\nWiFi conectado");
    Serial.print("IP ESP32: ");
    Serial.println(WiFi.localIP());
  } else {
    Serial.println("\nNo se pudo conectar a WiFi; se reintentara.");
  }
}

bool sendMeasurement(float ph, float turbidity, int phRaw, int turbRaw) {
  if (WiFi.status() != WL_CONNECTED) return false;

  HTTPClient http;
  http.begin(SERVER_URL);
  http.addHeader("Content-Type", "application/json");
  http.addHeader("X-API-Key", API_TOKEN);
  http.setTimeout(7000);

  char payload[180];
  snprintf(payload, sizeof(payload),
           "{\"ph\":%.2f,\"turbidity\":%.1f,\"ph_adc\":%d,\"turbidity_adc\":%d}",
           ph, turbidity, phRaw, turbRaw);

  int httpCode = http.POST((uint8_t*)payload, strlen(payload));

  Serial.print("HTTP POST: ");
  Serial.println(httpCode);

  if (httpCode > 0) {
    Serial.println(http.getString());
  } else {
    Serial.print("Error HTTP: ");
    Serial.println(http.errorToString(httpCode));
  }

  http.end();
  return httpCode == 201;
}

void setup() {
  Serial.begin(115200);

  analogReadResolution(12);
  analogSetPinAttenuation(PIN_PH, ADC_11db);
  analogSetPinAttenuation(PIN_TURB, ADC_11db);

  connectWiFi();
  lastSample = millis() - SAMPLE_INTERVAL_MS;
}

void loop() {
  if (WiFi.status() != WL_CONNECTED) {
    connectWiFi();
  }

  unsigned long now = millis();
  if (now - lastSample >= SAMPLE_INTERVAL_MS) {
    lastSample = now;

    int phRaw = readRawAverage(PIN_PH);
    int turbRaw = readRawAverage(PIN_TURB);
    float phVoltage = readVoltageAverage(PIN_PH);

    float ph = calculatePH(phVoltage);
    float turbidity = calculateTurbidity(turbRaw);

    Serial.printf("pH=%.2f | Turbiedad=%.1f%% | ADC pH=%d | ADC turb=%d\n",
                  ph, turbidity, phRaw, turbRaw);

    bool sent = sendMeasurement(ph, turbidity, phRaw, turbRaw);
    Serial.println(sent ? "Muestra enviada correctamente" : "No se pudo enviar la muestra");
  }

  delay(10);
}
