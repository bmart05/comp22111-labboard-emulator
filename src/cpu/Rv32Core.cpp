// RV32IM + Zicsr interpreter, machine mode only. Written from the RISC-V
// specifications (unprivileged ISA 20191213, privileged 20211203).

#include "Rv32Core.h"

#include <cstring>

#include "core/Board.h"
#include "periph/SimpleDevices.h"

namespace labboard {

namespace {

// ---- field extraction -------------------------------------------------------
inline uint32_t rd(uint32_t i) { return (i >> 7) & 31; }
inline uint32_t rs1(uint32_t i) { return (i >> 15) & 31; }
inline uint32_t rs2(uint32_t i) { return (i >> 20) & 31; }
inline uint32_t funct3(uint32_t i) { return (i >> 12) & 7; }
inline uint32_t funct7(uint32_t i) { return i >> 25; }

// Immediates, each sign-extended from its top bit (instruction bit 31).
inline int32_t immI(uint32_t i) { return static_cast<int32_t>(i) >> 20; }
inline int32_t immS(uint32_t i) { return (static_cast<int32_t>(i & 0xfe000000) >> 20) | ((i >> 7) & 0x1f); }
inline int32_t immB(uint32_t i) {
    return (static_cast<int32_t>(i & 0x80000000) >> 19) | ((i & 0x80) << 4) | ((i >> 20) & 0x7e0) | ((i >> 7) & 0x1e);
}
inline int32_t immU(uint32_t i) { return static_cast<int32_t>(i & 0xfffff000); }
inline int32_t immJ(uint32_t i) {
    return (static_cast<int32_t>(i & 0x80000000) >> 11) | (i & 0xff000) | ((i >> 9) & 0x800) | ((i >> 20) & 0x7fe);
}

// Opcodes (bits 6:0)
enum : uint32_t {
    OP_LOAD = 0x03, OP_MISC_MEM = 0x0f, OP_IMM = 0x13, OP_AUIPC = 0x17, OP_STORE = 0x23,
    OP_OP = 0x33, OP_LUI = 0x37, OP_BRANCH = 0x63, OP_JALR = 0x67, OP_JAL = 0x6f, OP_SYSTEM = 0x73,
};

// mcause values
enum : uint32_t {
    CAUSE_MISALIGNED_FETCH = 0, CAUSE_FETCH_FAULT = 1, CAUSE_ILLEGAL = 2, CAUSE_BREAKPOINT = 3,
    CAUSE_LOAD_FAULT = 5, CAUSE_STORE_FAULT = 7, CAUSE_ECALL_M = 11,
};

// CSR numbers
enum : uint16_t {
    CSR_MSTATUS = 0x300, CSR_MISA = 0x301, CSR_MIE = 0x304, CSR_MTVEC = 0x305, CSR_MSCRATCH = 0x340,
    CSR_MEPC = 0x341, CSR_MCAUSE = 0x342, CSR_MTVAL = 0x343, CSR_MIP = 0x344,
    CSR_MCYCLE = 0xB00, CSR_MINSTRET = 0xB02, CSR_MCYCLEH = 0xB80, CSR_MINSTRETH = 0xB82,
    CSR_CYCLE = 0xC00, CSR_TIME = 0xC01, CSR_INSTRET = 0xC02, CSR_CYCLEH = 0xC80, CSR_TIMEH = 0xC81, CSR_INSTRETH = 0xC82,
    CSR_MVENDORID = 0xF11, CSR_MARCHID = 0xF12, CSR_MIMPID = 0xF13, CSR_MHARTID = 0xF14,
};

constexpr uint32_t kMstatusMie = 1u << 3, kMstatusMpie = 1u << 7, kMstatusMpp = 3u << 11;

} // namespace

void Rv32Core::reset(uint32_t pc) {
    x_.fill(0);
    pc_ = pc;
    cycle_ = instret_ = 0;
    mstatus_ = kMstatusMpp;   // MPP = machine
    mtvec_ = mepc_ = mcause_ = mtval_ = mscratch_ = mie_ = mip_ = 0;
}

uint32_t Rv32Core::csr(uint16_t n) const {
    switch (n) {
    case CSR_MSTATUS: return mstatus_;
    case CSR_MISA: return (1u << 30) | (1u << 8) | (1u << 12);   // RV32, I, M
    case CSR_MIE: return mie_;
    case CSR_MTVEC: return mtvec_;
    case CSR_MSCRATCH: return mscratch_;
    case CSR_MEPC: return mepc_;
    case CSR_MCAUSE: return mcause_;
    case CSR_MTVAL: return mtval_;
    case CSR_MIP: return mip_;
    case CSR_MCYCLE: case CSR_CYCLE: case CSR_TIME: return static_cast<uint32_t>(cycle_);
    case CSR_MCYCLEH: case CSR_CYCLEH: case CSR_TIMEH: return static_cast<uint32_t>(cycle_ >> 32);
    case CSR_MINSTRET: case CSR_INSTRET: return static_cast<uint32_t>(instret_);
    case CSR_MINSTRETH: case CSR_INSTRETH: return static_cast<uint32_t>(instret_ >> 32);
    case CSR_MVENDORID: case CSR_MARCHID: case CSR_MIMPID: case CSR_MHARTID: return 0;
    default: return 0;
    }
}

void Rv32Core::setCsr(uint16_t n, uint32_t v) {
    switch (n) {
    case CSR_MSTATUS: mstatus_ = (v & (kMstatusMie | kMstatusMpie)) | kMstatusMpp; break;
    case CSR_MIE: mie_ = v; break;
    case CSR_MTVEC: mtvec_ = v & ~3u; break;   // direct mode only
    case CSR_MSCRATCH: mscratch_ = v; break;
    case CSR_MEPC: mepc_ = v & ~3u; break;
    case CSR_MCAUSE: mcause_ = v; break;
    case CSR_MTVAL: mtval_ = v; break;
    case CSR_MCYCLE: cycle_ = (cycle_ & ~0xffffffffull) | v; break;
    case CSR_MCYCLEH: cycle_ = (cycle_ & 0xffffffffull) | (uint64_t(v) << 32); break;
    case CSR_MINSTRET: instret_ = (instret_ & ~0xffffffffull) | v; break;
    case CSR_MINSTRETH: instret_ = (instret_ & 0xffffffffull) | (uint64_t(v) << 32); break;
    default: break;   // read-only or unimplemented: ignore
    }
}

StepEvent Rv32Core::trap(uint32_t cause, uint32_t tval, StepEvent ev) {
    if (mtvec_ == 0) {
        // No handler installed: leave PC on the faulting instruction and let
        // the run controller stop, so Bennett shows where it happened.
        mcause_ = cause;
        mtval_ = tval;
        nextPc_ = pc_;
        return ev;
    }
    mepc_ = pc_;
    mcause_ = cause;
    mtval_ = tval;
    // MPIE <- MIE, MIE <- 0, MPP <- M
    mstatus_ = (mstatus_ & ~(kMstatusMie | kMstatusMpie)) | ((mstatus_ & kMstatusMie) ? kMstatusMpie : 0) | kMstatusMpp;
    nextPc_ = mtvec_;
    return StepEvent::None;
}

Rv32Core::Rv32Core(Board& board) : board_(board), ram_(board.ram().bytes()) { reset(0); }

StepResult Rv32Core::step() {
    StepResult res;
    nextPc_ = pc_ + 4;

    if (pc_ & 3) {
        res.event = trap(CAUSE_MISALIGNED_FETCH, pc_, StepEvent::Fault);
        pc_ = nextPc_;
        return res;
    }
    BusResult fetch;
    if (const uint8_t* p = ramPtr(pc_, 4)) std::memcpy(&fetch.value, p, 4);   // little-endian host
    else fetch = board_.read(pc_, AccessSize::Word);
    res.cycles += fetch.stall;
    if (!fetch.ok) {
        res.event = trap(CAUSE_FETCH_FAULT, pc_, StepEvent::Fault);
        pc_ = nextPc_;
        return res;
    }
    const uint32_t insn = fetch.value;
    pendingStall_ = 0;

    StepEvent ev = StepEvent::None;
    if (courseSubset_.load(std::memory_order_relaxed) && outsideCourseSubset(insn)) {
        res.event = trap(CAUSE_ILLEGAL, insn, StepEvent::Fault);
        pc_ = nextPc_;
        return res;
    }
    switch (insn & 0x7f) {
    case OP_LUI: setReg(rd(insn), static_cast<uint32_t>(immU(insn))); break;
    case OP_AUIPC: setReg(rd(insn), pc_ + static_cast<uint32_t>(immU(insn))); break;
    case OP_JAL: {
        const uint32_t target = pc_ + static_cast<uint32_t>(immJ(insn));
        if (target & 3) { ev = trap(CAUSE_MISALIGNED_FETCH, target, StepEvent::Fault); break; }
        setReg(rd(insn), pc_ + 4);
        nextPc_ = target;
        break;
    }
    case OP_JALR: {
        const uint32_t target = (x_[rs1(insn)] + static_cast<uint32_t>(immI(insn))) & ~1u;
        if (target & 3) { ev = trap(CAUSE_MISALIGNED_FETCH, target, StepEvent::Fault); break; }
        setReg(rd(insn), pc_ + 4);   // after reading rs1, so rd == rs1 works
        nextPc_ = target;
        break;
    }
    case OP_BRANCH:
        if (funct3(insn) == 2 || funct3(insn) == 3) { ev = trap(CAUSE_ILLEGAL, insn, StepEvent::Fault); break; }
        execBranch(insn);
        if (nextPc_ & 3) ev = trap(CAUSE_MISALIGNED_FETCH, nextPc_, StepEvent::Fault);
        break;
    case OP_LOAD:
        if (!execLoad(insn)) ev = trap(CAUSE_LOAD_FAULT, x_[rs1(insn)] + static_cast<uint32_t>(immI(insn)), StepEvent::Fault);
        break;
    case OP_STORE:
        if (!execStore(insn)) ev = trap(CAUSE_STORE_FAULT, x_[rs1(insn)] + static_cast<uint32_t>(immS(insn)), StepEvent::Fault);
        break;
    case OP_IMM:
        if (!execOpImm(insn)) ev = trap(CAUSE_ILLEGAL, insn, StepEvent::Fault);
        break;
    case OP_OP:
        if (!execOp(insn)) ev = trap(CAUSE_ILLEGAL, insn, StepEvent::Fault);
        break;
    case OP_MISC_MEM: break;   // fence / fence.i: nothing to order in a single-hart interpreter
    case OP_SYSTEM: ev = execSystem(insn); break;
    default: ev = trap(CAUSE_ILLEGAL, insn, StepEvent::Fault); break;
    }

    res.event = ev;
    res.cycles += pendingStall_;
    pc_ = nextPc_;
    if (ev == StepEvent::None) ++instret_;
    cycle_ += res.cycles;
    return res;
}

bool Rv32Core::outsideCourseSubset(uint32_t insn) {
    const uint32_t f3 = funct3(insn), f7 = funct7(insn);
    switch (insn & 0x7f) {
    case OP_LUI: case OP_AUIPC: case OP_JAL: return false;
    case OP_JALR: return f3 != 0;
    case OP_LOAD: case OP_STORE: return f3 != 2;                      // lw / sw only
    case OP_BRANCH: return !(f3 == 0 || f3 == 1 || f3 == 4 || f3 == 5);  // no bltu / bgeu
    case OP_IMM: return !(f3 == 0 || f3 == 4 || f3 == 6 || f3 == 7);  // no slti(u), no shift immediates
    case OP_OP:                                                         // no slt(u), no M extension
        if (f7 == 0x00) return f3 == 2 || f3 == 3;
        if (f7 == 0x20) return !(f3 == 0 || f3 == 5);
        return true;
    case OP_SYSTEM: return insn != 0x00100073;                         // keep ebreak for breakpoints
    default: return true;
    }
}

bool Rv32Core::execOp(uint32_t insn) {
    // R-type: both operands come from registers.
    const uint32_t a = x_[rs1(insn)];
    const uint32_t b = x_[rs2(insn)];
    const uint32_t f7 = funct7(insn);
    uint32_t r = 0;

    if (f7 == 0x01) {   // RV32M
        const auto sa = static_cast<int32_t>(a), sb = static_cast<int32_t>(b);
        switch (funct3(insn)) {
        case 0: r = a * b; break;                                                                   // mul
        case 1: r = static_cast<uint32_t>((int64_t(sa) * int64_t(sb)) >> 32); break;               // mulh
        case 2: r = static_cast<uint32_t>((int64_t(sa) * int64_t(uint64_t(b))) >> 32); break;      // mulhsu
        case 3: r = static_cast<uint32_t>((uint64_t(a) * uint64_t(b)) >> 32); break;               // mulhu
        case 4: r = b == 0 ? ~0u : (sa == INT32_MIN && sb == -1) ? a : static_cast<uint32_t>(sa / sb); break;  // div
        case 5: r = b == 0 ? ~0u : a / b; break;                                                    // divu
        case 6: r = b == 0 ? a : (sa == INT32_MIN && sb == -1) ? 0 : static_cast<uint32_t>(sa % sb); break;   // rem
        case 7: r = b == 0 ? a : a % b; break;                                                      // remu
        }
        setReg(rd(insn), r);
        return true;
    }
    if (f7 != 0x00 && f7 != 0x20) return false;
    const bool alt = f7 == 0x20;
    switch (funct3(insn)) {
    case 0: r = alt ? a - b : a + b; break;                                         // add / sub
    case 1: if (alt) return false; r = a << (b & 31); break;                        // sll
    case 2: if (alt) return false; r = static_cast<int32_t>(a) < static_cast<int32_t>(b); break;  // slt
    case 3: if (alt) return false; r = a < b; break;                                // sltu
    case 4: if (alt) return false; r = a ^ b; break;                                // xor
    case 5: r = alt ? static_cast<uint32_t>(static_cast<int32_t>(a) >> (b & 31)) : a >> (b & 31); break;  // sra / srl
    case 6: if (alt) return false; r = a | b; break;                                // or
    case 7: if (alt) return false; r = a & b; break;                                // and
    }
    setReg(rd(insn), r);
    return true;
}

bool Rv32Core::execOpImm(uint32_t insn) {
    const uint32_t a = x_[rs1(insn)];
    const int32_t imm = immI(insn);
    const uint32_t b = static_cast<uint32_t>(imm);
    const uint32_t shamt = rs2(insn);   // bits 24:20
    uint32_t r = 0;
    switch (funct3(insn)) {
    case 0: r = a + b; break;                                                  // addi
    case 1: if (funct7(insn) != 0) return false; r = a << shamt; break;        // slli
    case 2: r = static_cast<int32_t>(a) < imm; break;                          // slti
    case 3: r = a < b; break;                                                  // sltiu (imm sign-extended, compared unsigned)
    case 4: r = a ^ b; break;                                                  // xori
    case 5:
        if (funct7(insn) == 0x00) r = a >> shamt;                              // srli
        else if (funct7(insn) == 0x20) r = static_cast<uint32_t>(static_cast<int32_t>(a) >> shamt);  // srai
        else return false;
        break;
    case 6: r = a | b; break;                                                  // ori
    case 7: r = a & b; break;                                                  // andi
    }
    setReg(rd(insn), r);
    return true;
}

bool Rv32Core::execLoad(uint32_t insn) {
    const uint32_t addr = x_[rs1(insn)] + static_cast<uint32_t>(immI(insn));
    AccessSize size;
    switch (funct3(insn)) {
    case 0: case 4: size = AccessSize::Byte; break;
    case 1: case 5: size = AccessSize::Half; break;
    case 2: size = AccessSize::Word; break;
    default: return false;
    }
    BusResult r;
    if (const uint8_t* p = ramPtr(addr, static_cast<unsigned>(size))) std::memcpy(&r.value, p, static_cast<unsigned>(size));
    else r = board_.read(addr, size);
    pendingStall_ += r.stall;
    // Undecoded addresses read 0 on the board (no bus error), so no fault here.
    uint32_t v = r.ok ? r.value : 0;
    switch (funct3(insn)) {
    case 0: v = static_cast<uint32_t>(static_cast<int8_t>(v)); break;    // lb
    case 1: v = static_cast<uint32_t>(static_cast<int16_t>(v)); break;   // lh
    case 4: v &= 0xff; break;                                            // lbu
    case 5: v &= 0xffff; break;                                          // lhu
    default: break;
    }
    setReg(rd(insn), v);
    return true;
}

bool Rv32Core::execStore(uint32_t insn) {
    const uint32_t addr = x_[rs1(insn)] + static_cast<uint32_t>(immS(insn));
    const uint32_t v = x_[rs2(insn)];
    uint32_t stall = 0;
    bool ok;
    const unsigned f3 = funct3(insn);
    if (f3 <= 2) {
        if (uint8_t* p = ramPtr(addr, 1u << f3)) { std::memcpy(p, &v, 1u << f3); return true; }
    }
    switch (f3) {
    case 0: ok = board_.write(addr, v & 0xff, AccessSize::Byte, &stall); break;
    case 1: ok = board_.write(addr, v & 0xffff, AccessSize::Half, &stall); break;
    case 2: ok = board_.write(addr, v, AccessSize::Word, &stall); break;
    default: return false;
    }
    pendingStall_ += stall;
    (void)ok;   // undecoded stores are dropped on the board, not faulted
    return true;
}

void Rv32Core::execBranch(uint32_t insn) {
    const uint32_t a = x_[rs1(insn)], b = x_[rs2(insn)];
    bool take = false;
    switch (funct3(insn)) {
    case 0: take = a == b; break;
    case 1: take = a != b; break;
    case 4: take = static_cast<int32_t>(a) < static_cast<int32_t>(b); break;
    case 5: take = static_cast<int32_t>(a) >= static_cast<int32_t>(b); break;
    case 6: take = a < b; break;
    case 7: take = a >= b; break;
    default: break;
    }
    if (take) nextPc_ = pc_ + static_cast<uint32_t>(immB(insn));
}

StepEvent Rv32Core::execSystem(uint32_t insn) {
    const uint32_t f3 = funct3(insn);
    if (f3 == 0) {
        switch (insn) {
        case 0x00000073: return trap(CAUSE_ECALL_M, 0, StepEvent::Ecall);          // ecall
        case 0x00100073:                                                           // ebreak
            // ebreak is how programs (and Bennett) say "stop here", so it
            // always halts rather than vectoring to mtvec.
            nextPc_ = pc_;
            return StepEvent::Ebreak;
        case 0x30200073:                                                           // mret
            nextPc_ = mepc_;
            mstatus_ = (mstatus_ & ~kMstatusMie) | ((mstatus_ & kMstatusMpie) ? kMstatusMie : 0) | kMstatusMpie;
            return StepEvent::None;
        case 0x10500073: return StepEvent::None;                                   // wfi: treat as nop
        default: return trap(CAUSE_ILLEGAL, insn, StepEvent::Fault);
        }
    }
    if (f3 == 4) return trap(CAUSE_ILLEGAL, insn, StepEvent::Fault);

    // Zicsr. Immediate forms use the rs1 field as a 5-bit zero-extended value.
    const auto csrNum = static_cast<uint16_t>(insn >> 20);
    const uint32_t src = (f3 & 4) ? rs1(insn) : x_[rs1(insn)];
    const bool writes = (f3 & 3) == 1 || rs1(insn) != 0;   // csrrs/c with x0/0 only read
    const uint32_t old = csr(csrNum);
    if (writes) {
        switch (f3 & 3) {
        case 1: setCsr(csrNum, src); break;
        case 2: setCsr(csrNum, old | src); break;
        case 3: setCsr(csrNum, old & ~src); break;
        }
    }
    setReg(rd(insn), old);
    return StepEvent::None;
}

} // namespace labboard
