#include "DisplayDevices.h"

#include "Timing.h"

#include <algorithm>
#include <cmath>

namespace labboard {

bool BusyTimer::tick(uint64_t cycles) {
    if (remaining == 0) return false;
    if (cycles >= remaining) { remaining = 0; return true; }
    remaining -= cycles;
    return false;
}

// ========================================================== LED matrix =====
namespace {
constexpr uint32_t kLedStatus = 0x0000;
constexpr uint32_t kLedFrameBase = 0x0100;
constexpr uint32_t kLedFrameEnd = kLedFrameBase + 4 * 64;
constexpr uint64_t kLedFlushCycles = timing::i2cTransfer(72);   // 8 header + 64 pixel bytes
} // namespace

uint32_t LedMatrix::read(uint32_t offset, AccessSize) {
    offset &= 0xffff;
    if (offset == kLedStatus) return flush.busy() ? 1 : 0;
    if (offset >= kLedFrameBase && offset < kLedFrameEnd) return frame[(offset - kLedFrameBase) >> 2];
    return 0;
}

void LedMatrix::write(uint32_t offset, uint32_t value, AccessSize) {
    offset &= 0xffff;
    if (offset == kLedStatus) {
        // A flush request while one is running is ignored, like the Verilog.
        if (!flush.busy() && (value & 0xff) == 1) flush.start(kLedFlushCycles);
        return;
    }
    // Spec: frame buffer writes are ignored while a flush is streaming it out.
    if (offset >= kLedFrameBase && offset < kLedFrameEnd && !flush.busy())
        frame[(offset - kLedFrameBase) >> 2] = static_cast<uint8_t>(value);
}

void LedMatrix::tick(uint64_t cycles) {
    if (flush.tick(cycles)) shown = frame;   // LEDs change when the I2C transfer completes
}

void LedMatrix::reset() {
    frame.fill(0xff);   // 0xff = off/black, the Verilog's reset value
    shown.fill(0xff);
    flush = {};
}

uint32_t LedMatrix::toRgb(uint8_t v) {
    if (v == 0xff) return 0x000000;
    if (v == 0xfe) return 0xffffff;
    // 0x00..0xfd sweeps the hue wheel red -> orange -> yellow -> green -> blue -> red.
    const float h = (static_cast<float>(v) / 0xfe) * 6.0f;
    const float x = 1.0f - std::fabs(std::fmod(h, 2.0f) - 1.0f);
    float r = 0, g = 0, b = 0;
    switch (static_cast<int>(h)) {
    case 0: r = 1; g = x; break;
    case 1: r = x; g = 1; break;
    case 2: g = 1; b = x; break;
    case 3: g = x; b = 1; break;
    case 4: r = x; b = 1; break;
    default: r = 1; b = x; break;
    }
    auto c = [](float f) { return static_cast<uint32_t>(std::lround(f * 255.0f)); };
    return (c(r) << 16) | (c(g) << 8) | c(b);
}

// ================================================================= LCD =====
namespace {
constexpr uint32_t kLcdStatus = 0x00;
constexpr uint32_t kLcdClearCmd = 0x10;      // undocumented, in LcdController.sv
constexpr uint32_t kLcdClearColour = 0x14;   // undocumented, in LcdController.sv
constexpr uint32_t kLcdExitSleep = 0x18;
constexpr uint32_t kLcdSetRgb565 = 0x1C;
constexpr uint32_t kLcdDisplayOn = 0x20;
constexpr uint32_t kLcdPowerMode = 0x24;
constexpr uint32_t kLcdSelfDiag = 0x28;
constexpr uint32_t kLcdSoftReset = 0x2C;
constexpr uint32_t kLcdDrawRect = 0x40;
constexpr uint32_t kLcdRectX1 = 0x44, kLcdRectX2 = 0x48, kLcdRectY1 = 0x4C, kLcdRectY2 = 0x50, kLcdRectCol = 0x54;
constexpr uint32_t kLcdFrameBase = 0x100;
constexpr uint32_t kLcdFrameEnd = kLcdFrameBase + 4 * Lcd::kWidth * Lcd::kHeight;
constexpr uint64_t kWindowHeader = 11;   // CASET(1+4) + PASET(1+4) + RAMWR(1)
} // namespace

uint32_t Lcd::read(uint32_t offset, AccessSize) {
    offset &= 0xfffff;
    switch (offset) {
    case kLcdStatus: return busy.busy() ? 1 : 0;
    case kLcdClearColour: return clearColour;
    case kLcdPowerMode:
        stallFor(static_cast<uint32_t>(timing::spiTransfer(3)));
        // ILI9341 RDDPM: bit7 booster, bit4 sleep out, bit3 normal mode, bit2 display on
        return 0x08 | (sleeping ? 0 : 0x90) | (displayOn ? 0x04 : 0);
    case kLcdSelfDiag:
        stallFor(static_cast<uint32_t>(timing::spiTransfer(3)));
        return sleeping ? 0x00 : 0xC0;
    case kLcdRectX1: return rectX1;
    case kLcdRectX2: return rectX2;
    case kLcdRectY1: return rectY1;
    case kLcdRectY2: return rectY2;
    case kLcdRectCol: return rectColour;
    default: break;
    }
    if (offset >= kLcdFrameBase && offset < kLcdFrameEnd) {
        waitForIdle();   // spec: a pixel access while busy waits, it is not dropped
        stallFor(static_cast<uint32_t>(timing::spiTransfer(kWindowHeader + 3)));
        return pixels[(offset - kLcdFrameBase) >> 2];
    }
    return 0xFFF;   // undecoded offsets read 0xFFF in the Verilog
}

void Lcd::write(uint32_t offset, uint32_t value, AccessSize) {
    offset &= 0xfffff;
    // Register writes that only latch values are always accepted.
    switch (offset) {
    case kLcdRectX1: rectX1 = value & 0xffff; return;
    case kLcdRectX2: rectX2 = value & 0xffff; return;
    case kLcdRectY1: rectY1 = value & 0xffff; return;
    case kLcdRectY2: rectY2 = value & 0xffff; return;
    case kLcdRectCol: rectColour = value & 0xffff; return;
    case kLcdClearColour: clearColour = value & 0xffff; return;
    case kLcdStatus: if ((value & 1) == 0) busy = {}; return;
    case kLcdPowerMode: case kLcdSelfDiag: return;   // read-only: ignored, never stall
    default: break;
    }

    // Pixel writes issued while busy wait for idle, then run.
    if (offset >= kLcdFrameBase && offset < kLcdFrameEnd) {
        waitForIdle();
        pixels[(offset - kLcdFrameBase) >> 2] = static_cast<uint16_t>(value);
        ++frameVersion;
        busy.start(timing::spiTransfer(kWindowHeader + 2));
        return;
    }

    // Everything else starts an SPI transaction, which the controller can
    // only do when idle. Count the ones a program sends too early.
    if (busy.busy()) { ++droppedWhileBusy; return; }

    switch (offset) {
    case kLcdSoftReset:
        sleeping = true; displayOn = false; rgb565 = false;
        busy.start(timing::spiTransfer(1));
        return;
    case kLcdExitSleep: sleeping = false; busy.start(timing::spiTransfer(1)); return;
    case kLcdSetRgb565: rgb565 = true; busy.start(timing::spiTransfer(2)); return;
    case kLcdDisplayOn: displayOn = true; busy.start(timing::spiTransfer(1)); return;
    case kLcdClearCmd:
        if (value & 1) {
            std::fill(pixels.begin(), pixels.end(), static_cast<uint16_t>(clearColour));
            ++frameVersion;
            busy.start(timing::spiTransfer(kWindowHeader + 2ull * kWidth * kHeight));
        }
        return;
    case kLcdDrawRect: if (value & 1) drawRect(); return;   // bit 0 clear: ignored
    default: break;
    }
}

void Lcd::waitForIdle() {
    if (!busy.busy()) return;
    stallFor(static_cast<uint32_t>(std::min<uint64_t>(busy.remaining, UINT32_MAX)));
    busy = {};
}

void Lcd::drawRect() {
    // Same rejection rule as the Verilog: inverted rectangles do nothing.
    if (rectX2 < rectX1 || rectY2 < rectY1) return;
    const uint32_t x2 = std::min<uint32_t>(rectX2, kWidth - 1);
    const uint32_t y2 = std::min<uint32_t>(rectY2, kHeight - 1);
    for (uint32_t y = rectY1; y <= y2; ++y)
        for (uint32_t x = rectX1; x <= x2; ++x)
            pixels[y * kWidth + x] = static_cast<uint16_t>(rectColour);
    ++frameVersion;
    const uint64_t n = uint64_t(rectX2 - rectX1 + 1) * (rectY2 - rectY1 + 1);
    busy.start(timing::spiTransfer(kWindowHeader + 2 * n));
}

void Lcd::tick(uint64_t cycles) { busy.tick(cycles); }

void Lcd::reset() {
    std::fill(pixels.begin(), pixels.end(), 0);
    rectX1 = rectX2 = rectY1 = rectY2 = rectColour = clearColour = 0;
    sleeping = true; displayOn = false; rgb565 = false;
    droppedWhileBusy = 0;
    busy = {};
    ++frameVersion;
}

// =============================================================== Touch =====
namespace {
constexpr uint32_t kTouchStatus = 0x0;
constexpr uint32_t kTouchRegBase = 0x100;
constexpr uint32_t kTouchReadCycles = timing::i2cTransfer(1) + timing::i2cTransfer(1);  // set pointer, read byte
} // namespace

uint8_t LcdTouch::touchRegister(uint8_t reg) const {
    // The emulator reports coordinates in LCD pixels by default. The real
    // panel is portrait-native, so `swapXY` / mirror flags let you match
    // whatever orientation the board's glass turns out to have.
    uint16_t x = in_.touchX, y = in_.touchY;
    if (swapXY) std::swap(x, y);
    if (mirrorX) x = static_cast<uint16_t>((swapXY ? Lcd::kHeight : Lcd::kWidth) - 1 - x);
    if (mirrorY) y = static_cast<uint16_t>((swapXY ? Lcd::kWidth : Lcd::kHeight) - 1 - y);
    const bool t = in_.touching;
    switch (reg) {
    case 0x00: return 0x00;                                     // DEV_MODE: working
    case 0x01: return 0x00;                                     // GEST_ID: none
    case 0x02: return t ? 1 : 0;                                // TD_STATUS: touch count
    case 0x03: return static_cast<uint8_t>((t ? 0x80 : 0x40) | ((x >> 8) & 0x0f));  // event: contact / lift-up
    case 0x04: return static_cast<uint8_t>(x & 0xff);
    case 0x05: return static_cast<uint8_t>((y >> 8) & 0x0f);   // touch id 0
    case 0x06: return static_cast<uint8_t>(y & 0xff);
    case 0x07: return t ? 0x20 : 0;                             // weight
    case 0x08: return t ? 0x10 : 0;                             // area
    case 0xA3: return 0x06;                                     // chip id (FT6206)
    case 0xA6: return 0x03;                                     // firmware version
    case 0xA8: return 0x11;                                     // FocalTech panel id
    default:   return regs_[reg];
    }
}

uint32_t LcdTouch::read(uint32_t offset, AccessSize) {
    offset &= 0xffff;
    // [31:24] controller state (non-zero while an I2C write is running), [0] live touch IRQ.
    if (offset == kTouchStatus) return (busy_.busy() ? (1u << 24) : 0u) | (in_.touching ? 1u : 0u);
    // Register reads block the CPU for the whole I2C round trip.
    stallFor(static_cast<uint32_t>(kTouchReadCycles));
    return touchRegister(static_cast<uint8_t>(((offset - kTouchRegBase) >> 2) & 0xff));
}

void LcdTouch::write(uint32_t offset, uint32_t value, AccessSize) {
    offset &= 0xffff;
    if (offset < kTouchRegBase) return;
    regs_[((offset - kTouchRegBase) >> 2) & 0xff] = static_cast<uint8_t>(value);
    busy_.start(timing::i2cTransfer(2));
}

void LcdTouch::tick(uint64_t cycles) { busy_.tick(cycles); }

void LcdTouch::reset() { regs_.fill(0); busy_ = {}; }

} // namespace labboard
