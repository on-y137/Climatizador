#include "storage.h"
#include "logging.h"
#include <LittleFS.h>
#include <cerrno>
#include <cstdio>
#include <limits>
#include <sys/stat.h>
#include <unistd.h>
#include <freertos/semphr.h>

namespace {
using namespace HistoryFormat;
constexpr char Directory[] = "/littlefs/history";
constexpr char Temporary[] = "/littlefs/history/pending.tmp";
// El índice está en RAM. El bloqueo de archivos termina antes de enviar datos por HTTP.
portMUX_TYPE indexLock = portMUX_INITIALIZER_UNLOCKED;
StaticSemaphore_t segmentMutexBuffer;
SemaphoreHandle_t segmentMutex = nullptr;

enum class ReadResult { Ok, Damaged, Missing, IoError };

void pathFor(unsigned slot, char (&path)[40]) {
    snprintf(path, sizeof(path), "%s/%02u.bin", Directory, slot);
}

ReadResult readSegment(unsigned slot, Record* records) {
    char path[40];
    pathFor(slot, path);
    xSemaphoreTake(segmentMutex, portMAX_DELAY);
    FILE* file = fopen(path, "rb");
    if (!file) {
        const int error = errno;
        xSemaphoreGive(segmentMutex);
        return error == ENOENT ? ReadResult::Missing : ReadResult::IoError;
    }
    uint8_t raw[sizeof(Record) * Config::RecordsPerSegment + 1];
    const auto size = fread(raw, 1, sizeof(raw), file);
    const bool ioError = ferror(file);
    fclose(file);
    xSemaphoreGive(segmentMutex);
    if (ioError) return ReadResult::IoError;
    return decode(raw, size, slot, records) ? ReadResult::Ok : ReadResult::Damaged;
}

bool replaceSegment(unsigned slot, const Record* records, unsigned count) {
    FILE* file = fopen(Temporary, "wb");
    if (!file) return false;
    bool written = fwrite(records, sizeof(Record), count, file) == count &&
                   fflush(file) == 0 && fsync(fileno(file)) == 0;
    written = fclose(file) == 0 && written;
    char path[40];
    pathFor(slot, path);
    // Se sincroniza un temporal antes de reemplazar el archivo visible, para conservar el anterior si falla la escritura.
    xSemaphoreTake(segmentMutex, portMAX_DELAY);
    const bool replaced = written && rename(Temporary, path) == 0;
    const int error = errno;
    xSemaphoreGive(segmentMutex);
    if (replaced) return true;
    unlink(Temporary);
    errno = error;
    return false;
}
}

bool Storage::mount() {
    if (!segmentMutex) segmentMutex = xSemaphoreCreateMutexStatic(&segmentMutexBuffer);
    if (!filesystemReady()) {
        // Si falla el montaje, se reintenta sin formatear para proteger el historial.
        const bool mounted = LittleFS.begin(false, "/littlefs", 8, "spiffs");
        if (!mounted) {
            logMessage(Level::Error, "HISTORIAL", "No se pudo montar LittleFS. Cargue la imagen de datos si la particion esta vacia. Se reintentara.");
            return false;
        }
        portENTER_CRITICAL(&indexLock);
        filesystemReady_ = true;
        portEXIT_CRITICAL(&indexLock);
        logMessage(Level::Info, "HISTORIAL", "LittleFS montado; %lu / %lu bytes usados",
                   static_cast<unsigned long>(LittleFS.usedBytes()),
                   static_cast<unsigned long>(LittleFS.totalBytes()));
    }

    if (mkdir(Directory, 0755) != 0 && errno != EEXIST) {
        logMessage(Level::Error, "HISTORIAL", "LittleFS: no se pudo crear el directorio de historial (errno=%d)", errno);
        return false;
    }
    return recover();
}

bool Storage::recover() {
    if (unlink(Temporary) != 0 && errno != ENOENT)
        logMessage(Level::Warn, "HISTORIAL", "LittleFS: no se pudo retirar el temporal previo (errno=%d)", errno);

    uint32_t last = 0;
    uint64_t elapsed = 0;
    unsigned damaged = 0;
    for (unsigned slot = 0; slot < Config::HistorySegments; ++slot) {
        Record records[Config::RecordsPerSegment]{};
        const auto result = readSegment(slot, records);
        if (result == ReadResult::IoError) {
            logMessage(Level::Error, "HISTORIAL", "LittleFS: error de lectura en segmento %u", slot);
            return false;
        }
        if (result == ReadResult::Damaged) ++damaged;
        index_[slot] = {};
        for (const auto& record : records) {
            if (record.sequence > index_[slot].lastSequence)
                index_[slot] = {record.sequence, record.observed};
            if (record.sequence > last) {
                last = record.sequence;
                elapsed = record.observed;
            }
        }
    }

    portENTER_CRITICAL(&indexLock);
    // Retoma la secuencia y el tiempo de funcionamiento del último registro válido al reiniciar.
    baseTime_ = elapsed;
    lastSequence_ = last;
    historyReady_ = true;
    lastWriteOk_ = true;
    portEXIT_CRITICAL(&indexLock);
    if (damaged) logMessage(Level::Warn, "HISTORIAL", "Historial: %u segmentos con datos incompletos o invalidos", damaged);
    logMessage(Level::Info, "HISTORIAL", "Indice recuperado. Ultima secuencia=%lu (0 si no hay muestras).", static_cast<unsigned long>(last));
    return true;
}

bool Storage::append(uint64_t now) {
    using namespace HistoryFormat;
    if (lastSequence_ == std::numeric_limits<uint32_t>::max()) {
        errno = EOVERFLOW;
        return false;
    }
    const auto snapshot = readSnapshot();
    const auto& m = snapshot.measurements;
    Record record{};
    record.sequence = lastSequence_ + 1;
    record.observed = baseTime_ + now / 1000;
    record.epoch = clockReference().at(now);
    if (std::isfinite(m.dht[0].temperature) || std::isfinite(m.dht[0].humidity)) record.flags |= Dht1Valid;
    if (std::isfinite(m.dht[1].temperature) || std::isfinite(m.dht[1].humidity)) record.flags |= Dht2Valid;
    record.air10 = std::isfinite(m.air) ? lroundf(m.air * 10) : Missing;
    record.humidity10 = std::isfinite(m.humidity) ? lroundf(m.humidity * 10) : Missing;
    if (hasReading(m.water.state)) {
        record.flags |= WaterValid;
        record.water10 = lroundf(m.water.temperature * 10);
    }
    if (snapshot.control.heating) record.flags |= RelayOn;
    record.flags |= VentiladorRegistrado;
    if (snapshot.control.ventilating) record.flags |= VentiladorEncendido;
    if (m.temperatureDisagreement || m.humidityDifference >= Config::AvisoDiferenciaHumedadPp)
        record.flags |= Disagreement;
    if (newBoot_) record.flags |= NewBoot;
    seal(record);

    // La secuencia asigna un segmento circular. Se publica como máximo un segmento por muestra.
    const auto address = addressOf(record.sequence);
    Record records[Config::RecordsPerSegment]{};
    if (address.offset) {
        const auto result = readSegment(address.slot, records);
        if (result == ReadResult::IoError) return false;
        for (auto& old : records) {
            if (old.sequence && addressOf(old.sequence).group != address.group) old = {};
        }
    }
    records[address.offset] = record;
    if (!replaceSegment(address.slot, records, address.offset + 1)) return false;

    portENTER_CRITICAL(&indexLock);
    lastSequence_ = record.sequence;
    index_[address.slot] = {record.sequence, record.observed};
    portEXIT_CRITICAL(&indexLock);
    newBoot_ = false;
    logMessage(Level::Debug, "HISTORIAL", "Muestra %lu guardada en LittleFS.", static_cast<unsigned long>(record.sequence));
    return true;
}

void Storage::tick(uint64_t now) {
    if (!historyReady() && now >= nextMount_) {
        nextMount_ = now + Config::StorageRetryMs;
        mount();
    }
    if (now < nextSample_) return;
    nextSample_ = (now / Config::HistoryIntervalMs + 1) * Config::HistoryIntervalMs;
    if (!historyReady()) {
        logMessage(Level::Error, "HISTORIAL", "Historial: muestra omitida; almacenamiento no disponible");
        return;
    }
    const bool written = append(uptimeMs());
    if (!written)
        logMessage(Level::Error, "HISTORIAL", "Historial: muestra omitida; fallo al guardar (errno=%d)", errno);
    else if (!healthy()) logMessage(Level::Info, "HISTORIAL", "Historial: escritura recuperada");
    portENTER_CRITICAL(&indexLock);
    lastWriteOk_ = written;
    portEXIT_CRITICAL(&indexLock);
}

bool Storage::filesystemReady() const {
    portENTER_CRITICAL(&indexLock);
    const bool ready = filesystemReady_;
    portEXIT_CRITICAL(&indexLock);
    return ready;
}

bool Storage::historyReady() const {
    portENTER_CRITICAL(&indexLock);
    const bool ready = historyReady_;
    portEXIT_CRITICAL(&indexLock);
    return ready;
}

bool Storage::healthy() const {
    portENTER_CRITICAL(&indexLock);
    const bool ok = historyReady_ && lastWriteOk_;
    portEXIT_CRITICAL(&indexLock);
    return ok;
}

HistoryWindow Storage::window(uint64_t now, unsigned hours) const {
    portENTER_CRITICAL(&indexLock);
    const uint64_t elapsed = baseTime_ + now / 1000;
    const uint32_t newest = lastSequence_;
    portEXIT_CRITICAL(&indexLock);
    const uint64_t interval = hours * 3600u;
    return {newest, elapsed, elapsed > interval ? elapsed - interval : 0};
}

bool Storage::readGroup(uint32_t group, uint64_t cutoff, HistoryFormat::Record* records) const {
    const unsigned slot = group % Config::HistorySegments;
    portENTER_CRITICAL(&indexLock);
    const auto entry = index_[slot];
    portEXIT_CRITICAL(&indexLock);
    if (!entry.lastSequence || HistoryFormat::addressOf(entry.lastSequence).group != group ||
        entry.lastTime < cutoff) return true;
    const auto result = readSegment(slot, records);
    if (result == ReadResult::IoError || result == ReadResult::Missing) {
        logMessage(Level::Error, "HISTORIAL", "Historial: segmento %u inaccesible durante consulta", slot);
        return false;
    }
    return result == ReadResult::Ok;
}
