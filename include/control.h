#pragma once

#include "measurements.h"
#include "validation.h"

enum class ControlMode : uint8_t {
    Recovering, RelayFault, SettingsFault, WaterFault, InteriorFault, SensorDisagreement,
    WaterOverheat, AirOverheat, WaterCeiling, AirMargin, HumidityMargin,
    MinimumOff, HeatingBoth, HeatingAir, HeatingHumidity,
    MinimumOn, InBand, FanCooling, FanDrying, FanWaiting, FirmwareUpdate, HeatingAndDrying, WaterDisabled
};

struct ControlResult {
    ControlMode mode = ControlMode::Recovering;
    bool heating = false;
    bool unmet = false;
    bool needsAir = false;
    bool needsHumidity = false;
    bool ventilating = false;
};

class Controller {
public:
    ControlResult update(uint64_t now, const Measurements& readings, const Settings& settings);
    ControlResult pauseForUpdate(uint64_t now);
    bool heating() const { return heating_; }

private:
    ControlResult set(uint64_t now, bool heating, ControlMode mode, bool ventilating = false);
    bool heating_ = false;
    bool needsAir_ = false;
    bool needsHumidity_ = false;
    bool waterLimited_ = false;
    bool airLimited_ = false;
    bool humidityLimited_ = false;
    bool hotRoom_ = false;
    bool humidRoom_ = false;
    bool localDrying_ = false;
    bool ventilating_ = false;
    bool unmet_ = false;
    uint64_t changedAt_ = 0;
    uint64_t safeSince_ = 0;
    uint64_t demandSince_ = 0;
    uint64_t fanChangedAt_ = 0;
    Settings previous_{};
};

struct ControlDescription {
    const char* code;
    const char* reason;
    bool warning;
};

ControlDescription describeControl(ControlMode mode);
