#include <ESP8266WiFi.h>
#include <ESP8266HTTPClient.h>
#include <SoftwareSerial.h>
#include "secrets.h"

const String TOPIC = NTFY_TOPIC;
const String NTFY_JSON_URL = "http://ntfy.sh/";
const char* COMMAND_URL = "http://ntfy.sh/" NTFY_TOPIC "-komandi";
const char* COMMAND_PHONE_URL = "https://ntfy.sh/" NTFY_TOPIC "-komandi";
const char* COMMAND_PATH = "/" NTFY_TOPIC "-komandi/json?since=";
const char* MODE_URL = "http://ntfy.sh/" NTFY_TOPIC "-rezim";
const char* DOORBELL_URL = "http://ntfy.sh/" NTFY_TOPIC "-zvonce";
const unsigned long SYNC_MS = 10000;
const unsigned long RECONNECT_MS = 3000;
const unsigned long GUEST_VALID_MS = 3600000;

SoftwareSerial mega(D7, D6);
WiFiClient cmdClient;

bool cmdOpen = false;
String lastCmdId = "";
unsigned long lastConnectTry = 0;
unsigned long lastSync = 0;
bool away = false;
float lastTemp = NAN;
float lastHum = NAN;
int lastGas = -1;
bool gasDanger = false;
String guestPin = "";
unsigned long guestCreated = 0;
bool guestEntered = false;

String jsonEscape(const String& text) {
  String out;
  for (unsigned int i = 0; i < text.length(); i++) {
    char c = text[i];
    if (c == '"') out += "\\\"";
    else if (c == '\\') out += "\\\\";
    else if (c == '\n') out += "\\n";
    else out += c;
  }
  return out;
}

String actionJson(const char* label, const char* body) {
  return String("{\"action\":\"http\",\"label\":\"") + label + "\",\"url\":\"" +
         COMMAND_PHONE_URL + "\",\"body\":\"" + body + "\"}";
}

String defaultActions() {
  String mode = away ? actionJson("Дома", "doma") : actionJson("Отсутен", "otsuten");
  return String("[") + actionJson("Статус", "status") + "," + mode + "," +
         actionJson("Шифра за гостин", "gost") + "]";
}

String statusActions() {
  return defaultActions();
}

String modeName() {
  return away ? "Отсутен" : "Дома";
}

void sendNotification(const String& message, int priority, const String& actions) {
  String body = String("{\"topic\":\"") + TOPIC + "\",\"title\":\"HomeSense\",\"message\":\"" +
                jsonEscape(message) + "\",\"priority\":" + String(priority) +
                ",\"actions\":" + actions + "}";
  for (int attempt = 1; attempt <= 3; attempt++) {
    WiFiClient client;
    HTTPClient http;
    http.setTimeout(8000);
    http.begin(client, NTFY_JSON_URL);
    http.addHeader("Content-Type", "application/json");
    int code = http.POST(body);
    http.end();
    Serial.print("Prateno na telefon, odgovor: ");
    Serial.println(code);
    if (code == 200) return;
    delay(500);
  }
}

void sendNotification(const String& message, int priority) {
  sendNotification(message, priority, defaultActions());
}

void publishTo(const char* url, const String& body) {
  WiFiClient client;
  HTTPClient http;
  http.setTimeout(8000);
  http.begin(client, url);
  int code = http.POST(body);
  http.end();
  Serial.print("Objaveno, odgovor: ");
  Serial.println(code);
}

String extract(const String& line, const char* key) {
  String pattern = String("\"") + key + "\":\"";
  int start = line.indexOf(pattern);
  if (start < 0) return "";
  start += pattern.length();
  int end = line.indexOf('"', start);
  if (end < 0) return "";
  return line.substring(start, end);
}

bool allDigits(const String& text) {
  for (unsigned int i = 0; i < text.length(); i++) {
    if (!isDigit(text[i])) return false;
  }
  return text.length() > 0;
}

String doorbellStatus() {
  String result = "исклучено";
  WiFiClient client;
  HTTPClient http;
  http.setTimeout(6000);
  http.begin(client, String(DOORBELL_URL) + "/json?poll=1&since=150s");
  if (http.GET() == 200) {
    String body = http.getString();
    int pos = 0;
    while (pos < (int)body.length()) {
      int nl = body.indexOf('\n', pos);
      if (nl < 0) nl = body.length();
      String line = body.substring(pos, nl);
      pos = nl + 1;
      if (extract(line, "event") != "message") continue;
      result = String("вклучено, сигнал ") + extract(line, "message") + " dBm";
    }
  }
  http.end();
  return result;
}

void sendStatus() {
  String message = "Состојба на домот\n";
  if (isnan(lastTemp)) {
    message += "Температура: уште не е измерена\n";
  } else {
    message += String("Температура: ") + String(lastTemp, 1) + " °C\n";
    message += String("Влажност: ") + String(lastHum, 0) + " %\n";
  }
  message += String("Режим: ") + modeName() + "\n";
  if (lastGas < 0) {
    message += "Гас: уште не е измерен\n";
  } else {
    message += String("Гас: ") + lastGas + (gasDanger ? " (опасно!)" : " (нормално)") + "\n";
  }
  message += String("Ѕвонче: ") + doorbellStatus();
  if (guestPin.length() > 0) {
    message += String("\nШифра за гостин: ") + guestPin;
    if (!guestEntered) {
      unsigned long left = (GUEST_VALID_MS - (millis() - guestCreated)) / 60000 + 1;
      message += String(" (важи уште ") + left + " мин)";
    }
  }
  sendNotification(message, 3, statusActions());
}

void sendGuestSync() {
  mega.println(String("GUEST:") + (guestPin.length() > 0 ? guestPin : String("-")));
}

void applyCommand(String command, bool announce) {
  command.trim();
  command.toLowerCase();

  if (command == "ring") {
    if (announce) mega.println("RING");
    return;
  }
  if (command == "status") {
    if (announce) sendStatus();
    return;
  }
  if (command.startsWith("gost")) {
    if (!announce) return;
    String arg = command.substring(4);
    arg.trim();
    if (arg == "off") {
      guestPin = "";
      sendGuestSync();
      sendNotification("Шифрата за гостин е избришана.", 3);
      return;
    }
    if (arg.length() >= 4 && arg.length() <= 8 && allDigits(arg)) {
      guestPin = arg;
    } else {
      guestPin = String(1000 + ESP.random() % 9000);
    }
    guestCreated = millis();
    guestEntered = false;
    sendGuestSync();
    sendNotification(String("Шифра за гостин: ") + guestPin +
                     "\nВлез: " + guestPin + " + D" +
                     "\nИзлез: " + guestPin + " + A", 3);
    return;
  }

  bool newAway;
  if (command == "otsuten") {
    newAway = true;
  } else if (command == "doma") {
    newAway = false;
  } else {
    return;
  }
  if (newAway == away) return;
  away = newAway;
  mega.println(away ? "AWAY" : "HOME");
  publishTo(MODE_URL, away ? "otsuten" : "doma");
  Serial.print("Rezim: ");
  Serial.println(away ? "OTSUTEN" : "DOMA");
  if (announce) {
    sendNotification(away ? "Режим: Отсутен\nСекое движење ќе ти биде пријавено."
                          : "Режим: Дома\nДвижењето не се пријавува.", 3);
  }
}

void loadLastMode() {
  WiFiClient client;
  HTTPClient http;
  http.setTimeout(8000);
  http.begin(client, String(MODE_URL) + "/json?poll=1&since=latest");
  String command = "";
  if (http.GET() == 200) {
    String body = http.getString();
    int pos = 0;
    while (pos < (int)body.length()) {
      int nl = body.indexOf('\n', pos);
      if (nl < 0) nl = body.length();
      String line = body.substring(pos, nl);
      pos = nl + 1;
      if (extract(line, "event") != "message") continue;
      command = extract(line, "message");
    }
  }
  http.end();
  if (command.length() > 0) applyCommand(command, false);
}

void openCommandStream() {
  cmdClient.stop();
  if (!cmdClient.connect("ntfy.sh", 80)) {
    cmdOpen = false;
    Serial.println("Vrskata za komandi ne uspea, probuvam pak");
    return;
  }
  String since = lastCmdId.length() > 0 ? lastCmdId : String("10s");
  cmdClient.print(String("GET ") + COMMAND_PATH + since +
                  " HTTP/1.1\r\nHost: ntfy.sh\r\nConnection: keep-alive\r\n\r\n");
  cmdClient.setTimeout(200);
  cmdOpen = true;
  Serial.println("Cekam komandi od telefon");
}

void readCommands() {
  while (cmdClient.available()) {
    String line = cmdClient.readStringUntil('\n');
    if (extract(line, "event") != "message") continue;
    String id = extract(line, "id");
    if (id.length() == 0 || id == lastCmdId) continue;
    lastCmdId = id;
    String command = extract(line, "message");
    Serial.print("Komanda: ");
    Serial.println(command);
    applyCommand(command, true);
  }
}

void handleMegaLine(const String& line) {
  if (line == "MOTION") {
    if (away) {
      sendNotification("Движење во домот!\nНикој не внесе шифра за 15 секунди.", 4);
    } else {
      Serial.println("Dvizenje, no si doma, ne prakam");
    }
  } else if (line == "SET_AWAY") {
    applyCommand("otsuten", true);
    publishTo(COMMAND_URL, "otsuten");
  } else if (line == "SET_HOME") {
    applyCommand("doma", true);
    publishTo(COMMAND_URL, "doma");
  } else if (line == "GUEST_HOME") {
    guestEntered = true;
    applyCommand("doma", false);
    publishTo(COMMAND_URL, "doma");
    sendNotification("Гостинот влезе\nАлармот е исклучен.", 4);
  } else if (line == "GUEST_AWAY") {
    applyCommand("otsuten", false);
    publishTo(COMMAND_URL, "otsuten");
    guestPin = "";
    sendNotification("Гостинот излезе\nАлармот е вклучен.\nШифрата за гостин е избришана.", 3);
  } else if (line == "BADCODE") {
    if (away) {
      sendNotification("Погрешна шифра 3 пати на тастатурата!\nАлармот е вклучен.", 5);
    } else {
      sendNotification("Погрешна шифра 3 пати на тастатурата!", 4);
    }
  } else if (line == "SILENCE") {
    sendNotification("Зујалката е стишена на 5 минути.\nЛентата трепка додека трае опасноста.", 3);
  } else if (line.startsWith("CLIMATE:")) {
    int comma = line.indexOf(',');
    if (comma > 0) {
      lastTemp = line.substring(8, comma).toFloat();
      lastHum = line.substring(comma + 1).toFloat();
    }
  } else if (line.startsWith("HOT:")) {
    lastTemp = line.substring(4).toFloat();
    sendNotification(String("Висока температура: ") + String(lastTemp, 1) +
                     " °C!\nПровери го домот.", 5);
  } else if (line.startsWith("GASLVL:")) {
    lastGas = line.substring(7).toInt();
    gasDanger = line.endsWith(",1");
  } else if (line.startsWith("GAS:")) {
    lastGas = line.substring(4).toInt();
    gasDanger = true;
    sendNotification(String("Детектиран гас или чад!\nВредност: ") + lastGas + "\nПровери го домот.", 5);
  }
}

void setup() {
  Serial.begin(115200);
  mega.begin(9600);
  WiFi.mode(WIFI_STA);
  WiFi.begin(WIFI_NAME, WIFI_PASSWORD);
  Serial.print("Se povrzuvam");
  while (WiFi.status() != WL_CONNECTED) {
    delay(500);
    Serial.print(".");
  }
  Serial.println(" POVRZAN!");

  loadLastMode();
  publishTo(MODE_URL, away ? "otsuten" : "doma");
  mega.println(away ? "AWAY" : "HOME");
  sendNotification(String("Уредот е вклучен\nРежим: ") + modeName(), 3);
  openCommandStream();
  lastConnectTry = millis();
}

void loop() {
  if (mega.available()) {
    String line = mega.readStringUntil('\n');
    line.trim();
    Serial.print("Od Mega: ");
    Serial.println(line);
    handleMegaLine(line);
  }

  if ((!cmdOpen || !cmdClient.connected()) && millis() - lastConnectTry > RECONNECT_MS) {
    lastConnectTry = millis();
    openCommandStream();
  }
  if (cmdOpen) readCommands();

  if (millis() - lastSync > SYNC_MS) {
    lastSync = millis();
    mega.println(away ? "AWAY" : "HOME");
    sendGuestSync();
  }

  if (guestPin.length() > 0 && !guestEntered && millis() - guestCreated > GUEST_VALID_MS) {
    guestPin = "";
    sendGuestSync();
    sendNotification("Шифрата за гостин истече и е избришана.", 3);
  }
}
