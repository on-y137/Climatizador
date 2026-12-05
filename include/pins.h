#pragma once

#include <cstdint>

namespace Pines {
constexpr int GpioDatosDhtInterior1 = 17;
constexpr int GpioDatosDhtInterior2 = 18;
// El DS18B20 usa tres hilos y una resistencia de 4,7 kΩ entre datos y 3,3 V.
constexpr int GpioDatosSondaAgua = 16;
constexpr int GpioReleCalentadorAgua = 27;
constexpr int GpioReleVentilador = 26;
// false indica un relé activo en LOW. Ajusta cada canal según el módulo.
constexpr bool ReleCalentadorActivoEnAlto = false;
constexpr bool ReleVentiladorActivoEnAlto = false;
constexpr int GpioSdaPantalla = 21;
constexpr int GpioSclPantalla = 22;
constexpr uint8_t DireccionI2cPantalla = 0x27;
}
