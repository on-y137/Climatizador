#pragma once

#include "measurements.h"

class Display {
public:
    void tick(uint64_t now, const Measurements& measurements);
    bool available() const;

private:
    bool begin();
    bool nibble(uint8_t value);
    bool command(uint8_t value);
    bool writeRow(unsigned row, const char* text);
    uint64_t nextUpdate_ = 0;
    bool busReady_ = false;
    bool ready_ = false;
    char previous_[2][17]{};
};
