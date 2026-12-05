#include "settings_store.h"
#include "logging.h"
#include <Preferences.h>

namespace {
// Cambia la versión si cambia la estructura guardada para evitar cargar un formato incompatible.
constexpr uint16_t SettingsVersion = 1;
constexpr char Namespace[] = "climate";
constexpr char CalibrationKey[] = "sensor_cal";
constexpr char LegacyCalibrationKey[] = "humidity_cal";
struct StoredSettings {
    uint16_t version;
    Settings settings;
};
portMUX_TYPE storeLock = portMUX_INITIALIZER_UNLOCKED;
}

void SettingsStore::begin() {
    Preferences nvs;
    nvsReady_ = nvs.begin(Namespace, false);
    if (!nvsReady_) {
        logMessage(Level::Error, "NVS", "No se pudo abrir la memoria de ajustes. Se aplican los valores iniciales.");
        return;
    }
    StoredSettings stored{};
    if (!nvs.isKey("settings")) {
        logMessage(Level::Info, "NVS", "Primera configuración. Se aplican los ajustes iniciales.");
    } else if (nvs.getBytesLength("settings") == sizeof(stored) &&
        nvs.getBytes("settings", &stored, sizeof(stored)) == sizeof(stored) &&
        stored.version == SettingsVersion && validSettings(stored.settings)) {
        settings_ = stored.settings;
        logMessage(Level::Info, "NVS", "Ajustes recuperados de la memoria.");
    } else {
        logMessage(Level::Warn, "NVS", "Ajustes guardados inválidos o versión incompatible. Se aplican los valores iniciales.");
    }
    // La calibración tiene su propia clave para conservar el formato de los objetivos guardados.
    const bool hasNewCalibration = nvs.isKey(CalibrationKey);
    const char* key = hasNewCalibration ? CalibrationKey : LegacyCalibrationKey;
    if (!nvs.isKey(key)) return;
    SensorCalibration calibration{};
    // En la versión anterior solo se guardaban las dos correcciones de humedad.
    void* destination = hasNewCalibration ? static_cast<void*>(&calibration) : calibration.humidity10;
    const size_t size = nvs.getBytesLength(key);
    const bool knownSize = hasNewCalibration
        ? size == sizeof(calibration) || size == offsetof(SensorCalibration, enabled)
        : size == sizeof(calibration.humidity10);
    if (knownSize && nvs.getBytes(key, destination, size) == size &&
        validCalibration(calibration)) {
        calibration_ = calibration;
        logMessage(Level::Info, "NVS", "Calibración recuperada de memoria.");
    } else {
        logMessage(Level::Warn, "NVS", "Calibración guardada inválida. Se aplican correcciones de cero.");
    }
}

Settings SettingsStore::current() const {
    portENTER_CRITICAL(&storeLock);
    const Settings copy = settings_;
    portEXIT_CRITICAL(&storeLock);
    return copy;
}

bool SettingsStore::available() const {
    return nvsReady_;
}

SensorCalibration SettingsStore::calibration() const {
    portENTER_CRITICAL(&storeLock);
    const auto copy = calibration_;
    portEXIT_CRITICAL(&storeLock);
    return copy;
}

SaveResult SettingsStore::save(const Settings& updated) {
    if (!nvsReady_ || !validSettings(updated)) return SaveResult::Error;
    if (sameSettings(current(), updated)) return SaveResult::Unchanged;
    const StoredSettings stored{SettingsVersion, updated};
    Preferences nvs;

    // El controlador aplica los ajustes cuando NVS confirma la escritura.
    if (!nvs.begin(Namespace, false) || nvs.putBytes("settings", &stored, sizeof(stored)) != sizeof(stored)) {
        logMessage(Level::Error, "NVS", "No se pudieron guardar los ajustes. Siguen vigentes los valores anteriores.");
        return SaveResult::Error;
    }

    portENTER_CRITICAL(&storeLock);
    settings_ = updated;
    portEXIT_CRITICAL(&storeLock);
    logMessage(Level::Info, "NVS", "Ajustes guardados desde el panel. Máxima de agua=%.1f C, aire=%.1f C, HR=%.1f%%",
               updated.water10 / 10.0, updated.air10 / 10.0, updated.humidity10 / 10.0);
    return SaveResult::Saved;
}

SaveResult SettingsStore::saveCalibration(const SensorCalibration& updated) {
    if (!nvsReady_ || !validCalibration(updated)) return SaveResult::Error;
    const auto previous = calibration();
    if (previous.humidity10[0] == updated.humidity10[0] && previous.humidity10[1] == updated.humidity10[1] &&
        previous.air10[0] == updated.air10[0] && previous.air10[1] == updated.air10[1] &&
        previous.water10 == updated.water10 && previous.enabled == updated.enabled) return SaveResult::Unchanged;

    Preferences nvs;
    if (!nvs.begin(Namespace, false) || nvs.putBytes(CalibrationKey, &updated, sizeof(updated)) != sizeof(updated)) {
        logMessage(Level::Error, "NVS", "No se pudo guardar la calibración. Se conservan las correcciones anteriores.");
        return SaveResult::Error;
    }
    portENTER_CRITICAL(&storeLock);
    calibration_ = updated;
    portEXIT_CRITICAL(&storeLock);
    logMessage(Level::Info, "NVS", "Calibración guardada. Agua %+.1f C | Interior 1 %+.1f C, %+.1f pp | Interior 2 %+.1f C, %+.1f pp | Uso=0x%02X.",
               updated.water10 / 10.0, updated.air10[0] / 10.0, updated.humidity10[0] / 10.0,
               updated.air10[1] / 10.0, updated.humidity10[1] / 10.0, unsigned(updated.enabled));
    return SaveResult::Saved;
}
