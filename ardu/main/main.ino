// Aleksa: 1× OLED (I2C 21/22) + Max98357 (I2S 32/33/25). См. WIRING.md
// Глаза: FluxGarage RoboEyes (Dennis Hoelscher, GPLv3) — FluxGarage_RoboEyes.h рядом.
#include <Wire.h>
#include <Adafruit_GFX.h>
#include <Adafruit_SSD1306.h>
#include <WiFi.h>
#include <WebServer.h>
#include <ESPmDNS.h>
#include "driver/i2s.h"
#include <math.h>

#define OLED_WIDTH  128
#define OLED_HEIGHT 64
#define OLED_I2C_SDA 21
#define OLED_I2C_SCL 22

Adafruit_SSD1306 display(OLED_WIDTH, OLED_HEIGHT, &Wire, -1);

#include "FluxGarage_RoboEyes.h"
RoboEyes<Adafruit_SSD1306> roboEyes(display);

// Max98357 I2S (стрим PCM с ПК по TCP :8081)
#define I2S_BCLK    32
#define I2S_LRC     33
#define I2S_DOUT    25
#define AUDIO_TCP_PORT 8081
#define AUDIO_RATE 24000
#define AUDIO_RING_SIZE 12288   // ~0.5 с @ 24 kHz (DRAM)
#define I2S_CHUNK 256

#define WIFI_SSID "HOME2"
#define WIFI_PASSWORD "89052266203"

WebServer server(80);

char currentEmotion = 'n';
bool mdnsStarted = false;
bool httpServerStarted = false;

int16_t audioRing[AUDIO_RING_SIZE];
volatile uint32_t audioWriteIdx = 0;
volatile uint32_t audioReadIdx = 0;
volatile bool audioStreamActive = false;
portMUX_TYPE audioMux = portMUX_INITIALIZER_UNLOCKED;
WiFiServer audioServer(AUDIO_TCP_PORT);

void setEmotion(char emo);
void applyEmotion(char emo);
void startMdnsIfNeeded();
void setupHttpServer();
void startAudioTasks();
void playStartupBeep();

// ---------------- AUDIO ----------------

static inline uint32_t ringUsed() {
  uint32_t w = audioWriteIdx, r = audioReadIdx;
  return (w >= r) ? (w - r) : (AUDIO_RING_SIZE - r + w);
}

static void ringPushBlocking(int16_t s) {
  for (;;) {
    portENTER_CRITICAL(&audioMux);
    uint32_t next = (audioWriteIdx + 1) % AUDIO_RING_SIZE;
    if (next != audioReadIdx) {
      audioRing[audioWriteIdx] = s;
      audioWriteIdx = next;
      portEXIT_CRITICAL(&audioMux);
      return;
    }
    portEXIT_CRITICAL(&audioMux);
    vTaskDelay(1);
  }
}

static inline bool ringPop(int16_t &s) {
  portENTER_CRITICAL(&audioMux);
  if (audioReadIdx == audioWriteIdx) {
    portEXIT_CRITICAL(&audioMux);
    return false;
  }
  s = audioRing[audioReadIdx];
  audioReadIdx = (audioReadIdx + 1) % AUDIO_RING_SIZE;
  portEXIT_CRITICAL(&audioMux);
  return true;
}

void setupI2S(uint32_t rate) {
  i2s_driver_uninstall(I2S_NUM_0);
  i2s_config_t cfg = {
    .mode = (i2s_mode_t)(I2S_MODE_MASTER | I2S_MODE_TX),
    .sample_rate = rate,
    .bits_per_sample = I2S_BITS_PER_SAMPLE_16BIT,
    .channel_format = I2S_CHANNEL_FMT_RIGHT_LEFT,
    .communication_format = I2S_COMM_FORMAT_STAND_I2S,
    .intr_alloc_flags = 0,
    .dma_buf_count = 8,
    .dma_buf_len = 256,
    .use_apll = true,
    .tx_desc_auto_clear = true,
    .fixed_mclk = 0
  };
  i2s_pin_config_t pins = {
    .bck_io_num = I2S_BCLK,
    .ws_io_num = I2S_LRC,
    .data_out_num = I2S_DOUT,
    .data_in_num = I2S_PIN_NO_CHANGE
  };
  i2s_driver_install(I2S_NUM_0, &cfg, 0, 0);
  i2s_set_pin(I2S_NUM_0, &pins);
  i2s_set_clk(I2S_NUM_0, rate, I2S_BITS_PER_SAMPLE_16BIT, I2S_CHANNEL_STEREO);
  i2s_zero_dma_buffer(I2S_NUM_0);
  i2s_set_sample_rates(I2S_NUM_0, rate);
}

void i2sPlayTask(void *arg) {
  int16_t mono[I2S_CHUNK];
  int16_t stereo[I2S_CHUNK * 2];
  size_t written = 0;
  while (true) {
    size_t filled = 0;
    while (filled < I2S_CHUNK) {
      int16_t s;
      if (ringPop(s)) {
        mono[filled++] = s;
      } else if (audioStreamActive) {
        vTaskDelay(1);
      } else {
        mono[filled++] = 0;
      }
    }
    for (size_t i = 0; i < I2S_CHUNK; i++) {
      stereo[i * 2] = mono[i];
      stereo[i * 2 + 1] = mono[i];
    }
    i2s_write(I2S_NUM_0, stereo, sizeof(stereo), &written, portMAX_DELAY);
  }
}

void audioTcpTask(void *arg) {
  audioServer.begin();
  Serial.print("Audio TCP :");
  Serial.println(AUDIO_TCP_PORT);
  for (;;) {
    WiFiClient c = audioServer.accept();
    if (!c) {
      vTaskDelay(10 / portTICK_PERIOD_MS);
      continue;
    }
    c.setNoDelay(true);
    uint8_t hdr[4];
    if (c.readBytes(hdr, 4) != 4) {
      c.stop();
      continue;
    }
    uint32_t rate = (uint32_t)hdr[0] | ((uint32_t)hdr[1] << 8) |
                    ((uint32_t)hdr[2] << 16) | ((uint32_t)hdr[3] << 24);
    if (rate != AUDIO_RATE) {
      Serial.print("Audio rate ");
      Serial.print(rate);
      Serial.println(" ignored, use 24000");
    }
    portENTER_CRITICAL(&audioMux);
    audioWriteIdx = audioReadIdx = 0;
    portEXIT_CRITICAL(&audioMux);
    audioStreamActive = true;

    uint8_t buf[512];
    while (c.connected() || c.available() > 0) {
      int avail = c.available();
      if (avail < 2) {
        vTaskDelay(1);
        continue;
      }
      if (avail > (int)sizeof(buf)) avail = sizeof(buf);
      avail &= ~1;
      int got = c.readBytes(buf, avail);
      for (int i = 0; i + 1 < got; i += 2) {
        int16_t s = (int16_t)((uint16_t)buf[i] | ((uint16_t)buf[i + 1] << 8));
        ringPushBlocking(s);
      }
    }
    c.stop();

    unsigned long drainStart = millis();
    while (millis() - drainStart < 15000) {
      uint32_t used;
      portENTER_CRITICAL(&audioMux);
      used = ringUsed();
      portEXIT_CRITICAL(&audioMux);
      if (used <= (uint32_t)(I2S_CHUNK * 4)) break;
      vTaskDelay(10);
    }
    audioStreamActive = false;
  }
}

void playStartupBeep() {
  const uint32_t rate = AUDIO_RATE;
  const int freq = 880;
  const int ms = 140;
  setupI2S(rate);
  int total = (rate * ms) / 1000;
  int16_t stereo[512];
  size_t written = 0;
  for (int n = 0; n < total; ) {
    int nChunk = 256;
    if (n + nChunk > total) nChunk = total - n;
    for (int i = 0; i < nChunk; i++) {
      float t = (float)(n + i) / (float)rate;
      float a = sinf(2.0f * 3.14159265f * (float)freq * t);
      int16_t s = (int16_t)(a * 14000.0f);
      stereo[i * 2] = s;
      stereo[i * 2 + 1] = s;
    }
    i2s_write(I2S_NUM_0, stereo, (size_t)nChunk * 4, &written, portMAX_DELAY);
    n += nChunk;
  }
}

void startAudioTasks() {
  setupI2S(AUDIO_RATE);
  xTaskCreatePinnedToCore(i2sPlayTask, "i2sPlay", 4096, NULL, 2, NULL, 1);
  xTaskCreatePinnedToCore(audioTcpTask, "audioTcp", 4096, NULL, 1, NULL, 0);
}

// ---------------- WIFI / HTTP ----------------

void ensureWifi() {
  if (WiFi.status() == WL_CONNECTED) return;
  if (strlen(WIFI_SSID) == 0) {
    Serial.println("WiFi credentials are empty");
    return;
  }
  Serial.println("WiFi connecting, SSID: " + String(WIFI_SSID));
  WiFi.persistent(false);
  WiFi.mode(WIFI_STA);
  WiFi.setSleep(false);
  WiFi.setAutoReconnect(true);
  WiFi.begin(WIFI_SSID, WIFI_PASSWORD);
  Serial.print("WiFi connecting");
  unsigned long start = millis();
  while (WiFi.status() != WL_CONNECTED && millis() - start < 12000) {
    delay(250);
    Serial.print(".");
  }
  Serial.println();
  if (WiFi.status() == WL_CONNECTED) {
    Serial.print("WiFi OK: ");
    Serial.println(WiFi.localIP());
  } else {
    Serial.println("WiFi failed");
  }
}

void keepWifiAlive() {
  static unsigned long lastCheck = 0;
  static wl_status_t lastStatus = WL_IDLE_STATUS;
  if (millis() - lastCheck < 5000) return;
  lastCheck = millis();
  wl_status_t status = WiFi.status();
  if (status != lastStatus) {
    Serial.print("WiFi status: ");
    Serial.println((int)status);
    lastStatus = status;
  }
  if (status != WL_CONNECTED) {
    Serial.println("WiFi reconnecting...");
    WiFi.disconnect();
    WiFi.begin(WIFI_SSID, WIFI_PASSWORD);
  } else {
    startMdnsIfNeeded();
    if (!httpServerStarted) setupHttpServer();
  }
}

String requestBody() {
  if (server.hasArg("plain")) return server.arg("plain");
  if (server.hasArg("value")) return server.arg("value");
  return "";
}

void sendOk(String body) {
  server.sendHeader("Access-Control-Allow-Origin", "*");
  server.send(200, "text/plain", body);
}

void handleRoot() {
  String body = "aleksa-eyes OK\n";
  body += "IP: " + WiFi.localIP().toString() + "\n";
  body += "Audio TCP: " + String(AUDIO_TCP_PORT) + " (PCM int16 LE, 4-byte rate prefix)\n";
  body += "POST /emotion — n h s a u y t z l i\n";
  server.send(200, "text/plain", body);
}

void handleStatus() {
  String json = "{";
  json += "\"wifi\":" + String(WiFi.status() == WL_CONNECTED ? "true" : "false") + ",";
  json += "\"ip\":\"" + WiFi.localIP().toString() + "\",";
  json += "\"emotion\":\"" + String(currentEmotion) + "\",";
  json += "\"audio_port\":" + String(AUDIO_TCP_PORT);
  json += "}";
  server.send(200, "application/json", json);
}

void handleEmotion() {
  String cmd = requestBody();
  cmd.trim();
  if (cmd.length() == 1) {
    char c = cmd[0];
    if (strchr("nhsauytzli", c)) setEmotion(c);
  }
  sendOk("emotion:" + cmd);
}

void handleWifi() {
  sendOk("wifi");
  ensureWifi();
}

void startMdnsIfNeeded() {
  if (mdnsStarted || WiFi.status() != WL_CONNECTED) return;
  if (MDNS.begin("voice-robot")) {
    MDNS.addService("http", "tcp", 80);
    mdnsStarted = true;
    Serial.println("mDNS OK: http://voice-robot.local");
  } else {
    Serial.println("mDNS failed");
  }
}

void showHttpStatus() {
  if (WiFi.status() == WL_CONNECTED) {
    Serial.println("HTTP OK http://" + WiFi.localIP().toString() + " / voice-robot.local");
  } else {
    Serial.println("HTTP server started, WiFi not connected yet");
  }
}

void setupHttpServer() {
  startMdnsIfNeeded();
  server.on("/", HTTP_GET, handleRoot);
  server.on("/status", HTTP_GET, handleStatus);
  server.on("/emotion", HTTP_POST, handleEmotion);
  server.on("/wifi", HTTP_POST, handleWifi);
  server.begin();
  httpServerStarted = true;
  Serial.println("HTTP server OK");
  showHttpStatus();
}

// ---------------- EMOTIONS (RoboEyes) ----------------

void setEmotion(char emo) {
  currentEmotion = emo;
  applyEmotion(emo);
}

// Каждый вызов начинает с «чистого листа» — иначе настройки протекают между эмоциями.
void applyEmotion(char emo) {
  roboEyes.setMood(DEFAULT);
  roboEyes.setHFlicker(OFF);
  roboEyes.setVFlicker(OFF);
  roboEyes.setSweat(OFF);
  roboEyes.setAutoblinker(ON, 3, 2);
  roboEyes.setIdleMode(ON, 2, 2);
  roboEyes.setCuriosity(ON);
  roboEyes.setWidth(36, 36);
  roboEyes.setHeight(36, 36);
  roboEyes.setBorderradius(8, 8);
  roboEyes.setPosition(DEFAULT);
  roboEyes.open();

  switch (emo) {
    case 'h':  // happy
      roboEyes.setMood(HAPPY);
      roboEyes.setAutoblinker(ON, 2, 2);
      break;
    case 's':  // sad / tired
      roboEyes.setMood(TIRED);
      roboEyes.setIdleMode(ON, 3, 3);
      break;
    case 'a':  // angry
      roboEyes.setMood(ANGRY);
      roboEyes.setSweat(ON);
      break;
    case 'u':  // surprised
      roboEyes.setIdleMode(OFF);
      roboEyes.setAutoblinker(OFF);
      roboEyes.setWidth(44, 44);
      roboEyes.setHeight(52, 52);
      roboEyes.setBorderradius(14, 14);
      break;
    case 'y':  // sly / wink
      roboEyes.setMood(HAPPY);
      roboEyes.setAutoblinker(OFF);
      roboEyes.close(false, true);
      break;
    case 't':  // thinking
      roboEyes.setMood(TIRED);
      roboEyes.setIdleMode(OFF);
      roboEyes.setPosition(NW);
      break;
    case 'z':  // sleeping
      roboEyes.setIdleMode(OFF);
      roboEyes.setAutoblinker(OFF);
      roboEyes.close();
      break;
    case 'l':  // laugh
      roboEyes.setMood(HAPPY);
      roboEyes.anim_laugh();
      break;
    case 'i':  // listening
      roboEyes.setIdleMode(ON, 1, 1);
      roboEyes.setCuriosity(ON);
      break;
    case 'n':
    default:
      break;
  }
}

// ---------------- SETUP / LOOP ----------------

void setup() {
  Serial.begin(115200);
  randomSeed(esp_random());

  Wire.begin(OLED_I2C_SDA, OLED_I2C_SCL);
  Wire.setClock(1000000);
  if (!display.begin(SSD1306_SWITCHCAPVCC, 0x3C)) {
    Serial.println("OLED не найден!");
    while (1);
  }
  display.clearDisplay();
  display.display();

  roboEyes.begin(OLED_WIDTH, OLED_HEIGHT, 100);
  roboEyes.setSpacebetween(10);
  applyEmotion('n');

  Serial.println("READY (RoboEyes + audio stream + Serial emotions)");
  playStartupBeep();
  ensureWifi();
  setupHttpServer();
  startAudioTasks();
  Serial.println("OK");
}

void loop() {
  server.handleClient();
  keepWifiAlive();

  if (Serial.available()) {
    String cmd = Serial.readStringUntil('\n');
    cmd.trim();
    if (cmd.length() == 1) {
      char c = cmd[0];
      if (strchr("nhsauytzli", c)) setEmotion(c);
    } else if (cmd == "WIFI") {
      ensureWifi();
    }
  }

  roboEyes.update();
}
