#pragma once
// Base class every memory-mapped device on the board derives from.
//
// Mirrors the shared Verilog port list (cs/rd/wr/address/wr_data/rd_data):
// the Bus does the chip-select decode and hands each device an *offset*
// inside its own window, so a device never needs to know its base address.

#include <cstdint>
#include <string_view>

namespace labboard {

enum class AccessSize : uint8_t { Byte = 1, Half = 2, Word = 4 };

class Peripheral {
public:
    virtual ~Peripheral() = default;

    // Human readable name, shown in the debug UI and in bus-error logs.
    virtual std::string_view name() const = 0;

    // Read a register. `offset` is relative to the device base address.
    // Most devices only decode whole words, so they ignore `size`.
    virtual uint32_t read(uint32_t offset, AccessSize size) = 0;

    // Write a register. `value` is already shifted to the low bits.
    virtual void write(uint32_t offset, uint32_t value, AccessSize size) = 0;

    // Advance the device by `cycles` clock cycles of the 50 MHz system clock.
    // Used for anything time-based: timers, I2C "busy" delays, buzzer notes.
    virtual void tick(uint64_t cycles) { (void)cycles; }

    // Return to power-on state (Bennett "Reset Periph", UI reset button).
    virtual void reset() {}

    // Clock cycles the last access held the CPU for (the Verilog `stall`
    // output). The Bus collects this after every access and the CPU adds it
    // to the instruction's cycle count, so blocking I2C reads cost real time.
    uint32_t takeStall() { uint32_t s = stall_; stall_ = 0; return s; }

protected:
    void stallFor(uint32_t cycles) { stall_ += cycles; }

private:
    uint32_t stall_ = 0;
};

} // namespace labboard
