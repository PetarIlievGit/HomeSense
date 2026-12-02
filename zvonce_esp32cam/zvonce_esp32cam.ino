#include "esp_camera.h"
#include "esp_http_server.h"
#include "img_converters.h"
#include "soc/soc.h"
#include "soc/rtc_cntl_reg.h"
#include <WiFi.h>
#include <HTTPClient.h>
#include <DFRobotDFPlayerMini.h>
#include "secrets.h"

const String NTFY_JSON_URL = "http://ntfy.sh/";
const String NTFY_URL = String("http://ntfy.sh/") + NTFY_TOPIC;
const String TOPIC = NTFY_TOPIC;
const String REPLY_PHONE_URL = String("https://ntfy.sh/") + NTFY_TOPIC + "-odgovor";
const String REPLY_PATH = String("/") + NTFY_TOPIC + "-odgovor/json?since=";
const String RING_URL = String("http://ntfy.sh/") + NTFY_TOPIC + "-komandi";
const String MODE_URL = String("http://ntfy.sh/") + NTFY_TOPIC + "-rezim/json?poll=1&since=latest";
const String DOORBELL_URL = String("http://ntfy.sh/") + NTFY_TOPIC + "-zvonce";
const uint8_t TOUCH_PIN = 13;
const uint8_t FLASH_PIN = 4;
const uint8_t DF_RX_PIN = 15;
const uint8_t DF_TX_PIN = 14;
const uint8_t VOLUME = 25;
const unsigned long COOLDOWN_MS = 5000;
const unsigned long REPLY_WINDOW_MS = 180000;
const unsigned long REPLY_POLL_MS = 3000;
const unsigned long AUTO_REPLY_MS = 15000;
const unsigned long HEARTBEAT_MS = 60000;

HardwareSerial dfSerial(2);
DFRobotDFPlayerMini player;
bool playerReady = false;

httpd_handle_t server = nullptr;
String videoUrl;
bool lastTouch = false;
bool sentOnce = false;
unsigned long lastSent = 0;
unsigned long ringTime = 0;
bool waitingReply = false;
unsigned long lastReplyPoll = 0;

WiFiClient replyClient;
bool replyOpen = false;
String lastPlayedId = "";
bool autoReplyPending = false;
unsigned long autoReplyAt = 0;
unsigned long lastHeartbeat = 0;

void blink(int times) {
  for (int i = 0; i < times; i++) {
    digitalWrite(FLASH_PIN, HIGH);
    delay(40);
    digitalWrite(FLASH_PIN, LOW);
    delay(300);
  }
}

bool startCamera() {
  camera_config_t config = {};
  config.ledc_channel = LEDC_CHANNEL_0;
  config.ledc_timer = LEDC_TIMER_0;
  config.pin_d0 = 5;
  config.pin_d1 = 18;
  config.pin_d2 = 19;
  config.pin_d3 = 21;
  config.pin_d4 = 36;
  config.pin_d5 = 39;
  config.pin_d6 = 34;
  config.pin_d7 = 35;
  config.pin_xclk = 0;
  config.pin_pclk = 22;
  config.pin_vsync = 25;
  config.pin_href = 23;
  config.pin_sccb_sda = 26;
  config.pin_sccb_scl = 27;
  config.pin_pwdn = 32;
  config.pin_reset = -1;
  config.xclk_freq_hz = 20000000;
  config.pixel_format = PIXFORMAT_RGB565;
  config.frame_size = FRAMESIZE_VGA;
  config.fb_location = CAMERA_FB_IN_PSRAM;
  config.fb_count = 1;
  config.grab_mode = CAMERA_GRAB_WHEN_EMPTY;
  return esp_camera_init(&config) == ESP_OK;
}

esp_err_t indexHandler(httpd_req_t* req) {
  const char* page =
    "<html><head><meta charset='utf-8'><meta name='viewport' content='width=device-width'>"
    "<title>HomeSense</title></head>"
    "<body style='margin:0;background:#000;color:#fff;font-family:sans-serif;text-align:center'>"
    "<h3>HomeSense - влезна врата</h3>"
    "<img src='/stream' style='width:100%;max-width:640px'>"
    "</body></html>";
  httpd_resp_set_type(req, "text/html");
  return httpd_resp_send(req, page, HTTPD_RESP_USE_STRLEN);
}

esp_err_t streamHandler(httpd_req_t* req) {
  httpd_resp_set_type(req, "multipart/x-mixed-replace;boundary=frame");
  char header[96];
  while (true) {
    camera_fb_t* fb = esp_camera_fb_get();
    if (!fb) {
      delay(50);
      continue;
    }
    uint8_t* jpg = nullptr;
    size_t jpgLen = 0;
    bool ok = frame2jpg(fb, 60, &jpg, &jpgLen);
    esp_camera_fb_return(fb);
    if (!ok) continue;
    int headerLen = snprintf(header, sizeof(header),
      "\r\n--frame\r\nContent-Type: image/jpeg\r\nContent-Length: %u\r\n\r\n",
      (unsigned int)jpgLen);
    esp_err_t res = httpd_resp_send_chunk(req, header, headerLen);
    if (res == ESP_OK) res = httpd_resp_send_chunk(req, (const char*)jpg, jpgLen);
    free(jpg);
    if (res != ESP_OK) break;
  }
  return ESP_OK;
}

void startServer() {
  httpd_config_t cfg = HTTPD_DEFAULT_CONFIG();
  if (httpd_start(&server, &cfg) != ESP_OK) {
    Serial.println("Serverot ne se vkluci");
    return;
  }
  httpd_uri_t indexUri = {};
  indexUri.uri = "/";
  indexUri.method = HTTP_GET;
  indexUri.handler = indexHandler;
  httpd_register_uri_handler(server, &indexUri);

  httpd_uri_t streamUri = {};
  streamUri.uri = "/stream";
  streamUri.method = HTTP_GET;
  streamUri.handler = streamHandler;
  httpd_register_uri_handler(server, &streamUri);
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

String urlEncode(const String& text) {
  const char* hex = "0123456789ABCDEF";
  String out;
  for (unsigned int i = 0; i < text.length(); i++) {
    uint8_t c = (uint8_t)text[i];
    if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
        c == '-' || c == '_' || c == '.' || c == '~') {
      out += (char)c;
    } else {
      out += '%';
      out += hex[c >> 4];
      out += hex[c & 15];
    }
  }
  return out;
}

void sendText(const String& message) {
  String body = String("{\"topic\":\"") + TOPIC + "\",\"title\":\"HomeSense\",\"message\":\"" +
                jsonEscape(message) + "\",\"click\":\"" + videoUrl + "\"}";
  for (int attempt = 1; attempt <= 3; attempt++) {
    WiFiClient client;
    HTTPClient http;
    http.setConnectTimeout(8000);
    http.setTimeout(10000);
    http.begin(client, NTFY_JSON_URL);
    http.addHeader("Content-Type", "application/json");
    int code = http.POST(body);
    http.end();
    Serial.print("Poraka pratena, odgovor: ");
    Serial.println(code);
    if (code == 200) return;
    delay(1000);
  }
}

void sendPhoto() {
  for (int i = 0; i < 2; i++) {
    camera_fb_t* old = esp_camera_fb_get();
    if (old) esp_camera_fb_return(old);
    delay(150);
  }

  camera_fb_t* fb = esp_camera_fb_get();
  if (!fb) {
    blink(5);
    return;
  }

  uint8_t* jpg = nullptr;
  size_t jpgLen = 0;
  bool ok = frame2jpg(fb, 60, &jpg, &jpgLen);
  esp_camera_fb_return(fb);
  if (!ok) {
    blink(6);
    return;
  }

  String actions =
    String("http, Доаѓам, ") + REPLY_PHONE_URL + ", body=1, clear=true; " +
    "http, Пакет, " + REPLY_PHONE_URL + ", body=2, clear=true; " +
    "http, Не сум дома, " + REPLY_PHONE_URL + ", body=3, clear=true";
  String message = "Некој ѕвони на вратата\nДопри за видео во живо.";

  String url = NTFY_URL + "?title=HomeSense&filename=posetitel.jpg" +
               "&message=" + urlEncode(message) +
               "&click=" + urlEncode(videoUrl) +
               "&actions=" + urlEncode(actions);

  int code = -1;
  for (int attempt = 1; attempt <= 3 && code != 200; attempt++) {
    WiFiClient client;
    HTTPClient http;
    http.setConnectTimeout(8000);
    http.setTimeout(15000);
    http.begin(client, url);
    code = http.PUT(jpg, jpgLen);
    http.end();
    Serial.print("Slika pratena, obid ");
    Serial.print(attempt);
    Serial.print(", odgovor: ");
    Serial.println(code);
    if (code != 200) delay(1000);
  }
  free(jpg);
}

void openReplyStream() {
  replyClient.stop();
  if (!replyClient.connect("ntfy.sh", 80)) {
    replyOpen = false;
    Serial.println("Vrskata za odgovori ne uspea, probuvam pak");
    return;
  }
  String since;
  if (lastPlayedId.length() > 0) since = lastPlayedId;
  else since = String((millis() - ringTime) / 1000 + 3) + "s";
  replyClient.print(String("GET ") + REPLY_PATH + since +
                    " HTTP/1.1\r\nHost: ntfy.sh\r\nConnection: keep-alive\r\n\r\n");
  replyOpen = true;
  Serial.println("Cekam odgovor od telefon");
}

void readReplies() {
  while (replyClient.available()) {
    String line = replyClient.readStringUntil('\n');
    if (extract(line, "event") != "message") continue;
    String id = extract(line, "id");
    if (id.length() == 0 || id == lastPlayedId) continue;
    lastPlayedId = id;
    autoReplyPending = false;
    int track = extract(line, "message").toInt();
    Serial.print("Odgovor od telefon: ");
    Serial.println(track);
    if (track >= 1 && track <= 3 && playerReady) {
      player.playMp3Folder(track);
    }
  }
}

void publishRing() {
  WiFiClient client;
  HTTPClient http;
  http.setConnectTimeout(5000);
  http.setTimeout(5000);
  http.begin(client, RING_URL);
  int code = http.POST("ring");
  http.end();
  Serial.print("Dzvonenjeto prateno vnatre, odgovor: ");
  Serial.println(code);
}

bool isAwayMode() {
  WiFiClient client;
  HTTPClient http;
  http.setConnectTimeout(5000);
  http.setTimeout(5000);
  http.begin(client, MODE_URL);
  bool result = false;
  if (http.GET() == 200) {
    String body = http.getString();
    result = body.indexOf("\"message\":\"otsuten\"") >= 0;
  }
  http.end();
  return result;
}

void sendHeartbeat() {
  WiFiClient client;
  HTTPClient http;
  http.setConnectTimeout(5000);
  http.setTimeout(5000);
  http.begin(client, DOORBELL_URL);
  http.POST(String(WiFi.RSSI()));
  http.end();
}

void setup() {
  WRITE_PERI_REG(RTC_CNTL_BROWN_OUT_REG, 0);
  Serial.begin(115200);
  Serial.println();
  pinMode(TOUCH_PIN, INPUT_PULLDOWN);
  pinMode(FLASH_PIN, OUTPUT);
  digitalWrite(FLASH_PIN, LOW);

  dfSerial.begin(9600, SERIAL_8N1, DF_RX_PIN, DF_TX_PIN);
  delay(1000);
  playerReady = player.begin(dfSerial);
  if (playerReady) {
    player.volume(VOLUME);
    Serial.println("MP3 modulot e spremen");
  } else {
    Serial.println("MP3 modulot ne odgovara");
  }

  if (!startCamera()) {
    Serial.println("Kamerata ne se vkluci");
    blink(5);
    return;
  }
  Serial.println("Kamerata e spremna");
  blink(1);

  WiFi.mode(WIFI_STA);
  WiFi.setSleep(false);
  WiFi.begin(WIFI_NAME, WIFI_PASSWORD);
  Serial.print("Se povrzuvam");
  while (WiFi.status() != WL_CONNECTED) {
    delay(500);
    Serial.print(".");
  }
  Serial.println(" POVRZAN!");
  blink(2);
  delay(2000);

  videoUrl = "http://" + WiFi.localIP().toString() + "/";
  startServer();
  Serial.print("Video vo zivo: ");
  Serial.println(videoUrl);

  String startMessage = String("Ѕвончето е вклучено\nЗвучник: ") +
                        (playerReady ? "во ред" : "не одговара") +
                        "\nСигнал: " + String(WiFi.RSSI()) + " dBm" +
                        "\nВидео: " + videoUrl;
  sendText(startMessage);
  sendHeartbeat();
  lastHeartbeat = millis();
  Serial.println("Cekam nekoj da dzvoni");
}

void loop() {
  bool touch = digitalRead(TOUCH_PIN) == HIGH;
  bool cooldownOver = !sentOnce || millis() - lastSent > COOLDOWN_MS;
  if (touch && !lastTouch && cooldownOver) {
    Serial.println("DZVONI!");
    blink(1);
    ringTime = millis();
    lastPlayedId = "";
    replyClient.stop();
    replyOpen = false;
    autoReplyPending = false;
    publishRing();
    bool away = isAwayMode();
    sendPhoto();
    if (away) {
      autoReplyPending = true;
      autoReplyAt = ringTime + AUTO_REPLY_MS;
    }
    waitingReply = true;
    lastReplyPoll = 0;
    lastSent = millis();
    sentOnce = true;
  }
  lastTouch = touch;

  if (waitingReply) {
    if (millis() - ringTime > REPLY_WINDOW_MS) {
      waitingReply = false;
      replyClient.stop();
      replyOpen = false;
    } else {
      if ((!replyOpen || !replyClient.connected()) && millis() - lastReplyPoll > REPLY_POLL_MS) {
        lastReplyPoll = millis();
        openReplyStream();
      }
      if (replyOpen) readReplies();
    }
  }

  if (autoReplyPending && (long)(millis() - autoReplyAt) >= 0) {
    autoReplyPending = false;
    if (playerReady) player.playMp3Folder(3);
    sendText("Автоматски одговор\nПосетителот слушна дека не си дома.");
  }

  if (millis() - lastHeartbeat > HEARTBEAT_MS) {
    lastHeartbeat = millis();
    sendHeartbeat();
  }

  delay(20);
}