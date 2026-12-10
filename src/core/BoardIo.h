#pragma once
// Plain data shared between the board and whatever drives it (the UI, a test,
// or your own emulator). Inputs are "things a human does to the board",
// outputs are "things you can see/hear" that are not already a register.
//
// Written by the UI thread and read by the emulation thread (and vice versa),
// always under Board::mutex().

#include <array>
#include <cstdint>
#include <deque>

namespace labboard {

struct BoardInputs {
    std::array<bool, 8> switches{};        // SW1..SW8 (keypad matrix)
    std::array<bool, 2> joystickButtons{}; // press on joystick 1 / 2
    // ADC readings, 0..0x7fff, centre ~0x3fff (see docs: always positive)
    std::array<uint16_t, 2> joyX{0x3fff, 0x3fff};
    std::array<uint16_t, 2> joyY{0x3fff, 0x3fff};
    bool touching = false;                 // single-touch capacitive panel
    uint16_t touchX = 0, touchY = 0;       // in LCD pixels
    float temperatureC = 21.0f;
    uint16_t light = 512;                  // LDR, 10-bit ADC (0..1023)
    bool magnetNear = false;               // Hall effect sensor
};

} // namespace labboard
