/* C interface to the lab board, for plugging in an emulator that is not
 * written against the C++ classes (or not written in C++ at all).
 *
 * Typical use from your own RISC-V emulator:
 *
 *     lb_board* b = lb_create();
 *     lb_gui_start(b);                     // optional: open the board window
 *     for (;;) {
 *         ... decode an instruction ...
 *         if (is_load)  ok = lb_read(b, addr, size, &value);
 *         if (is_store) ok = lb_write(b, addr, size, value);
 *         lb_tick(b, cycles_this_instruction);
 *     }
 *     lb_destroy(b);
 */
#ifndef LABBOARD_H
#define LABBOARD_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct lb_board lb_board;

lb_board* lb_create(void);                 /* RAM + all peripherals, powered on */
void lb_destroy(lb_board* b);

/* Bus access. size is 1, 2 or 4. Returns false if nothing is mapped there. */
bool lb_read(lb_board* b, uint32_t address, unsigned size, uint32_t* value);
bool lb_write(lb_board* b, uint32_t address, unsigned size, uint32_t value);

void lb_tick(lb_board* b, uint64_t cycles); /* advance peripheral time (50 MHz clock) */
void lb_reset(lb_board* b, bool clear_ram);

/* Optional, for speed: hold the board from lb_begin to lb_end so the calls
 * in between don't each take its lock (about 20 ns each). Keep a batch short,
 * a few hundred instructions, because the window waits for the board while
 * you hold it. Only call lb_* functions for this board from the same thread
 * in between, and not the lb_gui_* ones. */
void lb_begin(lb_board* b);
void lb_end(lb_board* b);

/* Optional fast path: the 64 KiB of RAM itself (little-endian). Addresses
 * 0x00000-0xFFFFF are RAM, repeated every 64 KiB, so use (address & 0xFFFF)
 * for those and lb_read/lb_write for everything else. Plain RAM never stalls.
 * Going through lb_read for every fetch also works, just more slowly. */
uint8_t* lb_ram(lb_board* b);

/* Clock cycles that slow devices (I2C sensors, the LCD, the RTC) held the bus
 * for since the last call. Add them to your CPU's cycle count, as the real
 * board stalls the processor for that long. */
uint64_t lb_take_stall(lb_board* b);

/* Tell the debug monitor (0x160000) how many instructions have retired in
 * total, so its instruction counters and instr/ms register work. */
void lb_instructions(lb_board* b, uint64_t total);

/* Host side of the serial port: bytes the program sent (returns how many were
 * copied into buf), and a byte to deliver to the program as if typed. The
 * window's UART tab shows the same output whether or not you call these. */
size_t lb_uart_read(lb_board* b, uint8_t* buf, size_t max);
void lb_uart_send(lb_board* b, uint8_t byte);

/* Open the board window on a background thread; it reflects and drives the
 * board while your emulator runs. Run controls in the window are disabled
 * because your emulator owns the CPU. */
bool lb_gui_start(lb_board* b);
void lb_gui_stop(lb_board* b);
bool lb_gui_closed(lb_board* b);           /* true once the user closed the window */

#ifdef __cplusplus
}
#endif

#endif
