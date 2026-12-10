#pragma once
// Address decoder + data path: the software equivalent of
// RISCV_memory_decoder.sv. Owns no devices, only routes accesses to them.

#include "Peripheral.h"

#include <cstdint>
#include <functional>
#include <vector>

namespace labboard {

struct BusRegion {
    uint32_t base;
    uint32_t size;        // window size in bytes (0x10000 for most devices)
    Peripheral* device;
    // Peripherals only decode whole words: the Bus aligns the offset and
    // picks the byte lane for lb/lh. RAM handles bytes itself.
    bool byteAddressable;
};

// Result of a bus access. `ok == false` means nothing was mapped there,
// which the CPU turns into a load/store access fault.
struct BusResult {
    uint32_t value = 0;
    bool ok = true;
    uint32_t stall = 0;   // extra cycles the device held the bus
};

class Bus {
public:
    // Map `device` at [base, base+size). Regions must not overlap.
    void attach(Peripheral& device, uint32_t base, uint32_t size, bool byteAddressable = false);

    // CPU / debugger loads and stores. Address is masked to 25 bits like the
    // hardware decoder, so aliases behave the same as on the board.
    BusResult read(uint32_t address, AccessSize size);
    // Returns stall cycles in `*stall` if given; false when unmapped.
    bool write(uint32_t address, uint32_t value, AccessSize size, uint32_t* stall = nullptr);

    // Advance every attached device by `cycles` clock cycles.
    void tick(uint64_t cycles);

    // Reset every attached device.
    void reset();

    // Find which region decodes an address (nullptr if unmapped). Used by the
    // debug UI to label addresses.
    const BusRegion* regionFor(uint32_t address) const;

    const std::vector<BusRegion>& regions() const { return regions_; }

    // True if a peripheral (not RAM) was accessed since the last call. The
    // run loop uses it to bring device time up to date before the program
    // can observe it, while still ticking devices in batches otherwise.
    bool takePeripheralTouched() { bool t = touched_; touched_ = false; return t; }

    // Optional observer for peripheral (non-RAM) accesses, for debugging:
    // (isWrite, address, value, size, ok). Called with the board lock held.
    std::function<void(bool, uint32_t, uint32_t, AccessSize, bool)> trace;

private:
    BusRegion* find(uint32_t address);
    std::vector<BusRegion> regions_;
    BusRegion* last_ = nullptr;   // one-entry cache: loops hit the same device
    bool touched_ = false;
};

} // namespace labboard
