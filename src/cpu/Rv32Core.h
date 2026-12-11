#pragma once
// Built-in RV32IM + Zicsr interpreter, written from the RISC-V unprivileged
// and privileged specs (machine mode only). Loads/stores go through the Board,
// so peripherals see exactly what a program on the FPGA would do.

#include "ICpu.h"

#include <array>
#include <atomic>
#include <cstdint>

namespace labboard {

class Board;

class Rv32Core : public ICpu {
public:
    explicit Rv32Core(Board& board);

    void reset(uint32_t pc = 0) override;
    StepResult step() override;   // fetch, decode, execute one instruction

    uint32_t reg(unsigned i) const override { return x_[i & 31]; }
    void setReg(unsigned i, uint32_t v) override { if (i & 31) x_[i & 31] = v; }
    uint32_t pc() const override { return pc_; }
    void setPc(uint32_t v) override { pc_ = v; }
    uint32_t csr(uint16_t n) const override;
    void setCsr(uint16_t n, uint32_t v) override;
    void setCourseSubset(bool on) override { courseSubset_.store(on, std::memory_order_relaxed); }
    bool courseSubset() const override { return courseSubset_.load(std::memory_order_relaxed); }

private:
    // One helper per instruction format group keeps step() a flat switch.
    bool execOp(uint32_t insn);       // R-type: add/sub/sll/.../mul/div; false = illegal encoding
    bool execOpImm(uint32_t insn);    // I-type ALU: addi/slti/.../srai; false = illegal encoding
    bool execLoad(uint32_t insn);     // lb/lh/lw/lbu/lhu; undecoded reads give 0; false = illegal funct3
    bool execStore(uint32_t insn);    // sb/sh/sw; undecoded stores dropped; false = illegal funct3
    void execBranch(uint32_t insn);   // beq/bne/blt/bge/bltu/bgeu
    StepEvent execSystem(uint32_t insn); // ecall/ebreak/mret/wfi/csrr*

    // Take a machine-mode trap if mtvec is set; otherwise report `ev` so the
    // run controller can stop and show it in Bennett.
    StepEvent trap(uint32_t cause, uint32_t tval, StepEvent ev);

    // RAM fast path: fetches and RAM loads/stores skip the bus (they are
    // most of the work and RAM never stalls). Returns nullptr if `addr`
    // (with `bytes` bytes) is not plainly inside RAM.
    uint8_t* ramPtr(uint32_t addr, unsigned bytes) const {
        addr &= 0x01FF'FFFF;                      // same decode as the bus
        if (addr >= 0x100000) return nullptr;     // not the RAM window
        const uint32_t off = addr & 0xFFFF;       // 64 KiB aliased
        return off + bytes <= 0x10000 ? ram_ + off : nullptr;
    }

    // True if `insn` is outside the COMP22111 core's instruction subset.
    static bool outsideCourseSubset(uint32_t insn);

    Board& board_;
    uint8_t* ram_;
    std::atomic<bool> courseSubset_{false};   // toggled from the UI thread
    std::array<uint32_t, 32> x_{};
    uint32_t pc_ = 0, nextPc_ = 0;
    uint32_t pendingStall_ = 0;     // bus stall cycles from this instruction's load/store
    uint64_t cycle_ = 0, instret_ = 0;
    uint32_t mstatus_ = 0, mtvec_ = 0, mepc_ = 0, mcause_ = 0, mtval_ = 0, mscratch_ = 0, mie_ = 0, mip_ = 0;
};

} // namespace labboard
