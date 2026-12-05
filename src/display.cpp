#include "display.h"
#include "config.h"
#include "logging.h"
#include "pins.h"
#include <Wire.h>
#include <atomic>
#include <cstring>

namespace {
// En el PCF8574, P0 selecciona datos, P2 da el pulso de escritura y P3 enciende la luz.
constexpr uint8_t Backlight = 0x08;
constexpr uint8_t Enable = 0x04;
constexpr uint8_t DataMode = 0x01;
std::atomic<bool> lcdReady{false};

void queueNibble(uint8_t highBits, bool dataMode) {
    const uint8_t bits = (highBits & 0xF0) | Backlight | (dataMode ? DataMode : 0);
    Wire.write(bits);
    Wire.write(bits | Enable);
    Wire.write(bits);
}

void queueByte(uint8_t value, bool dataMode) {
    queueNibble(value, dataMode);
    queueNibble(value << 4, dataMode);
}

void formatValue(float value, char (&output)[8]) {
    if (!std::isfinite(value)) {
        strcpy(output, "--.-");
        return;
    }
    const int width = snprintf(output, sizeof(output), "%.1f", value);
    if (Config::LcdSingleLine && width > 4) snprintf(output, sizeof(output), "%.0f", value);
}
}

bool Display::available() const {
    return lcdReady.load();
}

bool Display::nibble(uint8_t value) {
    Wire.beginTransmission(Pines::DireccionI2cPantalla);
    queueNibble(value << 4, false);
    return Wire.endTransmission() == 0;
}

bool Display::command(uint8_t value) {
    Wire.beginTransmission(Pines::DireccionI2cPantalla);
    queueByte(value, false);
    return Wire.endTransmission() == 0;
}

bool Display::begin() {
    if (!busReady_) {
        busReady_ = Wire.begin(Pines::GpioSdaPantalla, Pines::GpioSclPantalla, 100000);
        if (!busReady_) return false;
        Wire.setTimeOut(20);
    }

    // A 3,3 V se deja estabilizar el HD44780 antes de iniciar la interfaz de 4 bits.
    delay(50);
    if (!nibble(3)) return false;
    delay(5);
    if (!nibble(3)) return false;
    delay(1);
    const uint8_t functionSet = Config::LcdSingleLine ? 0x20 : 0x28;
    if (!nibble(3) || !nibble(2) || !command(functionSet) || !command(0x08) || !command(0x06))
        return false;
    memset(previous_, 0, sizeof(previous_));
    return true;
}

bool Display::writeRow(unsigned row, const char* text) {
    Wire.beginTransmission(Pines::DireccionI2cPantalla);
    queueByte(row == 0 ? 0x80 : 0xC0, false);
    for (unsigned i = 0; i < 16; ++i) queueByte(text[i], true);
    return Wire.endTransmission() == 0;
}

void Display::tick(uint64_t now, const Measurements& m) {
    if (now < nextUpdate_) return;
    const bool initializing = !ready_;
    if (initializing) {
        ready_ = begin();
        if (!ready_) {
            logMessage(Level::Warn, "LCD", "No responde en I2C 0x%02X. Revise direccion, cableado SDA/SCL y alimentacion.",
                       unsigned(Pines::DireccionI2cPantalla));
            nextUpdate_ = now + Config::NetworkRetryMs;
            return;
        }
    }

    char air[8], water[8], humidity[8];
    char rows[2][32];
    formatValue(m.air, air);
    formatValue(hasReading(m.water.state) ? m.water.temperature : NAN, water);
    formatValue(m.humidity, humidity);
    constexpr unsigned Degree = 0xDF; // ROM A00 de HD44780.
    if (Config::LcdSingleLine) {
        snprintf(rows[0], sizeof(rows[0]), "I%4sA%4sH%4s%%", air, water, humidity);
    } else {
        if (strlen(air) <= 4 && strlen(water) <= 4)
            snprintf(rows[0], sizeof(rows[0]), "TI%4s%c TA%4s%cC", air, Degree, water, Degree);
        else
            snprintf(rows[0], sizeof(rows[0]), "TI%5s%cTA%5s%c", air, Degree, water, Degree);
        snprintf(rows[1], sizeof(rows[1]), "H.I:%5s%%      ", humidity);
    }

    const unsigned rowCount = Config::LcdSingleLine ? 1 : 2;
    // La pantalla conserva el texto. Escribimos solo las filas que cambian para evitar parpadeos.
    for (unsigned row = 0; row < rowCount && ready_; ++row) {
        const char* text = rows[row];
        if (memcmp(text, previous_[row], 16) != 0) {
            ready_ = writeRow(row, text);
            if (ready_) memcpy(previous_[row], text, 16);
        }
    }
    if (initializing && ready_) ready_ = command(0x0C);
    if (initializing && ready_)
        logMessage(Level::Info, "LCD", "Pantalla 16x2 en I2C 0x%02X. Modo %s.",
                   unsigned(Pines::DireccionI2cPantalla), Config::LcdSingleLine ? "una linea con tres lecturas" : "dos lineas");
    if (!ready_) logMessage(Level::Warn, "LCD", "Fallo de escritura I2C. Se reintentara en el siguiente ciclo de recuperacion.");
    lcdReady.store(ready_);
    nextUpdate_ = now + (ready_ ? Config::LcdIntervalMs : Config::NetworkRetryMs);
}
