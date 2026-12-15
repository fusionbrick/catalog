// Camera (ESP32-CAM, AI-Thinker pinout): live MJPEG over Wi-Fi.
//   http://<ip>:81/stream   multipart MJPEG (what the Pi relays to the Studio/app)
//   http://<ip>/capture     one JPEG
// The serial (USB through the MB base) stays FbSerial: it announces
// cam_url / cam_status in info, so the Pi knows where the video is, and
// serves the "flash" control (white LED, GPIO 4).
#include <Arduino.h>
#include <WiFi.h>
#include "esp_camera.h"
#include "esp_http_server.h"
#define FB_SERIAL_LINE_LEN 320
#include <FbSerial.h>
#include <FbNetControl.h>
#include "camera_network.h"
#include "fusionbrick_config.h"

// AI-Thinker pin map (esp32-camera CAMERA_MODEL_AI_THINKER).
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
#define FLASH_GPIO_NUM 4

FbSerial fb;
static httpd_handle_t streamServer = nullptr, captureServer = nullptr;
static bool camOk = false;
static uint32_t frames = 0, lastWifiTry = 0;

static framesize_t frameSize() {
  String f = FRAME_SIZE;
  if (f == "QVGA") return FRAMESIZE_QVGA;
  if (f == "SVGA") return FRAMESIZE_SVGA;
  if (f == "HD") return FRAMESIZE_HD;
  return FRAMESIZE_VGA;
}

static bool startCamera() {
  camera_config_t c = {};
  c.ledc_channel = LEDC_CHANNEL_0;
  c.ledc_timer = LEDC_TIMER_0;
  c.pin_d0 = Y2_GPIO_NUM; c.pin_d1 = Y3_GPIO_NUM; c.pin_d2 = Y4_GPIO_NUM; c.pin_d3 = Y5_GPIO_NUM;
  c.pin_d4 = Y6_GPIO_NUM; c.pin_d5 = Y7_GPIO_NUM; c.pin_d6 = Y8_GPIO_NUM; c.pin_d7 = Y9_GPIO_NUM;
  c.pin_xclk = XCLK_GPIO_NUM; c.pin_pclk = PCLK_GPIO_NUM; c.pin_vsync = VSYNC_GPIO_NUM; c.pin_href = HREF_GPIO_NUM;
  c.pin_sccb_sda = SIOD_GPIO_NUM; c.pin_sccb_scl = SIOC_GPIO_NUM;
  c.pin_pwdn = PWDN_GPIO_NUM; c.pin_reset = RESET_GPIO_NUM;
  c.xclk_freq_hz = 20000000;
  c.pixel_format = PIXFORMAT_JPEG;
  c.frame_size = frameSize();
  c.jpeg_quality = JPEG_QUALITY;
  c.fb_count = psramFound() ? 2 : 1;
  c.fb_location = psramFound() ? CAMERA_FB_IN_PSRAM : CAMERA_FB_IN_DRAM;
  c.grab_mode = CAMERA_GRAB_LATEST;
  if (esp_camera_init(&c) != ESP_OK) return false;
  sensor_t *s = esp_camera_sensor_get();
  if (s && s->id.PID == OV3660_PID) { // OV3660 sai de cabeça para baixo e lavado
    s->set_vflip(s, 1);
    s->set_brightness(s, 1);
    s->set_saturation(s, -2);
  }
  return true;
}

#define PART_BOUNDARY "fbframe"
static const char *STREAM_TYPE = "multipart/x-mixed-replace;boundary=" PART_BOUNDARY;
static const char *STREAM_SEP = "\r\n--" PART_BOUNDARY "\r\n";
static const char *STREAM_PART = "Content-Type: image/jpeg\r\nContent-Length: %u\r\n\r\n";

static esp_err_t streamHandler(httpd_req_t *req) {
  httpd_resp_set_type(req, STREAM_TYPE);
  httpd_resp_set_hdr(req, "Access-Control-Allow-Origin", "*");
  char part[64];
  while (true) {
    camera_fb_t *f = esp_camera_fb_get();
    if (!f) return ESP_FAIL;
    size_t n = snprintf(part, sizeof(part), STREAM_PART, (unsigned)f->len);
    esp_err_t r = httpd_resp_send_chunk(req, STREAM_SEP, strlen(STREAM_SEP));
    if (r == ESP_OK) r = httpd_resp_send_chunk(req, part, n);
    if (r == ESP_OK) r = httpd_resp_send_chunk(req, (const char *)f->buf, f->len);
    esp_camera_fb_return(f);
    if (r != ESP_OK) return r; // quem assistia fechou
    frames++;
  }
}

static esp_err_t captureHandler(httpd_req_t *req) {
  camera_fb_t *f = esp_camera_fb_get();
  if (!f) { httpd_resp_send_500(req); return ESP_FAIL; }
  httpd_resp_set_type(req, "image/jpeg");
  httpd_resp_set_hdr(req, "Access-Control-Allow-Origin", "*");
  esp_err_t r = httpd_resp_send(req, (const char *)f->buf, f->len);
  esp_camera_fb_return(f);
  return r;
}

static void startServers() {
  httpd_config_t cfg = HTTPD_DEFAULT_CONFIG();
  httpd_uri_t identity = {"/identity", HTTP_GET, cameraNetworkIdentity, nullptr};
  httpd_uri_t cap = {"/capture", HTTP_GET, captureHandler, nullptr};
  if (httpd_start(&captureServer, &cfg) == ESP_OK) {
    httpd_register_uri_handler(captureServer, &cap);
    httpd_register_uri_handler(captureServer, &identity);
    fbNetControl(captureServer, fb, cameraNetworkKey);  // flash e demais controles fora da base
  }
  cfg.server_port = 81;
  cfg.ctrl_port += 1;
  httpd_uri_t st = {"/stream", HTTP_GET, streamHandler, nullptr};
  if (httpd_start(&streamServer, &cfg) == ESP_OK) httpd_register_uri_handler(streamServer, &st);
}

static void announce() {
  if (!camOk) { fb.info("cam_status", "camera not found: check the ribbon"); return; }
  if (strlen(WIFI_SSID) == 0) { fb.info("cam_status", "no Wi-Fi configured"); return; }
  switch (WiFi.status()) {
    case WL_CONNECTED: break;
    case WL_NO_SSID_AVAIL: fb.info("cam_status", "Wi-Fi network not found (2.4 GHz?)"); return;
    case WL_CONNECT_FAILED: fb.info("cam_status", "Wi-Fi password rejected"); return;
    default: fb.info("cam_status", "connecting to Wi-Fi"); return;
  }
  char url[64];
  snprintf(url, sizeof(url), "http://%s:81/stream", WiFi.localIP().toString().c_str());
  fb.info("cam_url", url);
  fb.info("cam_status", "streaming");
}

void setup() {
  Serial.begin(115200);
  fb.begin(FB_PACKAGE_ID, FB_PACKAGE_VERSION);
  fb.frames(cameraNetworkFrame);
  fb.info("cam_network", "v1");
  fb.onoff("flash", FLASH_GPIO_NUM);
  camOk = startCamera();
  if (strlen(WIFI_SSID)) {
    WiFi.mode(WIFI_STA);
    WiFi.setSleep(false); // vídeo fluido: sem economia de energia no rádio
    WiFi.begin(WIFI_SSID, WIFI_PASS);
  }
  announce();
}

void loop() {
  fb.loop();
  if (cameraNetworkRebootDue()) {
    fb.event("reboot_timeout", "no announce within health.rebootTimeoutSeconds, restarting");
    fb.loop();
    delay(200);
    ESP.restart();
  }
  static wl_status_t last = WL_IDLE_STATUS;
  wl_status_t now = WiFi.status();
  if (now != last) {
    last = now;
    if (now == WL_CONNECTED && camOk && !streamServer) {
      startServers();
      if (streamServer && captureServer) cameraNetworkStart();
    }
    announce();
    fb.event("wifi", now == WL_CONNECTED ? "connected" : "disconnected");
  }
  if (strlen(WIFI_SSID) && now != WL_CONNECTED && millis() - lastWifiTry > 15000) {
    lastWifiTry = millis();
    WiFi.reconnect();
  }
  static uint32_t lastGauge = 0;
  if (millis() - lastGauge > 5000) {
    lastGauge = millis();
    fb.gauge("frames", frames);
    fb.gauge("rssi", WiFi.RSSI());
  }
}
