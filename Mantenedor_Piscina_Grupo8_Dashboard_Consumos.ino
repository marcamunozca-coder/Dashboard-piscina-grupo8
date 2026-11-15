
#include <Arduino.h>
#include <Wire.h>
#include <LiquidCrystal_I2C.h>
#include <Keypad.h>
#include <Preferences.h>
#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <HTTPClient.h>

// =====================================================
// PROYECTO: MANTENEDOR DE PISCINAS - GRUPO 8
// INGENIERIA ELECTRICA Y AUTOMATIZACION - DUOC UC
// ESP32 WROOM-32
// =====================================================

// ---------------- CONEXION WIFI Y DASHBOARD -------------
// Completar con los datos de la red WiFi donde estará conectado el ESP32.
const char* WIFI_SSID = "NOMBRE_DE_TU_WIFI";
const char* WIFI_PASSWORD = "CONTRASENA_DE_TU_WIFI";

// URL pública del dashboard desplegado en Render.
const char* DASHBOARD_URL =
  "https://mantenedor-piscina-grupo8.onrender.com/api/measurements";

// Debe coincidir exactamente con API_TOKEN en Render > Environment.
const char* API_TOKEN = "tB3rAViTEnj6DtVEcFArFucudptDvNR9WI8z5trfx9s";

const unsigned long INTERVALO_ENVIO_NUBE = 5000;
const unsigned long INTERVALO_REINTENTO_WIFI = 15000;
unsigned long ultimoEnvioNube = 0;
unsigned long ultimoIntentoWiFi = 0;

// ---------------- PINES -------------------------------

#define BOMBA_RECIRC 16
#define BOMBA_BAJA   17
#define BOMBA_SUBE   18
#define BOMBA_VACIA  19

#define SENSOR_TURB  35
#define SENSOR_PH    34
#define BUZZER       21

#define LCD_SDA      23
#define LCD_SCL      22

// ---------------- LCD ---------------------------------

LiquidCrystal_I2C lcd(0x27, 20, 4);

// ---------------- TECLADO -----------------------------

const byte ROWS = 4;
const byte COLS = 4;

char keys[ROWS][COLS] = {
  {'1','2','3','A'},
  {'4','5','6','B'},
  {'7','8','9','C'},
  {'*','0','#','D'}
};

byte rowPins[ROWS] = {32, 33, 25, 26};
byte colPins[COLS] = {27, 14, 12, 13};

Keypad keypad = Keypad(
  makeKeymap(keys),
  rowPins,
  colPins,
  ROWS,
  COLS
);

// ---------------- CONFIGURACION ----------------------

const float POOL_INITIAL_ML = 2600.0;
const float TANK_INITIAL_ML = 500.0;

const unsigned long SHOT_TIME = 500;
const float SHOT_ML = 10.0;

const unsigned long MIX_TIME = 120000;
const unsigned long DOSE_LOCK = 180000;
const unsigned long TURB_MAX_TIME = 240000;
const unsigned long LCD_SLEEP_TIME = 300000;

const float PUMP_ML_PER_SECOND = 20.0;

// Calibracion inicial de sensores.
// Ajustar con patrones de pH y muestras de turbiedad.

const float PH_VOLTAGE_AT_7 = 2.50;
const float PH_CHANGE_PER_VOLT = -5.70;

// Valores ADC de referencia para turbiedad.
// Calibrar con agua clara y muestra turbia.

const int TURB_RAW_CLEAR = 3000;
const int TURB_RAW_DIRTY = 1200;

// ---------------- PARAMETROS -------------------------

float phObjetivo = 7.4;
float phDelta = 1.0;

float turbObjetivo = 50.0;
float turbDelta = 10.0;

// ---------------- CONTADORES -------------------------

float tanqueSube = 500.0;
float tanqueBaja = 500.0;

float volumenPiscina = 2600.0;

unsigned long totalShots = 0;
unsigned long shotsDesdeVaciado = 0;
unsigned long shotsSube = 0;
unsigned long shotsBaja = 0;

float totalSube = 0;
float totalBaja = 0;

bool alarmaSubeEmitida = false;
bool alarmaBajaEmitida = false;

// ---------------- MEMORIA ----------------------------

Preferences memoria;

// ---------------- ESTADOS -----------------------------

enum Estado {
  NORMAL,
  DOSIFICANDO_BAJA,
  DOSIFICANDO_SUBE,
  MEZCLANDO,
  RECIRCULANDO_TURB,
  VACIANDO_BAJA,
  VACIANDO_SUBE,
  VACIANDO_PISCINA,
  VACIANDO_TODO
};

Estado estado = NORMAL;

unsigned long tiempoEstado = 0;
unsigned long bloqueoDosificacion = 0;

bool vaciadoCompleto = false;
bool vaciarTodo = false;

bool mantenimientoPendiente = false;

bool bombaActiva = false;
int pinBombaActiva = -1;

// ---------------- PANTALLA Y MENU ---------------------

bool pantallaDormida = false;
unsigned long ultimaActividad = 0;

bool menuActivo = false;
bool menuVaciado = false;
bool modoEdicion = false;
bool modoClave = false;

int opcionMenu = 0;
int opcionVaciado = 0;

String claveIngresada = "";

const String CLAVE = "1234";

// ---------------- SENSORES ----------------------------

float phActual = 7.4;
float turbActual = 50.0;

int phRaw = 0;
int turbRaw = 0;

// ---------------- ALARMA ------------------------------

bool alarmaActiva = false;
bool alarmaReproducida = false;

const int notasAlarma[] = {
  659, 659, 659, 523, 659, 784,
  392, 523, 392, 330, 440, 494,
  466, 440, 392, 659, 784, 880,
  698, 784, 659, 523, 587, 494
};

const int duracionesAlarma[] = {
  150,150,300,150,300,600,
  300,150,150,300,150,150,
  150,300,300,150,150,300,
  150,150,300,150,150,600
};

int notaActual = 0;
unsigned long tiempoNota = 0;

// ---------------- TECLADO: COMBINACIONES --------------

unsigned long inicioB = 0;
bool bConsumido = false;

unsigned long inicioReset = 0;
bool resetConsumido = false;

unsigned long inicioResetSube = 0;
bool resetSubeConsumido = false;

unsigned long inicioResetBaja = 0;
bool resetBajaConsumido = false;

unsigned long inicioReinicio = 0;
bool reinicioConsumido = false;

// =====================================================
// FUNCIONES DE MEMORIA
// =====================================================

void guardarDatos() {

  memoria.putFloat("sube", tanqueSube);
  memoria.putFloat("baja", tanqueBaja);
  memoria.putFloat("pool", volumenPiscina);

  memoria.putFloat("phObj", phObjetivo);
  memoria.putFloat("phDel", phDelta);

  memoria.putFloat("tuObj", turbObjetivo);
  memoria.putFloat("tuDel", turbDelta);

  memoria.putUInt("shots", totalShots);
  memoria.putUInt("sDren", shotsDesdeVaciado);
  memoria.putUInt("shSube", shotsSube);
  memoria.putUInt("shBaja", shotsBaja);

  memoria.putFloat("totSub", totalSube);
  memoria.putFloat("totBaj", totalBaja);

  memoria.putBool("aSube", alarmaSubeEmitida);
  memoria.putBool("aBaja", alarmaBajaEmitida);
}

void cargarDatos() {

  tanqueSube = memoria.getFloat("sube", 500);
  tanqueBaja = memoria.getFloat("baja", 500);

  volumenPiscina = memoria.getFloat("pool", 2600);

  phObjetivo = memoria.getFloat("phObj", 7.4);
  phDelta = memoria.getFloat("phDel", 1.0);

  turbObjetivo = memoria.getFloat("tuObj", 50);
  turbDelta = memoria.getFloat("tuDel", 10);

  totalShots = memoria.getUInt("shots", 0);
  shotsDesdeVaciado = memoria.getUInt("sDren", 0);
  shotsSube = memoria.getUInt("shSube", 0);
  shotsBaja = memoria.getUInt("shBaja", 0);

  totalSube = memoria.getFloat("totSub", 0);
  totalBaja = memoria.getFloat("totBaj", 0);

  alarmaSubeEmitida = memoria.getBool("aSube", false);
  alarmaBajaEmitida = memoria.getBool("aBaja", false);
}

void restaurarValores() {

  tanqueSube = 500;
  tanqueBaja = 500;

  volumenPiscina = 2600;

  phObjetivo = 7.4;
  phDelta = 1.0;

  turbObjetivo = 50;
  turbDelta = 10;

  totalShots = 0;
  shotsDesdeVaciado = 0;
  shotsSube = 0;
  shotsBaja = 0;

  totalSube = 0;
  totalBaja = 0;

  alarmaSubeEmitida = false;
  alarmaBajaEmitida = false;

  guardarDatos();
}

// =====================================================
// FUNCIONES DE BOMBAS
// =====================================================

void apagarTodasBombas() {

  digitalWrite(BOMBA_RECIRC, LOW);
  digitalWrite(BOMBA_BAJA, LOW);
  digitalWrite(BOMBA_SUBE, LOW);
  digitalWrite(BOMBA_VACIA, LOW);

  bombaActiva = false;
  pinBombaActiva = -1;
}

void encenderBomba(int pin) {

  apagarTodasBombas();

  digitalWrite(pin, HIGH);

  bombaActiva = true;
  pinBombaActiva = pin;
}

void comenzarEstado(Estado nuevoEstado, unsigned long duracion) {

  estado = nuevoEstado;
  tiempoEstado = millis() + duracion;
}

// =====================================================
// SENSORES
// =====================================================

float leerPH() {

  long suma = 0;

  for (int i = 0; i < 15; i++) {
    suma += analogReadMilliVolts(SENSOR_PH);
    delay(3);
  }

  float voltaje = (suma / 15.0) / 1000.0;

  float ph = 7.0 +
             (voltaje - PH_VOLTAGE_AT_7) *
             PH_CHANGE_PER_VOLT;

  return constrain(ph, 0.0, 14.0);
}

float leerTurbiedad() {

  long suma = 0;

  for (int i = 0; i < 15; i++) {
    suma += analogRead(SENSOR_TURB);
    delay(3);
  }

  int raw = suma / 15;

  float porcentaje =
    100.0 *
    (TURB_RAW_CLEAR - raw) /
    (float)(TURB_RAW_CLEAR - TURB_RAW_DIRTY);

  return constrain(porcentaje, 0.0, 100.0);
}

void actualizarSensores() {

  phRaw = analogRead(SENSOR_PH);
  turbRaw = analogRead(SENSOR_TURB);

  phActual = leerPH();
  turbActual = leerTurbiedad();
}

// =====================================================
// WIFI Y ENVIO DE DATOS AL DASHBOARD
// =====================================================

void iniciarWiFi() {
  WiFi.mode(WIFI_STA);
  WiFi.begin(WIFI_SSID, WIFI_PASSWORD);
  ultimoIntentoWiFi = millis();

  Serial.println("Conectando a WiFi...");
}

void mantenerWiFi() {
  if (WiFi.status() == WL_CONNECTED) return;

  if (millis() - ultimoIntentoWiFi >= INTERVALO_REINTENTO_WIFI) {
    ultimoIntentoWiFi = millis();
    Serial.println("WiFi desconectado. Reintentando...");
    WiFi.disconnect();
    WiFi.begin(WIFI_SSID, WIFI_PASSWORD);
  }
}

void enviarDatosDashboard() {
  if (WiFi.status() != WL_CONNECTED) {
    Serial.println("No se envian datos: WiFi sin conexion.");
    return;
  }

  WiFiClientSecure cliente;
  cliente.setInsecure(); // HTTPS: cifra la conexion, sin validar certificado.

  HTTPClient http;
  http.setTimeout(5000);

  if (!http.begin(cliente, DASHBOARD_URL)) {
    Serial.println("Error al iniciar conexion HTTPS.");
    return;
  }

  http.addHeader("Content-Type", "application/json");
  http.addHeader("X-API-Key", API_TOKEN);

  char cuerpo[320];
  snprintf(
    cuerpo,
    sizeof(cuerpo),
    "{\"ph\":%.2f,\"turbidity\":%.1f,\"ph_adc\":%d,\"turbidity_adc\":%d,\"total_sube_ml\":%.1f,\"total_baja_ml\":%.1f,\"shots_sube\":%lu,\"shots_baja\":%lu,\"tanque_sube_ml\":%.1f,\"tanque_baja_ml\":%.1f}",
    phActual,
    turbActual,
    phRaw,
    turbRaw,
    totalSube,
    totalBaja,
    shotsSube,
    shotsBaja,
    tanqueSube,
    tanqueBaja
  );

  Serial.print("Enviando al dashboard: ");
  Serial.println(cuerpo);

  int codigoHTTP = http.POST((uint8_t*)cuerpo, strlen(cuerpo));

  if (codigoHTTP > 0) {
    Serial.print("Respuesta HTTP: ");
    Serial.println(codigoHTTP);
    Serial.println(http.getString());
  } else {
    Serial.print("Fallo de envio: ");
    Serial.println(http.errorToString(codigoHTTP));
  }

  http.end();
}

// =====================================================
// ALARMA SONORA
// =====================================================

void iniciarAlarma() {

  if (!alarmaReproducida) {

    alarmaActiva = true;
    alarmaReproducida = true;

    notaActual = 0;
    tiempoNota = 0;
  }
}

void actualizarAlarma() {

  if (!alarmaActiva) return;

  if (notaActual >= 24) {

    noTone(BUZZER);

    alarmaActiva = false;

    return;
  }

  if (millis() >= tiempoNota) {

    tone(BUZZER, notasAlarma[notaActual]);

    tiempoNota = millis() +
                 duracionesAlarma[notaActual];

    notaActual++;
  }
}

void revisarNiveles() {

  if (tanqueSube <= 30 && !alarmaSubeEmitida) {

    alarmaSubeEmitida = true;
    iniciarAlarma();
    guardarDatos();
  }

  if (tanqueBaja <= 30 && !alarmaBajaEmitida) {

    alarmaBajaEmitida = true;
    iniciarAlarma();
    guardarDatos();
  }
}

// =====================================================
// DOSIFICACION
// =====================================================

bool puedeDosificar() {

  return estado == NORMAL &&
         millis() >= bloqueoDosificacion &&
         !menuActivo;
}

void iniciarDosificacion(bool baja) {

  if (!puedeDosificar()) return;

  if (baja && tanqueBaja < SHOT_ML) return;
  if (!baja && tanqueSube < SHOT_ML) return;

  if (baja) {

    tanqueBaja -= SHOT_ML;
    totalBaja += SHOT_ML;
    shotsBaja++;

    encenderBomba(BOMBA_BAJA);

    comenzarEstado(DOSIFICANDO_BAJA, SHOT_TIME);

  } else {

    tanqueSube -= SHOT_ML;
    totalSube += SHOT_ML;
    shotsSube++;

    encenderBomba(BOMBA_SUBE);

    comenzarEstado(DOSIFICANDO_SUBE, SHOT_TIME);
  }

  volumenPiscina += SHOT_ML;

  totalShots++;
  shotsDesdeVaciado++;

  bloqueoDosificacion = millis() + DOSE_LOCK;

  guardarDatos();
}

void terminarDosificacion() {

  apagarTodasBombas();

  comenzarEstado(MEZCLANDO, MIX_TIME);

  encenderBomba(BOMBA_RECIRC);

  if (shotsDesdeVaciado >= 7) {
    mantenimientoPendiente = true;
  }

  revisarNiveles();
}

// =====================================================
// VACIADO AUTOMATICO DE MANTENIMIENTO
// =====================================================

void iniciarVaciadoMantenimiento() {

  if (estado != NORMAL) return;

  // 7 shots equivalen a 70 ml.
  // Caudal nominal: 20 ml/segundo.
  // Tiempo de descarga: 3,5 segundos.

  if (volumenPiscina < 70.0) return;

  apagarTodasBombas();

  encenderBomba(BOMBA_VACIA);

  comenzarEstado(VACIANDO_PISCINA, 3500);

  vaciadoCompleto = false;
  vaciarTodo = false;
}

// =====================================================
// VACIADO MANUAL
// =====================================================

unsigned long tiempoVaciadoML(float ml) {

  return (unsigned long)(
    (ml / PUMP_ML_PER_SECOND) * 1000.0
  );
}

void iniciarVaciadoBaja() {

  float cantidad = tanqueBaja + 20.0;

  apagarTodasBombas();

  encenderBomba(BOMBA_BAJA);

  comenzarEstado(
    VACIANDO_BAJA,
    tiempoVaciadoML(cantidad)
  );
}

void iniciarVaciadoSube() {

  float cantidad = tanqueSube + 20.0;

  apagarTodasBombas();

  encenderBomba(BOMBA_SUBE);

  comenzarEstado(
    VACIANDO_SUBE,
    tiempoVaciadoML(cantidad)
  );
}

void iniciarVaciadoPiscina() {

  if (volumenPiscina <= 0) return;

  apagarTodasBombas();

  encenderBomba(BOMBA_VACIA);

  comenzarEstado(
    VACIANDO_PISCINA,
    tiempoVaciadoML(volumenPiscina)
  );
}

void iniciarVaciadoTodo() {

  vaciarTodo = true;
  iniciarVaciadoBaja();
}

// =====================================================
// FINALIZACION DE VACIADOS
// =====================================================

void terminarVaciado() {

  apagarTodasBombas();

  if (estado == VACIANDO_BAJA) {

    tanqueBaja = 0;
    alarmaBajaEmitida = false;

    if (vaciarTodo) {
      iniciarVaciadoSube();
      guardarDatos();
      return;
    }
  }

  else if (estado == VACIANDO_SUBE) {

    tanqueSube = 0;
    alarmaSubeEmitida = false;

    if (vaciarTodo) {
      iniciarVaciadoPiscina();
      guardarDatos();
      return;
    }
  }

  else if (estado == VACIANDO_PISCINA) {

    if (mantenimientoPendiente) {

      volumenPiscina -= 70.0;
      shotsDesdeVaciado = 0;
      mantenimientoPendiente = false;

    } else {

      volumenPiscina = 0;
    }
  }

  vaciarTodo = false;

  estado = NORMAL;

  guardarDatos();
}

// =====================================================
// CONTROL AUTOMATICO
// =====================================================

void controlAutomatico() {

  if (menuActivo) return;

  // PRIORIDAD 1: DOSIFICACION DE PRODUCTO

  if (estado == RECIRCULANDO_TURB) {

    if (phActual >= phObjetivo + phDelta) {

      apagarTodasBombas();
      estado = NORMAL;

      iniciarDosificacion(true);
      return;
    }

    if (phActual <= phObjetivo - phDelta) {

      apagarTodasBombas();
      estado = NORMAL;

      iniciarDosificacion(false);
      return;
    }
  }

  if (estado == NORMAL) {

    if (phActual >= phObjetivo + phDelta) {

      iniciarDosificacion(true);
      return;
    }

    if (phActual <= phObjetivo - phDelta) {

      iniciarDosificacion(false);
      return;
    }
  }

  // PRIORIDAD 2: TURBIEDAD

  if (estado == NORMAL &&
      turbActual >= turbObjetivo + turbDelta) {

    encenderBomba(BOMBA_RECIRC);

    comenzarEstado(RECIRCULANDO_TURB, TURB_MAX_TIME);
  }
}

// =====================================================
// MAQUINA DE ESTADOS
// =====================================================

void actualizarEstados() {

  if (estado == NORMAL) return;

  if (millis() < tiempoEstado) {

    if (estado == RECIRCULANDO_TURB &&
        turbActual <= turbObjetivo) {

      apagarTodasBombas();
      estado = NORMAL;
    }

    return;
  }

  switch (estado) {

    case DOSIFICANDO_BAJA:
    case DOSIFICANDO_SUBE:

      terminarDosificacion();
      break;

    case MEZCLANDO:

      apagarTodasBombas();
      estado = NORMAL;

      if (mantenimientoPendiente) {
        iniciarVaciadoMantenimiento();
      }
      break;

    case RECIRCULANDO_TURB:

      apagarTodasBombas();
      estado = NORMAL;
      break;

    case VACIANDO_BAJA:
    case VACIANDO_SUBE:
    case VACIANDO_PISCINA:

      terminarVaciado();
      break;

    default:
      apagarTodasBombas();
      estado = NORMAL;
      break;
  }
}

// =====================================================
// PANTALLA PRINCIPAL
// =====================================================

void mostrarPrincipal() {

  if (pantallaDormida || menuActivo) return;

  lcd.setCursor(0,0);
  lcd.print("MANTENEDOR PISCINA ");

  lcd.setCursor(0,1);
  lcd.print("SUBE:");
  lcd.print(tanqueSube, 0);
  lcd.print("ml BAJA:");
  lcd.print(tanqueBaja, 0);
  lcd.print("ml ");

  lcd.setCursor(0,2);
  lcd.print("PH:");
  lcd.print(phActual, 2);
  lcd.print(" TURB:");
  lcd.print(turbActual, 0);
  lcd.print("%   ");

  lcd.setCursor(0,3);

  switch (estado) {

    case NORMAL:
      lcd.print("ESTADO: AUTOMATICO  ");
      break;

    case DOSIFICANDO_BAJA:
      lcd.print("INYECTANDO BAJA PH  ");
      break;

    case DOSIFICANDO_SUBE:
      lcd.print("INYECTANDO SUBE PH  ");
      break;

    case MEZCLANDO:
      lcd.print("MEZCLANDO AGUA      ");
      break;

    case RECIRCULANDO_TURB:
      lcd.print("RECIRC. TURBIEDAD   ");
      break;

    default:
      lcd.print("PROCESO EN CURSO    ");
      break;
  }
}

// =====================================================
// PANTALLA Y MENU
// =====================================================

void despertarPantalla() {

  pantallaDormida = false;

  lcd.backlight();

  ultimaActividad = millis();

  lcd.clear();
}

void dormirPantalla() {

  pantallaDormida = true;

  lcd.clear();
  lcd.noBacklight();
}

void solicitarClave(bool vaciado) {

  if (estado != NORMAL) {

    lcd.clear();
    lcd.print("EQUIPO OCUPADO");
    delay(1000);
    return;
  }

  menuActivo = true;
  modoClave = true;
  menuVaciado = vaciado;

  claveIngresada = "";

  lcd.clear();
  lcd.setCursor(0,0);
  lcd.print("CLAVE DE ACCESO");

  lcd.setCursor(0,1);
  lcd.print("INGRESE 4 DIGITOS");
}

void dibujarMenu() {

  lcd.clear();

  if (menuVaciado) {

    lcd.print("MENU DE VACIADO");

    const char* opciones[] = {
      "BAJA PH",
      "SUBE PH",
      "PISCINA",
      "TODO",
      "VOLVER"
    };

    lcd.setCursor(0,1);
    lcd.print("> ");
    lcd.print(opciones[opcionVaciado]);

    lcd.setCursor(0,3);
    lcd.print("C/D: MOVER A:OK");
    return;
  }

  lcd.print("MENU CONFIGURACION");

  const char* opciones[] = {
    "PH OBJETIVO",
    "DELTA PH",
    "TURB OBJETIVO",
    "DELTA TURB",
    "ESTADO DE BOMBAS",
    "CONSUMO PRODUCTOS",
    "SALIR"
  };

  lcd.setCursor(0,1);
  lcd.print("> ");
  lcd.print(opciones[opcionMenu]);

  lcd.setCursor(0,3);
  lcd.print("C/D:MOVER A:OK B:ATR");
}

void dibujarEdicion() {

  lcd.clear();

  if (opcionMenu == 0) {
    lcd.print("CONFIGURAR PH");
    lcd.setCursor(0,1);
    lcd.print(phObjetivo, 2);
  }

  if (opcionMenu == 1) {
    lcd.print("DELTA PH");
    lcd.setCursor(0,1);
    lcd.print(phDelta, 2);
  }

  if (opcionMenu == 2) {
    lcd.print("TURBIEDAD OBJETIVO");
    lcd.setCursor(0,1);
    lcd.print(turbObjetivo, 1);
    lcd.print("%");
  }

  if (opcionMenu == 3) {
    lcd.print("DELTA TURBIEDAD");
    lcd.setCursor(0,1);
    lcd.print(turbDelta, 1);
    lcd.print("%");
  }

  lcd.setCursor(0,3);
  lcd.print("C/D: CAMBIAR A:GUARD");
}

void procesarMenu(char tecla) {

  if (modoClave) {

    if (tecla >= '0' && tecla <= '9') {

      if (claveIngresada.length() < 4) {
        claveIngresada += tecla;
      }

      lcd.setCursor(0,2);
      lcd.print("CLAVE: ");
      lcd.print(claveIngresada);
      lcd.print("       ");
    }

    if (tecla == 'A') {

      if (claveIngresada == CLAVE) {

        modoClave = false;

        opcionMenu = 0;
        opcionVaciado = 0;

        dibujarMenu();

      } else {

        lcd.clear();
        lcd.print("CLAVE INCORRECTA");
        delay(1000);

        menuActivo = false;
        modoClave = false;
      }
    }

    if (tecla == 'B') {

      menuActivo = false;
      modoClave = false;
    }

    return;
  }

  if (menuVaciado) {

    if (tecla == 'C') {
      opcionVaciado--;
      if (opcionVaciado < 0) opcionVaciado = 4;
      dibujarMenu();
    }

    if (tecla == 'D') {
      opcionVaciado++;
      if (opcionVaciado > 4) opcionVaciado = 0;
      dibujarMenu();
    }

    if (tecla == 'A') {

      switch (opcionVaciado) {

        case 0:
          iniciarVaciadoBaja();
          break;

        case 1:
          iniciarVaciadoSube();
          break;

        case 2:
          iniciarVaciadoPiscina();
          break;

        case 3:
          iniciarVaciadoTodo();
          break;

        case 4:
          menuActivo = false;
          break;
      }

      if (opcionVaciado != 4) {
        menuActivo = false;
        lcd.clear();
        lcd.print("VACIADO INICIADO");
      }
    }

    if (tecla == 'B') {
      menuActivo = false;
    }

    return;
  }

  if (modoEdicion) {

    if (tecla == 'C' || tecla == 'D') {

      float cambio = tecla == 'C' ? 0.1 : -0.1;

      switch (opcionMenu) {

        case 0:
          phObjetivo += cambio;
          phObjetivo = constrain(phObjetivo, 6.0, 9.0);
          break;

        case 1:
          phDelta += cambio;
          phDelta = constrain(phDelta, 0.1, 1.0);
          break;

        case 2:
          turbObjetivo += cambio;
          turbObjetivo = constrain(turbObjetivo, 0, 100);
          break;

        case 3:
          turbDelta += cambio;
          turbDelta = constrain(turbDelta, 0, 50);
          break;
      }

      dibujarEdicion();
    }

    if (tecla == 'A') {

      guardarDatos();

      modoEdicion = false;

      dibujarMenu();
    }

    if (tecla == 'B') {

      modoEdicion = false;
      cargarDatos();
      dibujarMenu();
    }

    return;
  }

  if (tecla == 'C') {

    opcionMenu--;
    if (opcionMenu < 0) opcionMenu = 6;

    dibujarMenu();
  }

  if (tecla == 'D') {

    opcionMenu++;
    if (opcionMenu > 6) opcionMenu = 0;

    dibujarMenu();
  }

  if (tecla == 'A') {

    if (opcionMenu <= 3) {

      modoEdicion = true;
      dibujarEdicion();
    }

    else if (opcionMenu == 4) {

      lcd.clear();
      lcd.print("RECIRC: ");
      lcd.print(digitalRead(BOMBA_RECIRC));
      lcd.setCursor(0,1);
      lcd.print("BAJA: ");
      lcd.print(digitalRead(BOMBA_BAJA));
      lcd.setCursor(0,2);
      lcd.print("SUBE: ");
      lcd.print(digitalRead(BOMBA_SUBE));
      lcd.setCursor(0,3);
      lcd.print("VACIA: ");
      lcd.print(digitalRead(BOMBA_VACIA));
    }

    else if (opcionMenu == 5) {

      lcd.clear();
      lcd.print("CONSUMOS EN ML");
      lcd.setCursor(0,1);
      lcd.print("SUBE:");
      lcd.print(totalSube);
      lcd.setCursor(0,2);
      lcd.print("BAJA:");
      lcd.print(totalBaja);
      lcd.setCursor(0,3);
      lcd.print("SHOTS:");
      lcd.print(totalShots);
    }

    else {

      menuActivo = false;
    }
  }

  if (tecla == 'B') {
    menuActivo = false;
  }
}

// =====================================================
// REINICIO Y RESET DE PARAMETROS
// =====================================================

void reiniciarEquipo() {

  apagarTodasBombas();

  noTone(BUZZER);

  lcd.clear();
  lcd.print("REINICIANDO...");
  delay(500);

  ESP.restart();
}

void resetContadorSube() {

  tanqueSube = 500;
  alarmaSubeEmitida = false;

  guardarDatos();
}

void resetContadorBaja() {

  tanqueBaja = 500;
  alarmaBajaEmitida = false;

  guardarDatos();
}

// =====================================================
// DETECCION DE TECLAS Y COMBINACIONES
// =====================================================

bool teclaPresionada(char tecla) {

  for (int i = 0; i < LIST_MAX; i++) {

    if (keypad.key[i].kchar == tecla &&
        keypad.key[i].kstate != IDLE) {

      return true;
    }
  }

  return false;
}

void revisarCombinaciones() {

  unsigned long ahora = millis();

  bool b = teclaPresionada('B');
  bool estrella = teclaPresionada('*');
  bool numeral = teclaPresionada('#');
  bool uno = teclaPresionada('1');
  bool dos = teclaPresionada('2');

  // * + # + B: reinicio ESP32

  bool comboReinicio = estrella && numeral && b;

  if (comboReinicio) {

    if (inicioReinicio == 0) inicioReinicio = ahora;

    if (ahora - inicioReinicio >= 3000 &&
        !reinicioConsumido) {

      reinicioConsumido = true;
      reiniciarEquipo();
    }

  } else {

    inicioReinicio = 0;
    reinicioConsumido = false;
  }

  // * + #: restaurar valores de fabrica

  bool comboReset = estrella && numeral && !b;

  if (comboReset) {

    if (inicioReset == 0) inicioReset = ahora;

    if (ahora - inicioReset >= 3000 &&
        !resetConsumido) {

      resetConsumido = true;

      apagarTodasBombas();
      restaurarValores();

      lcd.clear();
      lcd.print("VALORES RESTAURADOS");
      delay(1200);
      lcd.clear();
    }

  } else {

    inicioReset = 0;
    resetConsumido = false;
  }

  // * + 1: reset sube PH

  bool comboSube = estrella && uno && !numeral && !b;

  if (comboSube) {

    if (inicioResetSube == 0) inicioResetSube = ahora;

    if (ahora - inicioResetSube >= 3000 &&
        !resetSubeConsumido) {

      resetSubeConsumido = true;
      resetContadorSube();
    }

  } else {

    inicioResetSube = 0;
    resetSubeConsumido = false;
  }

  // * + 2: reset baja PH

  bool comboBaja = estrella && dos && !numeral && !b;

  if (comboBaja) {

    if (inicioResetBaja == 0) inicioResetBaja = ahora;

    if (ahora - inicioResetBaja >= 3000 &&
        !resetBajaConsumido) {

      resetBajaConsumido = true;
      resetContadorBaja();
    }

  } else {

    inicioResetBaja = 0;
    resetBajaConsumido = false;
  }

  // B durante 3 segundos: vaciado

  if (b && !estrella && !numeral) {

    if (inicioB == 0) inicioB = ahora;

    if (ahora - inicioB >= 3000 && !bConsumido) {

      bConsumido = true;

      if (!menuActivo) {
        solicitarClave(true);
      }
    }

  } else {

    inicioB = 0;
    bConsumido = false;
  }
}

// =====================================================
// PROCESAMIENTO DEL TECLADO
// =====================================================

void procesarTeclado() {

  if (!keypad.getKeys()) return;

  for (int i = 0; i < LIST_MAX; i++) {

    if (keypad.key[i].stateChanged &&
        keypad.key[i].kstate == PRESSED) {

      char tecla = keypad.key[i].kchar;

      ultimaActividad = millis();

      if (pantallaDormida) {

        despertarPantalla();
        continue;
      }

      if (tecla == '*' || tecla == '#' ||
          tecla == 'B') {
        continue;
      }

      if (menuActivo) {

        procesarMenu(tecla);

      } else if (tecla == 'A') {

        solicitarClave(false);
      }
    }

    // B presionado una sola vez: ATRAS

    if (keypad.key[i].stateChanged &&
        keypad.key[i].kstate == RELEASED &&
        keypad.key[i].kchar == 'B') {

      if (!bConsumido && !menuActivo) {
        // En pantalla principal no realiza accion.
        // Dentro de menus se procesa como atras.
      }

      if (!bConsumido && menuActivo) {
        procesarMenu('B');
      }
    }
  }

  revisarCombinaciones();
}

// =====================================================
// INICIALIZACION
// =====================================================

void setup() {

  Serial.begin(115200);

  iniciarWiFi();

  pinMode(BOMBA_RECIRC, OUTPUT);
  pinMode(BOMBA_BAJA, OUTPUT);
  pinMode(BOMBA_SUBE, OUTPUT);
  pinMode(BOMBA_VACIA, OUTPUT);

  pinMode(BUZZER, OUTPUT);

  apagarTodasBombas();

  analogReadResolution(12);

  analogSetPinAttenuation(SENSOR_PH, ADC_11db);
  analogSetPinAttenuation(SENSOR_TURB, ADC_11db);

  Wire.begin(LCD_SDA, LCD_SCL);

  lcd.init();
  lcd.backlight();

  lcd.clear();

  lcd.setCursor(0,0);
  lcd.print("PROYECTO DUOC UC");

  lcd.setCursor(0,1);
  lcd.print("MANTENEDOR PISCINA");

  lcd.setCursor(0,2);
  lcd.print("GRUPO 8");

  lcd.setCursor(0,3);
  lcd.print("INICIANDO SISTEMA");

  memoria.begin("piscina", false);

  cargarDatos();

  delay(2000);

  actualizarSensores();

  lcd.clear();

  ultimaActividad = millis();
}

// =====================================================
// CICLO PRINCIPAL
// =====================================================

void loop() {

  procesarTeclado();

  actualizarSensores();

  // Mantener WiFi y enviar pH/turbiedad cada 5 segundos.
  mantenerWiFi();

  if (millis() - ultimoEnvioNube >= INTERVALO_ENVIO_NUBE) {
    ultimoEnvioNube = millis();
    enviarDatosDashboard();
  }

  revisarNiveles();

  actualizarAlarma();

  actualizarEstados();

  if (!menuActivo) {
    controlAutomatico();
  }

  if (!pantallaDormida &&
      !menuActivo &&
      millis() - ultimaActividad >= LCD_SLEEP_TIME) {

    dormirPantalla();
  }

  static unsigned long ultimaPantalla = 0;

  if (!pantallaDormida &&
      !menuActivo &&
      millis() - ultimaPantalla >= 500) {

    mostrarPrincipal();

    ultimaPantalla = millis();
  }

  static unsigned long ultimoGuardado = 0;

  if (millis() - ultimoGuardado >= 30000) {

    guardarDatos();

    ultimoGuardado = millis();
  }

  // Monitor serial para diagnostico

  static unsigned long ultimoSerial = 0;

  if (millis() - ultimoSerial >= 1000) {

    Serial.print("PH=");
    Serial.print(phActual, 2);

    Serial.print(" | TURB=");
    Serial.print(turbActual, 1);

    Serial.print("% | SUBE=");
    Serial.print(tanqueSube);

    Serial.print(" | BAJA=");
    Serial.print(tanqueBaja);

    Serial.print(" | BAJA_ML=");
    Serial.print(totalBaja, 1);
    Serial.print(" | BAJA_SHOTS=");
    Serial.print(shotsBaja);
    Serial.print(" | SUBE_ML=");
    Serial.print(totalSube, 1);
    Serial.print(" | SUBE_SHOTS=");
    Serial.print(shotsSube);
    Serial.print(" | POOL=");
    Serial.print(volumenPiscina);

    Serial.print(" | ESTADO=");
    Serial.println(estado);

    ultimoSerial = millis();
  }

  delay(10);
}

