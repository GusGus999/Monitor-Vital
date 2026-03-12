#include <Wire.h>
#include "MAX30100_PulseOximeter.h"
#include <Adafruit_MLX90614.h>
#include <Adafruit_GFX.h>
#include <Adafruit_SSD1306.h>
#include <BLEDevice.h>
#include <BLEServer.h>
#include <BLEUtils.h>
#include <BLE2902.h>

// ─── OLED ─────────────────────────────────────────────────
#define SCREEN_WIDTH  128
#define SCREEN_HEIGHT 64
#define OLED_RESET    -1
#define OLED_ADDRESS  0x3C

// ─── Pin botón ────────────────────────────────────────────
// GPIO 3 = SDA, GPIO 4 = SCL → botón en GPIO 5
#define PIN_BUTTON  2
#define SDA_PIN     3
#define SCL_PIN     4

// ─── Tiempos ──────────────────────────────────────────────
#define REPORTING_PERIOD_MS   1000UL  // Intervalo reporte serial/BLE/OLED
#define DISPLAY_TIMEOUT_MS   10000UL  // Pantalla ON máximo 10 s
#define DEBOUNCE_MS            200UL  // Debounce botón

// ─── Objetos ──────────────────────────────────────────────
Adafruit_SSD1306    display(SCREEN_WIDTH, SCREEN_HEIGHT, &Wire, OLED_RESET);
PulseOximeter       pox;
Adafruit_MLX90614   mlx = Adafruit_MLX90614();

// ─── BLE ──────────────────────────────────────────────────
#define SERVICE_UUID           "6E400001-B5A3-F393-E0A9-E50E24DCCA9E"
#define CHARACTERISTIC_UUID_TX "6E400003-B5A3-F393-E0A9-E50E24DCCA9E"

BLEServer*          pServer         = NULL;
BLECharacteristic*  pCharacteristic = NULL;
bool                deviceConnected = false;

class MyServerCallbacks : public BLEServerCallbacks {
  void onConnect(BLEServer* pSvr)    { deviceConnected = true;  }
  void onDisconnect(BLEServer* pSvr) { deviceConnected = false; }
};

// ─── Filtros / buffers ────────────────────────────────────
#define TAMANO_FILTRO 20
float bufferBPM[TAMANO_FILTRO];
float bufferSpO2[TAMANO_FILTRO];
float bufferTemp[TAMANO_FILTRO];
int   idxFiltro    = 0;
bool  buffersListos = false;

// ─── Variables de signos vitales ──────────────────────────
uint32_t lastReport = 0;
float bpm  = 0, spo2 = 0, tObj = 0;
int   fr   = 16, pas = 120, pad = 80;  // FR y PA simulados

// ─── Estado pantalla / botón ──────────────────────────────
unsigned long displayOnTime   = 0;
bool          displayActive   = false;
unsigned long lastButtonCheck = 0;
int           lastButtonState = HIGH;  // Pull-up: reposo = HIGH


// ─── BLE setup ────────────────────────────────────────────
void setupBLE() {
  BLEDevice::init("Signos_Vitales_BLE");
  pServer = BLEDevice::createServer();
  pServer->setCallbacks(new MyServerCallbacks());
  BLEService* pService = pServer->createService(SERVICE_UUID);
  pCharacteristic = pService->createCharacteristic(
    CHARACTERISTIC_UUID_TX,
    BLECharacteristic::PROPERTY_NOTIFY
  );
  pCharacteristic->addDescriptor(new BLE2902());
  pService->start();
  pServer->getAdvertising()->start();
}

// ─── Funciones de filtrado ────────────────────────────────
float calcularPromedio(float* datos, int tamano) {
  float suma = 0;
  for (int i = 0; i < tamano; i++) suma += datos[i];
  return suma / tamano;
}

float calcularModa(float* datos, int tamano) {
  int   conteoMaximo = 0;
  float valorModa    = 0;
  for (int i = 0; i < tamano; i++) {
    int conteo = 0;
    for (int j = 0; j < tamano; j++) {
      if (datos[j] == datos[i]) conteo++;
    }
    if (conteo > conteoMaximo) {
      conteoMaximo = conteo;
      valorModa    = datos[i];
    }
  }
  return valorModa;
}

// ─── Dibujar OLED ─────
void dibujarOled(float bpm, float spo2, float tObj, int fr, int pas, int pad) {
  display.clearDisplay();

  // Cabecera
  display.setTextSize(1);
  display.setCursor(20, 0);
  display.println("Signos Vitales");
  display.drawLine(0, 15, 127, 15, SSD1306_WHITE);

  // Columna izquierda: Pulso y Oxígeno
  display.setCursor(0, 16);
  display.print("BPM");
  display.setTextSize(2);
  display.setCursor(22, 16);
  if (bpm > 40) display.print((int)bpm);
  else          display.print("--");

  display.setTextSize(1);
  display.setCursor(0, 38);
  display.print("SpO2");
  display.setTextSize(2);
  display.setCursor(26, 38);
  if (spo2 > 60) display.print((int)spo2);
  else           display.print("--");
  display.setTextSize(1);
  display.print("%");

  // Columna derecha: Temp y Respiración
  display.setCursor(58, 16);
  display.print("Tm");
  display.setTextSize(2);
  display.setCursor(74, 16);
  display.print(tObj, 1);
  display.setTextSize(1);
  display.print("C");

  display.setCursor(64, 38);
  display.print("FR");
  display.setTextSize(2);
  display.setCursor(80, 38);
  display.print(fr);
  display.setTextSize(1);
  display.print("rpm");

  // Fila inferior: Presión Arterial
  display.setCursor(0, 57);
  display.print("PA: ");
  display.print(pas);
  display.print("/");
  display.print(pad);

  display.display();
}

// ─── Control de pantalla ──────────────────────────────────
void turnOnDisplay() {
  displayOnTime = millis();
  displayActive = true;
  // Dibuja de inmediato con los últimos valores disponibles
  dibujarOled(bpm, spo2, tObj, fr, pas, pad);
  Serial.println("[OLED] Pantalla ON (10 s)");
}

void turnOffDisplay() {
  display.clearDisplay();
  display.display();
  displayActive = false;
  Serial.println("[OLED] Pantalla apagada");
}

// ─── Chequeo botón con debounce — TOGGLE ──────────────────
void checkButton() {
  unsigned long now = millis();
  if (now - lastButtonCheck < DEBOUNCE_MS) return;
  lastButtonCheck = now;

  int currentState = digitalRead(PIN_BUTTON);

  // Flanco descendente = pulsación (pull-up: HIGH → LOW)
  if (lastButtonState == HIGH && currentState == LOW) {
    if (displayActive) {
      //Serial.println("[Boton] Presionado → pantalla OFF");
      //turnOffDisplay();
    } else {
      Serial.println("[Boton] Presionado → pantalla ON");
      turnOnDisplay();
    }
  }

  lastButtonState = currentState;
}

// ══════════════════════════════════════════════════════════
void setup() {
  Serial.begin(115200);
  setupBLE();

  Wire.begin(SDA_PIN, SCL_PIN);
  Wire.setClock(50000);

  // Botón
  pinMode(PIN_BUTTON, INPUT_PULLUP);
  Serial.printf("[GPIO] Boton en GPIO %d (INPUT_PULLUP)\n", PIN_BUTTON);

  // OLED
  if (!display.begin(SSD1306_SWITCHCAPVCC, OLED_ADDRESS)) {
    for (;;) { delay(1000); }
  }
  display.clearDisplay();
  display.setTextColor(SSD1306_WHITE);
  display.setTextSize(1);
  display.setCursor(0, 0);
  display.println("Iniciando...");
  display.display();

  // MAX30100
  if (!pox.begin()) {
    display.clearDisplay();
    display.setCursor(0, 0);
    display.println("Error MAX30100");
    display.display();
    while (1) { delay(1000); }
  }
  pox.setOnBeatDetectedCallback(onBeatDetected);

  // MLX90614
  if (!mlx.begin(0x5A, &Wire)) {
    display.clearDisplay();
    display.setCursor(0, 0);
    display.println("Error MLX90614");
    display.display();
    while (1) { delay(1000); }
  }

  // Mensaje inicial y apagar pantalla
  display.clearDisplay();
  display.setCursor(0, 0);
  display.println("Listo. Coloque dedo");
  display.setCursor(0, 16);
  display.drawLine(0, 15, 127, 15, SSD1306_WHITE);
  display.println("Midiendo...");
  display.println("Pulsa boton para ver los datos");
  display.display();
  delay(3000);

  // Apagar pantalla al terminar el splash
  display.clearDisplay();
  display.display();
  displayActive = false;

  lastButtonCheck = millis();
}

// ══════════════════════════════════════════════════════════
void loop() {
  pox.update();
  unsigned long now = millis();

  // 1) Chequeo botón (toggle ON/OFF)
  checkButton();

  // 2) Apagar pantalla automáticamente tras 10 s
  if (displayActive && (now - displayOnTime >= DISPLAY_TIMEOUT_MS)) {
    turnOffDisplay();
  }

  // 3) Lectura de sensores en cada ciclo
  float bpmInst  = pox.getHeartRate();
  float spo2Inst = pox.getSpO2();
  float tempInst = mlx.readObjectTempC();

  // 4) Llenar buffers de filtrado (solo lecturas válidas)
  if (bpmInst > 0 && spo2Inst > 50) {
    bufferBPM[idxFiltro]  = bpmInst;
    bufferSpO2[idxFiltro] = spo2Inst;
    bufferTemp[idxFiltro] = tempInst;
    idxFiltro++;
    if (idxFiltro >= TAMANO_FILTRO) {
      idxFiltro    = 0;
      buffersListos = true;
    }
  }

  // 5) Reporte periódico (Serial + BLE + OLED si activa)
  if (now - lastReport > REPORTING_PERIOD_MS) {
    lastReport = now;

    if (buffersListos) {
      bpm  = calcularPromedio(bufferBPM,  TAMANO_FILTRO);
      spo2 = calcularModa(bufferSpO2,     TAMANO_FILTRO);
      tObj = calcularPromedio(bufferTemp,  TAMANO_FILTRO);
    } else {
      bpm  = bpmInst;
      spo2 = spo2Inst;
      tObj = tempInst;
    }

    // Simulación de FR y PA
    fr  = 14 + (now / 5000) % 6;
    pas = 110 + (now / 7000) % 21;
    pad = 70  + (now / 9000) % 16;

    // Envío BLE
    if (deviceConnected) {
      String data = "BPM:" + String(bpm, 0)
                  + " SpO2:" + String(spo2, 0)
                  + " Temp:" + String(tObj, 1);
      pCharacteristic->setValue(data.c_str());
      pCharacteristic->notify();
    }

    // Monitor Serial
    Serial.print("BPM:");  Serial.print(bpm, 0);
    Serial.print(" SpO2:"); Serial.print(spo2, 0);
    Serial.print(" Temp:"); Serial.print(tObj, 1);
    Serial.print("C  FR:"); Serial.print(fr);
    Serial.print("  PA:");  Serial.print(pas);
    Serial.print("/");      Serial.println(pad);

    // OLED: solo dibujar si la pantalla está activa
    if (displayActive) {
      dibujarOled(bpm, spo2, tObj, fr, pas, pad);
    }
  }
}
