#include "esp_camera.h"
#include <WiFi.h>
#include <ESPmDNS.h>
#include "esp_http_server.h"
#include <time.h>
#include "SD_MMC.h"
#include "FS.h"

// ─── Пины камеры AI-Thinker ───────────────────────────────────────────────
#define PWDN_GPIO_NUM 32
#define RESET_GPIO_NUM -1
#define XCLK_GPIO_NUM 0
#define SIOD_GPIO_NUM 26
#define SIOC_GPIO_NUM 27
#define Y9_GPIO_NUM 35
#define Y8_GPIO_NUM 34
#define Y7_GPIO_NUM 39
#define Y6_GPIO_NUM 36
#define Y5_GPIO_NUM 21
#define Y4_GPIO_NUM 19
#define Y3_GPIO_NUM 18
#define Y2_GPIO_NUM 5
#define VSYNC_GPIO_NUM 25
#define HREF_GPIO_NUM 23
#define PCLK_GPIO_NUM 22

// ─── Настройки ────────────────────────────────────────────────────────────
#define PIR_PIN 13
#define JPEG_QUALITY 4
#define PHOTO_COOLDOWN 5000
#define AP_SSID "birdcam"
#define AP_PASSWORD "cam12345"

// ─── Глобальные переменные ────────────────────────────────────────────────
static httpd_handle_t server = NULL;
static uint32_t last_photo_ms = 0;
static uint32_t photo_count = 0;


// ─── Камера ───────────────────────────────────────────────────────────────
void init_camera() {
  camera_config_t config;
  config.ledc_channel = LEDC_CHANNEL_0;
  config.ledc_timer = LEDC_TIMER_0;
  config.pin_d0 = Y2_GPIO_NUM;
  config.pin_d1 = Y3_GPIO_NUM;
  config.pin_d2 = Y4_GPIO_NUM;
  config.pin_d3 = Y5_GPIO_NUM;
  config.pin_d4 = Y6_GPIO_NUM;
  config.pin_d5 = Y7_GPIO_NUM;
  config.pin_d6 = Y8_GPIO_NUM;
  config.pin_d7 = Y9_GPIO_NUM;
  config.pin_xclk = XCLK_GPIO_NUM;
  config.pin_pclk = PCLK_GPIO_NUM;
  config.pin_vsync = VSYNC_GPIO_NUM;
  config.pin_href = HREF_GPIO_NUM;
  config.pin_sscb_sda = SIOD_GPIO_NUM;
  config.pin_sscb_scl = SIOC_GPIO_NUM;
  config.pin_pwdn = PWDN_GPIO_NUM;
  config.pin_reset = RESET_GPIO_NUM;
  config.xclk_freq_hz = 20000000;
  config.pixel_format = PIXFORMAT_JPEG;
  config.frame_size = FRAMESIZE_UXGA;
  config.jpeg_quality = JPEG_QUALITY;
  config.fb_count = 2;

  if (esp_camera_init(&config) != ESP_OK) {
    Serial.println("Camera init FAILED — reboot");
    delay(5000);
    ESP.restart();
  }

  for (int i = 0; i < 5; i++) {
    camera_fb_t *fb = esp_camera_fb_get();
    if (fb) esp_camera_fb_return(fb);
    delay(50);
  }
  Serial.println("Camera OK");
}

// ─── SD-карта ─────────────────────────────────────────────────────────────
void init_sd() {
  pinMode(4, OUTPUT);
  digitalWrite(4, LOW);   // гасим вспышку/D0
  pinMode(4, INPUT);

  if (!SD_MMC.begin("/sdcard", true, false, 4000)) {
    Serial.println("SD FAILED — halting");
    pinMode(PIR_PIN, INPUT_DISABLE);  // отключаем пин
    delay(30000);  // ждём 60 сек
    ESP.restart();
  }
  if (SD_MMC.cardType() == CARD_NONE) {
    Serial.println("SD CARD_NONE — halting");
    pinMode(PIR_PIN, INPUT_DISABLE);  // отключаем пин
    delay(30000);  // ждём 60 сек
    ESP.restart();
  }
  Serial.printf("SD OK: %llu MB total, %llu MB free\n",
                SD_MMC.totalBytes() / (1024 * 1024),
                (SD_MMC.totalBytes() - SD_MMC.usedBytes()) / (1024 * 1024));
}


// ─── Снимок ───────────────────────────────────────────────────────────────
void take_photo() {
  camera_fb_t *fb = esp_camera_fb_get();
  if (!fb) {
    Serial.println("Photo failed!");
    return;
  }

  // Сохраняем на SD — путь от корня карты, без /sdcard
String path = "/" + String(millis()) + ".jpg";
  File f = SD_MMC.open(path, FILE_WRITE);
  if (f) {
    f.write(fb->buf, fb->len);
    f.close();
    photo_count++;
    Serial.printf("Saved: %s (%d bytes)\n", path.c_str(), fb->len);
  } else {
    Serial.printf("SD write failed: %s\n", path.c_str());
  }

  esp_camera_fb_return(fb);
}

// ─── Вспомогательная: защита имени файла от path traversal ───────────────
bool is_safe_name(const char *name) {
  for (const char *p = name; *p; p++) {
    if (*p == '/' || *p == '\\') return false;
  }
  return true;
}

// ─── HTTP-обработчики ─────────────────────────────────────────────────────

// GET /file?name=xxx.jpg
static esp_err_t file_handler(httpd_req_t *req) {
  char name[64] = { 0 };
  char query[128];
  if (httpd_req_get_url_query_len(req) == 0 || httpd_req_get_url_query_str(req, query, sizeof(query)) != ESP_OK || httpd_query_key_value(query, "name", name, sizeof(name)) != ESP_OK) {
    httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "missing ?name=");
    return ESP_OK;
  }
  if (!is_safe_name(name)) {
    httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "bad name");
    return ESP_OK;
  }

  String path = String("/") + name;
  File f = SD_MMC.open(path, FILE_READ);
  if (!f || f.isDirectory()) {
    httpd_resp_send_err(req, HTTPD_404_NOT_FOUND, "not found");
    return ESP_OK;
  }

  httpd_resp_set_type(req, "image/jpeg");
  String cd = String("attachment; filename=\"") + name + "\"";
  httpd_resp_set_hdr(req, "Content-Disposition", cd.c_str());

  uint8_t buf[4096];
  int bytes;
  while ((bytes = f.read(buf, sizeof(buf))) > 0) {
    httpd_resp_send_chunk(req, (const char *)buf, bytes);
  }
  f.close();
  httpd_resp_send_chunk(req, NULL, 0);
  return ESP_OK;
}

// GET /deleteall — удалить все .jpg с карты
static esp_err_t deleteall_handler(httpd_req_t *req) {
  File root = SD_MMC.open("/");
  int deleted = 0;
  if (root && root.isDirectory()) {
    File entry;
    // Сначала собираем имена — нельзя удалять во время итерации
    String names[256];
    int count = 0;
    while ((entry = root.openNextFile()) && count < 256) {
      if (!entry.isDirectory()) {
        String fname = entry.name();
        int slash = fname.lastIndexOf('/');
        if (slash >= 0) fname = fname.substring(slash + 1);
        names[count++] = fname;
      }
      entry.close();
    }
    root.close();
    for (int i = 0; i < count; i++) {
      if (SD_MMC.remove(String("/") + names[i])) deleted++;
    }
  }
  // Сбрасываем счётчик
  photo_count = 0;
  Serial.printf("Deleted all: %d files\n", deleted);

  httpd_resp_set_status(req, "302 Found");
  httpd_resp_set_hdr(req, "Location", "/");
  httpd_resp_send(req, "", 0);
  return ESP_OK;
}

static esp_err_t files_handler(httpd_req_t *req) {
  httpd_resp_set_type(req, "text/html; charset=utf-8");

  const char *header =
    "<!DOCTYPE html><html><head>"
    "<meta charset=\"utf-8\"><meta name=\"viewport\" content=\"width=device-width,initial-scale=1\">"
    "<title>Bird Cam - Files</title>"
    "<style>"
    "body{background:#111;color:#eee;font-family:sans-serif;padding:1rem}"
    "h2{margin-bottom:.5rem}"
    "table{border-collapse:collapse;width:100%;max-width:700px}"
    "th,td{padding:.4rem .8rem;text-align:left;border-bottom:1px solid #333}"
    "a{color:#6af}"
    ".delall{display:inline-block;margin-bottom:1rem;padding:.4rem 1rem;"
    "background:#7a0000;color:#fff;border-radius:4px;text-decoration:none}"
    "</style></head><body>"
    "<h2>Bird Cam &#8212; SD &#1092;&#1072;&#1081;&#1083;&#1099;</h2>"
    "<a class=\"delall\" href=\"/deleteall\""
    " onclick=\"return confirm('&#1059;&#1076;&#1072;&#1083;&#1080;&#1090;&#1100; &#1042;&#1057;&#1045;?')\">"
    "&#128465; &#1059;&#1076;&#1072;&#1083;&#1080;&#1090;&#1100; &#1074;&#1089;&#1077;</a>"
    "<table><tr><th>&#1060;&#1072;&#1081;&#1083;</th>"
    "<th>&#1056;&#1072;&#1079;&#1084;&#1077;&#1088;</th>"
    "<th>&#1057;&#1082;&#1072;&#1095;&#1072;&#1090;&#1100;</th></tr>";

  httpd_resp_sendstr_chunk(req, header);

  File root = SD_MMC.open("/");
  if (!root || !root.isDirectory()) {
    httpd_resp_sendstr_chunk(req, "<tr><td colspan=3>SD read error</td></tr>");
  } else {
    File entry;
    int count = 0;
    while ((entry = root.openNextFile())) {
      if (!entry.isDirectory()) {
        String fname = entry.name();
        int slash = fname.lastIndexOf('/');
        if (slash >= 0) fname = fname.substring(slash + 1);

        size_t fsize = entry.size();
        char row[512];
        snprintf(row, sizeof(row),
                 "<tr><td>%s</td><td>%d KB</td><td>"
                 "<a href=\"/file?name=%s\">&#8595; download</a>"
                 "</td></tr>",
                 fname.c_str(), (int)(fsize / 1024),
                 fname.c_str());
        httpd_resp_sendstr_chunk(req, row);
        count++;
      }
      entry.close();
    }
    root.close();
    if (count == 0) {
      httpd_resp_sendstr_chunk(req, "<tr><td colspan=3>No files</td></tr>");
    }
  }

  httpd_resp_sendstr_chunk(req, "</table></body></html>");
  httpd_resp_sendstr_chunk(req, NULL);
  return ESP_OK;
}

void blink_ready() {
  pinMode(4, OUTPUT);
  for (int i = 0; i < 3; i++) {
    digitalWrite(4, HIGH);
    delay(100);
    digitalWrite(4, LOW);
    delay(100);
  }
}

// ─── Setup ────────────────────────────────────────────────────────────────
void setup() {
  Serial.begin(115200);
  pinMode(PIR_PIN, INPUT);
  delay(3000);
  init_sd();
  init_camera();
  blink_ready();

  WiFi.mode(WIFI_AP);
  if (!WiFi.softAP(AP_SSID, AP_PASSWORD)) {
    Serial.println("softAP failed");
  }
  Serial.printf("Hotspot: SSID=%s pass=%s IP=http://%s\n",
                AP_SSID, AP_PASSWORD, WiFi.softAPIP().toString().c_str());
  if (MDNS.begin("bird-cam")) {
    MDNS.addService("http", "tcp", 80);
    Serial.println("mDNS: http://bird-cam.local");
  }

  httpd_config_t cfg = HTTPD_DEFAULT_CONFIG();
  cfg.server_port = 80;
  cfg.stack_size = 10240;
  cfg.max_uri_handlers = 10;

  if (httpd_start(&server, &cfg) == ESP_OK) {
    httpd_uri_t uris[] = {
      { "/", HTTP_GET, files_handler, NULL },
      { "/file", HTTP_GET, file_handler, NULL },
      { "/deleteall", HTTP_GET, deleteall_handler, NULL },
    };
    for (auto &u : uris) httpd_register_uri_handler(server, &u);
    Serial.println("HTTP OK");
  }

  last_photo_ms = millis();
  Serial.println("Waiting for motion...");
}
void take_burst() {
  take_photo();  // сразу
  delay(1000);
  take_photo();  // +1 сек
  delay(2000);
  take_photo();  // +3 сек
  delay(3000);
  take_photo();  // +6 сек
}

void loop() {
  int pir = digitalRead(PIR_PIN);

  if (pir == HIGH) {
    uint32_t now = millis();
    if (now - last_photo_ms > 4000) {
      last_photo_ms = now;
      Serial.printf("MOTION — burst 3 photos\n");
      take_burst();
    }
  }
  delay(20);
}