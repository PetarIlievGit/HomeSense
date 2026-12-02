#include <DHT.h>
#include <Adafruit_NeoPixel.h>
#include <Keypad.h>
#include "secrets.h"

const uint8_t DHT_PIN = 7;
const uint8_t PIR_PIN = 4;
const uint8_t BUZZER_PIN = 5;
const uint8_t LED_PIN = 6;
const uint8_t LED_COUNT = 10;
const unsigned long COOLDOWN_MS = 30000;
const unsigned long ALARM_MS = 30000;
const unsigned long EXIT_DELAY_MS = 15000;
const unsigned long SYNC_IGNORE_MS = 15000;
const unsigned long CLIMATE_SEND_MS = 30000;
const unsigned long HOT_ALERT_MS = 60000;
const unsigned long RING_SHOW_MS = 15000;
const float HOT_LIMIT = 35.0;
const char* PIN_CODE = ALARM_PIN;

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
bool lastPir = false;
bool sentOnce = false;
bool alarmActive = false;
bool exitDelay = false;
bool heatAlarm = false;
bool hotSentOnce = false;
bool localChanged = false;
unsigned long lastSent = 0;
unsigned long lastPrint = 0;
unsigned long alarmStart = 0;
unsigned long armedAt = 0;
unsigned long lastLocalChange = 0;
unsigned long lastClimateSend = 0;
unsigned long lastHotAlert = 0;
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
  if (!away) alarmActive = false;
  exitDelay = away && fromKeypad;
  if (exitDelay) armedAt = millis();
}

void readNodeMcu() {
  if (!Serial1.available()) return;
  String line = Serial1.readStringUntil('\n');
  line.trim();
  if (line == "RING") {
    ringUntil = millis() + RING_SHOW_MS;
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
      Serial.println("Gostin: OTSUTEN, sifrata e izbrisana");
    } else {
      Serial1.println("GUEST_HOME");
      Serial.println("Gostin: DOMA");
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

void updateLeds() {
  static uint8_t lastState = 255;
  static bool blinkOn = false;
  static unsigned long lastBlink = 0;
  static unsigned long lastRefresh = 0;

  uint8_t state;
  if (alarmActive || heatAlarm) state = 2;
  else if (millis() < ringUntil) state = 4;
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
  digitalWrite(BUZZER_PIN, ((pir && armed) || heatAlarm) ? HIGH : LOW);

  if (pir && armed && !alarmActive) {
    alarmActive = true;
    alarmStart = millis();
  }
  if (alarmActive && millis() - alarmStart > ALARM_MS) {
    alarmActive = false;
  }

  bool cooldownOver = !sentOnce || millis() - lastSent > COOLDOWN_MS;
  if (pir && !lastPir && cooldownOver && !exitDelay) {
    Serial1.println("MOTION");
    Serial.println(">>> Prateno do NodeMCU: MOTION");
    lastSent = millis();
    sentOnce = true;
  }
  lastPir = pir;

  updateLeds();

  if (millis() - lastPrint > 2000) {
    lastPrint = millis();
    float t = dht.readTemperature();
    float h = dht.readHumidity();
    checkClimate(t, h);
    Serial.print("Temp: ");
    Serial.print(t, 1);
    Serial.print(" C   Vlaz: ");
    Serial.print(h, 0);
    Serial.print(" %   PIR: ");
    Serial.print(pir ? 1 : 0);
    Serial.print("   Rezim: ");
    Serial.println(away ? (exitDelay ? "OTSUTEN (izleguvanje)" : "OTSUTEN") : "DOMA");
  }
}
