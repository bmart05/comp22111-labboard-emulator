#pragma once
// The seam between "a RISC-V CPU" and "the lab board".
//
// The built-in Rv32Core implements this. To drive the board from your own
// emulator instead, implement ICpu around it (forward step() to your core and
// have your core's loads/stores call Board::read/write), and the rest of the
// program (Bennett link, UI, run control) works unchanged.

#include <cstdint>

namespace labboard {

enum class StepEvent : uint8_t {
    None,         // instruction retired normally
    Ebreak,       // program asked to stop (Bennett: "Stopped (Programme)")
    Ecall,        // environment call with no trap handler installed
    Fault,        // illegal instruction / bus error with no trap handler
};

struct StepResult {
    StepEvent event = StepEvent::None;
    uint32_t cycles = 1;   // clock cycles the instruction took (drives peripheral time)
};

class ICpu {
public:
    virtual ~ICpu() = default;

    virtual void reset(uint32_t pc = 0) = 0;          // clear registers, set PC
    virtual StepResult step() = 0;                     // execute exactly one instruction

    virtual uint32_t reg(unsigned index) const = 0;    // x0..x31
    virtual void setReg(unsigned index, uint32_t value) = 0;
    virtual uint32_t pc() const = 0;
    virtual void setPc(uint32_t value) = 0;
    virtual uint32_t csr(uint16_t number) const = 0;   // for Bennett's CSR view
    virtual void setCsr(uint16_t number, uint32_t value) = 0;

    // COMP22111 core subset: when on, instructions the course's multi-cycle
    // core does not implement (anything but lw/sw, add/sub/and/or/xor/sll/srl/
    // sra, addi/andi/ori/xori, beq/bne/blt/bge, jal/jalr, lui/auipc) fault as
    // illegal. CPUs without the check ignore it.
    virtual void setCourseSubset(bool) {}
    virtual bool courseSubset() const { return false; }
};

} // namespace labboard
