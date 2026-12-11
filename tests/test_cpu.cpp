#include "Test.h"

#include "core/Board.h"
#include "cpu/Rv32Core.h"

#include <initializer_list>

using namespace labboard;
using namespace enc;

namespace {

// Load a program at 0 and run until ebreak (or a step limit).
struct Rig {
    Board board;
    Rv32Core cpu{board};
    void load(std::initializer_list<uint32_t> words) {
        uint32_t a = 0;
        for (uint32_t w : words) { board.write(a, w, AccessSize::Word); a += 4; }
        cpu.reset(0);
    }
    StepEvent run(int limit = 1000) {
        for (int n = 0; n < limit; ++n) {
            const auto r = cpu.step();
            if (r.event != StepEvent::None) return r.event;
        }
        return StepEvent::None;
    }
    uint32_t x(unsigned i) const { return cpu.reg(i); }
};

} // namespace

TEST(cpu_r_type_alu_uses_rs2) {
    Rig rig;
    rig.load({
        addi(1, 0, 100), addi(2, 0, -7),
        r(0x00, 2, 1, 0, 3),   // add  x3 = 100 + -7
        r(0x20, 2, 1, 0, 4),   // sub  x4 = 100 - -7
        r(0x00, 2, 1, 2, 5),   // slt  x5 = 100 < -7 (signed)
        r(0x00, 2, 1, 3, 6),   // sltu x6 = 100 < 0xfffffff9
        r(0x00, 2, 1, 4, 7),   // xor
        r(0x00, 2, 1, 6, 8),   // or
        r(0x00, 2, 1, 7, 9),   // and
        addi(10, 0, 4),
        r(0x00, 10, 2, 1, 11), // sll  -7 << 4
        r(0x00, 10, 2, 5, 12), // srl
        r(0x20, 10, 2, 5, 13), // sra
        ebreak,
    });
    EXPECT_TRUE(rig.run() == StepEvent::Ebreak);
    EXPECT_EQ(rig.x(3), 93u);
    EXPECT_EQ(rig.x(4), 107u);
    EXPECT_EQ(rig.x(5), 0u);
    EXPECT_EQ(rig.x(6), 1u);
    EXPECT_EQ(rig.x(7), uint32_t(100 ^ -7));
    EXPECT_EQ(rig.x(8), uint32_t(100 | -7));
    EXPECT_EQ(rig.x(9), uint32_t(100 & -7));
    EXPECT_EQ(rig.x(11), uint32_t(-7) << 4);
    EXPECT_EQ(rig.x(12), uint32_t(-7) >> 4);
    EXPECT_EQ(rig.x(13), uint32_t(-7 >> 4));
}

TEST(cpu_m_extension_edge_cases) {
    Rig rig;
    rig.load({
        lui(1, 0x80000), addi(2, 0, -1), addi(3, 0, 0), addi(4, 0, 7), addi(5, 0, -3),
        r(1, 2, 1, 4, 6),   // div  INT_MIN / -1 = INT_MIN
        r(1, 2, 1, 6, 7),   // rem  INT_MIN % -1 = 0
        r(1, 3, 4, 4, 8),   // div  7 / 0 = -1
        r(1, 3, 4, 6, 9),   // rem  7 % 0 = 7
        r(1, 5, 4, 4, 10),  // div  7 / -3 = -2
        r(1, 5, 4, 6, 11),  // rem  7 % -3 = 1
        r(1, 5, 4, 0, 12),  // mul  -21
        r(1, 2, 2, 3, 13),  // mulhu 0xffffffff^2 >> 32 = 0xfffffffe
        r(1, 2, 2, 1, 14),  // mulh  (-1 * -1) >> 32 = 0
        ebreak,
    });
    rig.run();
    EXPECT_EQ(rig.x(6), 0x80000000u);
    EXPECT_EQ(rig.x(7), 0u);
    EXPECT_EQ(rig.x(8), 0xffffffffu);
    EXPECT_EQ(rig.x(9), 7u);
    EXPECT_EQ(rig.x(10), uint32_t(-2));
    EXPECT_EQ(rig.x(11), 1u);
    EXPECT_EQ(rig.x(12), uint32_t(-21));
    EXPECT_EQ(rig.x(13), 0xfffffffeu);
    EXPECT_EQ(rig.x(14), 0u);
}

TEST(cpu_loads_sign_extend_and_stores_by_lane) {
    Rig rig;
    rig.load({
        lui(1, 0x1),                 // x1 = 0x1000
        addi(2, 0, -2),              // 0xfffffffe
        s(0, 2, 1, 2),               // sw x2, 0(x1)
        addi(3, 0, 0x7f),
        s(1, 3, 1, 0),               // sb x3, 1(x1) -> word = 0xffff7ffe
        i(0, 1, 0, 4, 0x03),         // lb  x4 = 0xfe -> -2
        i(0, 1, 4, 5, 0x03),         // lbu x5 = 0xfe
        i(0, 1, 1, 6, 0x03),         // lh  x6 = 0x7ffe
        i(2, 1, 1, 7, 0x03),         // lh  x7 = 0xffff -> -1
        i(0, 1, 2, 8, 0x03),         // lw
        ebreak,
    });
    rig.run();
    EXPECT_EQ(rig.x(4), uint32_t(-2));
    EXPECT_EQ(rig.x(5), 0xfeu);
    EXPECT_EQ(rig.x(6), 0x7ffeu);
    EXPECT_EQ(rig.x(7), 0xffffffffu);
    EXPECT_EQ(rig.x(8), 0xffff7ffeu);
}

TEST(cpu_branches_and_jumps) {
    Rig rig;
    rig.load({
        addi(1, 0, 0),               // 0: i = 0
        addi(2, 0, 5),               // 4
        addi(1, 1, 1),               // 8: loop: i++
        b(-4, 2, 1, 4),              // c: blt i, 5, loop
        jal(8, 5),                   // 10: jal x5, +8 -> 0x18
        addi(6, 0, 99),              // 14: skipped
        i(0x24, 0, 0, 7, 0x67),      // 18: jalr x7, 0x24(x0)
        addi(6, 0, 98),              // 1c: skipped
        addi(6, 0, 97),              // 20: skipped
        ebreak,                      // 24
    });
    EXPECT_TRUE(rig.run() == StepEvent::Ebreak);
    EXPECT_EQ(rig.x(1), 5u);
    EXPECT_EQ(rig.x(5), 0x14u);
    EXPECT_EQ(rig.x(7), 0x1cu);
    EXPECT_EQ(rig.x(6), 0u);
    EXPECT_EQ(rig.cpu.pc(), 0x24u);   // stopped on the ebreak
}

TEST(cpu_x0_stays_zero_and_auipc) {
    Rig rig;
    rig.load({addi(0, 0, 5), u(1, 1, 0x17), ebreak});
    rig.run();
    EXPECT_EQ(rig.x(0), 0u);
    EXPECT_EQ(rig.x(1), 0x1004u);
}

TEST(cpu_trap_to_mtvec_and_mret) {
    Rig rig;
    rig.load({
        addi(1, 0, 0x20),
        i(0x305, 1, 1, 0, 0x73),     // csrrw x0, mtvec, x1
        0x00000073,                  // 8: ecall -> 0x20
        addi(3, 0, 3),               // c: after mret
        ebreak,                      // 10
        0, 0, 0,
        i(0x341, 0, 2, 4, 0x73),     // 20: csrrs x4, mepc, x0
        addi(4, 4, 4),               // mepc += 4
        i(0x341, 4, 1, 0, 0x73),     // csrrw x0, mepc, x4
        0x30200073,                  // mret
    });
    EXPECT_TRUE(rig.run() == StepEvent::Ebreak);
    EXPECT_EQ(rig.x(3), 3u);
    EXPECT_EQ(rig.cpu.csr(0x342), 11u);   // mcause = ecall from M
}

TEST(cpu_illegal_without_handler_reports_fault) {
    Rig rig;
    rig.load({0xffffffff});
    EXPECT_TRUE(rig.run() == StepEvent::Fault);
    EXPECT_EQ(rig.cpu.pc(), 0u);
    EXPECT_EQ(rig.cpu.csr(0x342), 2u);
}

TEST(cpu_course_subset_rejects_missing_instructions) {
    // Allowed by the COMP22111 core: these run normally.
    {
        Rig rig;
        rig.cpu.setCourseSubset(true);
        rig.load({addi(1, 0, 3), addi(2, 0, 1),
                  r(0x00, 2, 1, 1, 3),          // sll  x3 = 3 << 1
                  r(0x20, 2, 1, 5, 4),          // sra
                  s(0, 1, 0, 2), i(0, 0, 2, 5, 0x03),   // sw / lw
                  0x00100073});
        EXPECT_TRUE(rig.run() == StepEvent::Ebreak);
        EXPECT_EQ(rig.x(3), 6u);
        EXPECT_EQ(rig.x(5), 3u);
    }
    // Each of these faults with the check on, and runs with it off.
    const uint32_t missing[] = {
        i(1, 1, 1, 3),                 // slli
        i(1, 1, 5, 3),                 // srli
        i(0x400 | 1, 1, 5, 3),         // srai
        i(1, 1, 2, 3),                 // slti
        r(0x00, 2, 1, 2, 3),           // slt
        r(0x01, 2, 1, 0, 3),           // mul
        i(0, 0, 4, 3, 0x03),           // lbu
        s(0, 1, 0, 0),                 // sb
        b(8, 2, 1, 6),                 // bltu
    };
    for (uint32_t insn : missing) {
        Rig on;
        on.cpu.setCourseSubset(true);
        on.load({insn, 0x00100073});
        EXPECT_TRUE(on.run() == StepEvent::Fault);
        Rig off;
        off.load({insn, 0x00100073, 0x00100073, 0x00100073});
        EXPECT_TRUE(off.run() == StepEvent::Ebreak);
    }
}
