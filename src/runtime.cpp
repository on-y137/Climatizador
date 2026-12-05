#include "runtime.h"
#include <Arduino.h>
#include <esp_timer.h>

namespace {
// Las tareas comparten copias de las lecturas y del estado de los relés.
// Se mantiene la sección crítica corta para que el control pueda seguir su ciclo.
portMUX_TYPE stateLock = portMUX_INITIALIZER_UNLOCKED;
Snapshot current;
ClockReference reference;
}

uint64_t uptimeMs() {
    return esp_timer_get_time() / 1000;
}

Snapshot readSnapshot() {
    portENTER_CRITICAL(&stateLock);
    Snapshot copy = current;
    portEXIT_CRITICAL(&stateLock);
    return copy;
}

void publishSnapshot(const Snapshot& snapshot) {
    portENTER_CRITICAL(&stateLock);
    current = snapshot;
    portEXIT_CRITICAL(&stateLock);
}

ClockReference clockReference() {
    portENTER_CRITICAL(&stateLock);
    ClockReference copy = reference;
    portEXIT_CRITICAL(&stateLock);
    return copy;
}

void synchronizeClock(uint32_t epoch) {
    // Vincula la hora del navegador al reloj monotónico que usan los intervalos del firmware.
    const uint64_t now = uptimeMs();
    portENTER_CRITICAL(&stateLock);
    reference = {epoch, now};
    portEXIT_CRITICAL(&stateLock);
}

uint32_t ClockReference::at(uint64_t time) const {
    if (!epoch || time < monotonicMs) return 0;
    const uint64_t result = epoch + (time - monotonicMs) / 1000;
    return result < Config::EpochMax ? result : 0;
}

const char* sensorName(SensorState state) {
    switch (state) {
        case SensorState::Waiting: return "espera";
        case SensorState::Ok: return "ok";
        case SensorState::Error: return "error";
        case SensorState::Offline: return "sin_respuesta";
        case SensorState::Stale: return "desactualizado";
        case SensorState::Retrying: return "reintento";
        case SensorState::Disabled: return "desactivado";
    }
    return "error";
}
