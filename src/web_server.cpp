#include "web_server.h"
#include "logging.h"
#include <ESPmDNS.h>
#include <WiFi.h>
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <cinttypes>
#include <esp_app_format.h>
#include <esp_ota_ops.h>
#include <strings.h>

extern const char WebIndex[] asm("_binary_data_index_html_start");
extern const char WebIndexEnd[] asm("_binary_data_index_html_end");
extern const char WebCss[] asm("_binary_data_style_css_start");
extern const char WebCssEnd[] asm("_binary_data_style_css_end");
extern const char WebJs[] asm("_binary_data_app_js_start");
extern const char WebJsEnd[] asm("_binary_data_app_js_end");

namespace {
const IPAddress AccessPoint(Config::IpPuntoAcceso);
const IPAddress Netmask(Config::MascaraPuntoAcceso);
constexpr char AdminHeader[] = "X-Admin-Key";
constexpr unsigned SocketTimeoutSeconds = 2;
constexpr uint32_t FirmwareUploadTimeoutMs = 90000;

void json(httpd_req_t* request) {
    httpd_resp_set_type(request, "application/json; charset=utf-8");
    httpd_resp_set_hdr(request, "Cache-Control", "no-store");
    httpd_resp_set_hdr(request, "X-Content-Type-Options", "nosniff");
}

esp_err_t reject(httpd_req_t* request, const char* status, const char* message, bool close = false) {
    json(request);
    httpd_resp_set_status(request, status);
    if (close) httpd_resp_set_hdr(request, "Connection", "close");
    char body[176];
    snprintf(body, sizeof(body), "{\"message\":\"%s\"}", message);
    const auto result = httpd_resp_sendstr(request, body);
    return close ? ESP_FAIL : result;
}

const char* jsonBoolean(bool value) { return value ? "true" : "false"; }

struct Number {
    char value[24];
    explicit Number(double number) {
        if (std::isfinite(number)) snprintf(value, sizeof(value), "%.1f", number);
        else strcpy(value, "null");
    }
};

struct Epoch {
    char value[12];
    explicit Epoch(uint32_t seconds) {
        if (seconds) snprintf(value, sizeof(value), "%" PRIu32, seconds);
        else strcpy(value, "null");
    }
};

size_t readBody(httpd_req_t* request, char* data) {
    const uint64_t deadline = uptimeMs() + SocketTimeoutSeconds * 1000;
    size_t received = 0;
    while (received < request->content_len) {
        if (uptimeMs() >= deadline) return 0;
        const int count = httpd_req_recv(request, data + received, request->content_len - received);
        if (count <= 0) return 0;
        received += count;
    }
    return received;
}

bool matchesHeader(httpd_req_t* request, const char* name, const char* expected) {
    char value[40];
    return httpd_req_get_hdr_value_str(request, name, value, sizeof(value)) == ESP_OK &&
           strcmp(value, expected) == 0;
}

bool fromLocalOrigin(httpd_req_t* request) {
    // Las escrituras admiten la IP o el nombre mDNS del equipo. Si hay cabecera Origin, debe coincidir.
    char host[74];
    if (httpd_req_get_hdr_value_str(request, "Host", host, sizeof(host)) != ESP_OK) return false;
    const size_t largo = strlen(host);
    if (largo > 3 && strcmp(host + largo - 3, ":80") == 0) host[largo - 3] = '\0';

    const String ip = AccessPoint.toString();
    char nombre[70];
    snprintf(nombre, sizeof(nombre), "%s.local", Config::NombreEquipo);
    if (strcmp(host, ip.c_str()) != 0 && strcasecmp(host, nombre) != 0) return false;

    char origin[81];
    const auto result = httpd_req_get_hdr_value_str(request, "Origin", origin, sizeof(origin));
    return result == ESP_ERR_NOT_FOUND ||
           (result == ESP_OK && strncmp(origin, "http://", 7) == 0 && strcasecmp(origin + 7, host) == 0);
}

unsigned historyHours(httpd_req_t* request) {
    char query[12];
    if (httpd_req_get_url_query_str(request, query, sizeof(query)) != ESP_OK) return 0;
    if (strcmp(query, "hours=1") == 0) return 1;
    if (strcmp(query, "hours=6") == 0) return 6;
    if (strcmp(query, "hours=12") == 0) return 12;
    if (strcmp(query, "hours=24") == 0) return 24;
    if (strcmp(query, "hours=48") == 0) return 48;
    return 0;
}

void confirmBootedFirmware() {
    esp_ota_img_states_t state;
    if (esp_ota_get_state_partition(esp_ota_get_running_partition(), &state) != ESP_OK ||
        state != ESP_OTA_IMG_PENDING_VERIFY) return;

    // Confirma la imagen cuando ya está disponible el panel para futuras actualizaciones.
    const auto result = esp_ota_mark_app_valid_cancel_rollback();
    logMessage(result == ESP_OK ? Level::Info : Level::Error, "OTA",
               "Confirmación del firmware en arranque: %s.", esp_err_to_name(result));
}
}

bool WebServer::startHttp() {
    httpd_config_t config = HTTPD_DEFAULT_CONFIG();
    config.core_id = 0;
    config.stack_size = 8192;
    config.task_priority = 3;
    config.max_open_sockets = 6;
    config.max_uri_handlers = 13;
    config.recv_wait_timeout = SocketTimeoutSeconds;
    config.send_wait_timeout = SocketTimeoutSeconds;
    config.lru_purge_enable = true;
    const auto startResult = httpd_start(&server_, &config);
    if (startResult != ESP_OK) {
        logMessage(Level::Error, "HTTP", "No se pudo abrir el puerto %u (%s).",
                   unsigned(config.server_port), esp_err_to_name(startResult));
        return false;
    }
    constexpr struct {
        const char* path;
        httpd_method_t method;
    } routes[] = {
        {"/", HTTP_GET}, {"/style.css", HTTP_GET}, {"/app.js", HTTP_GET},
        {"/api/status", HTTP_GET}, {"/api/settings", HTTP_GET}, {"/api/settings", HTTP_POST},
        {"/api/calibration", HTTP_GET}, {"/api/calibration", HTTP_POST},
        {"/api/notices", HTTP_GET},
        {"/api/history", HTTP_GET}, {"/api/history.csv", HTTP_GET}, {"/api/clock", HTTP_POST},
        {"/api/firmware", HTTP_POST}
    };
    auto dispatch = [](httpd_req_t* request) -> esp_err_t {
        return static_cast<WebServer*>(request->user_ctx)->route(request);
    };
    for (const auto& item : routes) {
        httpd_uri_t uri{};
        uri.uri = item.path;
        uri.method = item.method;
        uri.handler = dispatch;
        uri.user_ctx = this;
        const auto result = httpd_register_uri_handler(server_, &uri);
        if (result != ESP_OK) {
            logMessage(Level::Error, "HTTP", "No se pudo registrar %s (%s).", item.path, esp_err_to_name(result));
            stopHttp();
            return false;
        }
    }
    return true;
}

void WebServer::stopHttp() {
    if (server_ && httpd_stop(server_) == ESP_OK) {
        MDNS.end();
        server_ = nullptr;
        stationCount_ = -1;
    }
}

void WebServer::tick(uint64_t now) {
    if (updateState_.load() == UpdateState::Restart) {
        if (!restartAt_) restartAt_ = now + 750;
        if (now >= restartAt_) {
            notices_.flush(now);
            ESP.restart();
        }
    }
    if (now < nextNetworkCheck_) return;
    nextNetworkCheck_ = now + 250;
    // El panel y el almacenamiento tienen unos segundos para iniciar antes de registrar fallas.
    if (now >= 4000 && !updateInProgress()) {
        const auto epoch = clockReference().at(now);
        notices_.observe(activeNotices(readSnapshot(), epoch), epoch, now);
    }
    const auto online = [] { return WiFi.getMode() == WIFI_AP && WiFi.softAPIP() == AccessPoint; };
    if (!online()) {
        atenderMonitorWifi(now, false);
        if (updateInProgress()) return;
        if (server_) {
            logMessage(Level::Warn, "WIFI", "El punto de acceso perdio la IP local. Reintentando el servicio.");
            stopHttp();
        }
        if (now < nextStart_) return;
        nextStart_ = now + Config::NetworkRetryMs;
        WiFi.persistent(false);
        const char* failedStep = nullptr;
        if (!WiFi.mode(WIFI_AP)) failedStep = "activar modo AP";
        else if (!WiFi.softAPConfig(AccessPoint, AccessPoint, Netmask)) failedStep = "asignar la IP configurada";
        else if (!WiFi.softAP(Config::ApName, Config::ApPassword, Config::ApChannel, false, Config::ApClients))
            failedStep = "aplicar nombre de red y clave";
        if (failedStep) {
            logMessage(Level::Error, "WIFI", "Fallo al %s. Se reintentara en %lu ms.", failedStep,
                       static_cast<unsigned long>(Config::NetworkRetryMs));
            WiFi.mode(WIFI_OFF);
            return;
        }
        WiFi.softAPsetHostname(Config::NombreEquipo);
        logMessage(Level::Info, "WIFI", "Red %s activa, canal %u, maximo %u clientes.",
                   Config::ApName, Config::ApChannel, Config::ApClients);
        nextStart_ = now;
    }
    if (!online()) return;
    atenderMonitorWifi(now, true);
    if (!server_ && now >= nextStart_) {
        nextStart_ = now + Config::NetworkRetryMs;
        if (startHttp()) {
            confirmBootedFirmware();
            logMessage(Level::Info, "HTTP", "Panel, ajustes e historial en http://%s.", AccessPoint.toString().c_str());
            if (MDNS.begin(Config::NombreEquipo)) {
                MDNS.addService("http", "tcp", 80);
                logMessage(Level::Info, "WIFI", "Nombre del panel: http://%s.local.", Config::NombreEquipo);
            } else {
                MDNS.end();
                logMessage(Level::Warn, "WIFI", "Nombre local no disponible. Ingrese con la dirección IP.");
            }
        }
    }
    const int stations = WiFi.softAPgetStationNum();
    if (stations != stationCount_) {
        logMessage(Level::Info, "WIFI", "Clientes conectados al AP=%d.", stations);
        stationCount_ = stations;
    }
}

esp_err_t WebServer::route(httpd_req_t* request) {
    // ESP-IDF resuelve la ruta antes de que el manejador reciba la consulta.
    const char* path = request->uri;
    const size_t length = strcspn(path, "?");
    const auto is = [path, length](const char* expected) {
        return strlen(expected) == length && memcmp(path, expected, length) == 0;
    };
    if (is("/api/history")) return history(request);
    if (is("/api/history.csv")) return history(request, true);
    if (path[length] && request->method == HTTP_POST)
        return reject(request, "400 Bad Request", "Parámetros de URL inesperados.", true);
    if (is("/api/status")) return status(request);
    if (is("/api/notices")) return noticeHistory(request);
    if (is("/api/settings"))
        return request->method == HTTP_POST ? write(request, WriteKind::Targets) : settings(request);
    if (is("/api/calibration"))
        return request->method == HTTP_POST ? write(request, WriteKind::Calibration) : calibration(request);
    if (is("/api/clock")) return write(request, WriteKind::Clock);
    if (is("/api/firmware")) return updateFirmware(request);
    if (is("/")) return asset(request, WebIndex, WebIndexEnd, "text/html; charset=utf-8");
    if (is("/style.css")) return asset(request, WebCss, WebCssEnd, "text/css; charset=utf-8");
    return asset(request, WebJs, WebJsEnd, "text/javascript; charset=utf-8");
}

esp_err_t WebServer::asset(httpd_req_t* request, const char* data, const char* end, const char* contentType) {
    httpd_resp_set_type(request, contentType);
    httpd_resp_set_hdr(request, "Cache-Control", "no-cache");
    httpd_resp_set_hdr(request, "X-Content-Type-Options", "nosniff");
    httpd_resp_set_hdr(request, "Content-Security-Policy",
                      "default-src 'none'; script-src 'self'; style-src 'self'; connect-src 'self'; "
                      "base-uri 'none'; form-action 'self'; frame-ancestors 'none'");
    return httpd_resp_send(request, data, end - data);
}

ActiveNotices WebServer::activeNotices(const Snapshot& snapshot, uint32_t epoch) const {
    return controlNotices(snapshot, epoch != 0, storage_.filesystemReady() && storage_.healthy(),
                          settings_.available(), display_.available());
}

esp_err_t WebServer::noticeHistory(httpd_req_t* request) {
    const auto history = notices_.history();
    char buffer[320];
    size_t length = 0;
    buffer[length++] = '[';
    for (unsigned i = 0; i < history.count; ++i) {
        const auto& entry = history.entries[i];
        const int added = snprintf(buffer + length, sizeof(buffer) - length,
            "%s[%u,%" PRIu32 ",%u]", i ? "," : "", unsigned(entry.code), entry.epoch, unsigned(entry.value10));
        if (added < 0 || size_t(added) >= sizeof(buffer) - length) return ESP_FAIL;
        length += added;
    }
    buffer[length++] = ']';
    json(request);
    return httpd_resp_send(request, buffer, length);
}

esp_err_t WebServer::status(httpd_req_t* request) {
    const auto snapshot = readSnapshot();
    const uint64_t now = uptimeMs();
    const auto reference = clockReference();
    const auto& m = snapshot.measurements;
    const auto& c = snapshot.control;
    const uint32_t epoch = reference.at(now);
    const auto notices = activeNotices(snapshot, epoch);
    const auto age = [now](uint64_t last) { return last ? Number((now - last) / 1000.0) : Number(NAN); };
    char buffer[1600];
    const int length = snprintf(buffer, sizeof(buffer),
        "{\"firmware\":\"%s\",\"uptime\":%" PRIu64 ",\"lastMeasurement\":%s,\"measurementAge\":%s,"
        "\"clock\":%s,\"air\":%s,\"humidity\":%s,\"water\":%s,\"relay\":%s,\"fan\":%s,\"mode\":\"%s\","
        "\"csvMaxHours\":%u,\"notices\":%" PRIu32 ","
        "\"unmet\":%s,\"needsAir\":%s,\"needsHumidity\":%s,\"disagreement\":%s,\"checkingTemperature\":%s,"
        "\"humidityDifference\":%s,\"humidityDifferenceWarning\":%s,"
        "\"highestHumidity\":%s,\"localHumidityWarning\":%s,"
        "\"filesystem\":%s,\"history\":%s,\"nvs\":%s,\"lcd\":%s,\"admin\":true,"
        "\"dht\":[{\"state\":\"%s\",\"temperature\":%s,\"humidity\":%s,\"originalHumidity\":%s,\"originalTemperature\":%s,\"errors\":%" PRIu32 ",\"age\":%s},"
        "{\"state\":\"%s\",\"temperature\":%s,\"humidity\":%s,\"originalHumidity\":%s,\"originalTemperature\":%s,\"errors\":%" PRIu32 ",\"age\":%s}],"
        "\"probe\":{\"state\":\"%s\",\"errors\":%" PRIu32 ",\"age\":%s,\"lastValid\":%s,\"originalTemperature\":%s}}",
        Config::Firmware, now / 1000, Epoch(reference.at(m.lastAttemptMs)).value, age(m.lastAttemptMs).value,
        Epoch(epoch).value, Number(m.air).value, Number(m.humidity).value,
        Number(hasReading(m.water.state) ? m.water.temperature : NAN).value,
        jsonBoolean(c.heating), jsonBoolean(c.ventilating), describeControl(c.mode).code, Config::MaxHorasCsv, notices.mask,
        jsonBoolean(c.unmet), jsonBoolean(c.needsAir),
        jsonBoolean(c.needsHumidity), jsonBoolean(m.temperatureDisagreement), jsonBoolean(m.checkingTemperature),
        Number(m.humidityDifference).value,
        jsonBoolean(m.humidityDifference >= Config::AvisoDiferenciaHumedadPp),
        Number(m.highestHumidity).value, jsonBoolean(m.highestHumidity >= Config::HumidityCeiling),
        jsonBoolean(storage_.filesystemReady()),
        jsonBoolean(storage_.healthy()), jsonBoolean(settings_.available()), jsonBoolean(display_.available()),
        sensorName(m.dht[0].state), Number(m.dht[0].temperature).value, Number(m.dht[0].humidity).value,
        Number(m.dht[0].originalHumidity).value, Number(m.dht[0].originalTemperature).value,
        m.dht[0].errors, age(m.dht[0].lastGoodMs).value,
        sensorName(m.dht[1].state), Number(m.dht[1].temperature).value, Number(m.dht[1].humidity).value,
        Number(m.dht[1].originalHumidity).value, Number(m.dht[1].originalTemperature).value,
        m.dht[1].errors, age(m.dht[1].lastGoodMs).value,
        sensorName(m.water.state), m.water.errors, age(m.water.lastGoodMs).value,
        Number(m.water.temperature).value, Number(m.water.originalTemperature).value);
    if (length < 0 || static_cast<size_t>(length) >= sizeof(buffer)) return ESP_FAIL;
    json(request);
    return httpd_resp_send(request, buffer, length);
}

esp_err_t WebServer::settings(httpd_req_t* request, SaveResult result) {
    const Settings s = settings_.current();
    char buffer[440];
    const int length = snprintf(buffer, sizeof(buffer),
        "{\"water\":%.1f,\"air\":%.1f,\"humidity\":%.1f,\"waterMin\":%.1f,\"waterMax\":%.1f,"
        "\"airMin\":%.1f,\"airMax\":%.1f,\"humidityMin\":%.1f,\"humidityMax\":%.1f,"
        "\"waterHysteresis\":%.1f,\"airHysteresis\":%.1f,\"humidityHysteresis\":%.1f,"
        "\"maxOnMinutes\":0,\"changed\":%s}",
        s.water10 / 10.0, s.air10 / 10.0, s.humidity10 / 10.0,
        Config::WaterTarget.min, Config::WaterTarget.max, Config::AirTarget.min, Config::AirTarget.max,
        Config::HumidityTarget.min, Config::HumidityTarget.max, s.waterHysteresis10 / 10.0,
        s.airHysteresis10 / 10.0, s.humidityHysteresis10 / 10.0,
        jsonBoolean(result == SaveResult::Saved));
    if (length < 0 || static_cast<size_t>(length) >= sizeof(buffer)) return ESP_FAIL;
    json(request);
    return httpd_resp_send(request, buffer, length);
}

esp_err_t WebServer::calibration(httpd_req_t* request, SaveResult result) {
    const auto current = settings_.calibration();
    char buffer[220];
    const int length = snprintf(buffer, sizeof(buffer),
        "{\"dht1\":%.1f,\"dht2\":%.1f,\"temp1\":%.1f,\"temp2\":%.1f,\"water\":%.1f,"
        "\"min\":%.1f,\"max\":%.1f,\"tempMin\":%.1f,\"tempMax\":%.1f,\"enabled\":%u,\"changed\":%s}",
        current.humidity10[0] / 10.0, current.humidity10[1] / 10.0,
        current.air10[0] / 10.0, current.air10[1] / 10.0, current.water10 / 10.0,
        Config::HumidityCorrection.min, Config::HumidityCorrection.max,
        Config::TemperatureCorrection.min, Config::TemperatureCorrection.max,
        unsigned(current.enabled), jsonBoolean(result == SaveResult::Saved));
    if (length < 0 || static_cast<size_t>(length) >= sizeof(buffer)) return ESP_FAIL;
    json(request);
    return httpd_resp_send(request, buffer, length);
}

bool WebServer::authorizeWrite(httpd_req_t* request, const char* contentType) {
    if (!fromLocalOrigin(request)) {
        reject(request, "403 Forbidden", "Origen de solicitud no autorizado.", true);
        return false;
    }
    char transfer[24];
    if (httpd_req_get_hdr_value_str(request, "Transfer-Encoding", transfer, sizeof(transfer)) != ESP_ERR_NOT_FOUND) {
        reject(request, "400 Bad Request", "Formato de transferencia no admitido.", true);
        return false;
    }
    if (!matchesHeader(request, "Content-Type", contentType)) {
        reject(request, "415 Unsupported Media Type", "Tipo de contenido no admitido.", true);
        return false;
    }
    const auto now = uptimeMs();
    if (now < retryAuthAt_) {
        reject(request, "429 Too Many Requests", "Espere antes de volver a intentar.", true);
        return false;
    }
    char password[sizeof(Config::AdminPassword)]{};
    const bool accepted =
        httpd_req_get_hdr_value_str(request, AdminHeader, password, sizeof(password)) == ESP_OK &&
        strcmp(password, Config::AdminPassword) == 0;
    if (!accepted) {
        retryAuthAt_ = uptimeMs() + Config::AuthRetryMs;
        logMessage(Level::Warn, "HTTP", "Escritura rechazada por contraseña incorrecta (%s).", request->uri);
        reject(request, "401 Unauthorized", "Contraseña incorrecta.", true);
    }
    return accepted;
}

esp_err_t WebServer::write(httpd_req_t* request, WriteKind kind) {
    if (updateInProgress())
        return reject(request, "503 Service Unavailable", "Actualización en curso.", true);
    if (request->content_len > Config::MaxJsonBody)
        return reject(request, "413 Payload Too Large", "Solicitud demasiado grande.", true);
    if (!authorizeWrite(request, "application/json")) return ESP_FAIL;
    char body[Config::MaxJsonBody];
    if (!request->content_len)
        return reject(request, "400 Bad Request", "Solicitud vacía.");
    const size_t length = readBody(request, body);
    if (!length)
        return reject(request, "408 Request Timeout", "No se recibió la solicitud completa.", true);

    Settings proposed = settings_.current();
    SensorCalibration proposedCalibration;
    uint32_t epoch = 0;
    JsonResult parsed = JsonResult::Invalid;
    switch (kind) {
        case WriteKind::Targets: parsed = parseTargets(body, length, proposed); break;
        case WriteKind::Clock: parsed = parseClock(body, length, epoch); break;
        case WriteKind::Calibration:
            proposedCalibration = settings_.calibration();
            parsed = parseCalibration(body, length, proposedCalibration);
            break;
    }
    if (parsed == JsonResult::Invalid) {
        logMessage(Level::Warn, "HTTP", "Escritura rechazada por JSON o campos invalidos (%s).",
                   request->uri);
        return reject(request, "400 Bad Request", "JSON inválido o parámetros inesperados.");
    }
    if (parsed == JsonResult::OutOfRange) {
        logMessage(Level::Warn, "HTTP", "Escritura rechazada por valor fuera del rango permitido (%s).",
                   request->uri);
        return reject(request, "422 Unprocessable Content", "Valores fuera del rango o precisión permitidos.");
    }
    if (kind == WriteKind::Clock) {
        synchronizeClock(epoch);
        logMessage(Level::Info, "RELOJ", "Hora sincronizada desde la web (Unix=%" PRIu32 ").", epoch);
        json(request);
        return httpd_resp_sendstr(request, "{\"synced\":true}");
    }

    const bool calibrating = kind == WriteKind::Calibration;
    const auto result = calibrating ? settings_.saveCalibration(proposedCalibration) : settings_.save(proposed);
    if (result == SaveResult::Error)
        return reject(request, "503 Service Unavailable", "No se pudieron conservar los cambios.");
    return calibrating ? calibration(request, result) : settings(request, result);
}

void WebServer::confirmRelaysOff() {
    auto expected = UpdateState::Stopping;
    updateState_.compare_exchange_strong(expected, UpdateState::Ready);
}

esp_err_t WebServer::updateFirmware(httpd_req_t* request) {
    if (!authorizeWrite(request, "application/octet-stream")) return ESP_FAIL;
    if (updateInProgress())
        return reject(request, "503 Service Unavailable", "Actualización en curso.", true);
    const auto* partition = esp_ota_get_next_update_partition(nullptr);
    if (!partition)
        return reject(request, "503 Service Unavailable", "No se encontró una partición para actualizar por Wi-Fi.", true);

    constexpr size_t descriptorOffset = sizeof(esp_image_header_t) + sizeof(esp_image_segment_header_t);
    constexpr size_t minBytes = descriptorOffset + sizeof(uint32_t);
    const size_t total = request->content_len;
    if (total < minBytes)
        return reject(request, "400 Bad Request", "Selecciona el archivo firmware.bin de PlatformIO.", true);
    if (total > partition->size)
        return reject(request, "413 Payload Too Large", "El firmware supera el espacio disponible.", true);

    char buffer[1024];
    size_t received = 0;
    const uint64_t headerTimeout = uptimeMs() + SocketTimeoutSeconds * 1000;
    while (received < minBytes) {
        const int bytes = httpd_req_recv(request, buffer + received, std::min(sizeof(buffer), total) - received);
        if (bytes <= 0 || uptimeMs() >= headerTimeout)
            return reject(request, "408 Request Timeout", "No se recibió el encabezado del firmware.", true);
        received += bytes;
    }
    uint32_t descriptorMagic;
    memcpy(&descriptorMagic, buffer + descriptorOffset, sizeof(descriptorMagic));
    if (static_cast<uint8_t>(buffer[0]) != ESP_IMAGE_HEADER_MAGIC || descriptorMagic != ESP_APP_DESC_MAGIC_WORD)
        return reject(request, "400 Bad Request", "El archivo no es una imagen de firmware para ESP32.", true);

    const auto fail = [this, request](const char* status, const char* message, esp_err_t error) {
        logMessage(Level::Error, "OTA", "%s (%s).", message, esp_err_to_name(error));
        updateState_.store(UpdateState::Idle);
        return reject(request, status, message, true);
    };

    // Espera la confirmación de la tarea que controla físicamente los relés.
    updateState_.store(UpdateState::Stopping);
    const uint64_t stopAt = uptimeMs() + 1000;
    while (updateState_.load() == UpdateState::Stopping && uptimeMs() < stopAt) delay(10);
    if (updateState_.load() != UpdateState::Ready)
        return fail("503 Service Unavailable", "No se pudo confirmar el apagado de ambos relés.", ESP_ERR_TIMEOUT);

    esp_ota_handle_t handle;
    auto result = esp_ota_begin(partition, OTA_WITH_SEQUENTIAL_WRITES, &handle);
    if (result != ESP_OK)
        return fail("500 Internal Server Error", "No se pudo preparar la partición de actualización.", result);

    logMessage(Level::Info, "OTA", "Relés apagados. Recibiendo %u bytes en %s.",
               unsigned(total), partition->label);
    const uint64_t deadline = uptimeMs() + FirmwareUploadTimeoutMs;
    size_t written = 0;
    constexpr size_t PauseEveryBytes = 8192;
    size_t nextPause = PauseEveryBytes;
    int count = received;
    for (;;) {
        if (count <= 0 || uptimeMs() >= deadline) {
            esp_ota_abort(handle);
            return fail("408 Request Timeout", "No se recibió el firmware completo.", ESP_ERR_TIMEOUT);
        }
        result = esp_ota_write(handle, buffer, count);
        if (result != ESP_OK) {
            esp_ota_abort(handle);
            return fail("500 Internal Server Error", "No se pudo escribir el firmware.", result);
        }
        written += count;
        // Los datos pueden estar ya en TCP. Deja correr la tarea idle del núcleo 0 entre escrituras.
        if (written >= nextPause) {
            vTaskDelay(1);
            nextPause += PauseEveryBytes;
        }
        if (written == total) break;
        count = httpd_req_recv(request, buffer, std::min(sizeof(buffer), total - written));
    }

    // Solo cambia la partición de arranque cuando ESP-IDF ha verificado la imagen completa.
    result = esp_ota_end(handle);
    if (result != ESP_OK)
        return fail("422 Unprocessable Content", "El firmware está dañado o no es compatible.", result);
    result = esp_ota_set_boot_partition(partition);
    if (result != ESP_OK)
        return fail("500 Internal Server Error", "No se pudo seleccionar el firmware para el reinicio.", result);

    logMessage(Level::Info, "OTA", "Firmware verificado en %s. El equipo se reiniciará.", partition->label);
    json(request);
    const auto response = httpd_resp_sendstr(request, "{\"updated\":true}");
    updateState_.store(UpdateState::Restart);
    return response;
}

esp_err_t WebServer::history(httpd_req_t* request, bool csv) {
    using namespace HistoryFormat;
    const unsigned hours = historyHours(request);
    if (!hours) return reject(request, "400 Bad Request", "Periodo inválido. Use 1, 6, 12, 24 o 48 horas.");
    if (csv && hours > Config::MaxHorasCsv)
        return reject(request, "400 Bad Request", "El CSV admite periodos de hasta 24 horas.");
    if (!storage_.historyReady())
        return reject(request, "503 Service Unavailable", "Historial no disponible.");
    const uint64_t now = uptimeMs();
    const auto window = storage_.window(now, hours);
    // El mismo recorrido sirve al gráfico y al CSV. El búfer solo contiene un segmento.
    char buffer[Config::RecordsPerSegment * BytesFilaCsv];
    if (csv) {
        httpd_resp_set_type(request, "text/csv; charset=utf-8");
        httpd_resp_set_hdr(request, "Cache-Control", "no-store");
        httpd_resp_set_hdr(request, "Content-Disposition", "attachment; filename=\"historial-climatizador.csv\"");
        if (httpd_resp_sendstr_chunk(request, CabeceraCsv) != ESP_OK) return ESP_FAIL;
    } else {
        json(request);
        const int length = snprintf(buffer, sizeof(buffer), "{\"now\":%" PRIu64 ",\"samples\":[", window.now);
        if (httpd_resp_send_chunk(request, buffer, length) != ESP_OK) return ESP_FAIL;
    }

    bool first = true;
    bool complete = true;
    if (window.newestSequence) {
        const uint32_t last = addressOf(window.newestSequence).group;
        const uint32_t maxMuestras = hours * 3600u / Config::HistoryIntervalSeconds + 1;
        const uint32_t primeraMuestra = csv && window.newestSequence > maxMuestras
            ? window.newestSequence - maxMuestras + 1 : 1;
        const uint32_t primerGrupo = std::max(earliestGroup(last), addressOf(primeraMuestra).group);
        for (uint32_t group = primerGrupo; group <= last; ++group) {
            if (uptimeMs() - now >= Config::TiempoMaximoDescargaMs) return ESP_FAIL;
            Record records[Config::RecordsPerSegment]{};
            if (!storage_.readGroup(group, window.cutoff, records)) {
                if (csv) return ESP_FAIL; // Un corte del envío impide descargar un archivo incompleto.
                complete = false;
            }
            size_t used = 0;
            for (const auto& record : records) {
                if (record.sequence < primeraMuestra || record.sequence > window.newestSequence ||
                    addressOf(record.sequence).group != group || record.observed < window.cutoff ||
                    record.observed > window.now) continue;
                int length;
                if (csv) {
                    length = escribirFilaCsv(buffer + used, sizeof(buffer) - used, record);
                } else {
                    const bool water = record.flags & WaterValid;
                    length = snprintf(buffer + used, sizeof(buffer) - used,
                        "%s[%" PRIu64 ",%s,%s,%s,%s,%u]", first ? "" : ",", record.observed,
                        Epoch(record.epoch).value, Number(hasAir(record) ? record.air10 / 10.0 : NAN).value,
                        Number(water ? record.water10 / 10.0 : NAN).value,
                        Number(hasHumidity(record) ? record.humidity10 / 10.0 : NAN).value, unsigned(record.flags));
                }
                if (length < 0 || size_t(length) >= sizeof(buffer) - used) return ESP_FAIL;
                used += length;
                first = false;
            }
            if (used) {
                if (uptimeMs() - now >= Config::TiempoMaximoDescargaMs ||
                    httpd_resp_send_chunk(request, buffer, used) != ESP_OK) return ESP_FAIL;
                if (csv) vTaskDelay(1); // Deja correr al servicio de almacenamiento entre bloques.
            }
        }
    }
    if (!csv) {
        const char* end = complete ? "],\"complete\":true}" : "],\"complete\":false}";
        if (httpd_resp_sendstr_chunk(request, end) != ESP_OK) return ESP_FAIL;
    }
    return httpd_resp_send_chunk(request, nullptr, 0);
}
