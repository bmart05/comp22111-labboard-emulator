#pragma once
// Wire constants of the Bennett <-> board protocol (one command byte, then
// little-endian operands). Values match the board firmware and Bennett's
// libRISCV module; see docs/PROTOCOL.md for the per-command byte layout.

#include <cstdint>

namespace labboard {

enum class AccessSizeBytes : uint8_t { B1 = 1, B2 = 2, B4 = 4 };

enum class ProcessorStatus : uint8_t {
    Reset = 0x00,
    Busy = 0x01,
    BusyStepping = 0x02,
    StoppedBreakpoint = 0x40,
    StoppedWatchpoint = 0x42,
    StoppedProgramme = 0x44,
    StoppedHardware = 0x45,
    StoppedUser = 0x46,
    HandlingEcall = 0x47,
    Running = 0x80,
};

namespace cmd {
constexpr uint8_t NoOp = 0x00, Ping = 0x01, Pong = 0x02, ResetPeriph = 0x02, Reset = 0x04;
constexpr uint8_t WhatIsExecuting = 0x05;
constexpr uint8_t Stop = 0x21, Pause = 0x22, Continue = 0x23;
constexpr uint8_t BreakpointsRead = 0x30, BreakpointsSet = 0x31;
constexpr uint8_t PeripheralRead = 0x10, PeripheralWrite = 0x11;
constexpr uint8_t WatchpointsRead = 0xF4, WatchpointsSet = 0xF5;
constexpr uint8_t SystemFeatures = 0xF9, SystemFlash = 0xFA, SystemRun = 0xFB;
constexpr uint8_t SystemWrite = 0xFC, SystemRead = 0xFD, SystemUartTest = 0xFE, SystemEcho = 0xFF;
constexpr uint8_t Run = 0x80;              // + u32 steps (0 = free run)

// Memory-style commands: 0b01SS_WZZ  (SS = space, W = write, ZZ = size)
constexpr uint8_t MemMask = 0x40;
constexpr uint8_t SpaceMask = 0x30, SpaceMem = 0x00, SpaceReg = 0x10, SpaceCsr = 0x20;
constexpr uint8_t WriteBit = 0x08;
constexpr uint8_t SizeMask = 0x03, Size8 = 0x00, Size16 = 0x01, Size32 = 0x02;
} // namespace cmd

// Feature keys answered by SystemFeatures.
namespace feature {
constexpr uint16_t BreakpointCount = 0x1000;
constexpr uint16_t WatchpointCount = 0x2000;
constexpr uint16_t CsrRegisters = 0x4000;
} // namespace feature

} // namespace labboard
