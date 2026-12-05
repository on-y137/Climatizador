#pragma once

#include <cstdint>

// La configuración del equipo puede guardarse en un archivo local sin subirla a Git.
#if __has_include("config_red_local.h")
#include "config_red_local.h"
#else
#include "config_red_ejemplo.h"
#endif

namespace Config {
constexpr char Firmware[] = "1.3.9";

static_assert(sizeof(ApPassword) >= 9 && sizeof(ApPassword) <= 64, "La clave Wi-Fi admite 8 a 63 caracteres");
static_assert(sizeof(AdminPassword) > 1 && sizeof(AdminPassword) <= 65, "La clave web admite 1 a 64 caracteres");
static_assert(sizeof(NombreEquipo) > 1 && sizeof(NombreEquipo) <= 64, "Longitud de nombre mDNS invalida");
constexpr unsigned ApClients = 4;
constexpr unsigned ApChannel = 1;
constexpr uint16_t PuertoMonitorWifi = 2323;
constexpr uint32_t NetworkRetryMs = 10000;
constexpr uint32_t StorageRetryMs = 30000;

// Intervalos de lectura y caducidad en milisegundos. Cada DHT22 necesita al menos 2 s entre lecturas.
constexpr uint32_t DhtIntervalMs = 3000;
constexpr uint32_t DhtStaleMs = 10000;
constexpr uint32_t WaterIntervalMs = 2500;
constexpr uint32_t WaterConversionMs = 750;
constexpr uint32_t WaterStaleMs = 8500;
constexpr uint8_t SensorConfirmations = 3;

// Una diferencia de temperatura grande bloquea el control normal. La diferencia de humedad solo genera un aviso.
constexpr float DhtDiffTemperature = 3.0f;
constexpr float AvisoDiferenciaHumedadPp = 25.0f;

// Tiempos y límites de seguridad para evitar sobrecalentamiento y ciclos rápidos de los relés.
constexpr uint32_t SensorRecoveryMs = 10000;
constexpr uint32_t MinOnMs = 30000;
constexpr uint32_t MinOffMs = 60000;
constexpr uint32_t DemandWarningMs = 2700000;
constexpr float WaterSafetyBase = 33.0f;
constexpr float AirSafetyBase = 32.0f;
constexpr float WaterSafetyMargin = 2.0f;
constexpr float AirSafetyMargin = 3.0f;
constexpr float HumidityCeiling = 95.0f;
constexpr float AirMargin = 0.6f;
constexpr float HumidityMargin = 3.0f;
constexpr float MargenTemperaturaVentilador = 1.0f;
constexpr float MargenHumedadVentilador = 5.0f;
constexpr uint32_t ReposoMinimoVentiladorMs = 30000;
constexpr uint32_t LcdIntervalMs = 500;
constexpr bool LcdSingleLine = false; // Prueba true si el LCD tiene poco contraste a 3,3 V.
constexpr unsigned SerialBaud = 115200;
constexpr uint32_t DiagnosticsMs = 10000;

// El historial es circular. El límite del CSV acota el trabajo de cada descarga.
constexpr uint32_t HistoryIntervalMs = 300000;
constexpr uint32_t HistoryIntervalSeconds = HistoryIntervalMs / 1000;
constexpr unsigned RecordsPerSegment = 12;
constexpr unsigned HistorySegments = 72;
constexpr unsigned HistoryCapacity = RecordsPerSegment * HistorySegments;
constexpr unsigned MaxHorasCsv = 24;
constexpr uint32_t TiempoMaximoDescargaMs = 6000;
constexpr uint32_t EpochMin = 1704067200; // 2024-01-01 UTC
constexpr uint32_t EpochMax = 4102444800; // 2100-01-01 UTC, exclusive
constexpr unsigned MaxJsonBody = 160;
constexpr uint32_t AuthRetryMs = 1500;

// Rangos que puede guardar el usuario desde la web. Los límites de seguridad se aplican aparte.
struct Range {
    float min;
    float max;
};
constexpr Range WaterTarget{20.0f, 38.0f};
constexpr Range AirTarget{18.0f, 35.0f};
constexpr Range HumidityTarget{50.0f, 90.0f};
constexpr Range HumidityCorrection{-25.0f, 25.0f}; // Puntos porcentuales.
constexpr Range TemperatureCorrection{-5.0f, 5.0f}; // Grados Celsius.
}
