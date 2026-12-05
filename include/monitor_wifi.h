#pragma once

#include <cstddef>
#include <cstdint>

void guardarMensajeMonitorWifi(const char* linea, size_t longitud);
void atenderMonitorWifi(uint64_t ahora, bool redActiva);
