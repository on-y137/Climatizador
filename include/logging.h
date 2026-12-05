#pragma once

#include <Arduino.h>
#include <cstdarg>
#include <cstdio>
#include <cstring>

#include "monitor_wifi.h"

enum class Level { Debug, Info, Warn, Error };

inline void logMessage(Level level, const char* module, const char* format, ...) {
    constexpr Level threshold = Level::Info; // Cambiar a Debug para detallar cada escritura.
    if (level < threshold) return;

    constexpr const char* labels[] = {"DEBUG", "INFO", "WARN", "ERROR"};
    char line[224];
    const int prefix = snprintf(line, sizeof(line), "[+%lu ms] [%s] [%s] ", millis(),
                                labels[static_cast<int>(level)], module);
    if (prefix < 0 || size_t(prefix) >= sizeof(line) - 1) return;
    va_list args;
    va_start(args, format);
    vsnprintf(line + prefix, sizeof(line) - prefix - 1, format, args);
    va_end(args);
    const size_t length = strlen(line);
    line[length] = '\n';
    guardarMensajeMonitorWifi(line, length + 1);
    Serial.write(reinterpret_cast<const uint8_t*>(line), length + 1);
}
