#pragma once
// Speaks Bennett's binary protocol over a Transport and turns each command
// into Machine calls: the software twin of the MicroBlaze firmware's io.cpp.
//
// The reference is what Bennett itself sends and expects (read from its
// libRISCV module) cross-checked against its bundled riscvemu. Notably all
// multi-byte operands are BIG-endian and register "addresses" are indices
// (32 = PC). See docs/PROTOCOL.md.

#include "BennettProtocol.h"
#include "Transport.h"

#include <atomic>
#include <string>

namespace labboard {

class Machine;

class ProtocolServer {
public:
    ProtocolServer(Machine& machine, Transport& io);

    // Handle commands until the transport closes. Returns normally on EOF.
    void serve();

    // Count of commands handled, for the UI's "Bennett connected" indicator.
    uint64_t commandsHandled() const { return handled_.load(); }

private:
    bool handle(uint8_t command);              // dispatch one command; false = connection lost
    bool handleRun();                          // 0x80 + u32 steps
    bool handleStatus();                       // 0x05 -> status, priv, steps, steps
    bool handleMemRead(uint8_t command);       // 0x4x read: addr, count -> values
    bool handleMemWrite(uint8_t command);      // 0x4x write: addr, count, values
    bool handleBreakpointsRead();              // 0x30 -> count, (id, addr)*
    bool handleBreakpointsSet();               // 0x31 id, addr
    bool handleFeatures();                     // 0xF9 -> feature list
    bool handlePeripheralRead();               // 0x10 id: 0 = UART output for Bennett's terminal, 1 = CSR bitmap
    bool handlePeripheralWrite();              // 0x11 id, byte: 0 = key typed in Bennett's terminal

    bool read8(uint8_t& v) { return io_.read(v); }
    bool read32(uint32_t& v);                  // big-endian
    bool write8(uint8_t v) { return io_.write(v); }
    bool write16(uint16_t v);                  // big-endian
    bool write32(uint32_t v);                  // big-endian

    Machine& m_;
    Transport& io_;
    std::atomic<uint64_t> handled_{0};
};

} // namespace labboard
