#pragma once

#include "measurements.h"
#include <Arduino.h>
#include <DHT.h>
#include <OneWire.h>

#include "pins.h"
#include "validation.h"

class Sensors {
public:
    void begin(uint64_t now);
    void tick(uint64_t now, const SensorCalibration& calibration);
    Measurements current(uint64_t now, const SensorCalibration& calibration);

private:
    void sampleDht(DHT& device, unsigned index, bool useTemperature, bool useHumidity);
    void sampleWater();
    bool startConversion();
    void waterError(SensorState state, const char* reason);
    DHT dht1_{Pines::GpioDatosDhtInterior1, DHT22};
    DHT dht2_{Pines::GpioDatosDhtInterior2, DHT22};
    OneWire bus_;
    Measurements readings_;
    uint64_t nextDht_ = 0;
    uint64_t nextWater_ = 0;
    uint64_t conversionDone_ = 0;
    uint8_t rom_[8] = {};
    bool foundWater_ = false;
    uint64_t dhtAttempt_ = 0;
    TemperatureCheck temperatureCheck_;
    SensorCalibration previousCalibration_;
};
