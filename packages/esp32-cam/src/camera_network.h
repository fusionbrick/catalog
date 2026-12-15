#pragma once
#include <Arduino.h>
#include "esp_http_server.h"

bool cameraNetworkFrame(const char *line);
esp_err_t cameraNetworkIdentity(httpd_req_t *request);
void cameraNetworkStart();
// true when the camera could not announce itself for REBOOT_TIMEOUT_MS
bool cameraNetworkRebootDue();
// chave do cadastro de rede ("" sem cadastro): assina /control (FbNetControl.h)
String cameraNetworkKey();
