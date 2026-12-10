#pragma once
// A deliberately tiny test harness, so the tests have no dependencies.

#include <cstdint>
#include <cstdio>
#include <functional>
#include <string>
#include <vector>

namespace t {

struct Case { const char* name; std::function<void()> fn; };
inline std::vector<Case>& registry() { static std::vector<Case> r; return r; }
inline int& failures() { static int f = 0; return f; }
struct Register { Register(const char* n, std::function<void()> f) { registry().push_back({n, std::move(f)}); } };

} // namespace t

#define TEST(name) \
    static void name(); \
    static t::Register reg_##name(#name, name); \
    static void name()

#define EXPECT_EQ(a, b) do { \
    const auto va = (a); const auto vb = (b); \
    if (!(va == vb)) { ++t::failures(); \
        std::printf("    FAIL %s:%d  %s == %s  (0x%llx vs 0x%llx)\n", __FILE__, __LINE__, #a, #b, \
                    (unsigned long long)(va), (unsigned long long)(vb)); } } while (0)

#define EXPECT_TRUE(x) do { if (!(x)) { ++t::failures(); std::printf("    FAIL %s:%d  %s\n", __FILE__, __LINE__, #x); } } while (0)

// ---- RV32 encoders for building test programs -------------------------------
namespace enc {
inline uint32_t r(uint32_t f7, uint32_t rs2, uint32_t rs1, uint32_t f3, uint32_t rd, uint32_t op = 0x33) {
    return (f7 << 25) | (rs2 << 20) | (rs1 << 15) | (f3 << 12) | (rd << 7) | op;
}
inline uint32_t i(int32_t imm, uint32_t rs1, uint32_t f3, uint32_t rd, uint32_t op = 0x13) {
    return (uint32_t(imm & 0xfff) << 20) | (rs1 << 15) | (f3 << 12) | (rd << 7) | op;
}
inline uint32_t s(int32_t imm, uint32_t rs2, uint32_t rs1, uint32_t f3) {
    return (uint32_t((imm >> 5) & 0x7f) << 25) | (rs2 << 20) | (rs1 << 15) | (f3 << 12) | (uint32_t(imm & 0x1f) << 7) | 0x23;
}
inline uint32_t b(int32_t imm, uint32_t rs2, uint32_t rs1, uint32_t f3) {
    const uint32_t u = uint32_t(imm);
    return (((u >> 12) & 1) << 31) | (((u >> 5) & 0x3f) << 25) | (rs2 << 20) | (rs1 << 15) | (f3 << 12) |
           (((u >> 1) & 0xf) << 8) | (((u >> 11) & 1) << 7) | 0x63;
}
inline uint32_t u(uint32_t imm20, uint32_t rd, uint32_t op) { return (imm20 << 12) | (rd << 7) | op; }
inline uint32_t jal(int32_t imm, uint32_t rd) {
    const uint32_t v = uint32_t(imm);
    return (((v >> 20) & 1) << 31) | (((v >> 1) & 0x3ff) << 21) | (((v >> 11) & 1) << 20) | (((v >> 12) & 0xff) << 12) | (rd << 7) | 0x6f;
}
inline uint32_t addi(uint32_t rd, uint32_t rs1, int32_t imm) { return i(imm, rs1, 0, rd); }
inline uint32_t lui(uint32_t rd, uint32_t imm20) { return u(imm20, rd, 0x37); }
constexpr uint32_t ebreak = 0x00100073;
} // namespace enc
