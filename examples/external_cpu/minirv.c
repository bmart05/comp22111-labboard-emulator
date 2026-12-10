/* minirv: a deliberately small RV32IM interpreter that uses the lab board
 * only through the C API in include/labboard/labboard.h.
 *
 * It stands in for "your own emulator" (or a Verilog simulation of your own
 * CPU): peripheral loads and stores go through lb_read / lb_write, RAM is
 * reached directly through lb_ram, time is advanced with lb_tick, and the
 * board window comes from lb_gui_start. Nothing here uses the emulator's
 * built-in CPU.
 *
 *   minirv program.kmd [--max-seconds N] [--no-window]
 *
 * The program's UART output is printed on this terminal as well as in the
 * window's UART tab; with --no-window, lines typed here are sent to it.
 *
 * Runs until ebreak / ecall, an illegal instruction, the window being closed
 * or the time limit. Paced to 50 MHz (one instruction = one clock), so
 * buzzer notes, LED flushes and LCD transfers take their real time.
 */
#define _POSIX_C_SOURCE 200809L
#include "labboard/labboard.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <fcntl.h>
#include <unistd.h>

#define CLOCK_HZ 50000000ull

typedef struct {
    uint32_t x[32];
    uint32_t pc;
    uint64_t instret;
    uint8_t* ram;   /* lb_ram(): direct access for 0x00000-0xFFFFF */
} cpu_t;

/* Memory access: RAM directly, everything else through the board's bus.
 * The decoder only looks at address bits 24:0, like the FPGA. */
static inline int is_ram(uint32_t a, unsigned size) {
    a &= 0x01FFFFFF;
    return a < 0x100000 && (a & 0xFFFF) + size <= 0x10000;
}
static uint32_t mem_read(cpu_t* c, lb_board* b, uint32_t a, unsigned size) {
    uint32_t v = 0;
    if (is_ram(a, size)) memcpy(&v, c->ram + (a & 0xFFFF), size);   /* little-endian host */
    else lb_read(b, a, size, &v);                                  /* unmapped reads 0, like the board */
    return v;
}
static void mem_write(cpu_t* c, lb_board* b, uint32_t a, unsigned size, uint32_t v) {
    if (is_ram(a, size)) memcpy(c->ram + (a & 0xFFFF), &v, size);
    else lb_write(b, a, size, v);                                  /* unmapped stores are dropped */
}

/* ------------------------------------------------------------------ loader */
/* riscasm .kmd listing: "AAAAAAAA: XXXXXXXX XX ... ; source". Each hex token
 * after the colon is stored at the running address; its width (2, 4 or 8
 * digits) gives the store size. Data is little-endian like the board. */
static int load_kmd(lb_board* b, const char* path) {
    FILE* f = fopen(path, "r");
    if (!f) { perror(path); return -1; }
    char line[1024];
    int words = 0;
    while (fgets(line, sizeof line, f)) {
        if (!strncmp(line, "Symbol Table", 12)) break;   /* labels follow, not code */
        if (!isxdigit((unsigned char)line[0])) continue;  /* header, ": label" lines */
        char* semi = strchr(line, ';');
        if (semi) *semi = 0;
        char* colon = strchr(line, ':');
        if (!colon) continue;
        uint32_t addr = (uint32_t)strtoul(line, NULL, 16);
        char* p = colon + 1;
        for (;;) {
            while (*p && isspace((unsigned char)*p)) ++p;
            if (!isxdigit((unsigned char)*p)) break;
            char* end;
            uint32_t v = (uint32_t)strtoul(p, &end, 16);
            unsigned bytes = (unsigned)(end - p) / 2;
            if (bytes != 1 && bytes != 2 && bytes != 4) break;
            lb_write(b, addr, bytes, v);
            addr += bytes;
            ++words;
            p = end;
        }
    }
    fclose(f);
    return words;
}

/* --------------------------------------------------------------- the CPU */
static inline int32_t sx(uint32_t v, int bits) { return (int32_t)(v << (32 - bits)) >> (32 - bits); }

/* Returns 0 to keep going, 1 on ebreak/ecall, -1 on an error. */
static int step(cpu_t* c, lb_board* b) {
    if (!is_ram(c->pc, 4)) { fprintf(stderr, "fetch from outside RAM at %08x\n", c->pc); return -1; }
    uint32_t insn;
    memcpy(&insn, c->ram + (c->pc & 0xFFFF), 4);
    const uint32_t op = insn & 0x7f, rd = (insn >> 7) & 31, f3 = (insn >> 12) & 7;
    const uint32_t r1 = c->x[(insn >> 15) & 31], r2 = c->x[(insn >> 20) & 31], f7 = insn >> 25;
    const int32_t immI = sx(insn >> 20, 12);
    const int32_t immS = sx(((insn >> 25) << 5) | ((insn >> 7) & 31), 12);
    const int32_t immB = sx(((insn >> 31) << 12) | (((insn >> 7) & 1) << 11) | (((insn >> 25) & 63) << 5) | (((insn >> 8) & 15) << 1), 13);
    const int32_t immJ = sx(((insn >> 31) << 20) | (((insn >> 12) & 255) << 12) | (((insn >> 20) & 1) << 11) | (((insn >> 21) & 1023) << 1), 21);
    uint32_t next = c->pc + 4, v = 0;
    int write = 1;

    switch (op) {
    case 0x37: v = insn & 0xfffff000u; break;                       /* lui */
    case 0x17: v = c->pc + (insn & 0xfffff000u); break;             /* auipc */
    case 0x6f: v = next; next = c->pc + (uint32_t)immJ; break;      /* jal */
    case 0x67: v = next; next = (r1 + (uint32_t)immI) & ~1u; break; /* jalr */
    case 0x63: {                                                    /* branches */
        int t;
        switch (f3) {
        case 0: t = r1 == r2; break;
        case 1: t = r1 != r2; break;
        case 4: t = (int32_t)r1 < (int32_t)r2; break;
        case 5: t = (int32_t)r1 >= (int32_t)r2; break;
        case 6: t = r1 < r2; break;
        case 7: t = r1 >= r2; break;
        default: return -1;
        }
        if (t) next = c->pc + (uint32_t)immB;
        write = 0;
        break;
    }
    case 0x03: {                                                    /* loads */
        static const unsigned size[8] = {1, 2, 4, 0, 1, 2, 0, 0};
        if (!size[f3]) return -1;
        v = mem_read(c, b, r1 + (uint32_t)immI, size[f3]);
        if (f3 == 0) v = (uint32_t)sx(v, 8);
        if (f3 == 1) v = (uint32_t)sx(v, 16);
        break;
    }
    case 0x23:                                                      /* stores */
        if (f3 > 2) return -1;
        mem_write(c, b, r1 + (uint32_t)immS, 1u << f3, r2);
        write = 0;
        break;
    case 0x13: {                                                    /* ALU immediate */
        const uint32_t sh = (insn >> 20) & 31;
        switch (f3) {
        case 0: v = r1 + (uint32_t)immI; break;
        case 1: v = r1 << sh; break;
        case 2: v = (int32_t)r1 < immI; break;
        case 3: v = r1 < (uint32_t)immI; break;
        case 4: v = r1 ^ (uint32_t)immI; break;
        case 5: v = (f7 & 0x20) ? (uint32_t)((int32_t)r1 >> sh) : r1 >> sh; break;
        case 6: v = r1 | (uint32_t)immI; break;
        case 7: v = r1 & (uint32_t)immI; break;
        }
        break;
    }
    case 0x33:                                                      /* ALU register */
        if (f7 == 1) {                                              /* M extension */
            const int64_t a = (int32_t)r1, bb = (int32_t)r2;
            switch (f3) {
            case 0: v = r1 * r2; break;
            case 1: v = (uint32_t)((a * bb) >> 32); break;
            case 2: v = (uint32_t)((a * (int64_t)(uint64_t)r2) >> 32); break;
            case 3: v = (uint32_t)(((uint64_t)r1 * r2) >> 32); break;
            case 4: v = r2 == 0 ? ~0u : (r1 == 0x80000000u && r2 == ~0u) ? r1 : (uint32_t)((int32_t)r1 / (int32_t)r2); break;
            case 5: v = r2 == 0 ? ~0u : r1 / r2; break;
            case 6: v = r2 == 0 ? r1 : (r1 == 0x80000000u && r2 == ~0u) ? 0 : (uint32_t)((int32_t)r1 % (int32_t)r2); break;
            case 7: v = r2 == 0 ? r1 : r1 % r2; break;
            }
            break;
        }
        switch (f3) {
        case 0: v = (f7 & 0x20) ? r1 - r2 : r1 + r2; break;
        case 1: v = r1 << (r2 & 31); break;
        case 2: v = (int32_t)r1 < (int32_t)r2; break;
        case 3: v = r1 < r2; break;
        case 4: v = r1 ^ r2; break;
        case 5: v = (f7 & 0x20) ? (uint32_t)((int32_t)r1 >> (r2 & 31)) : r1 >> (r2 & 31); break;
        case 6: v = r1 | r2; break;
        case 7: v = r1 & r2; break;
        }
        break;
    case 0x0f: write = 0; break;                                    /* fence: nothing to do */
    case 0x73:                                                      /* system */
        if (f3 == 0) return 1;                                      /* ecall / ebreak: stop */
        v = 0;                                                      /* CSRs: not modelled, read 0 */
        break;
    default:
        fprintf(stderr, "illegal instruction %08x at %08x\n", insn, c->pc);
        return -1;
    }
    if (write && rd) c->x[rd] = v;
    c->pc = next;
    ++c->instret;
    return 0;
}

static double now_s(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec + ts.tv_nsec * 1e-9;
}

int main(int argc, char** argv) {
    if (argc < 2) { fprintf(stderr, "usage: %s program.kmd [--max-seconds N]\n", argv[0]); return 2; }
    double max_seconds = 0;
    int window = 1;
    for (int i = 2; i < argc; ++i) {
        if (!strcmp(argv[i], "--max-seconds") && i + 1 < argc) max_seconds = atof(argv[++i]);
        else if (!strcmp(argv[i], "--no-window")) window = 0;
    }

    lb_board* b = lb_create();
    const int words = load_kmd(b, argv[1]);
    if (words < 0) return 1;
    printf("minirv: loaded %d words from %s\n", words, argv[1]);
    if (window) lb_gui_start(b);
    else fcntl(0, F_SETFL, fcntl(0, F_GETFL) | O_NONBLOCK);
    setvbuf(stdout, NULL, _IONBF, 0);

    cpu_t c = {0};
    c.ram = lb_ram(b);
    const double t0 = now_s();
    uint64_t cycles = 0;
    int result = 0;
    while (result == 0) {
        /* Run 10 000 instructions (0.2 ms of board time) in groups of 250,
         * ticking the board after each group: one clock per instruction plus
         * any cycles a slow device stalled the bus for. */
        for (int i = 0; i < 40 && result == 0; ++i) {
            const uint64_t before = c.instret;
            lb_begin(b);   /* hold the board for the group: no lock per access */
            for (int j = 0; j < 250 && result == 0; ++j) result = step(&c, b);
            const uint64_t elapsed = (c.instret - before) + lb_take_stall(b);
            lb_tick(b, elapsed);
            lb_end(b);     /* let the window in */
            cycles += elapsed;
        }
        lb_instructions(b, c.instret);   /* feeds the debug monitor's counters */

        uint8_t out[256];
        size_t n;
        while ((n = lb_uart_read(b, out, sizeof out)) > 0) fwrite(out, 1, n, stdout);
        if (!window) {
            char in[64];
            ssize_t got = read(0, in, sizeof in);
            for (ssize_t k = 0; k < got; ++k) lb_uart_send(b, (uint8_t)in[k]);
        }
        const double ahead = (double)cycles / CLOCK_HZ - (now_s() - t0);
        if (ahead > 0) {
            struct timespec ts = {0, (long)(ahead * 1e9)};
            nanosleep(&ts, NULL);
        }
        if (window && lb_gui_closed(b)) break;
        if (max_seconds > 0 && now_s() - t0 > max_seconds) break;
    }

    const double secs = now_s() - t0;
    printf("minirv: %s after %llu instructions (%llu clocks including device stalls), pc=%08x, %.1f MHz\n",
           result > 0 ? "stopped at ebreak/ecall" : result < 0 ? "stopped on an error" : "stopped",
           (unsigned long long)c.instret, (unsigned long long)cycles, c.pc, cycles / secs / 1e6);
    if (window && result == 0 && !lb_gui_closed(b)) printf("minirv: close the window to exit\n");
    while (window && !lb_gui_closed(b)) {
        struct timespec ts = {0, 50000000};
        nanosleep(&ts, NULL);
    }
    lb_destroy(b);
    return result < 0 ? 1 : 0;
}
