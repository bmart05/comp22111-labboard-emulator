#pragma once
// Devices that draw something: the 8x8 LED matrix, the 240x320 ILI9341 LCD,
// and the LCD's capacitive touch controller.

#include "core/Peripheral.h"
#include "core/BoardIo.h"

#include <array>
#include <vector>

namespace labboard {

// Busy-time helper: the real devices sit behind I2C/SPI, so "start" writes
// leave the device busy for a while. Software that forgets to poll the status
// register breaks on the real board, so the emulator keeps the delay too.
struct BusyTimer {
    uint64_t remaining = 0;
    void start(uint64_t cycles) { remaining = cycles; }
    bool busy() const { return remaining != 0; }
    // Returns true on the tick the operation finishes.
    bool tick(uint64_t cycles);
};

// Grove 8x8 RGB LED matrix (MY9221) behind I2C.
// 0x0000 status (write 1 = flush frame, reads 1 while flushing),
// 0x0100 + 4*N frame buffer byte N (row-major, top-left first).
// The visible LEDs only change when a flush completes, like the hardware.
class LedMatrix : public Peripheral {
public:
    std::string_view name() const override { return "LED matrix"; }
    uint32_t read(uint32_t offset, AccessSize size) override;
    void write(uint32_t offset, uint32_t value, AccessSize size) override;
    void tick(uint64_t cycles) override;   // finish flush -> copy frame to `shown`
    void reset() override;
    std::array<uint8_t, 64> frame{};   // what the program has written
    std::array<uint8_t, 64> shown{};   // what the LEDs currently display
    BusyTimer flush;
    // Map a frame value to RGB: 0xff black, 0xfe white, else hue spectrum.
    static uint32_t toRgb(uint8_t value);
};

// ILI9341 LCD controller, portrait 240x320 (rows of 240 pixels, per the 2026
// spec's framestore example), RGB565.
// Registers per the doc: status, init commands (0x18..0x2C), rectangle
// engine (0x40..0x54) and a word-per-pixel framestore at 0x100.
class Lcd : public Peripheral {
public:
    static constexpr int kWidth = 240, kHeight = 320;
    std::string_view name() const override { return "LCD"; }
    uint32_t read(uint32_t offset, AccessSize size) override;
    void write(uint32_t offset, uint32_t value, AccessSize size) override;
    void tick(uint64_t cycles) override;   // completes commands / rectangle fills
    void reset() override;

    std::vector<uint16_t> pixels = std::vector<uint16_t>(kWidth * kHeight); // RGB565 framestore
    uint32_t rectX1 = 0, rectX2 = 0, rectY1 = 0, rectY2 = 0, rectColour = 0, clearColour = 0;
    bool sleeping = true, displayOn = false, rgb565 = false;
    uint64_t frameVersion = 0;      // bumped on every pixel change so the UI only re-uploads when needed
    uint64_t droppedWhileBusy = 0;  // commands sent without waiting for idle (shown as a warning)
    BusyTimer busy;
private:
    void drawRect();                // fill the rectangle registers' area (inclusive bounds)
    void waitForIdle();             // stall the CPU until the current transfer ends
};

// FocalTech capacitive touch controller (single touch) behind I2C.
// 0x0 status ([31:24] busy state, [0] touch IRQ), 0x100 + 4*R reads touch register R
// (R=2 TD_STATUS: touch count, R=3..6: P1_XH, P1_XL, P1_YH, P1_YL).
class LcdTouch : public Peripheral {
public:
    explicit LcdTouch(const BoardInputs& in) : in_(in) {}
    std::string_view name() const override { return "Touch"; }
    uint32_t read(uint32_t offset, AccessSize size) override;
    void write(uint32_t offset, uint32_t value, AccessSize size) override;
    void tick(uint64_t cycles) override;
    void reset() override;
    bool swapXY = false, mirrorX = false, mirrorY = false;   // orientation fix-ups, set from the UI
private:
    uint8_t touchRegister(uint8_t reg) const;   // synthesise FT6x06 register contents from BoardInputs
    const BoardInputs& in_;
    std::array<uint8_t, 256> regs_{};           // registers a program wrote (thresholds etc.)
    BusyTimer busy_;
};

} // namespace labboard
