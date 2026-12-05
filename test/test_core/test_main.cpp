#include <unity.h>

#include "control.h"
#include "history_format.h"
#include "notices.h"
#include "validation.h"
#include <cstring>

void setUp() {}
void tearDown() {}

namespace {
Measurements sample(uint64_t now, float air = 25, float humidity = 70, float water = 27) {
    Measurements m;
    m.dht[0] = {air, humidity, now, 0, SensorState::Ok};
    m.air = m.highestAir = air;
    m.humidity = m.highestHumidity = humidity;
    m.water = {water, now, 0, SensorState::Ok};
    return m;
}

constexpr uint64_t Ready = Config::MinOffMs;
constexpr uint64_t First = Ready - Config::SensorRecoveryMs;

ControlResult prime(Controller& controller, const Settings& settings,
                    float air = 25, float humidity = 70, float water = 27) {
    const auto initial = controller.update(First, sample(First, air, humidity, water), settings);
    TEST_ASSERT_FALSE(initial.heating);
    TEST_ASSERT_EQUAL_INT(int(ControlMode::Recovering), int(initial.mode));
    return controller.update(Ready, sample(Ready, air, humidity, water), settings);
}

void requires_recovery_and_valid_water() {
    Controller controller;
    const Settings s;
    const auto empty = controller.update(0, {}, s);
    TEST_ASSERT_EQUAL_INT(int(ControlMode::Recovering), int(empty.mode));
    TEST_ASSERT_FALSE(empty.heating);
    TEST_ASSERT_TRUE(prime(controller, s).heating);

    auto m = sample(Ready + 1);
    m.water.state = SensorState::Error;
    const auto waterFault = controller.update(Ready + 1, m, s);
    TEST_ASSERT_FALSE(waterFault.heating);
    TEST_ASSERT_EQUAL_INT(int(ControlMode::WaterFault), int(waterFault.mode));

    const auto now = Ready + Config::MinOffMs;
    TEST_ASSERT_FALSE(controller.update(now, sample(now), s).heating);
    TEST_ASSERT_TRUE(controller.update(now + Config::SensorRecoveryMs,
                                      sample(now + Config::SensorRecoveryMs), s).heating);
}

void actualizacion_pausa_el_control_y_respeta_el_tiempo_de_apagado() {
    const Settings settings;
    Controller calentador;
    TEST_ASSERT_TRUE(prime(calentador, settings).heating);

    const uint64_t pausa = Ready + 1;
    const auto detenido = calentador.pauseForUpdate(pausa);
    TEST_ASSERT_EQUAL_INT(int(ControlMode::FirmwareUpdate), int(detenido.mode));
    TEST_ASSERT_FALSE(detenido.heating);

    const auto reanudar = pausa + 2000;
    TEST_ASSERT_EQUAL_INT(int(ControlMode::Recovering),
                          int(calentador.update(reanudar, sample(reanudar), settings).mode));
    const auto casiListo = pausa + Config::MinOffMs - 1;
    TEST_ASSERT_EQUAL_INT(int(ControlMode::MinimumOff),
                          int(calentador.update(casiListo, sample(casiListo), settings).mode));
    TEST_ASSERT_TRUE(calentador.update(casiListo + 1, sample(casiListo + 1), settings).heating);

    Controller ventilador;
    TEST_ASSERT_TRUE(prime(ventilador, settings, 29, 80).ventilating);
    TEST_ASSERT_FALSE(ventilador.pauseForUpdate(pausa).ventilating);
}

void stale_water_and_invalid_interior() {
    Controller controller;
    const Settings s;
    TEST_ASSERT_TRUE(prime(controller, s).heating);
    const auto now = Ready + Config::WaterStaleMs + 1;
    TEST_ASSERT_EQUAL_INT(int(ControlMode::WaterFault), int(controller.update(now, sample(Ready), s).mode));

    auto m = sample(now);
    m.dht[0].lastGoodMs = now - Config::DhtStaleMs - 1;
    TEST_ASSERT_EQUAL_INT(int(ControlMode::InteriorFault), int(controller.update(now, m, s).mode));
    m.air = m.humidity = m.highestAir = m.highestHumidity = NAN;
    m.dht[0].state = SensorState::Error;
    TEST_ASSERT_EQUAL_INT(int(ControlMode::InteriorFault), int(controller.update(now, m, s).mode));
    TEST_ASSERT_FALSE(controller.heating());
}

void se_confirman_tres_fallos_antes_de_apagar() {
    const Settings settings;
    Controller controller;
    TEST_ASSERT_TRUE(prime(controller, settings).heating);

    auto measurements = sample(Ready);
    const auto firstWaterFailure = Ready + Config::WaterIntervalMs;
    recordReadFailure(measurements.water, SensorState::Offline, firstWaterFailure, Config::WaterStaleMs);
    TEST_ASSERT_EQUAL_INT(int(SensorState::Retrying), int(measurements.water.state));
    TEST_ASSERT_EQUAL_UINT64(Ready, measurements.water.lastGoodMs);
    TEST_ASSERT_TRUE(controller.update(firstWaterFailure, measurements, settings).heating);

    const auto firstDhtFailure = Ready + Config::DhtIntervalMs;
    recordReadFailure(measurements.dht[0], SensorState::Error, firstDhtFailure, Config::DhtStaleMs);
    TEST_ASSERT_TRUE(controller.update(firstDhtFailure, measurements, settings).heating);

    const auto secondWaterFailure = firstWaterFailure + Config::WaterIntervalMs;
    recordReadFailure(measurements.water, SensorState::Offline, secondWaterFailure, Config::WaterStaleMs);
    TEST_ASSERT_TRUE(controller.update(secondWaterFailure, measurements, settings).heating);

    const auto thirdWaterFailure = secondWaterFailure + Config::WaterIntervalMs;
    recordReadFailure(measurements.water, SensorState::Offline, thirdWaterFailure, Config::WaterStaleMs);
    const auto fault = controller.update(thirdWaterFailure, measurements, settings);
    TEST_ASSERT_EQUAL_UINT32(3, measurements.water.errors);
    TEST_ASSERT_EQUAL_INT(int(ControlMode::WaterFault), int(fault.mode));
    TEST_ASSERT_FALSE(fault.heating);
}

void discrepancia_se_cuenta_por_muestra_y_conserva_las_temperaturas_previas() {
    TemperatureCheck check;
    float first = 24;
    float second = 24.1f;
    TEST_ASSERT_FALSE(check.update(10, 10, true, first, second));
    const uint64_t interval = Config::DhtIntervalMs;
    for (unsigned i = 1; i <= 2; ++i) {
        const auto batch = 10 + i * interval;
        for (unsigned loop = 0; loop < 5; ++loop) {
            first = 24;
            second = 29;
            TEST_ASSERT_TRUE(check.update(batch + loop, batch, true, first, second));
            TEST_ASSERT_FLOAT_WITHIN(0.01f, 24.1f, second);
            TEST_ASSERT_FALSE(check.confirmed());
        }
    }
    first = 24;
    second = 29;
    TEST_ASSERT_FALSE(check.update(10 + 3 * interval, 10 + 3 * interval, true, first, second));
    TEST_ASSERT_TRUE(check.confirmed());
    first = 24;
    second = NAN;
    TEST_ASSERT_FALSE(check.update(10 + 4 * interval, 10 + 4 * interval, true, first, second));
    TEST_ASSERT_FALSE(check.confirmed());
}

void mediciones_excluidas_no_bloquean_las_activas() {
    const Settings s;
    Controller controller;
    const auto airOnly = [&s, &controller](uint64_t now) {
        auto readings = sample(now, 25, NAN);
        return controller.update(now, readings, s);
    };
    TEST_ASSERT_FALSE(airOnly(First).heating);
    TEST_ASSERT_EQUAL_INT(int(ControlMode::HeatingAir), int(airOnly(Ready).mode));

    const auto now = Ready + 1;
    auto readings = sample(now, 25, 86);
    readings.water.state = SensorState::Disabled;
    const auto disabledWater = controller.update(now, readings, s);
    TEST_ASSERT_EQUAL_INT(int(ControlMode::WaterDisabled), int(disabledWater.mode));
    TEST_ASSERT_FALSE(disabledWater.heating);
    TEST_ASSERT_TRUE(disabledWater.ventilating);
}

void lectura_en_reintento_caduca_y_no_inicia_calefaccion() {
    const Settings settings;
    Controller controller;
    TEST_ASSERT_FALSE(prime(controller, settings, 27, 80).heating);

    const auto now = Ready + Config::WaterIntervalMs;
    auto measurements = sample(now);
    measurements.water.lastGoodMs = Ready;
    recordReadFailure(measurements.water, SensorState::Error, now, Config::WaterStaleMs);
    TEST_ASSERT_FALSE(controller.update(now, measurements, settings).heating);

    const auto expired = Ready + Config::WaterStaleMs + 1;
    measurements.dht[0].lastGoodMs = expired;
    TEST_ASSERT_EQUAL_INT(int(ControlMode::WaterFault), int(controller.update(expired, measurements, settings).mode));

    WaterReading startup;
    recordReadFailure(startup, SensorState::Offline, 1, Config::WaterStaleMs);
    TEST_ASSERT_EQUAL_INT(int(SensorState::Offline), int(startup.state));

    Controller hotWater;
    TEST_ASSERT_TRUE(prime(hotWater, settings).heating);
    measurements = sample(now + 1, 25, 70, Config::WaterSafetyBase);
    TEST_ASSERT_EQUAL_INT(int(ControlMode::WaterOverheat), int(hotWater.update(now + 1, measurements, settings).mode));
}

void invalid_settings_disable_heating() {
    Controller controller;
    Settings s;
    TEST_ASSERT_TRUE(prime(controller, s).heating);
    s.water10 = 400;
    const auto now = Ready + 1;
    TEST_ASSERT_EQUAL_INT(int(ControlMode::SettingsFault), int(controller.update(now, sample(now), s).mode));
    TEST_ASSERT_FALSE(controller.heating());
}

void priority_caps_and_disagreement() {
    Controller controller;
    const Settings s;
    TEST_ASSERT_TRUE(prime(controller, s).heating);
    const auto now = Ready + 1000;
    auto m = sample(now, 25, 70, 30);
    TEST_ASSERT_EQUAL_INT(int(ControlMode::WaterCeiling), int(controller.update(now, m, s).mode));
    m.water.temperature = Config::WaterSafetyBase;
    TEST_ASSERT_EQUAL_INT(int(ControlMode::WaterOverheat), int(controller.update(now, m, s).mode));
    m.water.temperature = 29;
    m.highestAir = Config::AirSafetyBase;
    TEST_ASSERT_EQUAL_INT(int(ControlMode::AirOverheat), int(controller.update(now, m, s).mode));
    m.highestAir = 26;
    m.temperatureDisagreement = true;
    TEST_ASSERT_EQUAL_INT(int(ControlMode::SensorDisagreement), int(controller.update(now, m, s).mode));
    TEST_ASSERT_FALSE(controller.heating());
}

void heating_priorities_and_minimum_timing() {
    const Settings s;
    Controller humidity;
    TEST_ASSERT_EQUAL_INT(int(ControlMode::HeatingHumidity), int(prime(humidity, s, 27, 77).mode));
    const auto now = Ready + 5000;
    TEST_ASSERT_EQUAL_INT(int(ControlMode::AirMargin), int(humidity.update(now, sample(now, 27.7f, 77), s).mode));
    TEST_ASSERT_FALSE(humidity.heating());

    Controller air;
    TEST_ASSERT_EQUAL_INT(int(ControlMode::HeatingAir), int(prime(air, s, 25, 80).mode));
    TEST_ASSERT_EQUAL_INT(int(ControlMode::MinimumOn), int(air.update(now, sample(now, 27, 80), s).mode));
    TEST_ASSERT_EQUAL_INT(int(ControlMode::HumidityMargin), int(air.update(now, sample(now, 25, 95), s).mode));
    TEST_ASSERT_EQUAL_INT(int(ControlMode::MinimumOff), int(air.update(now + 10, sample(now + 10, 25, 80), s).mode));
}

void calentamiento_continuo_con_aviso_y_corte_por_temperatura() {
    Controller controller;
    const Settings s;
    TEST_ASSERT_TRUE(prime(controller, s).heating);
    const auto oldLimit = Ready + 1800000u;
    TEST_ASSERT_TRUE(controller.update(oldLimit, sample(oldLimit), s).heating);
    const auto unmet = Ready + Config::DemandWarningMs;
    const auto pending = controller.update(unmet, sample(unmet), s);
    TEST_ASSERT_TRUE(pending.unmet);
    TEST_ASSERT_TRUE(pending.heating);
    const auto stop = Ready + 7200000u;
    TEST_ASSERT_TRUE(controller.update(stop - 1, sample(stop - 1), s).heating);
    TEST_ASSERT_EQUAL_INT(int(ControlMode::WaterCeiling), int(controller.update(stop, sample(stop, 25, 70, 30), s).mode));
    const auto resume = stop + Config::MinOffMs;
    TEST_ASSERT_EQUAL_INT(int(ControlMode::MinimumOff), int(controller.update(resume - 1, sample(resume - 1), s).mode));
    TEST_ASSERT_TRUE(controller.update(resume, sample(resume), s).heating);
}

void ventilacion_por_calor_con_histeresis() {
    Controller controller;
    const Settings s;
    TEST_ASSERT_TRUE(prime(controller, s).heating);
    auto now = Ready + 1000;
    const auto hot = controller.update(now, sample(now, 28, 77), s);
    TEST_ASSERT_EQUAL_INT(int(ControlMode::FanCooling), int(hot.mode));
    TEST_ASSERT_TRUE(hot.ventilating);
    TEST_ASSERT_FALSE(hot.heating);

    now += 1000;
    TEST_ASSERT_TRUE(controller.update(now, sample(now, 27.7f, 77), s).ventilating);
    now += 1000;
    TEST_ASSERT_FALSE(controller.update(now, sample(now, 27.4f, 77), s).ventilating);
    now += 1000;
    const auto waiting = controller.update(now, sample(now, 28, 77), s);
    TEST_ASSERT_EQUAL_INT(int(ControlMode::FanWaiting), int(waiting.mode));
    TEST_ASSERT_FALSE(waiting.heating);
    TEST_ASSERT_FALSE(waiting.ventilating);
}

void ventilacion_por_humedad_y_emergencia() {
    Controller controller;
    const Settings s;
    const auto humid = prime(controller, s, 27, 85);
    TEST_ASSERT_EQUAL_INT(int(ControlMode::FanDrying), int(humid.mode));
    TEST_ASSERT_TRUE(humid.ventilating);
    TEST_ASSERT_FALSE(humid.heating);

    auto now = Ready + 1000;
    const auto frioYHumedo = controller.update(now, sample(now, 26, 90), s);
    TEST_ASSERT_EQUAL_INT(int(ControlMode::HeatingAndDrying), int(frioYHumedo.mode));
    TEST_ASSERT_TRUE(frioYHumedo.ventilating);
    TEST_ASSERT_TRUE(frioYHumedo.heating);
    ++now;
    auto emergency = sample(now, Config::AirSafetyBase, 80);
    emergency.water.state = SensorState::Error;
    const auto result = controller.update(now, emergency, s);
    TEST_ASSERT_TRUE(result.ventilating);
    TEST_ASSERT_FALSE(result.heating);
    emergency.temperatureDisagreement = true;
    TEST_ASSERT_FALSE(controller.update(now, emergency, s).ventilating);
}

void frio_con_humedad_local_alta_calienta_con_ventilacion() {
    Settings s;
    s.air10 = 320;
    s.water10 = 350;
    s.humidity10 = 850;
    Controller controller;
    auto m = sample(First, 18.8f, 83.8f, 16.3f);
    m.dht[0].humidity = 68;
    m.dht[1] = {18.7f, 99.5f, First, 0, SensorState::Ok};
    m.highestHumidity = 99.5f;
    TEST_ASSERT_FALSE(controller.update(First, m, s).heating);

    m.dht[0].lastGoodMs = m.dht[1].lastGoodMs = m.water.lastGoodMs = Ready;
    const auto combined = controller.update(Ready, m, s);
    TEST_ASSERT_EQUAL_INT(int(ControlMode::HeatingAndDrying), int(combined.mode));
    TEST_ASSERT_TRUE(combined.heating);
    TEST_ASSERT_TRUE(combined.ventilating);

    m.humidity = 95.0f;
    const auto saturado = controller.update(Ready + 1, m, s);
    TEST_ASSERT_EQUAL_INT(int(ControlMode::HumidityMargin), int(saturado.mode));
    TEST_ASSERT_FALSE(saturado.heating);
    TEST_ASSERT_TRUE(saturado.ventilating);

    m.humidity = 99.5f;
    m.dht[0].state = SensorState::Error;
    const auto unSensor = controller.update(Ready + 2, m, s);
    TEST_ASSERT_EQUAL_INT(int(ControlMode::HumidityMargin), int(unSensor.mode));
    TEST_ASSERT_FALSE(unSensor.heating);
    TEST_ASSERT_TRUE(unSensor.ventilating);
}

void ventilador_se_apaga_con_la_humedad_calibrada_del_equipo() {
    Settings s;
    s.air10 = 320;
    s.water10 = 350;
    s.humidity10 = 850;
    Controller controller;
    TEST_ASSERT_TRUE(prime(controller, s, 18.8f, 90, 18.4f).ventilating);

    const auto now = Ready + 1000;
    auto m = sample(now, 18.8f, 74.75f, 18.4f);
    m.dht[0].humidity = m.dht[0].originalHumidity = 73.5f;
    m.dht[1] = {18.6f, 76, now, 0, SensorState::Ok};
    m.dht[1].originalHumidity = 96;
    m.highestHumidity = 76;
    const auto decision = controller.update(now, m, s);
    TEST_ASSERT_FALSE(decision.ventilating);
    TEST_ASSERT_TRUE(decision.heating);
}

void histeresis_del_promedio_no_activa_la_banda_local() {
    const Settings s;
    Controller controller;
    TEST_ASSERT_TRUE(prime(controller, s, 27, 85).ventilating);

    const auto now = Ready + 1000;
    auto m = sample(now, 27, 70);
    m.highestHumidity = 94;
    TEST_ASSERT_FALSE(controller.update(now, m, s).ventilating);

    const auto afterRest = now + Config::ReposoMinimoVentiladorMs;
    m = sample(afterRest, 28, 70);
    TEST_ASSERT_EQUAL_INT(int(ControlMode::FanCooling), int(controller.update(afterRest, m, s).mode));
}

void ventilacion_sigue_activa_si_la_calefaccion_alcanza_un_tope() {
    const Settings s;
    Controller controller;
    const auto combined = prime(controller, s, 25, 84);
    TEST_ASSERT_EQUAL_INT(int(ControlMode::HeatingAndDrying), int(combined.mode));
    TEST_ASSERT_TRUE(combined.heating);
    TEST_ASSERT_TRUE(combined.ventilating);

    const auto now = Ready + 1000;
    const auto waterLimit = controller.update(now, sample(now, 25, 84, 30), s);
    TEST_ASSERT_EQUAL_INT(int(ControlMode::WaterCeiling), int(waterLimit.mode));
    TEST_ASSERT_FALSE(waterLimit.heating);
    TEST_ASSERT_TRUE(waterLimit.ventilating);
}

void diferencia_humedad_no_bloquea_el_control() {
    Controller controller;
    const Settings s;
    TEST_ASSERT_TRUE(prime(controller, s, 26.5f, 76).heating);

    auto now = Ready + 1000;
    auto m = sample(now, 26.5f, 76);
    m.humidityDifference = 16;
    m.highestHumidity = 84;
    TEST_ASSERT_TRUE(controller.update(now, m, s).heating);

    now += 1000;
    m = sample(now, 27.0f, 85);
    m.humidityDifference = 28;
    m.highestHumidity = 99;
    const auto ventilando = controller.update(now, m, s);
    TEST_ASSERT_EQUAL_INT(int(ControlMode::FanDrying), int(ventilando.mode));
    TEST_ASSERT_TRUE(ventilando.ventilating);
    TEST_ASSERT_FALSE(ventilando.heating);

    now += 1000;
    m = sample(now, 26, 78);
    m.humidityDifference = 36;
    m.highestHumidity = 96;
    const auto limiteLocal = controller.update(now, m, s);
    TEST_ASSERT_EQUAL_INT(int(ControlMode::HumidityMargin), int(limiteLocal.mode));
    TEST_ASSERT_FALSE(limiteLocal.heating);
    TEST_ASSERT_TRUE(limiteLocal.ventilating);
}

JsonResult targets(const char* input, Settings& settings) {
    return parseTargets(input, strlen(input), settings);
}

void strict_json_and_ranges() {
    Settings s;
    TEST_ASSERT_TRUE(validSettings(s));
    TEST_ASSERT_EQUAL_INT(int(JsonResult::Ok), int(targets(
        " { \"humidity\" : 8e1 , \"air\":26.7, \"water\":29 }\n", s)));
    TEST_ASSERT_EQUAL_UINT16(267, s.air10);
    TEST_ASSERT_EQUAL_UINT16(290, s.water10);
    TEST_ASSERT_EQUAL_UINT16(800, s.humidity10);
    const Settings current = s;

    const char* malformed[] = {
        "{\"water\":30,\"water\":30,\"air\":27}",
        "{\"water\":30,\"air\":27,\"humidity\":80,\"extra\":0}",
        "{\"water\":30,\"air\":27,\"unexpected\":80}",
        "{\"water\":30,\"air\":27,\"humidity\":\"80\"}",
        "{\"water\":30,\"air\":27,\"humidity\":NaN}",
        "{\"water\":30,\"air\":27,\"humidity\":true}",
        "{\"water\":30,\"air\":27,\"humidity\":080}",
        "{\"water\":30,\"air\":27,\"humidity\":80.}",
        "{\"water\":30,\"air\":27,\"humidity\":80,}",
        "{\"water\":30,\"air\":27,\"humidity\":80}{}"
    };
    for (const char* input : malformed) {
        TEST_ASSERT_EQUAL_INT_MESSAGE(int(JsonResult::Invalid), int(targets(input, s)), input);
    }
    const char* invalidValues[] = {
        "{\"water\":38.1,\"air\":27,\"humidity\":80}",
        "{\"water\":30,\"air\":35.1,\"humidity\":80}",
        "{\"water\":30,\"air\":35.01,\"humidity\":80}",
        "{\"water\":30,\"air\":27,\"humidity\":1e999}",
        "{\"water\":30,\"air\":27,\"humidity\":49.9}"
    };
    for (const char* input : invalidValues) {
        TEST_ASSERT_EQUAL_INT_MESSAGE(int(JsonResult::OutOfRange), int(targets(input, s)), input);
    }
    TEST_ASSERT_TRUE(sameSettings(s, current));
    s.waterHysteresis10 = 0;
    TEST_ASSERT_FALSE(validSettings(s));

    char large[Config::MaxJsonBody + 1]{};
    TEST_ASSERT_EQUAL_INT(int(JsonResult::Invalid), int(parseTargets(large, sizeof(large), s)));
}

void objetivos_ampliados_conservan_la_proteccion_termica() {
    Settings settings;
    TEST_ASSERT_EQUAL_INT(int(JsonResult::Ok), int(targets("{\"water\":38,\"air\":35,\"humidity\":80}", settings)));
    TEST_ASSERT_EQUAL_UINT16(380, settings.water10);
    TEST_ASSERT_EQUAL_UINT16(350, settings.air10);
    const auto now = Ready + 1;

    Controller water;
    TEST_ASSERT_TRUE(prime(water, settings, 33, 70, 36).heating);
    auto readings = sample(now, 33, 70, 38);
    TEST_ASSERT_EQUAL_INT(int(ControlMode::WaterCeiling), int(water.update(now, readings, settings).mode));
    readings.water.temperature = 36;
    readings.water.originalTemperature = 40;
    TEST_ASSERT_EQUAL_INT(int(ControlMode::MinimumOff), int(water.update(now, readings, settings).mode));
    readings.water.temperature = 40;
    TEST_ASSERT_EQUAL_INT(int(ControlMode::WaterOverheat), int(water.update(now, readings, settings).mode));

    Controller air;
    TEST_ASSERT_TRUE(prime(air, settings, 33, 70, 36).heating);
    readings = sample(now, 33, 70, 36);
    readings.highestSafetyAir = 38;
    const auto emergency = air.update(now, readings, settings);
    TEST_ASSERT_EQUAL_INT(int(ControlMode::AirOverheat), int(emergency.mode));
    TEST_ASSERT_FALSE(emergency.heating);
    TEST_ASSERT_TRUE(emergency.ventilating);
}

void calibracion_valida_signos_limites_y_precision() {
    SensorCalibration calibration;
    TEST_ASSERT_EQUAL_INT(0, calibration.humidity10[0]);
    TEST_ASSERT_EQUAL_INT(0, calibration.humidity10[1]);
    TEST_ASSERT_EQUAL_INT(0, calibration.air10[0]);
    TEST_ASSERT_EQUAL_INT(0, calibration.air10[1]);
    TEST_ASSERT_EQUAL_INT(0, calibration.water10);
    TEST_ASSERT_TRUE(validCalibration(calibration));

    const char valid[] = "{\"dht2\":-19.7,\"temp1\":-0.5,\"water\":1.2,\"temp2\":0.3,\"dht1\":4.5,\"enabled\":21}";
    TEST_ASSERT_EQUAL_INT(int(JsonResult::Ok), int(parseCalibration(valid, sizeof(valid) - 1, calibration)));
    TEST_ASSERT_EQUAL_INT(45, calibration.humidity10[0]);
    TEST_ASSERT_EQUAL_INT(-197, calibration.humidity10[1]);
    TEST_ASSERT_EQUAL_INT(-5, calibration.air10[0]);
    TEST_ASSERT_EQUAL_INT(3, calibration.air10[1]);
    TEST_ASSERT_EQUAL_INT(12, calibration.water10);
    TEST_ASSERT_TRUE(calibration.uses(Humidity1));
    TEST_ASSERT_TRUE(calibration.uses(Water));
    TEST_ASSERT_FALSE(calibration.uses(Humidity2));
    TEST_ASSERT_FALSE(calibration.uses(Air2));

    const char outOfRange[] = "{\"dht1\":-25.1,\"dht2\":0}";
    const char tooPrecise[] = "{\"dht1\":0,\"dht2\":1.25}";
    const char invalidTemp[] = "{\"dht1\":0,\"dht2\":0,\"temp1\":0,\"temp2\":-5.1,\"water\":0}";
    const char invalidMask[] = "{\"dht1\":0,\"dht2\":0,\"temp1\":0,\"temp2\":0,\"water\":0,\"enabled\":32}";
    const char repeated[] = "{\"dht1\":0,\"dht1\":1}";
    TEST_ASSERT_EQUAL_INT(int(JsonResult::OutOfRange),
                          int(parseCalibration(outOfRange, sizeof(outOfRange) - 1, calibration)));
    TEST_ASSERT_EQUAL_INT(int(JsonResult::OutOfRange),
                          int(parseCalibration(tooPrecise, sizeof(tooPrecise) - 1, calibration)));
    TEST_ASSERT_EQUAL_INT(int(JsonResult::OutOfRange),
                          int(parseCalibration(invalidTemp, sizeof(invalidTemp) - 1, calibration)));
    TEST_ASSERT_EQUAL_INT(int(JsonResult::OutOfRange),
                          int(parseCalibration(invalidMask, sizeof(invalidMask) - 1, calibration)));
    TEST_ASSERT_EQUAL_INT(int(JsonResult::Invalid),
                          int(parseCalibration(repeated, sizeof(repeated) - 1, calibration)));
    TEST_ASSERT_EQUAL_INT(45, calibration.humidity10[0]);
    TEST_ASSERT_EQUAL_INT(-197, calibration.humidity10[1]);

    const char bounds[] = "{\"dht1\":25,\"dht2\":-25}";
    TEST_ASSERT_EQUAL_INT(int(JsonResult::Ok), int(parseCalibration(bounds, sizeof(bounds) - 1, calibration)));
    TEST_ASSERT_EQUAL_INT(-5, calibration.air10[0]);
    TEST_ASSERT_EQUAL_INT(3, calibration.air10[1]);
    TEST_ASSERT_EQUAL_INT(12, calibration.water10);
    TEST_ASSERT_EQUAL_UINT16(21, calibration.enabled);
    TEST_ASSERT_TRUE(validCalibration(calibration));
    calibration.water10 = 51;
    TEST_ASSERT_FALSE(validCalibration(calibration));
}

void calendar_requires_valid_unix_time() {
    uint32_t epoch = 0;
    const char good[] = "{\"epoch\":1795580000}";
    TEST_ASSERT_EQUAL_INT(int(JsonResult::Ok), int(parseClock(good, sizeof(good) - 1, epoch)));
    TEST_ASSERT_EQUAL_UINT32(1795580000, epoch);
    const char fraction[] = "{\"epoch\":1795580000.5}";
    TEST_ASSERT_EQUAL_INT(int(JsonResult::OutOfRange), int(parseClock(fraction, sizeof(fraction) - 1, epoch)));
    const char stale[] = "{\"epoch\":1000}";
    TEST_ASSERT_EQUAL_INT(int(JsonResult::OutOfRange), int(parseClock(stale, sizeof(stale) - 1, epoch)));
}

void historial_guarda_solo_avisos_nuevos_y_limita_a_diez() {
    Snapshot snapshot;
    auto active = controlNotices(snapshot, false, true, true, true);
    TEST_ASSERT_EQUAL_UINT32(noticeBit(Notice::ClockUnsynced), active.mask);
    NoticeHistory history;
    TEST_ASSERT_TRUE(history.recordNew(active, 0, 0));
    TEST_ASSERT_FALSE(history.recordNew(active, active.mask, 0));
    TEST_ASSERT_EQUAL_UINT32(1, history.count);
    TEST_ASSERT_EQUAL_INT(int(Notice::ClockUnsynced), int(history.entries[0].code));

    snapshot.control.unmet = true;
    snapshot.control.mode = ControlMode::WaterOverheat;
    snapshot.measurements.humidityDifference = 27.4f;
    snapshot.measurements.highestHumidity = 97.5f;
    const uint32_t epoch = Config::EpochMin + 10;
    const auto stage = controlNotices(snapshot, true, true, true, true);
    TEST_ASSERT_TRUE(history.recordNew(stage, active.mask, epoch));
    TEST_ASSERT_EQUAL_UINT32(5, history.count);
    TEST_ASSERT_EQUAL_INT(int(Notice::UnmetGoal), int(history.entries[0].code));
    TEST_ASSERT_EQUAL_INT(int(Notice::LocalHumidity), int(history.entries[1].code));
    TEST_ASSERT_EQUAL_UINT16(975, history.entries[1].value10);
    TEST_ASSERT_EQUAL_UINT32(epoch, history.entries[1].epoch);
    TEST_ASSERT_EQUAL_INT(int(Notice::HumidityDifference), int(history.entries[2].code));
    TEST_ASSERT_EQUAL_UINT16(274, history.entries[2].value10);
    TEST_ASSERT_EQUAL_INT(int(Notice::WaterOverheat), int(history.entries[3].code));
    NoticeHistory legacy;
    TEST_ASSERT_TRUE(legacy.recordNew({noticeBit(Notice::HeatingPause)}, 0, epoch));
    TEST_ASSERT_TRUE(legacy.valid());

    for (unsigned i = 0; i < 16; ++i) {
        TEST_ASSERT_FALSE(history.recordNew({}, stage.mask, epoch + i));
        TEST_ASSERT_TRUE(history.recordNew(active, 0, epoch + i));
    }
    TEST_ASSERT_EQUAL_UINT32(10, history.count);
    TEST_ASSERT_EQUAL_UINT32(epoch + 15, history.entries[0].epoch);
    TEST_ASSERT_EQUAL_UINT32(epoch + 6, history.entries[9].epoch);
    TEST_ASSERT_TRUE(history.valid());
    history.entries[0].code = Notice::Count;
    TEST_ASSERT_FALSE(history.valid());
}

using namespace HistoryFormat;

Record recordFor(uint32_t sequence) {
    Record r{};
    r.sequence = sequence;
    r.observed = uint64_t(sequence) * Config::HistoryIntervalSeconds;
    r.air10 = 270;
    r.water10 = 290;
    r.humidity10 = 790;
    r.flags = Dht1Valid | WaterValid;
    seal(r);
    return r;
}

void history_ring_rotation() {
    uint32_t groups[Config::HistorySegments]{};
    uint64_t previousTime = 0;
    for (uint32_t n = 1; n <= 3 * Config::HistoryCapacity; ++n) {
        const auto r = recordFor(n);
        const auto address = addressOf(n);
        TEST_ASSERT_TRUE(valid(r, address.slot, address.offset));
        TEST_ASSERT_TRUE(r.observed > previousTime);
        previousTime = r.observed;
        if (address.offset == 0) groups[address.slot] = address.group + 1;
        if (n > Config::HistoryCapacity) {
            const uint32_t earliest = earliestGroup(address.group);
            const uint32_t retained = n - earliest * Config::RecordsPerSegment;
            TEST_ASSERT_TRUE(retained >= 576 && retained <= Config::HistoryCapacity);
            TEST_ASSERT_EQUAL_UINT32(earliest + 1, groups[earliest % Config::HistorySegments]);
        }
    }
}

void history_crc_partial_record_and_clock_change() {
    Record stored[] = {recordFor(1), recordFor(2), recordFor(3), recordFor(4)};
    stored[0].epoch = Config::EpochMin + 1200;
    stored[1].epoch = Config::EpochMin;
    stored[2].flags |= NewBoot;
    seal(stored[0]);
    seal(stored[1]);
    seal(stored[2]);
    Record recovered[Config::RecordsPerSegment]{};
    const auto* data = reinterpret_cast<const uint8_t*>(stored);
    TEST_ASSERT_TRUE(decode(data, sizeof(stored), 0, recovered));
    TEST_ASSERT_TRUE(recovered[1].epoch < recovered[0].epoch);
    TEST_ASSERT_TRUE(recovered[1].observed > recovered[0].observed);
    TEST_ASSERT_EQUAL_UINT32(0, recovered[2].epoch);

    stored[1].air10 ^= 1;
    TEST_ASSERT_FALSE(decode(data, sizeof(stored) - 1, 0, recovered));
    TEST_ASSERT_EQUAL_UINT32(1, recovered[0].sequence);
    TEST_ASSERT_EQUAL_UINT32(0, recovered[1].sequence);
    TEST_ASSERT_EQUAL_UINT32(3, recovered[2].sequence);
    TEST_ASSERT_EQUAL_UINT32(0, recovered[3].sequence);

    TEST_ASSERT_FALSE(valid(stored[0], 1, 0));
    TEST_ASSERT_FALSE(valid(stored[0], 0, 1));
}

void csv_compartible_con_historial_previo_y_fecha_peru() {
    auto r = recordFor(1);
    r.epoch = Config::EpochMin;
    char line[HistoryFormat::BytesFilaCsv];
    HistoryFormat::escribirFilaCsv(line, sizeof(line), r);
    TEST_ASSERT_EQUAL_STRING("2023-12-31 19:00:00,300,27.0,29.0,79.0,0,,1,0,1,0,0\r\n", line);

    r.epoch = Config::EpochMax - 1;
    r.flags = VentiladorRegistrado | VentiladorEncendido | NewBoot;
    seal(r);
    TEST_ASSERT_TRUE(valid(r, 0, 0));
    HistoryFormat::escribirFilaCsv(line, sizeof(line), r);
    TEST_ASSERT_EQUAL_STRING("2099-12-31 18:59:59,300,,,,0,1,0,0,0,1,0\r\n", line);
}

void csv_capacidad_por_bloques_del_rango_mayor() {
    constexpr unsigned rows = Config::MaxHorasCsv * 3600 / Config::HistoryIntervalSeconds + 1;
    TEST_ASSERT_EQUAL_UINT(289, rows);
    char buffer[Config::RecordsPerSegment * HistoryFormat::BytesFilaCsv];
    size_t used = 0;
    for (unsigned i = 0; i < rows; ++i) {
        auto r = recordFor(i + 1);
        r.epoch = Config::EpochMax - 1;
        r.observed = UINT64_MAX - rows + i;
        r.air10 = -400;
        r.water10 = 1250;
        r.humidity10 = 1000;
        r.flags |= VentiladorRegistrado | VentiladorEncendido;
        if (i % Config::RecordsPerSegment == 0) used = 0;
        const int bytes = HistoryFormat::escribirFilaCsv(buffer + used, sizeof(buffer) - used, r);
        TEST_ASSERT_TRUE(bytes > 0 && size_t(bytes) < sizeof(buffer) - used);
        used += bytes;
    }
}
}

int main() {
    UNITY_BEGIN();
    RUN_TEST(requires_recovery_and_valid_water);
    RUN_TEST(actualizacion_pausa_el_control_y_respeta_el_tiempo_de_apagado);
    RUN_TEST(stale_water_and_invalid_interior);
    RUN_TEST(se_confirman_tres_fallos_antes_de_apagar);
    RUN_TEST(discrepancia_se_cuenta_por_muestra_y_conserva_las_temperaturas_previas);
    RUN_TEST(mediciones_excluidas_no_bloquean_las_activas);
    RUN_TEST(lectura_en_reintento_caduca_y_no_inicia_calefaccion);
    RUN_TEST(invalid_settings_disable_heating);
    RUN_TEST(priority_caps_and_disagreement);
    RUN_TEST(heating_priorities_and_minimum_timing);
    RUN_TEST(calentamiento_continuo_con_aviso_y_corte_por_temperatura);
    RUN_TEST(ventilacion_por_calor_con_histeresis);
    RUN_TEST(ventilacion_por_humedad_y_emergencia);
    RUN_TEST(frio_con_humedad_local_alta_calienta_con_ventilacion);
    RUN_TEST(ventilador_se_apaga_con_la_humedad_calibrada_del_equipo);
    RUN_TEST(histeresis_del_promedio_no_activa_la_banda_local);
    RUN_TEST(ventilacion_sigue_activa_si_la_calefaccion_alcanza_un_tope);
    RUN_TEST(diferencia_humedad_no_bloquea_el_control);
    RUN_TEST(strict_json_and_ranges);
    RUN_TEST(objetivos_ampliados_conservan_la_proteccion_termica);
    RUN_TEST(calibracion_valida_signos_limites_y_precision);
    RUN_TEST(calendar_requires_valid_unix_time);
    RUN_TEST(historial_guarda_solo_avisos_nuevos_y_limita_a_diez);
    RUN_TEST(history_ring_rotation);
    RUN_TEST(history_crc_partial_record_and_clock_change);
    RUN_TEST(csv_compartible_con_historial_previo_y_fecha_peru);
    RUN_TEST(csv_capacidad_por_bloques_del_rango_mayor);
    return UNITY_END();
}
