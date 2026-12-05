#include "validation.h"

#include <cmath>
#include <cstdlib>
#include <cstring>

namespace {
bool inRange(int value, Config::Range range) {
    return value >= range.min * 10 && value <= range.max * 10;
}

// Ajustes y reloj aceptan un objeto plano con claves conocidas y valores numéricos.
class NumericObject {
public:
    NumericObject(const char* source, size_t length) : next_(source), end_(source + length) {}

    bool parse(const char* const names[], unsigned count, double values[]) {
        if (!take('{')) return false;
        unsigned seen = 0;
        for (unsigned member = 0; member < count; ++member) {
            if (member && !take(',')) return false;
            if (!take('"')) return false;

            const char* begin = next_;
            while (next_ < end_ && ((*next_ >= 'a' && *next_ <= 'z') ||
                                    (*next_ >= '0' && *next_ <= '9'))) ++next_;
            const size_t length = next_ - begin;
            if (next_ == end_ || *next_++ != '"') return false;

            unsigned field = 0;
            while (field < count && (strlen(names[field]) != length ||
                                    memcmp(begin, names[field], length) != 0)) ++field;
            if (field == count || (seen & (1u << field))) return false;
            if (!take(':') || !number(values[field])) return false;
            seen |= 1u << field;
        }
        if (!take('}')) return false;
        spaces();
        return next_ == end_;
    }

private:
    void spaces() {
        while (next_ < end_ && (*next_ == ' ' || *next_ == '\n' ||
                                *next_ == '\r' || *next_ == '\t')) ++next_;
    }

    bool take(char token) {
        spaces();
        if (next_ == end_ || *next_ != token) return false;
        ++next_;
        return true;
    }

    bool digits() {
        const char* begin = next_;
        while (next_ < end_ && *next_ >= '0' && *next_ <= '9') ++next_;
        return next_ != begin;
    }

    bool number(double& result) {
        spaces();
        if (next_ == end_) return false;
        const char* begin = next_;
        if (*next_ == '-') ++next_;
        if (next_ != end_ && *next_ == '0') ++next_;
        else if (!digits()) return false;

        if (next_ != end_ && *next_ == '.') {
            ++next_;
            if (!digits()) return false;
        }
        if (next_ != end_ && (*next_ == 'e' || *next_ == 'E')) {
            ++next_;
            if (next_ != end_ && (*next_ == '+' || *next_ == '-')) ++next_;
            if (!digits()) return false;
        }

        char token[32];
        const size_t length = next_ - begin;
        if (length >= sizeof(token)) return false;
        memcpy(token, begin, length);
        token[length] = '\0';
        result = strtod(token, nullptr);
        return true;
    }

    const char* next_;
    const char* end_;
};

template<typename Integer>
bool tenths(double value, Config::Range range, Integer& result) {
    if (!std::isfinite(value) || value < range.min || value > range.max) return false;
    const double rounded = std::round(value * 10);
    if (std::abs(value * 10 - rounded) > 1e-7) return false;
    result = static_cast<Integer>(rounded);
    return true;
}
}

bool validSettings(const Settings& s) {
    return inRange(s.water10, Config::WaterTarget) &&
           inRange(s.air10, Config::AirTarget) &&
           inRange(s.humidity10, Config::HumidityTarget) &&
           s.waterHysteresis10 >= 2 && s.waterHysteresis10 <= 20 &&
           s.airHysteresis10 >= 2 && s.airHysteresis10 <= 20 &&
           s.humidityHysteresis10 >= 5 && s.humidityHysteresis10 <= 50;
}

bool sameSettings(const Settings& a, const Settings& b) {
    return a.water10 == b.water10 && a.air10 == b.air10 && a.humidity10 == b.humidity10 &&
           a.waterHysteresis10 == b.waterHysteresis10 &&
           a.airHysteresis10 == b.airHysteresis10 &&
           a.humidityHysteresis10 == b.humidityHysteresis10;
}

bool validCalibration(const SensorCalibration& calibration) {
    return inRange(calibration.humidity10[0], Config::HumidityCorrection) &&
           inRange(calibration.humidity10[1], Config::HumidityCorrection) &&
           inRange(calibration.air10[0], Config::TemperatureCorrection) &&
           inRange(calibration.air10[1], Config::TemperatureCorrection) &&
           inRange(calibration.water10, Config::TemperatureCorrection) &&
           calibration.enabled <= AllChannels;
}

JsonResult parseTargets(const char* input, size_t length, Settings& settings) {
    const char* const fields[] = {"water", "air", "humidity"};
    double values[3] = {};
    if (length > Config::MaxJsonBody || !NumericObject(input, length).parse(fields, 3, values))
        return JsonResult::Invalid;

    Settings updated = settings;
    if (!tenths(values[0], Config::WaterTarget, updated.water10) ||
        !tenths(values[1], Config::AirTarget, updated.air10) ||
        !tenths(values[2], Config::HumidityTarget, updated.humidity10) ||
        !validSettings(updated)) return JsonResult::OutOfRange;

    settings = updated;
    return JsonResult::Ok;
}

JsonResult parseCalibration(const char* input, size_t length, SensorCalibration& calibration) {
    if (length > Config::MaxJsonBody) return JsonResult::Invalid;
    const char* const fields[] = {"dht1", "dht2", "temp1", "temp2", "water", "enabled"};
    double values[6] = {};
    const bool withEnabled = NumericObject(input, length).parse(fields, 6, values);
    const bool allValues = withEnabled || NumericObject(input, length).parse(fields, 5, values);
    // Las solicitudes anteriores solo modifican las dos correcciones de humedad.
    if (!allValues && !NumericObject(input, length).parse(fields, 2, values))
        return JsonResult::Invalid;
    SensorCalibration updated = calibration;
    if (!tenths(values[0], Config::HumidityCorrection, updated.humidity10[0]) ||
        !tenths(values[1], Config::HumidityCorrection, updated.humidity10[1]))
        return JsonResult::OutOfRange;
    if (allValues && (!tenths(values[2], Config::TemperatureCorrection, updated.air10[0]) ||
                      !tenths(values[3], Config::TemperatureCorrection, updated.air10[1]) ||
                      !tenths(values[4], Config::TemperatureCorrection, updated.water10)))
        return JsonResult::OutOfRange;
    if (withEnabled) {
        if (!std::isfinite(values[5]) || values[5] < 0 || values[5] > AllChannels ||
            std::floor(values[5]) != values[5]) return JsonResult::OutOfRange;
        updated.enabled = static_cast<uint16_t>(values[5]);
    }
    calibration = updated;
    return JsonResult::Ok;
}

JsonResult parseClock(const char* input, size_t length, uint32_t& epoch) {
    const char* const fields[] = {"epoch"};
    double value = 0;
    if (length > Config::MaxJsonBody || !NumericObject(input, length).parse(fields, 1, &value))
        return JsonResult::Invalid;
    if (!std::isfinite(value) || value < Config::EpochMin || value >= Config::EpochMax ||
        std::floor(value) != value) return JsonResult::OutOfRange;
    epoch = static_cast<uint32_t>(value);
    return JsonResult::Ok;
}
