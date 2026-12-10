#include "ProtocolServer.h"

#include "Machine.h"

#include <array>
#include <cstdio>

namespace labboard {

ProtocolServer::ProtocolServer(Machine& machine, Transport& io) : m_(machine), io_(io) {}

// ---- big-endian helpers (Bennett's read16/read32 put the high byte first) ----
bool ProtocolServer::read32(uint32_t& v) {
    uint8_t b[4];
    if (!io_.readExact(b, 4)) return false;
    v = (uint32_t(b[0]) << 24) | (uint32_t(b[1]) << 16) | (uint32_t(b[2]) << 8) | b[3];
    return true;
}

bool ProtocolServer::write16(uint16_t v) {
    const uint8_t b[2] = {uint8_t(v >> 8), uint8_t(v)};
    return io_.writeAll(b, 2);
}

bool ProtocolServer::write32(uint32_t v) {
    const uint8_t b[4] = {uint8_t(v >> 24), uint8_t(v >> 16), uint8_t(v >> 8), uint8_t(v)};
    return io_.writeAll(b, 4);
}

void ProtocolServer::serve() {
    uint8_t command;
    while (read8(command)) {
        if (!handle(command)) break;
        ++handled_;
    }
}

bool ProtocolServer::handle(uint8_t c) {
    if ((c & 0xC0) == cmd::MemMask) {
        return (c & cmd::WriteBit) ? handleMemWrite(c) : handleMemRead(c);
    }
    switch (c) {
    case cmd::NoOp: return true;
    case cmd::Ping: return true;   // riscvemu ignores it; Bennett never waits for a pong from an emulator
    case cmd::ResetPeriph: m_.resetPeripherals(); return true;
    case cmd::Reset: m_.resetCpu(); return write8(0xff);   // Bennett asserts on 0xff
    case cmd::WhatIsExecuting: return handleStatus();
    case cmd::Stop: m_.stop(); return write8(cmd::Stop);
    case cmd::Pause: case cmd::Continue: return true;
    case cmd::BreakpointsRead: return handleBreakpointsRead();
    case cmd::BreakpointsSet: return handleBreakpointsSet();
    case cmd::Run: return handleRun();
    case cmd::SystemFeatures: return handleFeatures();
    case cmd::PeripheralRead: return handlePeripheralRead();
    case cmd::PeripheralWrite: return handlePeripheralWrite();

    case cmd::WatchpointsRead: return write8(0);          // count; no watchpoints
    case cmd::WatchpointsSet: {                            // id, 3 x u32: accepted, ignored
        uint8_t id; uint32_t a, b, d;
        return read8(id) && read32(a) && read32(b) && read32(d);
    }
    case cmd::SystemEcho: {                                // echo one byte back
        uint8_t v;
        return read8(v) && write8(v);
    }
    case cmd::SystemUartTest:                              // magic values Bennett checks
        return write8(0x21) && write16(0xf00d) && write32(0xdeadbeef);
    case cmd::SystemRead: {                                // u16 address -> u32 (no system regs: 0)
        uint8_t hi, lo;
        return read8(hi) && read8(lo) && write32(0);
    }
    case cmd::SystemWrite: {                               // u16 address, u32 value: ignored
        uint8_t hi, lo; uint32_t v;
        return read8(hi) && read8(lo) && read32(v);
    }
    case cmd::SystemRun: case cmd::SystemFlash: return true;   // MicroBlaze-only; nothing to do
    default:
        std::fprintf(stderr, "labboard: unknown Bennett command 0x%02x\n", c);
        return true;
    }
}

bool ProtocolServer::handleRun() {
    uint32_t steps;
    if (!read32(steps)) return false;
    if (steps == 0) m_.run();
    else m_.step(steps);
    return write8(cmd::Run);
}

bool ProtocolServer::handleStatus() {
    // status, privilege (0 = machine in Bennett's table), then the step count twice
    const auto steps = static_cast<uint32_t>(m_.stepsSinceReset());
    return write8(static_cast<uint8_t>(m_.status())) && write8(0) && write32(steps) && write32(steps);
}

bool ProtocolServer::handleMemRead(uint8_t c) {
    uint32_t address;
    uint8_t count;
    if (!read32(address) || !read8(count)) return false;
    const uint8_t space = c & cmd::SpaceMask;
    const uint8_t sizeCode = c & cmd::SizeMask;
    const unsigned bytes = sizeCode == cmd::Size8 ? 1 : sizeCode == cmd::Size16 ? 2 : 4;

    for (unsigned i = 0; i < count; ++i) {
        uint32_t v = 0;
        if (space == cmd::SpaceReg) v = m_.readRegister(address + i);          // registers are indexed
        else if (space == cmd::SpaceCsr) v = m_.readCsr(static_cast<uint16_t>(address + i));
        else v = m_.readMemory(address + i * bytes, static_cast<AccessSizeBytes>(bytes));

        bool ok = bytes == 1 ? write8(static_cast<uint8_t>(v))
                : bytes == 2 ? write16(static_cast<uint16_t>(v))
                : write32(v);
        if (!ok) return false;
    }
    return true;
}

bool ProtocolServer::handleMemWrite(uint8_t c) {
    uint32_t address;
    uint8_t count;
    if (!read32(address) || !read8(count)) return false;
    const uint8_t space = c & cmd::SpaceMask;
    const uint8_t sizeCode = c & cmd::SizeMask;
    const unsigned bytes = sizeCode == cmd::Size8 ? 1 : sizeCode == cmd::Size16 ? 2 : 4;

    for (unsigned i = 0; i < count; ++i) {
        uint8_t b[4] = {};
        if (!io_.readExact(b, bytes)) return false;
        uint32_t v = 0;
        for (unsigned k = 0; k < bytes; ++k) v = (v << 8) | b[k];   // big-endian
        if (space == cmd::SpaceReg) m_.writeRegister(address + i, v);
        else if (space == cmd::SpaceCsr) m_.writeCsr(static_cast<uint16_t>(address + i), v);
        else m_.writeMemory(address + i * bytes, v, static_cast<AccessSizeBytes>(bytes));
    }
    return true;   // no acknowledgement: Bennett doesn't read one
}

bool ProtocolServer::handleBreakpointsRead() {
    std::array<std::pair<uint8_t, uint32_t>, Machine::kBreakpoints> active{};
    uint8_t n = 0;
    for (unsigned i = 0; i < Machine::kBreakpoints; ++i) {
        const Breakpoint bp = m_.breakpoint(i);
        if (bp.active()) active[n++] = {static_cast<uint8_t>(i), bp.address};
    }
    if (!write8(n)) return false;
    for (unsigned i = 0; i < n; ++i)
        if (!write8(active[i].first) || !write32(active[i].second)) return false;
    return true;
}

bool ProtocolServer::handleBreakpointsSet() {
    uint8_t id;
    uint32_t address;
    if (!read8(id) || !read32(address)) return false;
    m_.setBreakpoint(id, address);
    return true;
}

bool ProtocolServer::handleFeatures() {
    // count, then (u16 key, u32 value) pairs
    return write16(1) && write16(feature::BreakpointCount) && write32(Machine::kBreakpoints);
}

bool ProtocolServer::handlePeripheralRead() {
    uint8_t which;
    if (!read8(which)) return false;
    if (which == 0) {
        // Bennett's terminal: (0xff, byte) per waiting byte, then a terminator.
        for (uint8_t b : m_.drainUartOutput())
            if (!write8(0xff) || !write8(b)) return false;
        return write8(0x00);
    }
    if (which == 1) {
        // CSR bitmap: 4096 bits, one per CSR number, set if implemented.
        static constexpr uint16_t kCsrs[] = {0x300, 0x301, 0x304, 0x305, 0x340, 0x341, 0x342, 0x343, 0x344,
                                             0xB00, 0xB02, 0xB80, 0xB82, 0xC00, 0xC01, 0xC02, 0xC80, 0xC81, 0xC82,
                                             0xF11, 0xF12, 0xF13, 0xF14};
        std::array<uint8_t, 512> bitmap{};
        for (uint16_t csr : kCsrs) bitmap[csr >> 3] |= static_cast<uint8_t>(1u << (csr & 7));
        return io_.writeAll(bitmap.data(), bitmap.size());
    }
    return write8(0);
}

bool ProtocolServer::handlePeripheralWrite() {
    uint8_t which, value;
    if (!read8(which) || !read8(value)) return false;
    if (which == 0) m_.sendUartInput(value);   // key typed in Bennett's terminal
    return write8(0xff);
}

} // namespace labboard
