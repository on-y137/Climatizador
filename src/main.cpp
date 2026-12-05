#include <Arduino.h>
#include <driver/gpio.h>
#include <esp_system.h>
#include <esp_task_wdt.h>

#include "display.h"
#include "logging.h"
#include "pins.h"
#include "runtime.h"
#include "sensors.h"
#include "settings_store.h"
#include "storage.h"
#include "web_server.h"

namespace {
struct SalidaRele {
    gpio_num_t gpio;
    bool activaEnAlto;
    bool encendida = false;

    bool iniciar() const {
        return forzarApagado() && gpio_set_direction(gpio, GPIO_MODE_OUTPUT) == ESP_OK;
    }
    bool forzarApagado() const { return gpio_set_level(gpio, !activaEnAlto) == ESP_OK; }
    bool aplicar(bool encender) {
        if (encendida == encender) return true;
        if (gpio_set_level(gpio, encender == activaEnAlto) != ESP_OK) return false;
        encendida = encender;
        return true;
    }
};

SalidaRele releCalentador{static_cast<gpio_num_t>(Pines::GpioReleCalentadorAgua), Pines::ReleCalentadorActivoEnAlto};
SalidaRele releVentilador{static_cast<gpio_num_t>(Pines::GpioReleVentilador), Pines::ReleVentiladorActivoEnAlto};

Sensors sensors;
Controller controller;
SettingsStore settings;
Storage storage;
Display display;
WebServer web(settings, storage, display);
bool salidasDisponibles = false;
bool watchdog = false;

const char* resetCause(esp_reset_reason_t reason) {
    switch (reason) {
        case ESP_RST_POWERON: return "encendido";
        case ESP_RST_EXT: return "reinicio externo";
        case ESP_RST_SW: return "reinicio por software";
        case ESP_RST_PANIC: return "error de ejecucion";
        case ESP_RST_INT_WDT:
        case ESP_RST_TASK_WDT:
        case ESP_RST_WDT: return "watchdog";
        case ESP_RST_BROWNOUT: return "caida de tension";
        default: return "otra causa";
    }
}

void logControl(const Snapshot& snapshot) {
    const auto& c = snapshot.control;
    const auto& m = snapshot.measurements;
    const auto s = settings.current();
    char air[12] = "--", humidity[12] = "--", water[12] = "--";
    if (std::isfinite(m.air)) snprintf(air, sizeof(air), "%.1f", m.air);
    if (std::isfinite(m.humidity)) snprintf(humidity, sizeof(humidity), "%.1f", m.humidity);
    if (hasReading(m.water.state)) snprintf(water, sizeof(water), "%.1f", m.water.temperature);
    const auto description = describeControl(c.mode);
    logMessage(description.warning ? Level::Warn : Level::Info, "CONTROL",
               "Calentador %s | Ventilador %s | %s | aire %s/%.1f C, HR %s/%.1f%%, agua %s/%.1f C",
               c.heating ? "ENCENDIDO" : "APAGADO", c.ventilating ? "ENCENDIDO" : "APAGADO",
               description.reason, air, s.air10 / 10.0,
               humidity, s.humidity10 / 10.0, water, s.water10 / 10.0);
}

void logDiagnostics(const Measurements& m) {
    for (unsigned i = 0; i < 2; ++i) {
        const auto& dht = m.dht[i];
        if (hasReading(dht.state))
            logMessage(Level::Info, "SENSORES", "DHT22 #%u T=%.1f C, HR=%.1f%% (original %.1f%%), estado=%s, errores=%lu",
                       i + 1, dht.temperature, dht.humidity, dht.originalHumidity, sensorName(dht.state),
                       static_cast<unsigned long>(dht.errors));
        else
            logMessage(Level::Info, "SENSORES", "DHT22 #%u estado=%s, errores=%lu",
                       i + 1, sensorName(dht.state), static_cast<unsigned long>(dht.errors));
    }
    if (hasReading(m.water.state))
        logMessage(Level::Info, "SENSORES", "DS18B20 T=%.1f C, estado=%s, errores=%lu",
                   m.water.temperature, sensorName(m.water.state), static_cast<unsigned long>(m.water.errors));
    else
        logMessage(Level::Info, "SENSORES", "DS18B20 estado=%s, errores=%lu",
                   sensorName(m.water.state), static_cast<unsigned long>(m.water.errors));
    logMessage(Level::Info, "SISTEMA", "Heap libre=%u B, minimo=%u B | LCD=%s | LittleFS=%s | historial=%s",
               ESP.getFreeHeap(), ESP.getMinFreeHeap(), display.available() ? "ok" : "sin respuesta",
               storage.filesystemReady() ? "montado" : "sin montar", storage.healthy() ? "ok" : "no disponible");
}

void serviceTask(void*) {
    uint64_t nextReport = uptimeMs() + 4000; // Deja tiempo para las primeras lecturas.
    ControlResult previous;
    bool previousDegraded = false;
    bool previousHumidityWarning = false;
    for (;;) {
        const uint64_t now = uptimeMs();
        const auto snapshot = readSnapshot();
        const auto& c = snapshot.control;
        const auto& m = snapshot.measurements;
        const bool reportDue = now >= nextReport;
        if (reportDue || c.mode != previous.mode || c.heating != previous.heating ||
            c.ventilating != previous.ventilating) logControl(snapshot);
        if (c.unmet && !previous.unmet)
            logMessage(Level::Warn, "CONTROL", "Demanda de temperatura o humedad sostenida durante %lu min.",
                       static_cast<unsigned long>(Config::DemandWarningMs / 60000));
        const bool degraded = hasReading(m.dht[0].state) != hasReading(m.dht[1].state);
        if (degraded && !previousDegraded)
            logMessage(Level::Warn, "CONTROL", "El promedio interior usa el unico DHT22 con lectura valida.");
        if (c.mode == ControlMode::SensorDisagreement && c.mode != previous.mode)
            logMessage(Level::Warn, "SENSORES", "Diferencia de temperatura entre DHT22: %.1f C.",
                       std::abs(m.dht[0].temperature - m.dht[1].temperature));
        const bool humidityWarning = m.humidityDifference >= Config::AvisoDiferenciaHumedadPp;
        if (humidityWarning && !previousHumidityWarning)
            logMessage(Level::Info, "SENSORES", "Diferencia de humedad entre extremos: %.1f puntos. Se usa el promedio.",
                       m.humidityDifference);
        if (reportDue) {
            logDiagnostics(m);
            nextReport = now + Config::DiagnosticsMs;
        }
        previous = c;
        previousDegraded = degraded;
        previousHumidityWarning = humidityWarning;
        web.tick(now);
        storage.tick(uptimeMs());
        vTaskDelay(pdMS_TO_TICKS(100));
    }
}

void displayTask(void*) {
    for (;;) {
        display.tick(uptimeMs(), readSnapshot().measurements);
        vTaskDelay(pdMS_TO_TICKS(100));
    }
}
}

void setup() {
    // Precarga el nivel inactivo antes de habilitar el GPIO de salida.
    const bool calentadorListo = releCalentador.iniciar();
    const bool ventiladorListo = releVentilador.iniciar();
    salidasDisponibles = calentadorListo && ventiladorListo;

    Serial.begin(Config::SerialBaud);
    const auto reset = esp_reset_reason();
    logMessage(Level::Info, "ARRANQUE", "Climatizador v%s | esp32dev / %s | flash=%u B | causa=%s (%d)",
               Config::Firmware, ESP.getChipModel(), ESP.getFlashChipSize(), resetCause(reset), int(reset));
    logMessage(Level::Info, "GPIO", "DHT22 #1 DATA=%d, DHT22 #2 DATA=%d, DS18B20 DQ=%d, LCD SDA=%d SCL=%d (0x%02X)",
               Pines::GpioDatosDhtInterior1, Pines::GpioDatosDhtInterior2, Pines::GpioDatosSondaAgua, Pines::GpioSdaPantalla,
               Pines::GpioSclPantalla, unsigned(Pines::DireccionI2cPantalla));
    logMessage(salidasDisponibles ? Level::Info : Level::Error, "GPIO",
               "Relé del calentador GPIO%d: %s. Relé del ventilador GPIO%d: %s.",
               Pines::GpioReleCalentadorAgua, calentadorListo ? "apagado" : "falla",
               Pines::GpioReleVentilador, ventiladorListo ? "apagado" : "falla");

    settings.begin();
    web.begin();
    const auto s = settings.current();
    logMessage(Level::Info, "CONTROL", "Objetivos iniciales aire=%.1f C, HR=%.1f%%, máxima de agua=%.1f C.",
               s.air10 / 10.0, s.humidity10 / 10.0, s.water10 / 10.0);
    sensors.begin(uptimeMs());

    // El control de los relés sigue en loop. La red, el historial y el LCD corren en tareas aparte.
    if (xTaskCreatePinnedToCore(serviceTask, "climate_service", 6144, nullptr, 2, nullptr, 0) != pdPASS)
        logMessage(Level::Error, "ARRANQUE", "No se pudo crear la tarea de Wi-Fi, historial y diagnosticos.");
    if (xTaskCreatePinnedToCore(displayTask, "climate_lcd", 3072, nullptr, 1, nullptr, 0) != pdPASS)
        logMessage(Level::Error, "ARRANQUE", "No se pudo crear la tarea del LCD.");
    watchdog = esp_task_wdt_status(nullptr) == ESP_OK || esp_task_wdt_add(nullptr) == ESP_OK;
    if (!watchdog) logMessage(Level::Warn, "ARRANQUE", "El watchdog de la tarea de control no se pudo habilitar.");
}

void loop() {
    const auto calibration = settings.calibration();
    sensors.tick(uptimeMs(), calibration);
    const auto now = uptimeMs();
    const auto measurements = sensors.current(now, calibration);
    const bool actualizando = web.updateInProgress();
    ControlResult decision;
    if (salidasDisponibles) {
        decision = actualizando ? controller.pauseForUpdate(now) :
                                   controller.update(now, measurements, settings.current());
        // Los dos relés pueden estar activos únicamente al calentar por frío y ventilar por humedad.
        const bool ambos = decision.heating && decision.ventilating;
        salidasDisponibles = (!ambos || decision.mode == ControlMode::HeatingAndDrying) &&
            (decision.heating || releCalentador.aplicar(false)) &&
            (decision.ventilating || releVentilador.aplicar(false)) &&
            releVentilador.aplicar(decision.ventilating) && releCalentador.aplicar(decision.heating);
    }
    if (!salidasDisponibles) {
        releCalentador.forzarApagado();
        releVentilador.forzarApagado();
        decision = {ControlMode::RelayFault, false, false, false, false};
    }
    publishSnapshot({measurements, decision});
    if (actualizando && salidasDisponibles) web.confirmRelaysOff();
    if (watchdog) esp_task_wdt_reset();
    delay(25);
}
