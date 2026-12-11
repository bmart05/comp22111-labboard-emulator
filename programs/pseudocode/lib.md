# lib.s as pseudocode

Collected from the comments in [`lib.s`](../lib.s) by `tools/gen_pseudocode.py`. Each block below is the comment above a function, so it says what that function does; the assembly does the same thing a register at a time.

## Overview

```text
lib.s - shared routines for the lab board programs.

Each program ends with "INCLUDE lib.s", so this code and data sit after the
program's own code. Only instructions the COMP22111 core implements are used:
lw/sw (no byte or halfword loads/stores), add/sub/and/or/xor, sll/srl/sra by
a REGISTER (no slli/srli/srai), addi/andi/ori/xori, beq/bne/blt/bge, jal/jalr,
lui/auipc. No mul/div, so there is a shift-and-add multiply below.

Calling convention (the standard RISC-V one):
  a0-a7  arguments and return values      (caller-saved: may be changed)
  t0-t6  temporaries                       (caller-saved: may be changed)
  s0-s11 saved registers                   (callee-saved: a function that
         uses one pushes it on the stack first and pops it before ret)
  ra     return address; a function that calls another saves ra too
  sp     stack pointer, grows down from 0xFFFC, kept word aligned
Every routine here is a plain function: call it, it returns with ret.
Shifting by a constant N is "li tX, N" then sll/srl/sra by tX; shifting left
by 1 is just "add x, x, x".
```

## Constants

```c
#define TIMER0     0x100000   // 0x0 count (write starts a countdown), 0x4 frequency
#define TIMER1     0x110000
#define UART       0x120000   // 0x0 TX ready, 0x4 TX data
#define MATRIX     0x130000   // 0x0 status / flush, 0x100 + 4*N pixel N
#define TOUCH      0x140000   // 0x0 status (bit 0 = touching), 0x100 + 4*R register R
#define HAPTIC     0x180000   // 0x0 motor on/off
#define SWITCHES   0x190000   // 0x0 buttons, 0x4 blue LEDs
#define DAC        0x1B0000   // 0x0 period ns, 0x4 amplitude, 0x8 status, 0x100 table
#define JOYSTICK   0x1C0000   // 0x0 X1, 0x4 Y1, 0x8 X2, 0xC Y2 (0..0x7FFF, centre 0x3FFF)
#define BUZZER     0x1D0000   // 0x0 note, 0x4 duration ms, 0x8 control
#define LCD        0x200000   // 240 x 320 portrait, RGB565
// LED matrix colours (anything 0..0xFD is a hue)
#define M_OFF      0xFF
#define M_WHITE    0xFE
#define M_RED      0
#define M_ORANGE   20
#define M_YELLOW   42
#define M_GREEN    85
#define M_CYAN     127
#define M_BLUE     170
#define M_MAGENTA  212
```

## Data

Globals live in memory after the code (`int` = one 32-bit word, `DEFW`; `char` = bytes, `DEFB`).

```c
int  rand_state = 0x2545F491;
int  buttons_prev = 0;
int  powers_of_ten[] = { 1000000, 100000, 10000, 1000, 100, 10, 1 };
```

## Memory

### load_byte

```c
// load_byte(a0 = address) -> a0 = the byte stored there (0..255)
// There is no lbu, so load the whole word and shift the byte we want down.
word  = mem[address & ~3]
shift = (address & 3) * 8          // little-endian: byte 0 is bits 7..0
return (word >> shift) & 0xFF
```

### mul

```c
// mul(a0 = a, a1 = b) -> a0 = a * b (low 32 bits, so signed values work too)
// Long multiplication in binary: for each 1 bit of b, add a shifted copy of a.
result = 0
while (b != 0) {
    if (b & 1) result += a
    a = a << 1
    b = b >>> 1                     // logical shift, so a negative b ends too
}
return result
```

## Random

### rand

```c
// rand() -> a0 = next pseudo-random 32-bit number (xorshift32)
x = state
x ^= x << 13;  x ^= x >> 17;  x ^= x << 5
state = x; return x
```

### rand_mix

```c
// rand_mix(a0 = value): stir a value (e.g. a frame count at the moment a
// button was pressed) into the random state, so each game is different.
state ^= value;  if (state == 0) state = 1     // xorshift must not be 0
```

### rand_below

```c
// rand_below(a0 = n, n >= 1) -> a0 = random number in 0 .. n-1
// Take random bits under a mask just big enough for n-1 and retry when the
// result is too big; with no divide, this avoids "rand % n".
mask = 1;  while (mask < n - 1) mask = mask * 2 + 1
do r = rand() & mask  while (r >= n)
return r
```

## Timers

### ms_to_ticks

```c
// ms_to_ticks(a0 = milliseconds) -> a0 = timer ticks for that long
// The timer's frequency is read from the hardware (0x4). Ticks per ms is
// freq / 1000; with no divide, use 1/1000 ~= 1/1024 + 1/65536 + 1/131072
// (0.05% off).
f = TIMER0.frequency
per_ms = (f >> 10) + (f >> 16) + (f >> 17)
return ms * per_ms
```

### delay_ms

```c
// delay_ms(a0 = milliseconds): busy-wait using timer 0.
TIMER0.count = ms_to_ticks(ms)
while (TIMER0.count != 0) {}
```

### frame_start

```c
// frame_start(a0 = milliseconds): start timer 1 counting a frame's length.
// Do the frame's work, then frame_wait. Every frame then takes the same time
// however much work it did (as long as the work fits).
```

### frame_wait

```c
// frame_wait(): wait until timer 1 reaches 0.
```

## Inputs

### read_buttons

```c
// read_buttons() -> a0 = buttons held now, one bit each:
bit 0..7 = SW1..SW8, bit 8 = joystick 1 button, bit 9 = joystick 2 button
// The hardware has SW5-8 in bits 3..0 and SW1-4 in bits 7..4, so swap the
// two nibbles.
raw = SWITCHES[0]
return ((raw >> 4) & 0xF) | ((raw & 0xF) << 4) | (raw & 0x300)
```

### poll_buttons

```c
// poll_buttons() -> a0 = buttons held now, a1 = buttons pressed since the
// last call (were up, now down). Use a1 for "do this once per press".
now = read_buttons()
pressed = now & ~previous
previous = now
```

### joy_dir

```c
// joy_dir(a0 = 0 for joystick 1, 1 for joystick 2) -> a0 = x, a1 = y,
// each -1, 0 or +1 (left/up = -1). Readings are 0..0x7FFF, centre 0x3FFF;
// the middle half counts as centred.
x = JOYSTICK[stick*8];  y = JOYSTICK[stick*8 + 4]
dir(v) = v < 0x2000 ? -1 : v > 0x6000 ? +1 : 0
```

### read_touch

```c
// read_touch() -> a0 = 1 while the LCD is touched (else 0), a1 = x, a2 = y
// Coordinates are LCD pixels (x 0..239, y 0..319). The touch controller's
// registers are 8 bits each: XH holds the top 4 bits of x, XL the low 8.
if (!(TOUCH.status & 1)) return 0
x = (XH & 0xF) << 8 | XL;  y = (YH & 0xF) << 8 | YL
```

## Outputs

### set_leds

```c
// set_leds(a0): blue LEDs 1-3 = bits 0-2
```

### beep

```c
// beep(a0 = note 1..85 (1 = C2, 13 = C3, 34 = A4), a1 = milliseconds)
// Starts the piezo buzzer and returns at once; it stops by itself.
```

### buzz

```c
// buzz(a0 = 1 on, 0 off): the haptic motor
```

### uart_putc

```c
// uart_putc(a0 = character): wait until the UART can send, then send it.
```

### uart_puts

```c
// uart_puts(a0 = address of a zero-terminated string)
while ((c = load_byte(p)) != 0) { uart_putc(c); p++ }
```

## LED matrix

```text
The 8x8 matrix has a 64-byte frame buffer (pixel N = row*8 + col, top-left
first). Writes collect there; matrix_show sends the frame to the LEDs over
I2C, which takes ~1.6 ms; the status register reads 1 until it is done.
```

### matrix_wait

```c
// matrix_wait(): wait for a frame send in progress to finish
```

### matrix_fill

```c
// matrix_fill(a0 = colour): set all 64 pixels
for (i = 0; i < 64; i++) frame[i] = colour
```

### matrix_set

```c
// matrix_set(a0 = pixel 0..63, a1 = colour)
frame[pixel] = colour            // each pixel register is a word apart
```

### matrix_show

```c
// matrix_show(): send the frame buffer to the LEDs
```

## LCD

```text
Colours are RGB565: rrrrrggggggbbbbb.
```

### lcd_wait

```c
// lcd_wait(): wait until the LCD has finished its last command
```

### lcd_init

```c
// lcd_init(): reset the LCD, wake it up, select RGB565 and switch it on.
// The controller needs time after reset and after leaving sleep.
```

### lcd_rect

```c
// lcd_rect(a0 = x, a1 = y, a2 = width, a3 = height, a4 = colour)
// Fill a rectangle using the LCD's rectangle engine. Leaves a0-a4 unchanged,
// so callers can draw several rectangles changing only what differs.
if (width <= 0 || height <= 0) return
wait until idle
X1 = x;  X2 = x + width - 1;  Y1 = y;  Y2 = y + height - 1
COLOUR = colour;  DRAW = 1
```

### lcd_clear

```c
// lcd_clear(a0 = colour): fill the whole screen
```

## Text

```text
Characters are 3x5 font pixels; each font pixel is drawn as a scale x scale
square, so a character is 3*scale wide and 5*scale tall. Text advances
4*scale per character (one font pixel of space). Only lit pixels are drawn:
clear the background first with lcd_rect if you need to.
```

### draw_char

```c
// draw_char(a0 = ASCII code, a1 = x, a2 = y, a3 = colour, a4 = scale)
if (c is 'a'..'z') c -= 32                  // font has upper case only
if (c < 32 || c > 95) return
bits = font[c - 32]
for (row = 0; row < 5; row++)
    for (col = 0; col < 3; col++) {
        if (bits & 0x4000) lcd_rect(x + col*scale, y + row*scale, scale, scale, colour)
        bits <<= 1                          // next pixel into bit 14
    }
```

### draw_string

```c
// draw_string(a0 = address of zero-terminated string, a1 = x, a2 = y,
          a3 = colour, a4 = scale) -> a0 = x just after the text
while ((c = load_byte(p++)) != 0) { draw_char(c, x, y, colour, scale); x += 4*scale }
```

### draw_number

```c
// draw_number(a0 = value 0..9999999, a1 = x, a2 = y, a3 = colour, a4 = scale)
-> a0 = x just after the number
// Decimal without divide: count how many times each power of ten fits.
started = false
for p in [1000000, 100000, 10000, 1000, 100, 10, 1]:
    digit = 0;  while (value >= p) { value -= p; digit++ }
    if (digit != 0 || started || p == 1) {
        draw_char('0' + digit, x, y, colour, scale);  x += 4*scale;  started = true
    }
```
