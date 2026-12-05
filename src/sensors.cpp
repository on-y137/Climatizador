#include "sensors.h"
#include "config.h"
#include "logging.h"
#include "runtime.h"
#include <algorithm>

namespace {
constexpr uint8_t Ds18b20Family = 0x28;
constexpr uint8_t ConvertTemperature = 0x44;
constexpr uint8_t ReadScratchpad = 0xBE;
constexpr SensorChannel AirChannels[] = {Air1, Air2};
constexpr SensorChannel HumidityChannels[] = {Humidity1, Humidity2};

bool within(float value, float min, float max) {
    return std::isfinite(value) && value >= min && value <= max;
}
}

void Sensors::begin(uint64_t now) {
    dht1_.begin();
    dht2_.begin();
    bus_.begin(Pines::GpioDatosSondaAgua);
    nextDht_ = now + Config::DhtIntervalMs;
    nextWater_ = now;
    logMessage(Level::Info, "SENSORES", "Esperando primeras muestras. DHT22 cada %lu ms y DS18B20 cada %lu ms.",
               static_cast<unsigned long>(Config::DhtIntervalMs), static_cast<unsigned long>(Config::WaterIntervalMs));
}

void Sensors::sampleDht(DHT& device, unsigned index, bool useTemperature, bool useHumidity) {
    auto& sample = readings_.dht[index];
    if (!useTemperature && !useHumidity) {
        sample.state = SensorState::Waiting;
        return;
    }
    // La biblioteca hace una sola adquisición y reutiliza la trama al pedir la humedad.
    const float temperature = device.readTemperature();
    const float humidity = device.readHumidity();
    if ((!useTemperature || within(temperature, -40, 80)) && (!useHumidity || within(humidity, 0, 100))) {
        sample.temperature = useTemperature ? temperature : NAN;
        sample.humidity = useHumidity ? humidity : NAN;
        sample.lastGoodMs = uptimeMs();
        if (sample.state != SensorState::Ok)
            logMessage(Level::Info, "SENSORES", "DHT22 #%u confirma una lectura válida.", index + 1);
        sample.state = SensorState::Ok;
        sample.failures = 0;
    } else {
        const auto previous = sample.state;
        recordReadFailure(sample, SensorState::Offline, uptimeMs(), Config::DhtStaleMs);
        if (previous != sample.state)
            logMessage(Level::Warn, "SENSORES", "DHT22 #%u fallo de lectura. %s (errores acumulados=%lu).",
                       index + 1, sample.state == SensorState::Retrying ? "Se conserva la ultima lectura" : sensorName(sample.state),
                       static_cast<unsigned long>(sample.errors));
    }
}

bool Sensors::startConversion() {
    if (!foundWater_) {
        bus_.reset_search();
        if (!bus_.search(rom_) || rom_[0] != Ds18b20Family || OneWire::crc8(rom_, 7) != rom_[7])
            return false;
        foundWater_ = true;
    }
    if (!bus_.reset()) return false;
    bus_.select(rom_);
    // La conversión se inicia aquí y se recoge más tarde para no detener el ciclo de control.
    bus_.write(ConvertTemperature); // Alimentación por VDD, sin modo parásito.
    conversionDone_ = uptimeMs() + Config::WaterConversionMs;
    return true;
}

void Sensors::waterError(SensorState state, const char* reason) {
    auto& sample = readings_.water;
    const auto previous = sample.state;
    const auto now = uptimeMs();
    recordReadFailure(sample, state, now, Config::WaterStaleMs);
    if (previous != sample.state)
        logMessage(Level::Warn, "SENSORES", "DS18B20 fallo de lectura. %s. %s (errores acumulados=%lu).", reason,
                   sample.state == SensorState::Retrying ? "Se conserva la ultima lectura" : sensorName(sample.state),
                   static_cast<unsigned long>(sample.errors));
    readings_.lastAttemptMs = now;
    foundWater_ = false; // Vuelve a identificar la sonda en el próximo ciclo.
}

void Sensors::sampleWater() {
    if (!bus_.read_bit()) {
        waterError(SensorState::Error, "La conversion no termino");
        return;
    }
    if (!bus_.reset()) {
        waterError(SensorState::Offline, "No responde en el bus 1-Wire");
        return;
    }
    bus_.select(rom_);
    bus_.write(ReadScratchpad);
    uint8_t bytes[9];
    bus_.read_bytes(bytes, sizeof(bytes));
    const auto raw = static_cast<int16_t>((static_cast<uint16_t>(bytes[1]) << 8) | bytes[0]);
    const float value = raw / 16.0f;
    if (OneWire::crc8(bytes, 8) != bytes[8] || (bytes[4] & 0x9F) != 0x1F) {
        waterError(SensorState::Error, "Trama 1-Wire con CRC o configuracion invalida");
        return;
    }
    // 85 °C es el valor inicial que contiene el registro al encenderse.
    if (raw == 0x0550 || !within(value, -55, 125)) {
        waterError(SensorState::Error, "Lectura inicial de 85 C o fuera de rango");
        return;
    }
    auto& sample = readings_.water;
    if (sample.state != SensorState::Ok)
        logMessage(Level::Info, "SENSORES", "DS18B20 responde. Agua=%.1f C", value);
    sample.temperature = value;
    sample.lastGoodMs = uptimeMs();
    sample.state = SensorState::Ok;
    sample.failures = 0;
    readings_.lastAttemptMs = sample.lastGoodMs;
}

void Sensors::tick(uint64_t now, const SensorCalibration& calibration) {
    if (!calibration.uses(Water)) {
        conversionDone_ = 0;
        foundWater_ = false;
        nextWater_ = now;
        readings_.water.state = SensorState::Waiting;
    }
    if (conversionDone_ && now >= conversionDone_) {
        conversionDone_ = 0;
        sampleWater();
    }
    if (calibration.uses(Water) && !conversionDone_ && now >= nextWater_) {
        nextWater_ = now + Config::WaterIntervalMs;
        if (!startConversion()) waterError(SensorState::Offline, "No se encontro una sonda valida en el bus 1-Wire");
    }
    if (now >= nextDht_) {
        sampleDht(dht1_, 0, calibration.uses(Air1), calibration.uses(Humidity1));
        sampleDht(dht2_, 1, calibration.uses(Air2), calibration.uses(Humidity2));
        dhtAttempt_ = uptimeMs();
        if (calibration.enabled & (Air1 | Air2 | Humidity1 | Humidity2)) readings_.lastAttemptMs = dhtAttempt_;
        nextDht_ = dhtAttempt_ + Config::DhtIntervalMs;
    }
}

Measurements Sensors::current(uint64_t now, const SensorCalibration& calibration) {
    if ((calibration.enabled & (Air1 | Air2)) != (previousCalibration_.enabled & (Air1 | Air2)) ||
        calibration.air10[0] != previousCalibration_.air10[0] ||
        calibration.air10[1] != previousCalibration_.air10[1]) temperatureCheck_.reset();
    previousCalibration_ = calibration;
    auto result = readings_;
    unsigned humidityCount = 0;
    float sumTemperature = 0;
    float sumHumidity = 0;
    for (unsigned i = 0; i < 2; ++i) {
        auto& sample = result.dht[i];
        const bool useTemperature = calibration.uses(AirChannels[i]);
        const bool useHumidity = calibration.uses(HumidityChannels[i]);
        if (!useTemperature && !useHumidity) sample.state = SensorState::Disabled;
        else if (hasReading(sample.state) && !freshReading(sample, now, Config::DhtStaleMs))
            sample.state = SensorState::Stale;
        if (!hasReading(sample.state)) {
            sample.temperature = sample.humidity = NAN;
            continue;
        }
        if (useTemperature && std::isfinite(sample.temperature)) {
            sample.originalTemperature = sample.temperature;
            sample.temperature += calibration.air10[i] / 10.0f;
            result.highestSafetyAir = std::fmax(result.highestSafetyAir, sample.temperature);
        } else {
            sample.temperature = NAN;
        }
        if (useHumidity && std::isfinite(sample.humidity)) {
            sample.originalHumidity = sample.humidity;
            sample.humidity = std::clamp(sample.originalHumidity + calibration.humidity10[i] / 10.0f, 0.0f, 100.0f);
            ++humidityCount;
            sumHumidity += sample.humidity;
            result.highestHumidity = std::fmax(result.highestHumidity, sample.humidity);
        } else {
            sample.humidity = NAN;
        }
    }
    const bool freshPair = result.dht[0].state == SensorState::Ok && result.dht[1].state == SensorState::Ok;
    result.checkingTemperature = temperatureCheck_.update(now, dhtAttempt_, freshPair,
        result.dht[0].temperature, result.dht[1].temperature);
    result.temperatureDisagreement = temperatureCheck_.confirmed();
    unsigned temperatureCount = 0;
    for (const auto& sample : result.dht) {
        if (!std::isfinite(sample.temperature)) continue;
        ++temperatureCount;
        sumTemperature += sample.temperature;
        result.highestAir = std::fmax(result.highestAir, sample.temperature);
    }
    if (temperatureCount) result.air = sumTemperature / temperatureCount;
    if (humidityCount) result.humidity = sumHumidity / humidityCount;
    if (humidityCount == 2) {
        result.humidityDifference = std::abs(result.dht[0].humidity - result.dht[1].humidity);
    }
    if (!calibration.uses(Water)) {
        result.water = {};
        result.water.state = SensorState::Disabled;
        return result;
    }
    if (hasReading(result.water.state) && !freshReading(result.water, now, Config::WaterStaleMs))
        result.water.state = SensorState::Stale;
    if (hasReading(result.water.state)) result.water.originalTemperature = result.water.temperature;
    result.water.temperature += calibration.water10 / 10.0f;
    return result;
}
