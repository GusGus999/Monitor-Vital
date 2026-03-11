#include <Wire.h>
#include "MAX30100_PulseOximeter.h"
#include <Adafruit_MLX90614.h>
#include <Adafruit_GFX.h>
#include <Adafruit_SSD1306.h>
#include <BLEDevice.h>
#include <BLEServer.h>
#include <BLEUtils.h>
#include <BLE2902.h>

#define SCREEN_WIDTH 128
#define SCREEN_HEIGHT 64
#define OLED_RESET -1
#define OLED_ADDRESS 0x3C

Adafruit_SSD1306 display(SCREEN_WIDTH, SCREEN_HEIGHT, &Wire, OLED_RESET);
PulseOximeter pox;
Adafruit_MLX90614 mlx = Adafruit_MLX90614();

// UI/Timing
#define REPORTING_PERIOD_MS 1000
uint32_t lastReport = 0;
float bpm = 0, spo2 = 0, tObj = 0;

// Variables simuladas
int fr = 16;          // frecuencia respiratoria simulada (rpm)
int pas = 120;        // presión sistólica simulada
int pad = 80;         // presión diastólica simulada

void onBeatDetected() {
  // Indicador de latido opcional
}

BLEServer* pServer = NULL;
BLECharacteristic* pCharacteristic = NULL;
bool deviceConnected = false;

// UUIDs estándar para servicio UART
#define SERVICE_UUID           "6E400001-B5A3-F393-E0A9-E50E24DCCA9E"
#define CHARACTERISTIC_UUID_TX "6E400003-B5A3-F393-E0A9-E50E24DCCA9E"

class MyServerCallbacks: public BLEServerCallbacks {
    void onConnect(BLEServer* pServer) { deviceConnected = true; };
    void onDisconnect(BLEServer* pServer) { deviceConnected = false; }
};

void setupBLE() {
  BLEDevice::init("Signos_Vitales_BLE"); // Nombre del dispositivo
  pServer = BLEDevice::createServer();
  pServer->setCallbacks(new MyServerCallbacks());
  BLEService *pService = pServer->createService(SERVICE_UUID);
  pCharacteristic = pService->createCharacteristic(
                      CHARACTERISTIC_UUID_TX,
                      BLECharacteristic::PROPERTY_NOTIFY
                    );
  pCharacteristic->addDescriptor(new BLE2902());
  pService->start();
  pServer->getAdvertising()->start();
}

#define TAMANO_FILTRO 20  // Cantidad de muestras para promediar/moda
float bufferBPM[TAMANO_FILTRO];
float bufferSpO2[TAMANO_FILTRO];
float bufferTemp[TAMANO_FILTRO];
int idxFiltro = 0;
bool buffersListos = false;

void setup() {
  Serial.begin(115200);
  setupBLE();
  Wire.begin(3, 4);
  Wire.setClock(50000);

  if (!display.begin(SSD1306_SWITCHCAPVCC, OLED_ADDRESS)) {
    for(;;) { delay(1000); }
  }
  display.clearDisplay();
  display.setTextColor(SSD1306_WHITE);
  display.setTextSize(1);
  display.setCursor(0,0);
  display.println("Iniciando...");
  display.display();

  if (!pox.begin()) {
    display.clearDisplay();
    display.setCursor(0,0);
    display.println("Error MAX30100");
    display.display();
    while(1) { delay(1000); }
  }
  pox.setOnBeatDetectedCallback(onBeatDetected);

  if (!mlx.begin(0x5A, &Wire)) {
    display.clearDisplay();
    display.setCursor(0,0);
    display.println("Error MLX90614");
    display.display();
    while(1) { delay(1000); }
  }

  display.clearDisplay();
  display.setCursor(0,0);
  display.println("Listo. Coloque dedo");
  display.display();
}

void loop() {
  pox.update();
  // 1. Lectura de sensores en cada ciclo del loop
  float bpmInst = pox.getHeartRate();
  float spo2Inst = pox.getSpO2();
  float tempInst = mlx.readObjectTempC();

  // 2. Llenar los buffers para filtrado (solo si hay lectura válida)
  // El pulso debe ser mayor a 0 y SpO2 mayor a 50 para ser considerado
  if (bpmInst > 0 && spo2Inst > 50) {
      bufferBPM[idxFiltro] = bpmInst;
      bufferSpO2[idxFiltro] = spo2Inst;
      bufferTemp[idxFiltro] = tempInst;
      
      idxFiltro++;
      if (idxFiltro >= TAMANO_FILTRO) {
          idxFiltro = 0;
          buffersListos = true;
      }
  }

  // 3. Procesar datos solo en el intervalo de reporte (para no saturar la pantalla)
  if (millis() - lastReport > REPORTING_PERIOD_MS) {
      lastReport = millis();

      if (buffersListos) {
          bpm  = calcularPromedio(bufferBPM, TAMANO_FILTRO);
          spo2 = calcularModa(bufferSpO2, TAMANO_FILTRO); // Moda para SpO2
          tObj = calcularPromedio(bufferTemp, TAMANO_FILTRO); // Promedio para Temperatura
      } else {
          // Mientras se llenan los buffers, usamos valores instantáneos
          bpm = bpmInst;
          spo2 = spo2Inst;
          tObj = tempInst;
      }

      // Lógica de simulación de FR y PA (se mantiene igual)
      fr  = 14 + (millis() / 5000) % 6;
      pas = 110 + (millis() / 7000) % 21;
      pad = 70  + (millis() / 9000) % 16;

      // --- Envío de datos BLE ---
      if (deviceConnected) {
          String data = "BPM:" + String(bpm,0) + " SpO2:" + String(spo2,0) + " Temp:" + String(tObj,1);
          pCharacteristic->setValue(data.c_str());
          pCharacteristic->notify();
      }

      Serial.print("BPM:"); Serial.print(bpm,0);
      Serial.print(" SpO2:"); Serial.print(spo2,0);
      Serial.print(" Temp:"); Serial.print(tObj,1);
      Serial.print("C  FR:"); Serial.print(fr);
      Serial.print("  PA:"); Serial.print(pas);
      Serial.print("/"); Serial.println(pad);
    
      // --- Dibujado en Pantalla OLED ---
      dibujarOled(bpm, spo2, tObj, fr, pas, pad);

  }
}

void dibujarOled(float bpm, float spo2, float tObj, int fr, int pas, int pad) {
  display.clearDisplay();
        
  // Cabecera
  display.setTextSize(1);
  display.setCursor(20, 0);
  display.println("Signos Vitales");
  display.drawLine(0, 15, 127, 15, SSD1306_WHITE);

  // Columna Izquierda: Pulso y Oxígeno
  display.setCursor(0, 16); 
  display.print("BPM");
  display.setTextSize(2); 
  display.setCursor(22, 16);
  if (bpm > 40) display.print((int)bpm); 
  else display.print("--");

  display.setTextSize(1); 
  display.setCursor(0, 38); 
  display.print("SpO2");
  display.setTextSize(2); 
  display.setCursor(26, 38);
  if (spo2 > 60) display.print((int)spo2); 
  else display.print("--");
  display.setTextSize(1); 
  display.print("%");

  // Columna Derecha: Temp y Respiración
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

  // Fila Inferior: Presión Arterial
  display.setCursor(0, 57);
  display.print("PA: "); 
  display.print(pas); 
  display.print("/"); 
  display.print(pad);

  display.display();

}

float calcularModa(float* datos, int tamano) {
  int conteoMaximo = 0;
  float valorModa = 0;

  for (int i = 0; i < tamano; i++) {
    int conteo = 0;
    for (int j = 0; j < tamano; j++) {
      if (datos[j] == datos[i]) {
        conteo++;
      }
    }
    if (conteo > conteoMaximo) {
      conteoMaximo = conteo;
      valorModa = datos[i];
    }
  }
  return valorModa;
}

float calcularPromedio(float* datos, int tamano) {
    float suma = 0;
    for (int i = 0; i < tamano; i++) {
        suma += datos[i];
    }
    return suma / tamano;
}
