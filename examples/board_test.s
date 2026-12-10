; board_test.s - exercises every peripheral on the ACS lab board (2026 spec).
;
;   SW1-SW3        blue LEDs 1-3
;   SW4            haptic motor
;   SW5            buzzer beep (A4)
;   SW6            audio DAC 440 Hz tone
;   Joystick 1     moves a dot on the LED matrix (dot turns white near a magnet)
;   J1 button      clears the LCD
;   J2 button      buzzer low note (C3)
;   Touch the LCD  draws white squares where you touch
;   GPIO           port A pins (inputs) are copied to port B pins (outputs)
;   UART           echoes what you type; every second prints temperature,
;                  light, Hall sensor, joystick 1, RTC time and instructions/ms
;   Timers         timer 0 paces LCD start-up, timer 1 paces the 10 Hz main loop
;
; Assemble: riscasm -lk board_test.kmd board_test.s

start:
        li    sp, 0xFFFC

; ---------------------------------------------------------------- LCD init
        li    s0, 0x200000         ; LCD
        sw    zero, 0x2C[s0]       ; software reset
        li    a0, 2                ; wait freq >> 2 (250 ms)
        li    a1, 0x100000         ; on timer 0
        call  delay
        sw    zero, 0x18[s0]       ; exit sleep
        li    a0, 2
        li    a1, 0x100000
        call  delay
        sw    zero, 0x1C[s0]       ; RGB565
        li    a0, 2
        li    a1, 0x100000
        call  delay
        sw    zero, 0x20[s0]       ; display on
        call  clear_lcd

        ; colour bars along the top
        li    a0, 10
        li    a1, 79
        li    a2, 10
        li    a3, 49
        li    a4, 0xF800           ; red
        call  lcd_rect
        li    a0, 85
        li    a1, 154
        li    a2, 10
        li    a3, 49
        li    a4, 0x07E0           ; green
        call  lcd_rect
        li    a0, 160
        li    a1, 229
        li    a2, 10
        li    a3, 49
        li    a4, 0x001F           ; blue
        call  lcd_rect

        ; a yellow diagonal written pixel by pixel through the framestore
        li    t2, 0                ; i
        li    t5, 0xFFE0           ; yellow
diag_loop:
        addi  t3, t2, 60           ; y = i + 60
        slli  t4, t3, 8
        slli  t6, t3, 4
        sub   t4, t4, t6           ; y * 240 (rows are 240 pixels)
        addi  t6, t2, 20           ; x = i + 20
        add   t4, t4, t6
        slli  t4, t4, 2            ; word per pixel
        add   t4, t4, s0
        sw    t5, 0x100[t4]        ; waits for the LCD if it is busy
        addi  t2, t2, 1
        li    t6, 200
        blt   t2, t6, diag_loop

; ---------------------------------------------------------------- other init
        li    s1, 0x190000         ; switches / blue LEDs
        li    s2, 0x130000         ; LED matrix
        li    s3, 0x150000         ; GPIO
        li    s4, 0x120000         ; UART
        li    s5, 0                ; loop counter (report every 10 loops)
        li    s6, -1               ; LED dot index currently shown
        li    s7, 0x1D0000         ; buzzer

        li    t0, 0x00FF
        sw    t0, 4[s3]            ; GPIO direction: port A inputs, port B outputs

        la    a0, banner
        call  puts

; ---------------------------------------------------------------- main loop
loop:
        lw    s8, 0[s1]            ; switch state

        ; SW1-3 -> blue LEDs 1-3
        srli  t1, s8, 4
        andi  t1, t1, 7
        sw    t1, 4[s1]

        ; SW4 -> haptic motor
        srli  t1, s8, 7
        andi  t1, t1, 1
        li    t2, 0x180000
        sw    t1, 0[t2]

        ; SW5 -> beep A4; J2 button -> C3 (only when the buzzer is idle)
        lw    t1, 8[s7]
        bne   t1, zero, buzzer_done
        andi  t1, s8, 1
        li    t2, 34               ; A4
        bne   t1, zero, buzzer_play
        srli  t1, s8, 9
        andi  t1, t1, 1
        li    t2, 13               ; C3
        beq   t1, zero, buzzer_done
buzzer_play:
        sw    t2, 0[s7]            ; note
        li    t1, 80
        sw    t1, 4[s7]            ; 80 ms
        li    t1, 1
        sw    t1, 8[s7]            ; on
buzzer_done:

        ; SW6 -> audio DAC 440 Hz sine (default table)
        li    t2, 0x1B0000
        andi  t1, s8, 2
        beq   t1, zero, audio_off
        lw    t1, 8[t2]
        li    t3, 1
        beq   t1, t3, audio_done   ; already playing
        li    t1, 2272727          ; period in ns for 440 Hz
        sw    t1, 0[t2]
        li    t1, 8                ; half amplitude
        sw    t1, 4[t2]
        sw    t3, 8[t2]            ; play
        j     audio_done
audio_off:
        sw    zero, 8[t2]          ; stop
audio_done:

        ; J1 button -> clear the LCD
        srli  t1, s8, 8
        andi  t1, t1, 1
        beq   t1, zero, clear_done
        call  clear_lcd
clear_done:

        ; joystick 1 -> dot on the LED matrix
        li    t2, 0x1C0000
        lw    t1, 0[t2]            ; X1, 0..0x7fff
        srli  t1, t1, 12           ; column 0..7
        lw    t3, 4[t2]            ; Y1
        srli  t3, t3, 12           ; row 0..7
        slli  t3, t3, 3
        add   t1, t1, t3           ; index = row * 8 + col
        li    t2, 0x1E2000
        lw    t3, 0[t2]            ; Hall sensor
        slli  t3, t3, 8
        or    t1, t1, t3           ; remember magnet state with the index
        beq   t1, s6, matrix_done
        mv    s6, t1
matrix_wait:
        lw    t3, 0[s2]
        bne   t3, zero, matrix_wait
        addi  t3, s2, 0x100
        li    t4, 64
        li    t5, 0xFF             ; off
matrix_clear:
        sw    t5, 0[t3]
        addi  t3, t3, 4
        addi  t4, t4, -1
        bne   t4, zero, matrix_clear
        andi  t4, t1, 63
        slli  t4, t4, 2
        add   t4, t4, s2
        li    t5, 0x55             ; green-ish
        srli  t3, t1, 8
        beq   t3, zero, matrix_colour
        li    t5, 0xFE             ; white near a magnet
matrix_colour:
        sw    t5, 0x100[t4]
        li    t3, 1
        sw    t3, 0[s2]            ; flush
matrix_done:

        ; touch -> white 4x4 square on the LCD
        li    t2, 0x140000
        lw    t1, 0[t2]
        andi  t1, t1, 1            ; live touch line
        beq   t1, zero, touch_done
        lw    t3, 0x10C[t2]        ; P1_XH
        andi  t3, t3, 0x0F
        slli  t3, t3, 8
        lw    t4, 0x110[t2]        ; P1_XL
        or    t3, t3, t4
        lw    t5, 0x114[t2]        ; P1_YH
        andi  t5, t5, 0x0F
        slli  t5, t5, 8
        lw    t4, 0x118[t2]        ; P1_YL
        or    t5, t5, t4
        mv    a0, t3
        addi  a1, t3, 3
        mv    a2, t5
        addi  a3, t5, 3
        li    a4, 0xFFFF
        call  lcd_rect
touch_done:

        ; GPIO: copy port A inputs to port B outputs
        lw    t1, 8[s3]
        andi  t1, t1, 0xFF
        slli  t1, t1, 8
        sw    t1, 0[s3]

        ; UART echo
        lw    t1, 8[s4]            ; RX status (cleared by this read)
        beq   t1, zero, echo_done
        lw    a0, 12[s4]
        call  putc
echo_done:

        ; once a second: sensor / RTC / debug report
        addi  s5, s5, 1
        li    t1, 10
        bne   s5, t1, report_done
        li    s5, 0
        call  report
report_done:

        li    a0, 3                ; freq >> 3 (125 ms)
        li    a1, 0x110000         ; on timer 1
        call  delay
        j     loop

; ---------------------------------------------------------------- report
report:
        addi  sp, sp, -4
        sw    ra, 0[sp]
        la    a0, s_temp
        call  puts
        li    t2, 0x1E0000
        lw    a0, 0[t2]            ; temperature, 0.125 C per LSB
        li    a1, 3
        call  puthex
        la    a0, s_light
        call  puts
        li    t2, 0x1E1000
        lw    a0, 0[t2]            ; LDR 0..1023
        li    a1, 3
        call  puthex
        la    a0, s_hall
        call  puts
        li    t2, 0x1E2000
        lw    a0, 0[t2]
        li    a1, 1
        call  puthex
        la    a0, s_joy
        call  puts
        li    t2, 0x1C0000
        lw    a0, 0[t2]
        li    a1, 4
        call  puthex
        li    a0, 44               ; ','
        call  putc
        li    t2, 0x1C0000
        lw    a0, 4[t2]
        li    a1, 4
        call  puthex
        la    a0, s_rtc
        call  puts
        li    t2, 0x1A0000
        lw    a0, 0x10[t2]         ; hours (BCD prints as decimal)
        andi  a0, a0, 0x3F
        li    a1, 2
        call  puthex
        li    a0, 58               ; ':'
        call  putc
        li    t2, 0x1A0000
        lw    a0, 0x0C[t2]         ; minutes
        li    a1, 2
        call  puthex
        li    a0, 58
        call  putc
        li    t2, 0x1A0000
        lw    a0, 0x08[t2]         ; seconds
        li    a1, 2
        call  puthex
        la    a0, s_ipms
        call  puts
        li    t2, 0x160000
        lw    a0, 0x28[t2]         ; debug monitor: instructions in the last ms
        li    a1, 5
        call  puthex
        li    a0, 13
        call  putc
        li    a0, 10
        call  putc
        lw    ra, 0[sp]
        addi  sp, sp, 4
        ret

; ---------------------------------------------------------------- helpers

; delay: a0 = shift (waits timer frequency >> a0 ticks), a1 = timer base
delay:
        lw    t1, 4[a1]            ; countdown frequency (Hz)
        srl   t1, t1, a0
        sw    t1, 0[a1]            ; start counting down
delay_wait:
        lw    t1, 0[a1]
        bne   t1, zero, delay_wait
        ret

; lcd_rect: a0 x1, a1 x2, a2 y1, a3 y2, a4 colour (RGB565)
lcd_rect:
        li    t0, 0x200000
lcd_rect_wait:
        lw    t1, 0[t0]
        bne   t1, zero, lcd_rect_wait
        sw    a0, 0x44[t0]
        sw    a1, 0x48[t0]
        sw    a2, 0x4C[t0]
        sw    a3, 0x50[t0]
        sw    a4, 0x54[t0]
        li    t1, 1
        sw    t1, 0x40[t0]         ; draw (bit 0)
        ret

; clear_lcd: dark blue background over the whole 240x320 screen
clear_lcd:
        addi  sp, sp, -4
        sw    ra, 0[sp]
        li    a0, 0
        li    a1, 239
        li    a2, 0
        li    a3, 319
        li    a4, 0x0010
        call  lcd_rect
        lw    ra, 0[sp]
        addi  sp, sp, 4
        ret

; putc: send a0 over the UART (waits for TX ready)
putc:
        li    t0, 0x120000
putc_wait:
        lw    t1, 0[t0]
        beq   t1, zero, putc_wait
        sw    a0, 4[t0]
        ret

; puts: send the zero-terminated string at a0
puts:
        addi  sp, sp, -8
        sw    ra, 4[sp]
        sw    s9, 0[sp]
        mv    s9, a0
puts_loop:
        lbu   a0, 0[s9]
        beq   a0, zero, puts_end
        call  putc
        addi  s9, s9, 1
        j     puts_loop
puts_end:
        lw    s9, 0[sp]
        lw    ra, 4[sp]
        addi  sp, sp, 8
        ret

; puthex: send the low a1 hex digits of a0
puthex:
        addi  sp, sp, -12
        sw    ra, 8[sp]
        sw    s9, 4[sp]
        sw    s10, 0[sp]
        mv    s9, a0
        mv    s10, a1
puthex_loop:
        addi  s10, s10, -1
        slli  t2, s10, 2
        srl   t3, s9, t2
        andi  t3, t3, 0xF
        li    t4, 10
        blt   t3, t4, puthex_digit
        addi  a0, t3, 55           ; 'A' - 10
        j     puthex_out
puthex_digit:
        addi  a0, t3, 48           ; '0'
puthex_out:
        call  putc
        bne   s10, zero, puthex_loop
        lw    s10, 0[sp]
        lw    s9, 4[sp]
        lw    ra, 8[sp]
        addi  sp, sp, 12
        ret

; ---------------------------------------------------------------- strings
banner: DEFB  "ACS lab board test: SW1-3 blue LEDs, SW4 haptic, SW5 beep, SW6 tone,", 13, 10
        DEFB  "J1 moves the LED dot, J1 button clears LCD, J2 button low note,", 13, 10
        DEFB  "touch draws, GPIO port A -> port B, typing is echoed.", 13, 10, 0
s_temp: DEFB  "T=", 0
s_light: DEFB " L=", 0
s_hall: DEFB  " H=", 0
s_joy:  DEFB  " J1=", 0
s_rtc:  DEFB  " RTC=", 0
s_ipms: DEFB  " instr/ms=", 0
