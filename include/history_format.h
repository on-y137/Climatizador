#pragma once

#include "config.h"
#include <cstddef>

namespace HistoryFormat {
enum Flags : uint8_t {
    Dht1Valid = 1, Dht2Valid = 2, WaterValid = 4, RelayOn = 8,
    NewBoot = 16, Disagreement = 32, VentiladorEncendido = 64, VentiladorRegistrado = 128
};
constexpr int16_t Missing = INT16_MIN;

// Formato binario de LittleFS. Un epoch de cero indica una muestra sin hora sincronizada.
struct Record {
    uint64_t observed;
    uint32_t sequence;
    uint32_t epoch;
    int16_t air10;
    int16_t water10;
    int16_t humidity10;
    uint8_t flags;
    uint8_t version;
    uint32_t reserved;
    uint32_t crc;
};
inline bool hasAir(const Record& record) {
    return (record.flags & (Dht1Valid | Dht2Valid)) && record.air10 != Missing;
}
inline bool hasHumidity(const Record& record) {
    return (record.flags & (Dht1Valid | Dht2Valid)) && record.humidity10 != Missing;
}
static_assert(sizeof(Record) == 32 && offsetof(Record, crc) == 28, "Formato LittleFS v1");
static_assert(Config::HistoryCapacity - Config::RecordsPerSegment >= 576, "Historial minimo");

struct Address {
    uint32_t group;
    unsigned slot;
    unsigned offset;
};

Address addressOf(uint32_t sequence);
uint32_t earliestGroup(uint32_t latestGroup);
void seal(Record& record);
bool valid(const Record& record, unsigned slot, unsigned offset);
bool decode(const uint8_t* data, size_t size, unsigned slot, Record* records);

constexpr unsigned BytesFilaCsv = 112;
constexpr char CabeceraCsv[] =
    "fecha_hora_peru,segundos_de_funcionamiento,temperatura_interior_c,temperatura_agua_c,humedad_pct,"
    "calentador,ventilador,dht_1_valido,dht_2_valido,sonda_agua_valida,reinicio,discrepancia_sensores\r\n";
int escribirFilaCsv(char* buffer, size_t capacidad, const Record& record);
}
