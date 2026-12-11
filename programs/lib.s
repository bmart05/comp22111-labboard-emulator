; lib.s - shared routines for the lab board programs.
;
; Each program ends with "INCLUDE lib.s", so this code and data sit after the
; program's own code. Only instructions the COMP22111 core implements are used:
; lw/sw (no byte or halfword loads/stores), add/sub/and/or/xor, sll/srl/sra by
; a REGISTER (no slli/srli/srai), addi/andi/ori/xori, beq/bne/blt/bge, jal/jalr,
; lui/auipc. No mul/div, so there is a shift-and-add multiply below.
;
; Calling convention (the standard RISC-V one):
;   a0-a7  arguments and return values      (caller-saved: may be changed)
;   t0-t6  temporaries                       (caller-saved: may be changed)
;   s0-s11 saved registers                   (callee-saved: a function that
;          uses one pushes it on the stack first and pops it before ret)
;   ra     return address; a function that calls another saves ra too
;   sp     stack pointer, grows down from 0xFFFC, kept word aligned
; Every routine here is a plain function: call it, it returns with ret.
; Shifting by a constant N is "li tX, N" then sll/srl/sra by tX; shifting left
; by 1 is just "add x, x, x".

; ------------------------------------------------------------ addresses ----
TIMER0    EQU 0x100000       ; 0x0 count (write starts a countdown), 0x4 frequency
TIMER1    EQU 0x110000
UART      EQU 0x120000       ; 0x0 TX ready, 0x4 TX data
MATRIX    EQU 0x130000       ; 0x0 status / flush, 0x100 + 4*N pixel N
TOUCH     EQU 0x140000       ; 0x0 status (bit 0 = touching), 0x100 + 4*R register R
HAPTIC    EQU 0x180000       ; 0x0 motor on/off
SWITCHES  EQU 0x190000       ; 0x0 buttons, 0x4 blue LEDs
DAC       EQU 0x1B0000       ; 0x0 period ns, 0x4 amplitude, 0x8 status, 0x100 table
JOYSTICK  EQU 0x1C0000       ; 0x0 X1, 0x4 Y1, 0x8 X2, 0xC Y2 (0..0x7FFF, centre 0x3FFF)
BUZZER    EQU 0x1D0000       ; 0x0 note, 0x4 duration ms, 0x8 control
LCD       EQU 0x200000       ; 240 x 320 portrait, RGB565

; LED matrix colours (anything 0..0xFD is a hue)
M_OFF     EQU 0xFF
M_WHITE   EQU 0xFE
M_RED     EQU 0
M_ORANGE  EQU 20
M_YELLOW  EQU 42
M_GREEN   EQU 85
M_CYAN    EQU 127
M_BLUE    EQU 170
M_MAGENTA EQU 212

; ============================================================== memory =====
        ALIGN                      ; the program's strings may end mid-word

; load_byte(a0 = address) -> a0 = the byte stored there (0..255)
; There is no lbu, so load the whole word and shift the byte we want down.
;   word  = mem[address & ~3]
;   shift = (address & 3) * 8          ; little-endian: byte 0 is bits 7..0
;   return (word >> shift) & 0xFF
load_byte:
        andi  t0, a0, -4           ; t0 = address of the word holding the byte
        lw    t1, 0[t0]
        andi  t0, a0, 3            ; t0 = byte number within the word
        add   t0, t0, t0           ; *2
        add   t0, t0, t0           ; *4
        add   t0, t0, t0           ; *8
        srl   t1, t1, t0
        andi  a0, t1, 0xFF
        ret

; mul(a0 = a, a1 = b) -> a0 = a * b (low 32 bits, so signed values work too)
; Long multiplication in binary: for each 1 bit of b, add a shifted copy of a.
;   result = 0
;   while (b != 0) {
;       if (b & 1) result += a
;       a = a << 1
;       b = b >>> 1                     ; logical shift, so a negative b ends too
;   }
;   return result
mul:
        li    t0, 0                ; result
        li    t2, 1                ; shift amount for srl
mul_loop:
        beq   a1, zero, mul_done
        andi  t1, a1, 1
        beq   t1, zero, mul_skip
        add   t0, t0, a0
mul_skip:
        add   a0, a0, a0           ; a <<= 1
        srl   a1, a1, t2           ; b >>= 1
        j     mul_loop
mul_done:
        mv    a0, t0
        ret

; ============================================================== random =====

; rand() -> a0 = next pseudo-random 32-bit number (xorshift32)
;   x = state
;   x ^= x << 13;  x ^= x >> 17;  x ^= x << 5
;   state = x; return x
rand:
        la    t0, rand_state
        lw    a0, 0[t0]
        li    t1, 13
        sll   t2, a0, t1
        xor   a0, a0, t2
        li    t1, 17
        srl   t2, a0, t1
        xor   a0, a0, t2
        li    t1, 5
        sll   t2, a0, t1
        xor   a0, a0, t2
        sw    a0, 0[t0]
        ret

; rand_mix(a0 = value): stir a value (e.g. a frame count at the moment a
; button was pressed) into the random state, so each game is different.
;   state ^= value;  if (state == 0) state = 1     ; xorshift must not be 0
rand_mix:
        la    t0, rand_state
        lw    t1, 0[t0]
        xor   t1, t1, a0
        bne   t1, zero, rand_mix_ok
        li    t1, 1
rand_mix_ok:
        sw    t1, 0[t0]
        ret

; rand_below(a0 = n, n >= 1) -> a0 = random number in 0 .. n-1
; Take random bits under a mask just big enough for n-1 and retry when the
; result is too big; with no divide, this avoids "rand % n".
;   mask = 1;  while (mask < n - 1) mask = mask * 2 + 1
;   do r = rand() & mask  while (r >= n)
;   return r
rand_below:
        addi  sp, sp, -12
        sw    ra, 8[sp]
        sw    s0, 4[sp]
        sw    s1, 0[sp]
        mv    s0, a0               ; s0 = n
        addi  t0, a0, -1           ; t0 = n - 1
        li    s1, 1                ; s1 = mask
rand_below_mask:
        bge   s1, t0, rand_below_try
        add   s1, s1, s1
        addi  s1, s1, 1
        j     rand_below_mask
rand_below_try:
        call  rand
        and   a0, a0, s1
        bge   a0, s0, rand_below_try
        lw    s1, 0[sp]
        lw    s0, 4[sp]
        lw    ra, 8[sp]
        addi  sp, sp, 12
        ret

; ============================================================== timers =====

; ms_to_ticks(a0 = milliseconds) -> a0 = timer ticks for that long
; The timer's frequency is read from the hardware (0x4). Ticks per ms is
; freq / 1000; with no divide, use 1/1000 ~= 1/1024 + 1/65536 + 1/131072
; (0.05% off).
;   f = TIMER0.frequency
;   per_ms = (f >> 10) + (f >> 16) + (f >> 17)
;   return ms * per_ms
ms_to_ticks:
        addi  sp, sp, -4
        sw    ra, 0[sp]
        li    t0, TIMER0
        lw    t0, 4[t0]            ; t0 = timer frequency in Hz
        li    t1, 10
        srl   t2, t0, t1
        li    t1, 16
        srl   t3, t0, t1
        add   t2, t2, t3
        li    t1, 17
        srl   t3, t0, t1
        add   a1, t2, t3           ; a1 = ticks per millisecond
        call  mul                  ; a0 = ms * per_ms
        lw    ra, 0[sp]
        addi  sp, sp, 4
        ret

; delay_ms(a0 = milliseconds): busy-wait using timer 0.
;   TIMER0.count = ms_to_ticks(ms)
;   while (TIMER0.count != 0) {}
delay_ms:
        addi  sp, sp, -4
        sw    ra, 0[sp]
        call  ms_to_ticks
        li    t0, TIMER0
        sw    a0, 0[t0]            ; start counting down
delay_ms_wait:
        lw    t1, 0[t0]
        bne   t1, zero, delay_ms_wait
        lw    ra, 0[sp]
        addi  sp, sp, 4
        ret

; frame_start(a0 = milliseconds): start timer 1 counting a frame's length.
; Do the frame's work, then frame_wait. Every frame then takes the same time
; however much work it did (as long as the work fits).
frame_start:
        addi  sp, sp, -4
        sw    ra, 0[sp]
        call  ms_to_ticks
        li    t0, TIMER1
        sw    a0, 0[t0]
        lw    ra, 0[sp]
        addi  sp, sp, 4
        ret

; frame_wait(): wait until timer 1 reaches 0.
frame_wait:
        li    t0, TIMER1
frame_wait_loop:
        lw    t1, 0[t0]
        bne   t1, zero, frame_wait_loop
        ret

; ============================================================== inputs =====

; read_buttons() -> a0 = buttons held now, one bit each:
;   bit 0..7 = SW1..SW8, bit 8 = joystick 1 button, bit 9 = joystick 2 button
; The hardware has SW5-8 in bits 3..0 and SW1-4 in bits 7..4, so swap the
; two nibbles.
;   raw = SWITCHES[0]
;   return ((raw >> 4) & 0xF) | ((raw & 0xF) << 4) | (raw & 0x300)
read_buttons:
        li    t0, SWITCHES
        lw    t0, 0[t0]
        li    t2, 4
        srl   t1, t0, t2
        andi  t1, t1, 0xF          ; SW1-4 -> bits 0..3
        andi  a0, t0, 0xF
        sll   a0, a0, t2           ; SW5-8 -> bits 4..7
        or    a0, a0, t1
        andi  t0, t0, 0x300        ; joystick buttons stay where they are
        or    a0, a0, t0
        ret

; poll_buttons() -> a0 = buttons held now, a1 = buttons pressed since the
; last call (were up, now down). Use a1 for "do this once per press".
;   now = read_buttons()
;   pressed = now & ~previous
;   previous = now
poll_buttons:
        addi  sp, sp, -4
        sw    ra, 0[sp]
        call  read_buttons
        la    t0, buttons_prev
        lw    t1, 0[t0]
        sw    a0, 0[t0]
        xori  t1, t1, -1           ; ~previous
        and   a1, a0, t1
        lw    ra, 0[sp]
        addi  sp, sp, 4
        ret

; joy_dir(a0 = 0 for joystick 1, 1 for joystick 2) -> a0 = x, a1 = y,
; each -1, 0 or +1 (left/up = -1). Readings are 0..0x7FFF, centre 0x3FFF;
; the middle half counts as centred.
;   x = JOYSTICK[stick*8];  y = JOYSTICK[stick*8 + 4]
;   dir(v) = v < 0x2000 ? -1 : v > 0x6000 ? +1 : 0
joy_dir:
        add   t0, a0, a0
        add   t0, t0, t0
        add   t0, t0, t0           ; t0 = stick * 8
        li    t1, JOYSTICK
        add   t0, t0, t1
        lw    t1, 0[t0]            ; x reading
        lw    t2, 4[t0]            ; y reading
        li    t3, 0x2000
        li    t4, 0x6000
        li    a0, 0
        bge   t1, t3, joy_dir_x_hi
        li    a0, -1
joy_dir_x_hi:
        ble   t1, t4, joy_dir_y
        li    a0, 1
joy_dir_y:
        li    a1, 0
        bge   t2, t3, joy_dir_y_hi
        li    a1, -1
joy_dir_y_hi:
        ble   t2, t4, joy_dir_done
        li    a1, 1
joy_dir_done:
        ret

; read_touch() -> a0 = 1 while the LCD is touched (else 0), a1 = x, a2 = y
; Coordinates are LCD pixels (x 0..239, y 0..319). The touch controller's
; registers are 8 bits each: XH holds the top 4 bits of x, XL the low 8.
;   if (!(TOUCH.status & 1)) return 0
;   x = (XH & 0xF) << 8 | XL;  y = (YH & 0xF) << 8 | YL
read_touch:
        li    t0, TOUCH
        lw    a0, 0[t0]
        andi  a0, a0, 1
        beq   a0, zero, read_touch_done
        li    t2, 8
        lw    t1, 0x10C[t0]        ; register 3: P1_XH
        andi  t1, t1, 0xF
        sll   t1, t1, t2
        lw    a1, 0x110[t0]        ; register 4: P1_XL
        andi  a1, a1, 0xFF
        or    a1, a1, t1
        lw    t1, 0x114[t0]        ; register 5: P1_YH
        andi  t1, t1, 0xF
        sll   t1, t1, t2
        lw    a2, 0x118[t0]        ; register 6: P1_YL
        andi  a2, a2, 0xFF
        or    a2, a2, t1
read_touch_done:
        ret

; ============================================================= outputs =====

; set_leds(a0): blue LEDs 1-3 = bits 0-2
set_leds:
        li    t0, SWITCHES
        sw    a0, 4[t0]
        ret

; beep(a0 = note 1..85 (1 = C2, 13 = C3, 34 = A4), a1 = milliseconds)
; Starts the piezo buzzer and returns at once; it stops by itself.
beep:
        li    t0, BUZZER
        sw    a0, 0[t0]
        sw    a1, 4[t0]
        li    t1, 1
        sw    t1, 8[t0]
        ret

; buzz(a0 = 1 on, 0 off): the haptic motor
buzz:
        li    t0, HAPTIC
        sw    a0, 0[t0]
        ret

; uart_putc(a0 = character): wait until the UART can send, then send it.
uart_putc:
        li    t0, UART
uart_putc_wait:
        lw    t1, 0[t0]
        beq   t1, zero, uart_putc_wait
        sw    a0, 4[t0]
        ret

; uart_puts(a0 = address of a zero-terminated string)
;   while ((c = load_byte(p)) != 0) { uart_putc(c); p++ }
uart_puts:
        addi  sp, sp, -8
        sw    ra, 4[sp]
        sw    s0, 0[sp]
        mv    s0, a0
uart_puts_loop:
        mv    a0, s0
        call  load_byte
        beq   a0, zero, uart_puts_done
        call  uart_putc
        addi  s0, s0, 1
        j     uart_puts_loop
uart_puts_done:
        lw    s0, 0[sp]
        lw    ra, 4[sp]
        addi  sp, sp, 8
        ret

; ========================================================== LED matrix =====
; The 8x8 matrix has a 64-byte frame buffer (pixel N = row*8 + col, top-left
; first). Writes collect there; matrix_show sends the frame to the LEDs over
; I2C, which takes ~1.6 ms; the status register reads 1 until it is done.

; matrix_wait(): wait for a frame send in progress to finish
matrix_wait:
        li    t0, MATRIX
matrix_wait_loop:
        lw    t1, 0[t0]
        bne   t1, zero, matrix_wait_loop
        ret

; matrix_fill(a0 = colour): set all 64 pixels
;   for (i = 0; i < 64; i++) frame[i] = colour
matrix_fill:
        li    t0, MATRIX
matrix_fill_wait:
        lw    t1, 0[t0]
        bne   t1, zero, matrix_fill_wait
        addi  t1, t0, 0x100        ; t1 = &frame[0]
        li    t2, 64
matrix_fill_loop:
        sw    a0, 0[t1]
        addi  t1, t1, 4
        addi  t2, t2, -1
        bne   t2, zero, matrix_fill_loop
        ret

; matrix_set(a0 = pixel 0..63, a1 = colour)
;   frame[pixel] = colour            ; each pixel register is a word apart
matrix_set:
        li    t0, MATRIX
matrix_set_wait:
        lw    t1, 0[t0]
        bne   t1, zero, matrix_set_wait
        add   t1, a0, a0
        add   t1, t1, t1           ; pixel * 4
        add   t1, t1, t0
        sw    a1, 0x100[t1]
        ret

; matrix_show(): send the frame buffer to the LEDs
matrix_show:
        li    t0, MATRIX
matrix_show_wait:
        lw    t1, 0[t0]
        bne   t1, zero, matrix_show_wait
        li    t1, 1
        sw    t1, 0[t0]
        ret

; ================================================================= LCD =====
; Colours are RGB565: rrrrrggggggbbbbb.

; lcd_wait(): wait until the LCD has finished its last command
lcd_wait:
        li    t0, LCD
lcd_wait_loop:
        lw    t1, 0[t0]
        bne   t1, zero, lcd_wait_loop
        ret

; lcd_init(): reset the LCD, wake it up, select RGB565 and switch it on.
; The controller needs time after reset and after leaving sleep.
lcd_init:
        addi  sp, sp, -4
        sw    ra, 0[sp]
        li    t0, LCD
        sw    zero, 0x2C[t0]       ; software reset
        li    a0, 150
        call  delay_ms
        li    t0, LCD
        sw    zero, 0x18[t0]       ; exit sleep
        li    a0, 150
        call  delay_ms
        call  lcd_wait
        sw    zero, 0x1C[t0]       ; RGB565 colour mode
        call  lcd_wait
        sw    zero, 0x20[t0]       ; display on
        call  lcd_wait
        lw    ra, 0[sp]
        addi  sp, sp, 4
        ret

; lcd_rect(a0 = x, a1 = y, a2 = width, a3 = height, a4 = colour)
; Fill a rectangle using the LCD's rectangle engine. Leaves a0-a4 unchanged,
; so callers can draw several rectangles changing only what differs.
;   if (width <= 0 || height <= 0) return
;   wait until idle
;   X1 = x;  X2 = x + width - 1;  Y1 = y;  Y2 = y + height - 1
;   COLOUR = colour;  DRAW = 1
lcd_rect:
        bge   zero, a2, lcd_rect_done
        bge   zero, a3, lcd_rect_done
        li    t0, LCD
lcd_rect_wait:
        lw    t1, 0[t0]
        bne   t1, zero, lcd_rect_wait
        sw    a0, 0x44[t0]         ; X1
        add   t1, a0, a2
        addi  t1, t1, -1
        sw    t1, 0x48[t0]         ; X2
        sw    a1, 0x4C[t0]         ; Y1
        add   t1, a1, a3
        addi  t1, t1, -1
        sw    t1, 0x50[t0]         ; Y2
        sw    a4, 0x54[t0]         ; colour
        li    t1, 1
        sw    t1, 0x40[t0]         ; go
lcd_rect_done:
        ret

; lcd_clear(a0 = colour): fill the whole screen
lcd_clear:
        addi  sp, sp, -4
        sw    ra, 0[sp]
        mv    a4, a0
        li    a0, 0
        li    a1, 0
        li    a2, 240
        li    a3, 320
        call  lcd_rect
        lw    ra, 0[sp]
        addi  sp, sp, 4
        ret

; ================================================================ text =====
; Characters are 3x5 font pixels; each font pixel is drawn as a scale x scale
; square, so a character is 3*scale wide and 5*scale tall. Text advances
; 4*scale per character (one font pixel of space). Only lit pixels are drawn:
; clear the background first with lcd_rect if you need to.

; draw_char(a0 = ASCII code, a1 = x, a2 = y, a3 = colour, a4 = scale)
;   if (c is 'a'..'z') c -= 32                  ; font has upper case only
;   if (c < 32 || c > 95) return
;   bits = font[c - 32]
;   for (row = 0; row < 5; row++)
;       for (col = 0; col < 3; col++) {
;           if (bits & 0x4000) lcd_rect(x + col*scale, y + row*scale, scale, scale, colour)
;           bits <<= 1                          ; next pixel into bit 14
;       }
draw_char:
        addi  sp, sp, -36
        sw    ra, 32[sp]
        sw    s0, 28[sp]
        sw    s1, 24[sp]
        sw    s2, 20[sp]
        sw    s3, 16[sp]
        sw    s4, 12[sp]
        sw    s5, 8[sp]
        sw    s6, 4[sp]
        sw    s7, 0[sp]
        li    t0, 97               ; 'a'
        blt   a0, t0, draw_char_upper
        li    t0, 122              ; 'z'
        bgt   a0, t0, draw_char_upper
        addi  a0, a0, -32
draw_char_upper:
        addi  a0, a0, -32          ; index into the font
        blt   a0, zero, draw_char_done
        li    t0, 64
        bge   a0, t0, draw_char_done
        add   a0, a0, a0
        add   a0, a0, a0           ; index * 4
        la    t0, font
        add   t0, t0, a0
        lw    s0, 0[t0]            ; s0 = glyph bits
        mv    s7, a1               ; s7 = left edge
        mv    s2, a2               ; s2 = y of this row
        mv    s5, a3               ; s5 = colour
        mv    s6, a4               ; s6 = scale
        li    s4, 5                ; s4 = rows left
draw_char_row:
        mv    s1, s7               ; s1 = x of this pixel
        li    s3, 3                ; s3 = columns left
draw_char_col:
        li    t0, 0x4000
        and   t0, s0, t0
        beq   t0, zero, draw_char_next
        mv    a0, s1
        mv    a1, s2
        mv    a2, s6
        mv    a3, s6
        mv    a4, s5
        call  lcd_rect
draw_char_next:
        add   s0, s0, s0           ; bits <<= 1
        add   s1, s1, s6           ; x += scale
        addi  s3, s3, -1
        bne   s3, zero, draw_char_col
        add   s2, s2, s6           ; y += scale
        addi  s4, s4, -1
        bne   s4, zero, draw_char_row
draw_char_done:
        lw    s7, 0[sp]
        lw    s6, 4[sp]
        lw    s5, 8[sp]
        lw    s4, 12[sp]
        lw    s3, 16[sp]
        lw    s2, 20[sp]
        lw    s1, 24[sp]
        lw    s0, 28[sp]
        lw    ra, 32[sp]
        addi  sp, sp, 36
        ret

; draw_string(a0 = address of zero-terminated string, a1 = x, a2 = y,
;             a3 = colour, a4 = scale) -> a0 = x just after the text
;   while ((c = load_byte(p++)) != 0) { draw_char(c, x, y, colour, scale); x += 4*scale }
draw_string:
        addi  sp, sp, -28
        sw    ra, 24[sp]
        sw    s0, 20[sp]
        sw    s1, 16[sp]
        sw    s2, 12[sp]
        sw    s3, 8[sp]
        sw    s4, 4[sp]
        sw    s5, 0[sp]
        mv    s0, a0               ; s0 = pointer into the string
        mv    s1, a1               ; s1 = x
        mv    s2, a2               ; s2 = y
        mv    s3, a3               ; s3 = colour
        mv    s4, a4               ; s4 = scale
        add   s5, a4, a4
        add   s5, s5, s5           ; s5 = advance = 4 * scale
draw_string_loop:
        mv    a0, s0
        call  load_byte
        beq   a0, zero, draw_string_done
        mv    a1, s1
        mv    a2, s2
        mv    a3, s3
        mv    a4, s4
        call  draw_char
        addi  s0, s0, 1
        add   s1, s1, s5
        j     draw_string_loop
draw_string_done:
        mv    a0, s1
        lw    s5, 0[sp]
        lw    s4, 4[sp]
        lw    s3, 8[sp]
        lw    s2, 12[sp]
        lw    s1, 16[sp]
        lw    s0, 20[sp]
        lw    ra, 24[sp]
        addi  sp, sp, 28
        ret

; draw_number(a0 = value 0..9999999, a1 = x, a2 = y, a3 = colour, a4 = scale)
;   -> a0 = x just after the number
; Decimal without divide: count how many times each power of ten fits.
;   started = false
;   for p in [1000000, 100000, 10000, 1000, 100, 10, 1]:
;       digit = 0;  while (value >= p) { value -= p; digit++ }
;       if (digit != 0 || started || p == 1) {
;           draw_char('0' + digit, x, y, colour, scale);  x += 4*scale;  started = true
;       }
draw_number:
        addi  sp, sp, -32
        sw    ra, 28[sp]
        sw    s0, 24[sp]
        sw    s1, 20[sp]
        sw    s2, 16[sp]
        sw    s3, 12[sp]
        sw    s4, 8[sp]
        sw    s5, 4[sp]
        sw    s6, 0[sp]
        mv    s0, a0               ; s0 = value still to print
        mv    s1, a1               ; s1 = x
        mv    s2, a2
        mv    s3, a3
        mv    s4, a4
        la    s5, powers_of_ten    ; s5 = pointer to the current power
        li    s6, 0                ; s6 = started
draw_number_power:
        lw    t0, 0[s5]            ; t0 = p
        li    t1, 0                ; t1 = digit
draw_number_count:
        blt   s0, t0, draw_number_digit
        sub   s0, s0, t0
        addi  t1, t1, 1
        j     draw_number_count
draw_number_digit:
        bne   t1, zero, draw_number_show
        bne   s6, zero, draw_number_show
        li    t2, 1
        bne   t0, t2, draw_number_next ; leading zero: skip (but always show the last digit)
draw_number_show:
        li    s6, 1
        addi  a0, t1, 48           ; '0' + digit
        mv    a1, s1
        mv    a2, s2
        mv    a3, s3
        mv    a4, s4
        call  draw_char
        add   t0, s4, s4
        add   t0, t0, t0
        add   s1, s1, t0           ; x += 4 * scale
draw_number_next:
        lw    t0, 0[s5]
        addi  s5, s5, 4
        li    t2, 1
        bne   t0, t2, draw_number_power   ; stop after p == 1
        mv    a0, s1
        lw    s6, 0[sp]
        lw    s5, 4[sp]
        lw    s4, 8[sp]
        lw    s3, 12[sp]
        lw    s2, 16[sp]
        lw    s1, 20[sp]
        lw    s0, 24[sp]
        lw    ra, 28[sp]
        addi  sp, sp, 32
        ret

; ================================================================ data =====
        ALIGN
rand_state:     DEFW  0x2545F491
buttons_prev:   DEFW  0
powers_of_ten:  DEFW  1000000, 100000, 10000, 1000, 100, 10, 1

        INCLUDE font.s
