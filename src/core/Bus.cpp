#include "Bus.h"

#include <stdexcept>

namespace labboard {

namespace {
// The hardware decoder only looks at address[24:0].
constexpr uint32_t kDecodeMask = 0x01FF'FFFF;
} // namespace

void Bus::attach(Peripheral& device, uint32_t base, uint32_t size, bool byteAddressable) {
    for (const auto& r : regions_) {
        if (base < r.base + r.size && r.base < base + size)
            throw std::logic_error("Bus::attach: overlapping regions");
    }
    regions_.push_back({base, size, &device, byteAddressable});
    last_ = nullptr;   // vector may have reallocated
}

BusRegion* Bus::find(uint32_t address) {
    if (last_ && address - last_->base < last_->size) return last_;
    for (auto& r : regions_) {
        if (address - r.base < r.size) return last_ = &r;
    }
    return nullptr;
}

const BusRegion* Bus::regionFor(uint32_t address) const {
    address &= kDecodeMask;
    for (const auto& r : regions_)
        if (address - r.base < r.size) return &r;
    return nullptr;
}

BusResult Bus::read(uint32_t address, AccessSize size) {
    address &= kDecodeMask;
    BusRegion* r = find(address);
    if (!r) { if (trace) trace(false, address, 0, size, false); return {0, false, 0}; }
    BusResult res;
    uint32_t offset = address - r->base;
    if (r->byteAddressable) {
        res.value = r->device->read(offset, size);
    } else {
        touched_ = true;
        uint32_t word = r->device->read(offset & ~3u, AccessSize::Word);
        uint32_t shifted = word >> ((offset & 3) * 8);
        res.value = size == AccessSize::Byte ? (shifted & 0xff)
                  : size == AccessSize::Half ? (shifted & 0xffff) : word;
    }
    res.stall = r->device->takeStall();
    if (trace && !r->byteAddressable) trace(false, address, res.value, size, true);
    return res;
}

bool Bus::write(uint32_t address, uint32_t value, AccessSize size, uint32_t* stall) {
    address &= kDecodeMask;
    BusRegion* r = find(address);
    if (!r) { if (trace) trace(true, address, value, size, false); return false; }
    if (trace && !r->byteAddressable) trace(true, address, value, size, true);
    uint32_t offset = address - r->base;
    if (!r->byteAddressable) touched_ = true;
    r->device->write(r->byteAddressable ? offset : (offset & ~3u), value, size);
    uint32_t s = r->device->takeStall();
    if (stall) *stall = s;
    return true;
}

void Bus::tick(uint64_t cycles) {
    for (auto& r : regions_) r.device->tick(cycles);
}

void Bus::reset() {
    for (auto& r : regions_) r.device->reset();
}

} // namespace labboard
