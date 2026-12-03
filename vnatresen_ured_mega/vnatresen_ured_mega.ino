#include <DHT.h>
#include <Adafruit_NeoPixel.h>
#include <Keypad.h>
#include "secrets.h"

const uint8_t DHT_PIN = 7;
const uint8_t PIR_PIN = 4;
const uint8_t BUZZER_PIN = 5;
const uint8_t LED_PIN = 6;
const uint8_t LED_COUNT = 10;
const uint8_t MQ2_PIN = A0;
const unsigned long ALARM_MS = 30000;
const unsigned long EXIT_DELAY_MS = 15000;
const unsigned long ENTRY_DELAY_MS = 15000;
const unsigned long SILENCE_MS = 300000;
const unsigned long SYNC_IGNORE_MS = 15000;
const unsigned long CLIMATE_SEND_MS = 30000;
const unsigned long HOT_ALERT_MS = 60000;
const float HOT_LIMIT = 35.0;
const int GAS_RISE = 100;
const unsigned long GAS_WARMUP_MS = 120000;
const unsigned long GAS_ALERT_MS = 60000;
const unsigned long GAS_SEND_MS = 30000;

const byte ROWS = 4;
const byte COLS = 4;
char keys[ROWS][COLS] = {
  {'1', '2', '3', 'A'},
  {'4', '5', '6', 'B'},
  {'7', '8', '9', 'C'},
  {'*', '0', '#', 'D'}
};
byte rowPins[ROWS] = {22, 24, 26, 28};
byte colPins[COLS] = {30, 32, 36, 34};

Keypad keypad = Keypad(makeKeymap(keys), rowPins, colPins, ROWS, COLS);
DHT dht(DHT_PIN, DHT11);
Adafruit_NeoPixel strip(LED_COUNT, LED_PIN, NEO_GRB + NEO_KHZ800);

bool away = false;
bool alarmActive = false;
bool exitDelay = false;
bool entryDelay = false;
bool codeAlarm = false;
bool heatAlarm = false;
bool hotSentOnce = false;
bool gasAlarm = false;
bool gasSentOnce = false;
float gasBase = -1;
bool localChanged = false;
unsigned long lastPrint = 0;
unsigned long alarmStart = 0;
unsigned long armedAt = 0;
unsigned long entryStart = 0;
unsigned long silenceUntil = 0;
unsigned long lastLocalChange = 0;
unsigned long lastClimateSend = 0;
unsigned long lastHotAlert = 0;
unsigned long lastGasAlert = 0;
unsigned long lastGasSend = 0;
unsigned long ringUntil = 0;
String entered = "";
String guestPin = "";
uint8_t wrongCount = 0;

void beep(unsigned int ms) {
  digitalWrite(BUZZER_PIN, HIGH);
  delay(ms);
  digitalWrite(BUZZER_PIN, LOW);
}

void showColor(uint8_t r, uint8_t g, uint8_t b) {
  for (uint8_t i = 0; i < LED_COUNT; i++) {
    strip.setPixelColor(i, strip.Color(r, g, b));
  }
  strip.show();
}

void setAway(bool value, bool fromKeypad) {
  away = value;
  if (!away) {
    alarmActive = false;
    entryDelay = false;
    codeAlarm = false;
  }
  exitDelay = away && fromKeypad;
  if (exitDelay) armedAt = millis();
}

void readNodeMcu() {
  if (!Serial1.available()) return;
  String line = Serial1.readStringUntil('\n');
  line.trim();
  if (line == "RING") {
    ringUntil = millis() + 15000;
    Serial.println("Nekoj dzvoni na vratata!");
    beep(250);
    delay(120);
    beep(500);
    return;
  }
  if (localChanged && millis() - lastLocalChange < SYNC_IGNORE_MS) return;
  localChanged = false;
  if (line.startsWith("GUEST:")) {
    String pin = line.substring(6);
    guestPin = (pin == "-") ? "" : pin;
    return;
  }
  if (line == "AWAY" && !away) setAway(true, false);
  else if (line == "HOME" && away) setAway(false, false);
}

void handleKeypad() {
  char key = keypad.getKey();
  if (!key) return;
  beep(30);

  if (key >= '0' && key <= '9') {
    if (entered.length() < 8) entered += key;
    return;
  }
  if (key == '*') {
    entered = "";
    return;
  }
  if (key != 'A' && key != 'D') return;

  bool wantAway = key == 'A';
  if (entered == PIN_CODE) {
    wrongCount = 0;
    if (!wantAway && (heatAlarm || gasAlarm)) {
      silenceUntil = millis() + SILENCE_MS;
      Serial1.println("SILENCE");
      Serial.println("Zujalkata e stisena na 5 minuti");
    }
    setAway(wantAway, true);
    lastLocalChange = millis();
    localChanged = true;
    Serial1.println(wantAway ? "SET_AWAY" : "SET_HOME");
    Serial.println(wantAway ? "Tastatura: OTSUTEN" : "Tastatura: DOMA");
    beep(400);
  } else if (guestPin.length() > 0 && entered == guestPin) {
    wrongCount = 0;
    setAway(wantAway, true);
    lastLocalChange = millis();
    localChanged = true;
    if (wantAway) {
      Serial1.println("GUEST_AWAY");
      guestPin = "";
      Serial.println("Gost: OTSUTEN, sifrata e izbrisana");
    } else {
      Serial1.println("GUEST_HOME");
      Serial.println("Gost: DOMA");
    }
    beep(400);
  } else {
    wrongCount++;
    Serial.println("Pogresna sifra");
    for (uint8_t i = 0; i < 3; i++) {
      beep(80);
      delay(80);
    }
    if (wrongCount >= 3) {
      Serial1.println("BADCODE");
      wrongCount = 0;
      if (away) {
        entryDelay = false;
        exitDelay = false;
        alarmActive = true;
        codeAlarm = true;
        alarmStart = millis();
        Serial.println(">>> 3 pogresni sifri, alarmot e vklucen");
      }
    }
  }
  entered = "";
}

void checkClimate(float t, float h) {
  if (isnan(t)) return;

  if (millis() - lastClimateSend > CLIMATE_SEND_MS) {
    lastClimateSend = millis();
    Serial1.print("CLIMATE:");
    Serial1.print(t, 1);
    Serial1.print(",");
    Serial1.println(h, 0);
  }

  if (t > HOT_LIMIT) {
    heatAlarm = true;
    if (!hotSentOnce || millis() - lastHotAlert > HOT_ALERT_MS) {
      Serial1.print("HOT:");
      Serial1.println(t, 1);
      Serial.println(">>> Visoka temperatura, prateno do NodeMCU");
      lastHotAlert = millis();
      hotSentOnce = true;
    }
  } else if (t < HOT_LIMIT - 2) {
    heatAlarm = false;
  }
}

void checkGas(int gas) {
  if (millis() < GAS_WARMUP_MS) return;
  if (gasBase < 0) gasBase = gas;
  if (!gasAlarm && gas < gasBase + GAS_RISE / 2) {
    gasBase = gasBase * 0.95 + gas * 0.05;
  }
  int limit = gasBase + GAS_RISE;

  if (gas > limit) {
    gasAlarm = true;
    if (!gasSentOnce || millis() - lastGasAlert > GAS_ALERT_MS) {
      Serial1.print("GAS:");
      Serial1.println(gas);
      Serial.println(">>> Gas detektiran, prateno do NodeMCU");
      lastGasAlert = millis();
      gasSentOnce = true;
    }
  } else if (gas < limit - 20) {
    gasAlarm = false;
  }

  if (millis() - lastGasSend > GAS_SEND_MS) {
    lastGasSend = millis();
    Serial1.print("GASLVL:");
    Serial1.print(gas);
    Serial1.println(gasAlarm ? ",1" : ",0");
  }
}

void updateLeds() {
  static uint8_t lastState = 255;
  static bool blinkOn = false;
  static unsigned long lastBlink = 0;
  static unsigned long lastRefresh = 0;

  uint8_t state;
  if (alarmActive || heatAlarm || gasAlarm) state = 2;
  else if (millis() < ringUntil) state = 4;
  else if (entryDelay) state = 5;
  else if (exitDelay) state = 3;
  else state = away ? 1 : 0;

  if (state >= 2) {
    unsigned long period = (state == 2) ? 200 : (state == 4 ? 250 : 400);
    if (state != lastState || millis() - lastBlink > period) {
      lastBlink = millis();
      blinkOn = !blinkOn;
      if (state == 2) {
        if (blinkOn) showColor(255, 0, 0);
        else showColor(255, 255, 255);
      } else if (!blinkOn) {
        showColor(0, 0, 0);
      } else if (state == 4) {
        showColor(0, 0, 255);
      } else if (state == 5) {
        showColor(255, 160, 0);
      } else {
        showColor(160, 0, 255);
      }
    }
    lastState = state;
    return;
  }

  if (state == lastState && millis() - lastRefresh < 2000) return;
  lastState = state;
  lastRefresh = millis();
  if (away) showColor(255, 0, 0);
  else showColor(0, 255, 0);
}
void setup() {
  Serial.begin(9600);
  Serial1.begin(9600);
  Serial1.setTimeout(50);
  dht.begin();
  strip.begin();
  strip.setBrightness(120);
  strip.clear();
  strip.show();
  pinMode(PIR_PIN, INPUT);
  pinMode(BUZZER_PIN, OUTPUT);
  for (uint8_t i = 0; i < 3; i++) {
    beep(150);
    delay(150);
  }
  Serial.println("Mega e spremna");
}

void loop() {
  readNodeMcu();
  handleKeypad();

  if (exitDelay && millis() - armedAt > EXIT_DELAY_MS) {
    exitDelay = false;
  }
  bool armed = away && !exitDelay;

  bool pir = digitalRead(PIR_PIN) == HIGH;

  if (pir && armed && !alarmActive && !entryDelay) {
    entryDelay = true;
    entryStart = millis();
    Serial.println("Dvizenje, imas 15 sekundi za sifra");
  }
  if (entryDelay && millis() - entryStart > ENTRY_DELAY_MS) {
    entryDelay = false;
    if (away) {
      alarmActive = true;
      alarmStart = millis();
      Serial1.println("MOTION");
      Serial.println(">>> Prateno do NodeMCU: MOTION");
    }
  }
  if (alarmActive && millis() - alarmStart > ALARM_MS) {
    alarmActive = false;
    codeAlarm = false;
  }

  bool silenced = millis() < silenceUntil;
  bool hazard = (heatAlarm || gasAlarm) && !silenced;
  bool entryBeep = entryDelay && (millis() - entryStart) % 1000 < 80;
  digitalWrite(BUZZER_PIN, ((alarmActive && (pir || codeAlarm)) || hazard || entryBeep) ? HIGH : LOW);

  updateLeds();

  if (millis() - lastPrint > 2000) {
    lastPrint = millis();
    float t = dht.readTemperature();
    float h = dht.readHumidity();
    int gas = analogRead(MQ2_PIN);
    checkClimate(t, h);
    checkGas(gas);
    Serial.print("Temp: ");
    Serial.print(t, 1);
    Serial.print(" C   Vlaz: ");
    Serial.print(h, 0);
    Serial.print(" %   PIR: ");
    Serial.print(pir ? 1 : 0);
    Serial.print("   Gas: ");
    Serial.print(gas);
    if (gasBase >= 0) {
      Serial.print(" (prag ");
      Serial.print((int)(gasBase + GAS_RISE));
      Serial.print(")");
    }
    Serial.print("   Rezim: ");
    Serial.println(away ? (exitDelay ? "OTSUTEN (izleguvanje)" : (entryDelay ? "OTSUTEN (vlez)" : "OTSUTEN")) : "DOMA");
  }
}
