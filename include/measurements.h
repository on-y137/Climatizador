#pragma once

#include "config.h"
#include <cmath>
#include <cstdint>

enum class SensorState : uint8_t {
    Waiting, Ok, Error, Offline, Stale, Retrying, Disabled
};

constexpr bool hasReading(SensorState state) {
    return state == SensorState::Ok || state == SensorState::Retrying;
}

template<typename Reading>
bool freshReading(const Reading& reading, uint64_t now, uint32_t maxAge) {
    return hasReading(reading.state) && now >= reading.lastGoodMs && now - reading.lastGoodMs <= maxAge;
}

template<typename Reading>
void recordReadFailure(Reading& reading, SensorState failure, uint64_t now, uint32_t maxAge) {
    ++reading.errors;
    if (reading.failures < Config::SensorConfirmations) ++reading.failures;
    const bool retry = reading.failures < Config::SensorConfirmations && freshReading(reading, now, maxAge);
    reading.state = retry ? SensorState::Retrying : failure;
}

struct DhtReading {
    float temperature = NAN;
    float humidity = NAN;
    uint64_t lastGoodMs = 0;
    uint32_t errors = 0;
    SensorState state = SensorState::Waiting;
    float originalHumidity = NAN;
    float originalTemperature = NAN;
    uint8_t failures = 0;
};

struct WaterReading {
    float temperature = NAN;
    uint64_t lastGoodMs = 0;
    uint32_t errors = 0;
    SensorState state = SensorState::Waiting;
    float originalTemperature = NAN;
    uint8_t failures = 0;
};

struct Measurements {
    DhtReading dht[2];
    WaterReading water;
    float air = NAN;
    float humidity = NAN;
    float highestAir = NAN;
    float highestSafetyAir = NAN;
    float highestHumidity = NAN;
    bool temperatureDisagreement = false;
    bool checkingTemperature = false;
    float humidityDifference = NAN;
    uint64_t lastAttemptMs = 0;
};

class TemperatureCheck {
public:
    void reset() { *this = {}; }

    bool update(uint64_t now, uint64_t batch, bool freshPair, float& first, float& second) {
        if (!std::isfinite(first) || !std::isfinite(second)) {
            reset();
            return false;
        }
        const bool different = std::abs(first - second) >= Config::DhtDiffTemperature;
        if (batch != lastBatch_) {
            lastBatch_ = batch;
            if (freshPair && different) {
                if (differences_ < Config::SensorConfirmations) ++differences_;
            } else if (freshPair) {
                differences_ = 0;
                acceptedAt_ = batch;
                accepted_[0] = first;
                accepted_[1] = second;
            } else if (differences_ < Config::SensorConfirmations) {
                differences_ = 0;
            }
        }
        if (!different || differences_ == Config::SensorConfirmations) return false;
        // Las lecturas nuevas se siguen usando para el corte de seguridad por sobretemperatura.
        const bool recent = acceptedAt_ && now - acceptedAt_ <= Config::DhtStaleMs;
        first = recent ? accepted_[0] : NAN;
        second = recent ? accepted_[1] : NAN;
        return true;
    }

    bool confirmed() const { return differences_ == Config::SensorConfirmations; }

private:
    uint64_t lastBatch_ = 0;
    uint64_t acceptedAt_ = 0;
    float accepted_[2]{};
    uint8_t differences_ = 0;
};
