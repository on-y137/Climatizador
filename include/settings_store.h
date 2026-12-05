#pragma once

#include "validation.h"

enum class SaveResult { Saved, Unchanged, Error };

class SettingsStore {
public:
    void begin();
    Settings current() const;
    SensorCalibration calibration() const;
    SaveResult save(const Settings& updated);
    SaveResult saveCalibration(const SensorCalibration& updated);
    bool available() const;

private:
    Settings settings_;
    SensorCalibration calibration_;
    bool nvsReady_ = false;
};
