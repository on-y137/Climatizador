#pragma once

#include "config.h"
#include <cstddef>

// Las temperaturas y la humedad se guardan en décimas (300 equivale a 30,0 °C en el agua).
// Los valores guardados en NVS prevalecen sobre estos valores de fábrica.
struct Settings {
    uint16_t water10 = 300;
    uint16_t air10 = 270;
    uint16_t humidity10 = 800;
    uint16_t waterHysteresis10 = 5;
    uint16_t airHysteresis10 = 5;
    uint16_t humidityHysteresis10 = 20;
    uint16_t legacyMaxOnSeconds = 1800; // Conserva el formato de los ajustes guardados en NVS.
};

bool validSettings(const Settings& settings);
bool sameSettings(const Settings& a, const Settings& b);

enum SensorChannel : uint16_t {
    Humidity1 = 1, Humidity2 = 2, Air1 = 4, Air2 = 8, Water = 16, AllChannels = 31
};

struct SensorCalibration {
    int16_t humidity10[2] = {};
    int16_t air10[2] = {};
    int16_t water10 = 0;
    uint16_t enabled = AllChannels;

    bool uses(SensorChannel channel) const { return (enabled & channel) != 0; }
};

bool validCalibration(const SensorCalibration& calibration);

enum class JsonResult { Ok, Invalid, OutOfRange };
JsonResult parseTargets(const char* input, size_t length, Settings& settings);
JsonResult parseCalibration(const char* input, size_t length, SensorCalibration& calibration);
JsonResult parseClock(const char* input, size_t length, uint32_t& epoch);
