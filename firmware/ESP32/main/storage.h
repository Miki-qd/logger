#pragma once
#include <string>
#include "esp_http_server.h"

// Storage owns the archive, its mutex, and the archive HTTP endpoints.
bool storage_init();
void storage_save(const std::string& msg);
void storage_note_lost();
void storage_note_stm32_online();
void storage_sync_pending();
esp_err_t handleClear(httpd_req_t* req);
esp_err_t handleDays(httpd_req_t* req);
esp_err_t handleRecords(httpd_req_t* req);
esp_err_t handleFix(httpd_req_t* req);
esp_err_t handleExport(httpd_req_t* req);
