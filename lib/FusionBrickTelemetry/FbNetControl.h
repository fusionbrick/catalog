#pragma once
// FbNetControl: os mesmos controles da serial (fb.onoff/fb.level) pela rede,
// para placas que funcionam fora da base (Wi-Fi). Só ESP32.
//
//   GET /control?to=<id>&set=<valor>&ts=<unix>&sig=<hex>
//   sig = HMAC-SHA256(chave da placa, "fb-control\n" ts "\n" to "\n" set)
//   200 {"to":"flash","value":1}  |  403 assinatura/horário  |  409 {"error":...}
//
// A chave é a mesma do cadastro de rede da placa (a API a deriva; nunca passa
// pelo navegador). ts precisa estar a menos de FB_NET_CONTROL_SKEW_S do relógio
// (NTP) e ser maior que o último aceito: um pedido gravado não vale de novo.
//
// Uso:
//   fbNetControl(server, fb, [] { return minhaChave(); });

#if defined(ESP32)
#include <Arduino.h>
#include <time.h>
#include "esp_http_server.h"
#include "mbedtls/md.h"
#include "FbSerial.h"

#ifndef FB_NET_CONTROL_SKEW_S
#define FB_NET_CONTROL_SKEW_S 60
#endif

namespace fbnet {
using KeyFn = String (*)();
inline FbSerial *board = nullptr;
inline KeyFn keyOf = nullptr;
inline long lastTs = 0;

inline bool isHex(const char *s, size_t n) { return strlen(s) == n && strspn(s, "0123456789abcdef") == n; }

inline esp_err_t handler(httpd_req_t *req) {
  char q[256], to[FB_SERIAL_NAME_LEN] = {0}, set[24] = {0}, ts[16] = {0}, sig[65] = {0};
  if (httpd_req_get_url_query_str(req, q, sizeof(q)) != ESP_OK ||
      httpd_query_key_value(q, "to", to, sizeof(to)) != ESP_OK ||
      httpd_query_key_value(q, "set", set, sizeof(set)) != ESP_OK ||
      httpd_query_key_value(q, "ts", ts, sizeof(ts)) != ESP_OK ||
      httpd_query_key_value(q, "sig", sig, sizeof(sig)) != ESP_OK || !isHex(sig, 64)) {
    return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "pedido invalido");
  }
  const String key = keyOf ? keyOf() : String();
  const long t = atol(ts), now = (long)time(nullptr);
  if (key.isEmpty() || now < 1700000000 || labs(now - t) > FB_NET_CONTROL_SKEW_S || t <= lastTs) {
    return httpd_resp_send_err(req, HTTPD_403_FORBIDDEN, "horario ou cadastro invalido");
  }
  const String msg = String("fb-control\n") + ts + "\n" + to + "\n" + set;
  unsigned char mac[32];
  if (mbedtls_md_hmac(mbedtls_md_info_from_type(MBEDTLS_MD_SHA256),
                      reinterpret_cast<const unsigned char *>(key.c_str()), key.length(),
                      reinterpret_cast<const unsigned char *>(msg.c_str()), msg.length(), mac) != 0) {
    return httpd_resp_send_500(req);
  }
  char want[65];
  for (size_t i = 0; i < sizeof(mac); i++) snprintf(want + 2 * i, 3, "%02x", mac[i]);
  unsigned diff = 0;
  for (int i = 0; i < 64; i++) diff |= (unsigned)(want[i] ^ sig[i]);
  if (diff) return httpd_resp_send_err(req, HTTPD_403_FORBIDDEN, "assinatura invalida");
  lastTs = t;

  double v = !strcmp(set, "true") ? 1 : !strcmp(set, "false") ? 0 : atof(set), applied = 0;
  const char *err = board->apply(to, v, applied);
  char out[96];
  httpd_resp_set_type(req, "application/json");
  if (err) {
    httpd_resp_set_status(req, "409 Conflict");
    snprintf(out, sizeof(out), "{\"to\":\"%s\",\"error\":\"%s\"}", to, err);
  } else {
    snprintf(out, sizeof(out), "{\"to\":\"%s\",\"value\":%g}", to, applied);
  }
  return httpd_resp_sendstr(req, out);
}
}  // namespace fbnet

inline void fbNetControl(httpd_handle_t server, FbSerial &board, fbnet::KeyFn key) {
  fbnet::board = &board;
  fbnet::keyOf = key;
  httpd_uri_t u = {"/control", HTTP_GET, fbnet::handler, nullptr};
  httpd_register_uri_handler(server, &u);
}
#endif
