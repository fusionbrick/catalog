#include <Arduino.h>
#include <Preferences.h>
#include <WiFi.h>
#include "esp_crt_bundle.h"
#include "esp_http_client.h"
#include "mbedtls/md.h"
#include "camera_network.h"
#include "fusionbrick_config.h"

namespace {
volatile bool rebootDue = false;

struct Registration {
  String id;
  String key;
  String endpoint;
};

bool hex(const String &text, size_t size) {
  return text.length() == size &&
         strspn(text.c_str(), "0123456789abcdef") == size;
}

Registration parse(const String &value) {
  const int first = value.indexOf(' ');
  const int second = value.indexOf(' ', first + 1);
  if (first < 0 || second < 0) return {};
  Registration r{value.substring(0, first), value.substring(first + 1, second), value.substring(second + 1)};
  if (!hex(r.id, 32) || !hex(r.key, 64) || !r.endpoint.startsWith("https://") ||
      r.endpoint.length() > 148 || r.endpoint.indexOf(' ') >= 0) return {};
  return r;
}

Registration load() {
  Preferences prefs;
  if (!prefs.begin("fb-camera", true)) return {};
  const String stored = prefs.getString("registration", "");
  prefs.end();
  return parse(stored);
}

bool registerAddress(const Registration &r, const String &ip) {
  const String url = r.endpoint + "/" + r.id;
  esp_http_client_config_t config{};
  config.url = url.c_str();
  config.crt_bundle_attach = esp_crt_bundle_attach;
  config.method = HTTP_METHOD_POST;
  config.timeout_ms = FB_HEALTH_LIVENESS_TIMEOUT_MS;
  config.disable_auto_redirect = true;
  esp_http_client_handle_t client = esp_http_client_init(&config);
  if (!client) return false;
  const String auth = "Bearer " + r.key;
  const String body = "{\"ip\":\"" + ip + "\"}";
  esp_http_client_set_header(client, "Authorization", auth.c_str());
  esp_http_client_set_header(client, "Content-Type", "application/json");
  esp_http_client_set_post_field(client, body.c_str(), body.length());
  const bool ok = esp_http_client_perform(client) == ESP_OK && esp_http_client_get_status_code(client) == 204;
  esp_http_client_cleanup(client);
  return ok;
}

// Liveness from the camera side, like ESPHome's reboot_timeout: a registered
// camera that cannot announce itself for this long restarts. It heals stuck
// TLS/socket state (seen after hours of uptime) without anyone at the bench.
// Both come from the package health in fusionbrick.yaml (fusionbrick_config.h).
constexpr uint32_t ANNOUNCE_PERIOD_MS = FB_HEALTH_LIVENESS_PERIOD_MS;
constexpr uint32_t REBOOT_TIMEOUT_MS = FB_HEALTH_REBOOT_TIMEOUT_MS;

void reportAddress(void *) {
  String lastIP;
  String lastCamera;
  uint32_t lastReport = 0;
  uint32_t lastOk = millis();
  for (;;) {
    if (REBOOT_TIMEOUT_MS && !load().id.isEmpty() && millis() - lastOk >= REBOOT_TIMEOUT_MS) rebootDue = true;
    if (WiFi.status() == WL_CONNECTED && time(nullptr) > 1700000000) {
      const Registration r = load();
      const String ip = WiFi.localIP().toString();
      if (!r.id.isEmpty() && (ip != lastIP || r.id != lastCamera || millis() - lastReport >= ANNOUNCE_PERIOD_MS)) {
        if (registerAddress(r, ip)) {
          lastCamera = r.id;
          lastIP = ip;
          lastReport = lastOk = millis();
        }
      }
    } else {
      lastIP = "";
    }
    vTaskDelay(pdMS_TO_TICKS(3000));
  }
}
}

bool cameraNetworkRebootDue() { return rebootDue; }

String cameraNetworkKey() { return load().key; }

bool cameraNetworkFrame(const char *line) {
  if (!strstr(line, "\"kind\":\"camera_config\"")) return false;
  const char *value = strstr(line, "\"camera\":\"");
  if (!value) return true;
  value += strlen("\"camera\":\"");
  const char *end = strchr(value, '"');
  if (!end) return true;
  const String data(value, end - value);
  if (parse(data).id.isEmpty()) return true;
  Preferences prefs;
  if (prefs.begin("fb-camera", false)) {
    prefs.putString("registration", data);
    prefs.end();
  }
  return true;
}

esp_err_t cameraNetworkIdentity(httpd_req_t *request) {
  char query[80], nonce[65];
  if (httpd_req_get_url_query_str(request, query, sizeof(query)) != ESP_OK ||
      httpd_query_key_value(query, "nonce", nonce, sizeof(nonce)) != ESP_OK || !hex(nonce, 64)) {
    return httpd_resp_send_err(request, HTTPD_400_BAD_REQUEST, "nonce invalido");
  }
  const Registration r = load();
  if (r.id.isEmpty()) return httpd_resp_send_err(request, HTTPD_404_NOT_FOUND, "camera sem cadastro");
  unsigned char mac[32];
  if (mbedtls_md_hmac(mbedtls_md_info_from_type(MBEDTLS_MD_SHA256),
      reinterpret_cast<const unsigned char *>(r.key.c_str()), r.key.length(),
      reinterpret_cast<const unsigned char *>(nonce), 64, mac) != 0) {
    return httpd_resp_send_500(request);
  }
  char proof[65];
  for (size_t i = 0; i < sizeof(mac); i++) snprintf(proof + 2 * i, 3, "%02x", mac[i]);
  return httpd_resp_send(request, proof, 64);
}

void cameraNetworkStart() {
  static TaskHandle_t task;
  if (task) return;
  configTime(0, 0, "pool.ntp.org");
  xTaskCreate(reportAddress, "camera-network", 8192, nullptr, 1, &task);
}
