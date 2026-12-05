#pragma once

#include "display.h"
#include "notices.h"
#include "settings_store.h"
#include "storage.h"
#include <atomic>
#include <esp_http_server.h>

class WebServer {
public:
    WebServer(SettingsStore& settings, Storage& storage, Display& display)
        : settings_(settings), storage_(storage), display_(display) {}
    void begin() { notices_.begin(); }
    void tick(uint64_t now);
    bool updateInProgress() const { return updateState_.load() != UpdateState::Idle; }
    void confirmRelaysOff();

private:
    enum class UpdateState { Idle, Stopping, Ready, Restart };
    enum class WriteKind { Targets, Clock, Calibration };

    bool startHttp();
    void stopHttp();
    esp_err_t route(httpd_req_t* request);
    esp_err_t asset(httpd_req_t* request, const char* data, const char* end, const char* contentType);
    esp_err_t status(httpd_req_t* request);
    esp_err_t noticeHistory(httpd_req_t* request);
    esp_err_t settings(httpd_req_t* request, SaveResult result = SaveResult::Unchanged);
    esp_err_t calibration(httpd_req_t* request, SaveResult result = SaveResult::Unchanged);
    esp_err_t history(httpd_req_t* request, bool csv = false);
    esp_err_t write(httpd_req_t* request, WriteKind kind);
    esp_err_t updateFirmware(httpd_req_t* request);
    bool authorizeWrite(httpd_req_t* request, const char* contentType);
    ActiveNotices activeNotices(const Snapshot& snapshot, uint32_t epoch) const;

    SettingsStore& settings_;
    Storage& storage_;
    Display& display_;
    NoticeLog notices_;
    httpd_handle_t server_ = nullptr;
    uint64_t nextNetworkCheck_ = 0;
    uint64_t nextStart_ = 0;
    uint64_t retryAuthAt_ = 0;
    uint64_t restartAt_ = 0;
    std::atomic<UpdateState> updateState_{UpdateState::Idle};
    int stationCount_ = -1;
};
