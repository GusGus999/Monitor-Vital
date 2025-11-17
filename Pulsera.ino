#include <Wire.h>
#include "MAX30100_PulseOximeter.h"
#include <Adafruit_MLX90614.h>
#include <BluetoothSerial.h>

BluetoothSerial SerialBT; 
PulseOximeter pox;
Adafruit_MLX90614 mlx = Adafruit_MLX90614();

#define REPORTING_PERIOD_MS 1000
uint32_t lastReport = 0;
float bpm = 0, spo2 = 0;
float tObj = 0;

void onBeatDetected() {
  // Indicador opcional
}

void setup() {
  Serial.begin(115200);
  SerialBT.begin("ESP32-SignosVitales"); // Nombre Bluetooth

  Wire.begin(21, 22);
  Wire1.begin(4, 5);

  if (!pox.begin()) {
    Serial.println("Error MAX30100");
    while(1) { delay(1000); }
  }
  pox.setOnBeatDetectedCallback(onBeatDetected);

  if (!mlx.begin(0x5A, &Wire1)) {
    Serial.println("Error MLX90614");
    while(1) { delay(1000); }
  }
}

void loop() {
  pox.update();
  bpm  = pox.getHeartRate();
  spo2 = pox.getSpO2();
  tObj = mlx.readObjectTempC();

  if (millis() - lastReport > REPORTING_PERIOD_MS) {
    lastReport = millis();

    String mensaje = "BPM: ";
    if (bpm > 45 && bpm < 150)
      mensaje += String((int)bpm);
    else
      mensaje += "--";
    mensaje += " | SpO2: ";
    if (spo2 > 60 && spo2 <= 100)
      mensaje += String((int)spo2) + "%";
    else
      mensaje += "--%";
    mensaje += " | Temp: ";
    mensaje += String(tObj, 1) + "C";

    SerialBT.print(mensaje); // Enviar por Bluetooth
    Serial.println(mensaje);   // Opcional: también por USB serial
  }
}
