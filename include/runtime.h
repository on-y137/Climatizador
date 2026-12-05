#pragma once

#include "control.h"

struct Snapshot {
    Measurements measurements;
    ControlResult control;
};

struct ClockReference {
    uint32_t epoch = 0;
    uint64_t monotonicMs = 0;
    uint32_t at(uint64_t time) const;
};

uint64_t uptimeMs();
Snapshot readSnapshot();
void publishSnapshot(const Snapshot& snapshot);
ClockReference clockReference();
void synchronizeClock(uint32_t epoch);

const char* sensorName(SensorState state);
