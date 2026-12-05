#include "control.h"

namespace {
bool wantsHeat(bool previous, float reading, float target, float hysteresis) {
    return reading < (previous ? target : target - hysteresis);
}

// Después de alcanzar un límite, exige un margen de retorno antes de liberarlo.
bool atCeiling(bool previous, float reading, float ceiling, float hysteresis) {
    return reading >= (previous ? ceiling - hysteresis : ceiling);
}
}

ControlResult Controller::set(uint64_t now, bool heating, ControlMode mode, bool ventilating) {
    if (heating_ != heating) {
        changedAt_ = now;
        heating_ = heating;
    }
    if (ventilating_ != ventilating) {
        fanChangedAt_ = now;
        ventilating_ = ventilating;
    }
    return {mode, heating_, unmet_, needsAir_, needsHumidity_, ventilating_};
}

ControlResult Controller::pauseForUpdate(uint64_t now) {
    // Conserva las pausas de seguridad y registra el apagado de las salidas.
    safeSince_ = demandSince_ = 0;
    needsAir_ = needsHumidity_ = unmet_ = false;
    return set(now, false, ControlMode::FirmwareUpdate);
}

ControlResult Controller::update(uint64_t now, const Measurements& m, const Settings& s) {
    if (!sameSettings(s, previous_)) {
        previous_ = s;
        needsAir_ = needsHumidity_ = false;
        waterLimited_ = airLimited_ = humidityLimited_ = false;
        hotRoom_ = humidRoom_ = localDrying_ = false;
        demandSince_ = 0;
        unmet_ = false;
    }

    const bool waitingForInterior = m.dht[0].state == SensorState::Waiting && m.dht[1].state == SensorState::Waiting;
    if (m.water.state == SensorState::Waiting || (m.water.state == SensorState::Ok && waitingForInterior)) {
        safeSince_ = 0;
        return set(now, false, ControlMode::Recovering);
    }

    // Una falla o sobretemperatura puede apagar el calentador antes del tiempo mínimo.
    const bool firstDhtUsable = freshReading(m.dht[0], now, Config::DhtStaleMs);
    const bool secondDhtUsable = freshReading(m.dht[1], now, Config::DhtStaleMs);
    const bool interiorAvailable = firstDhtUsable || secondDhtUsable;
    const bool airValid = interiorAvailable && std::isfinite(m.air) && std::isfinite(m.highestAir);
    const bool humidityValid = interiorAvailable && std::isfinite(m.humidity) && std::isfinite(m.highestHumidity);
    const float waterTarget = s.water10 / 10.0f;
    const float airTarget = s.air10 / 10.0f;
    const float waterSafetyMax = std::fmax(Config::WaterSafetyBase, waterTarget + Config::WaterSafetyMargin);
    const float airSafetyMax = std::fmax(Config::AirSafetyBase, airTarget + Config::AirSafetyMargin);
    const bool hotEmergency = interiorAvailable && !m.temperatureDisagreement &&
        std::fmax(m.highestAir, m.highestSafetyAir) >= airSafetyMax;
    ControlMode fault = ControlMode::Recovering;
    if (!validSettings(s))
        fault = ControlMode::SettingsFault;
    else if (m.water.state == SensorState::Disabled)
        fault = ControlMode::WaterDisabled;
    else if (!freshReading(m.water, now, Config::WaterStaleMs) || !std::isfinite(m.water.temperature))
        fault = ControlMode::WaterFault;
    else if (m.water.temperature >= waterSafetyMax)
        fault = ControlMode::WaterOverheat;
    else if (m.temperatureDisagreement)
        fault = ControlMode::SensorDisagreement;
    else if (hotEmergency)
        fault = ControlMode::AirOverheat;
    else if (!airValid)
        fault = ControlMode::InteriorFault;

    if (fault != ControlMode::Recovering) {
        safeSince_ = demandSince_ = 0;
        needsAir_ = needsHumidity_ = unmet_ = false;
        if (fault == ControlMode::SettingsFault) {
            hotRoom_ = humidRoom_ = localDrying_ = false;
            return set(now, false, fault);
        }
    } else if (!safeSince_) {
        safeSince_ = now;
    }

    const bool recovered = safeSince_ && now - safeSince_ >= Config::SensorRecoveryMs;
    if (fault == ControlMode::Recovering && !recovered && !ventilating_)
        return set(now, false, ControlMode::Recovering);

    const float humidityTarget = s.humidity10 / 10.0f;
    const float airHysteresis = s.airHysteresis10 / 10.0f;
    const float humidityHysteresis = s.humidityHysteresis10 / 10.0f;
    needsAir_ = fault == ControlMode::Recovering && airValid && wantsHeat(needsAir_, m.air, airTarget, airHysteresis);
    needsHumidity_ = fault == ControlMode::Recovering && humidityValid &&
        wantsHeat(needsHumidity_, m.humidity, humidityTarget, humidityHysteresis);
    if (needsAir_ || needsHumidity_) {
        if (!demandSince_) demandSince_ = now;
        unmet_ = now - demandSince_ >= Config::DemandWarningMs;
    } else {
        demandSince_ = 0;
        unmet_ = false;
    }

    waterLimited_ = atCeiling(waterLimited_, m.water.temperature, waterTarget,
                              s.waterHysteresis10 / 10.0f);
    airLimited_ = atCeiling(airLimited_, m.highestAir, airTarget + Config::AirMargin,
                            airHysteresis);
    // Los extremos pueden tener distinta humedad. La regulación normal usa el promedio.
    humidityLimited_ = humidityValid && atCeiling(humidityLimited_, m.humidity,
                                std::fmin(Config::HumidityCeiling, humidityTarget + Config::HumidityMargin),
                                humidityHysteresis);

    const uint64_t timeInState = now - changedAt_;

    hotRoom_ = airValid && !m.temperatureDisagreement &&
        atCeiling(hotRoom_, m.highestAir, airTarget + Config::MargenTemperaturaVentilador, airHysteresis);
    const bool localHumidityLimit = humidityValid && m.highestHumidity >= Config::HumidityCeiling;
    const bool chamberHumidityLimit = humidityValid && m.humidity >= Config::HumidityCeiling;
    const float dryingMargin = needsAir_ ? Config::HumidityMargin : Config::MargenHumedadVentilador;
    humidRoom_ = humidityValid && atCeiling(humidRoom_, m.humidity,
        std::fmin(Config::HumidityCeiling, humidityTarget + dryingMargin), humidityHysteresis);
    // El promedio y el máximo local entran y salen de sus bandas por separado.
    localDrying_ = humidityValid && atCeiling(localDrying_, m.highestHumidity,
        Config::HumidityCeiling, humidityHysteresis);
    const bool needsDrying = humidRoom_ || localDrying_;
    const bool fanReady = ventilating_ || now - fanChangedAt_ >= Config::ReposoMinimoVentiladorMs;
    if (fault != ControlMode::Recovering)
        return set(now, false, fault, hotEmergency || (fanReady && (hotRoom_ || needsDrying)));
    if (hotRoom_ || (needsDrying && !needsAir_)) {
        if (!fanReady)
            return set(now, false, ControlMode::FanWaiting);
        return set(now, false, hotRoom_ ? ControlMode::FanCooling : ControlMode::FanDrying, true);
    }

    const bool drying = needsDrying && fanReady;
    if (!recovered) return set(now, false, ControlMode::Recovering, drying);
    if (waterLimited_) return set(now, false, ControlMode::WaterCeiling, drying);
    if (airLimited_) return set(now, false, ControlMode::AirMargin, drying);

    // Una lectura local extrema permite calentar por frío solo con ambos DHT22 y ventilación activa.
    const bool canHeatWhileDrying = needsAir_ && drying && firstDhtUsable && secondDhtUsable &&
        std::isfinite(m.dht[0].humidity) && std::isfinite(m.dht[1].humidity);
    if (chamberHumidityLimit || (localHumidityLimit && !canHeatWhileDrying) ||
        (humidityLimited_ && !needsAir_))
        return set(now, false, ControlMode::HumidityMargin, drying);

    if (!needsAir_ && !needsHumidity_) {
        if (heating_ && timeInState < Config::MinOnMs) return set(now, true, ControlMode::MinimumOn);
        return set(now, false, ControlMode::InBand);
    }

    if (!heating_ && timeInState < Config::MinOffMs)
        return set(now, false, ControlMode::MinimumOff, drying);

    // Un reintento puede mantener un ciclo, pero para iniciar se exige confirmar agua y aire.
    const bool interiorConfirmed = (firstDhtUsable && m.dht[0].state == SensorState::Ok && std::isfinite(m.dht[0].temperature)) ||
                                   (secondDhtUsable && m.dht[1].state == SensorState::Ok && std::isfinite(m.dht[1].temperature));
    if (!heating_ && (m.water.state == SensorState::Retrying || !interiorConfirmed))
        return set(now, false, ControlMode::Recovering, drying);

    if (drying) return set(now, true, ControlMode::HeatingAndDrying, true);
    if (needsAir_ && needsHumidity_) return set(now, true, ControlMode::HeatingBoth);
    return set(now, true, needsAir_ ? ControlMode::HeatingAir : ControlMode::HeatingHumidity);
}

ControlDescription describeControl(ControlMode mode) {
    switch (mode) {
        case ControlMode::Recovering: return {"RECUPERACION", "Esperando lecturas estables", false};
        case ControlMode::RelayFault: return {"FALLO_RELE", "Falla en una salida de relé", true};
        case ControlMode::SettingsFault: return {"FALLO_CONFIGURACION", "Ajustes fuera del rango permitido", true};
        case ControlMode::WaterFault: return {"FALLO_AGUA", "DS18B20 sin lectura valida", true};
        case ControlMode::InteriorFault: return {"FALLO_INTERIOR", "Sin temperatura interior utilizable", true};
        case ControlMode::SensorDisagreement: return {"DHT_EN_DESACUERDO", "Diferencia excesiva de temperatura entre DHT22", true};
        case ControlMode::WaterOverheat: return {"ALARMA_AGUA_CALIENTE", "Agua sobre el limite de seguridad", true};
        case ControlMode::AirOverheat: return {"ALARMA_INTERIOR_CALIENTE", "Aire sobre el limite de seguridad", true};
        case ControlMode::WaterCeiling: return {"TOPE_AGUA", "Tope de agua activo", false};
        case ControlMode::AirMargin: return {"MARGEN_TERMICO_AGOTADO", "Limite de temperatura del aire activo", false};
        case ControlMode::HumidityMargin: return {"MARGEN_HUMEDAD_AGOTADO", "Limite de humedad activo", false};
        case ControlMode::MinimumOff: return {"REPOSO_MINIMO", "Tiempo minimo entre encendidos", false};
        case ControlMode::HeatingBoth: return {"CALENTANDO_AMBAS_CONSIGNAS", "Demanda de temperatura y humedad", false};
        case ControlMode::HeatingAir: return {"CALENTANDO_INTERIOR", "Demanda de temperatura del aire", false};
        case ControlMode::HeatingHumidity: return {"CALENTANDO_POR_HUMEDAD", "Demanda de humedad", false};
        case ControlMode::MinimumOn: return {"ENCENDIDO_MINIMO", "Completando tiempo minimo de encendido", false};
        case ControlMode::InBand: return {"DENTRO_DE_BANDA", "Temperatura y humedad cerca de los objetivos", false};
        case ControlMode::FanCooling: return {"VENTILANDO_CALOR", "Ventilando por temperatura alta", false};
        case ControlMode::FanDrying: return {"VENTILANDO_HUMEDAD", "Ventilando por exceso de humedad", false};
        case ControlMode::FanWaiting: return {"REPOSO_VENTILADOR", "Esperando el tiempo mínimo para volver a ventilar", false};
        case ControlMode::FirmwareUpdate: return {"ACTUALIZACION", "Control en pausa por actualización del firmware", false};
        case ControlMode::HeatingAndDrying: return {"CALENTANDO_Y_VENTILANDO", "Temperatura baja y ventilación por humedad alta", false};
        case ControlMode::WaterDisabled: return {"AGUA_DESACTIVADA", "Calentador apagado por sensor del agua desactivado", true};
    }
    return {"DESCONOCIDO", "Estado de control desconocido", true};
}
