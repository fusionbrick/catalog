#pragma once
#include "esp_http_server.h"

bool cameraNetworkFrame(const char *line);
esp_err_t cameraNetworkIdentity(httpd_req_t *request);
void cameraNetworkStart();
