#include "history_format.h"
#include <cinttypes>
#include <cstdio>
#include <cstring>

namespace HistoryFormat {
namespace {
constexpr uint8_t Version = 1;

void fechaPeru(uint32_t epoch, char (&fecha)[20]) {
    if (!epoch) return;
    // UTC-5. Conversión independiente de time_t de 32 bits en Arduino-ESP32 2.x.
    const uint32_t local = epoch - 5 * 3600;
    uint32_t dias = local / 86400;
    const unsigned hora = (local / 3600) % 24;
    const unsigned minuto = (local / 60) % 60;
    const unsigned segundo = local % 60;
    const auto bisiesto = [](unsigned anio) { return anio % 4 == 0 && (anio % 100 != 0 || anio % 400 == 0); };
    unsigned anio = 1970;
    while (dias >= 365u + bisiesto(anio)) {
        dias -= 365u + bisiesto(anio);
        ++anio;
    }
    const unsigned diasDelMes[] = {31, 28u + bisiesto(anio), 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
    unsigned mes = 0;
    while (dias >= diasDelMes[mes]) dias -= diasDelMes[mes++];
    snprintf(fecha, sizeof(fecha), "%04u-%02u-%02u %02u:%02u:%02u", anio, mes + 1,
             unsigned(dias + 1), hora, minuto, segundo);
}

uint32_t checksum(const Record& record) {
    const auto* bytes = reinterpret_cast<const uint8_t*>(&record);
    uint32_t crc = 0xffffffffu;
    for (size_t i = 0; i < offsetof(Record, crc); ++i) {
        crc ^= bytes[i];
        for (unsigned bit = 0; bit < 8; ++bit)
            crc = (crc >> 1) ^ ((crc & 1u) ? 0xedb88320u : 0u);
    }
    return ~crc;
}
}

Address addressOf(uint32_t sequence) {
    const uint32_t index = sequence - 1;
    const uint32_t group = index / Config::RecordsPerSegment;
    return {group, group % Config::HistorySegments, index % Config::RecordsPerSegment};
}

uint32_t earliestGroup(uint32_t latestGroup) {
    return latestGroup < Config::HistorySegments ? 0 : latestGroup - Config::HistorySegments + 1;
}

void seal(Record& record) {
    record.version = Version;
    record.reserved = 0;
    record.crc = checksum(record);
}

bool valid(const Record& record, unsigned slot, unsigned offset) {
    if (record.version != Version || !record.sequence || !record.observed || record.reserved ||
        ((record.flags & VentiladorEncendido) && !(record.flags & VentiladorRegistrado)) ||
        checksum(record) != record.crc)
        return false;
    const Address address = addressOf(record.sequence);
    return address.slot == slot && address.offset == offset &&
           (!record.epoch || (record.epoch >= Config::EpochMin && record.epoch < Config::EpochMax)) &&
           (record.air10 == Missing || (record.air10 >= -450 && record.air10 <= 850)) &&
           (record.humidity10 == Missing || (record.humidity10 >= 0 && record.humidity10 <= 1000)) &&
           record.water10 >= -550 && record.water10 <= 1250;
}

bool decode(const uint8_t* data, size_t size, unsigned slot, Record* records) {
    const Record empty{};
    bool complete = size != 0 && size % sizeof(Record) == 0 &&
                    size <= Config::RecordsPerSegment * sizeof(Record);
    for (unsigned i = 0; i < Config::RecordsPerSegment; ++i) {
        records[i] = empty;
        if (size < (i + 1) * sizeof(Record)) continue;
        Record candidate;
        memcpy(&candidate, data + i * sizeof(Record), sizeof(Record));
        if (valid(candidate, slot, i)) records[i] = candidate;
        else if (memcmp(&candidate, &empty, sizeof(Record)) != 0) complete = false;
    }
    return complete;
}

int escribirFilaCsv(char* buffer, size_t capacidad, const Record& r) {
    char fecha[20]{}, aire[8]{}, agua[8]{}, humedad[8]{};
    fechaPeru(r.epoch, fecha);
    if (hasAir(r)) snprintf(aire, sizeof(aire), "%.1f", r.air10 / 10.0);
    if (hasHumidity(r)) snprintf(humedad, sizeof(humedad), "%.1f", r.humidity10 / 10.0);
    if (r.flags & WaterValid) snprintf(agua, sizeof(agua), "%.1f", r.water10 / 10.0);

    const char* ventilador = "";
    if (r.flags & VentiladorRegistrado) ventilador = r.flags & VentiladorEncendido ? "1" : "0";
    return snprintf(buffer, capacidad, "%s,%" PRIu64 ",%s,%s,%s,%d,%s,%d,%d,%d,%d,%d\r\n",
                    fecha, r.observed, aire, agua, humedad, bool(r.flags & RelayOn), ventilador,
                    bool(r.flags & Dht1Valid), bool(r.flags & Dht2Valid), bool(r.flags & WaterValid),
                    bool(r.flags & NewBoot), bool(r.flags & Disagreement));
}
}
