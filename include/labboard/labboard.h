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
