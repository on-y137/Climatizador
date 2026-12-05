#pragma once

#include <cstdint>

namespace Config {
// Copia este archivo a config_red_local.h para configurar tu instalación.
constexpr char ApName[] = "CONF_HUM";
constexpr char ApPassword[] = "climatizador-demo";
constexpr char AdminPassword[] = "admin";
constexpr uint8_t IpPuntoAcceso[] = {192, 168, 4, 1};
constexpr uint8_t MascaraPuntoAcceso[] = {255, 255, 255, 0};
constexpr char NombreEquipo[] = "climatizador"; // El acceso por mDNS usa el sufijo .local.
}
