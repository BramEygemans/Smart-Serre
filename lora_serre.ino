
#include <Wire.h>
#include <BH1750.h>
#include <DHT.h>
#include <ESP32Servo.h>

// ==========================================
// PINNEN
// ==========================================

// LoRa
#define LORA_RX 16
#define LORA_TX 17

// Sensoren
#define BODEM_PIN 34
#define DHT_PIN 4
#define DHT_TYPE DHT11

// Actuatoren
#define SERVO_PIN 33
#define LED_GEEL 25
#define LED_BLAUW 27
#define LED_BH1750 26

// Servohoeken
#define DAK_DICHT 0
#define DAK_OPEN 90

// ==========================================
// OBJECTEN
// ==========================================

HardwareSerial LoRa(2);

BH1750 lichtSensor;
DHT temperatuurSensor(DHT_PIN, DHT_TYPE);

Servo dakServo;

// ==========================================
// VARIABELEN
// ==========================================

int bodemvocht = 0;
float licht = 0;
float temperatuur = -127.0;

bool bh1750Beschikbaar = false;

unsigned long vorigeVerzending = 0;
const unsigned long verzendInterval = 3000;

String ontvangenBericht = "";

// ==========================================
// ACK TERUGSTUREN
// ==========================================

void stuurACK(String opdracht) {

  String antwoord = "ACK;" + opdracht.substring(4);

  LoRa.println(antwoord);

  Serial.print("ACK verzonden: ");
  Serial.println(antwoord);
}

// ==========================================
// SETUP
// ==========================================

void setup() {

  Serial.begin(115200);

  // LoRa
  LoRa.begin(9600, SERIAL_8N1, LORA_RX, LORA_TX);

  // LED's
  pinMode(LED_GEEL, OUTPUT);
  pinMode(LED_BLAUW, OUTPUT);
  pinMode(LED_BH1750, OUTPUT);

  digitalWrite(LED_GEEL, LOW);
  digitalWrite(LED_BLAUW, LOW);
  digitalWrite(LED_BH1750, LOW);

  // Servo
  dakServo.setPeriodHertz(50);
  dakServo.attach(SERVO_PIN, 500, 2400);
  dakServo.write(DAK_DICHT);

  // I2C
  Wire.begin(21, 22);

  // BH1750
  bh1750Beschikbaar = lichtSensor.begin(
    BH1750::CONTINUOUS_HIGH_RES_MODE,
    0x23,
    &Wire
  );

  if (bh1750Beschikbaar) {
    Serial.println("BH1750 gevonden!");
  } else {
    Serial.println("FOUT: BH1750 niet gevonden!");
  }

  // DHT11
  temperatuurSensor.begin();

  Serial.println("DHT11 gestart op GPIO 4");

  delay(2000);

  Serial.println("==========================");
  Serial.println("SERRE ESP32 GESTART");
  Serial.println("==========================");
}

// ==========================================
// SENSORWAARDEN METEN
// ==========================================

void meetSensoren() {

  // Bodemvocht
  bodemvocht = analogRead(BODEM_PIN);

  // Licht
  if (bh1750Beschikbaar) {

    licht = lichtSensor.readLightLevel();

    if (licht >= 0) {
      digitalWrite(LED_BH1750, HIGH);
    } else {
      digitalWrite(LED_BH1750, LOW);
      Serial.println("FOUT bij lichtmeting!");
    }

  } else {
    licht = -2.0;
    digitalWrite(LED_BH1750, LOW);
  }

  // Temperatuur via DHT11
  float nieuweTemperatuur = temperatuurSensor.readTemperature();

  if (!isnan(nieuweTemperatuur)) {

    temperatuur = nieuweTemperatuur;

    Serial.print("Temperatuur: ");
    Serial.print(temperatuur);
    Serial.println(" °C");

  } else {

    temperatuur = -127.0;

    Serial.println("FOUT: DHT11 kan niet meten!");
  }
}

// ==========================================
// DATA VERZENDEN
// ==========================================

void verstuurData() {

  meetSensoren();

  String bericht = "DATA;";
  bericht += "bodemvocht=" + String(bodemvocht) + ";";
  bericht += "licht=" + String(licht, 1) + ";";
  bericht += "temperatuur=" + String(temperatuur, 1);

  LoRa.println(bericht);

  Serial.println("Verzonden:");
  Serial.println(bericht);
}

// ==========================================
// OPDRACHTEN ONTVANGEN
// ==========================================

void verwerkOpdracht(String bericht) {

  bericht.trim();

  Serial.print("Ontvangen: ");
  Serial.println(bericht);

  bool geldig = true;

  if (bericht == "CMD;LIGHT;1") {
    digitalWrite(LED_GEEL, HIGH);
  }

  else if (bericht == "CMD;LIGHT;0") {
    digitalWrite(LED_GEEL, LOW);
  }

  else if (bericht == "CMD;WATER;1") {
    digitalWrite(LED_BLAUW, HIGH);
  }

  else if (bericht == "CMD;WATER;0") {
    digitalWrite(LED_BLAUW, LOW);
  }

  else if (bericht == "CMD;ROOF;OPEN") {

    Serial.println("Dakluik openen...");
    dakServo.write(DAK_OPEN);

  }

  else if (bericht == "CMD;ROOF;CLOSE") {

    Serial.println("Dakluik sluiten...");
    dakServo.write(DAK_DICHT);

  }

  else {

    geldig = false;
    Serial.println("Onbekend commando!");
  }

  if (geldig) {
    delay(50);
    stuurACK(bericht);
  }
}

// ==========================================
// LOOP
// ==========================================

void loop() {

  // LoRa-berichten ontvangen
  while (LoRa.available()) {

    char c = LoRa.read();

    if (c == '\n') {

      ontvangenBericht.trim();

      if (ontvangenBericht.startsWith("CMD;")) {
        verwerkOpdracht(ontvangenBericht);
      }
      else if (ontvangenBericht.length() > 0) {
        Serial.print("Niet-herkend berichttype: ");
        Serial.println(ontvangenBericht);
      }

      ontvangenBericht = "";
    }

    else if (c != '\r') {

      if (ontvangenBericht.length() < 150) {
        ontvangenBericht += c;
      } else {
        ontvangenBericht = "";
        Serial.println("Ontvangen bericht te lang!");
      }
    }
  }

  // Om de 3 seconden data verzenden
  if (millis() - vorigeVerzending >= verzendInterval) {

    vorigeVerzending = millis();
    verstuurData();
  }
}
