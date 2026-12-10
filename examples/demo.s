; Demo for the lab board emulator (not coursework): exercises the LCD,
; LED matrix, UART, switches and blue LED.
; Build: riscasm -lk demo.kmd demo.s     Run: labboard --run demo.kmd

start:
        lui   s0, 0x200000          ; s0 = LCD base 0x200000
        sw    zero, 0x2C[s0]     ; software reset
        jal   ra, wait_lcd
        sw    zero, 0x18[s0]     ; exit sleep
        jal   ra, wait_lcd
        sw    zero, 0x1C[s0]     ; RGB565
        jal   ra, wait_lcd
        sw    zero, 0x20[s0]     ; display on
        jal   ra, wait_lcd

        ; background: dark blue rectangle over the whole screen
        sw    zero, 0x44[s0]     ; X1
        addi  t0, zero, 239
        sw    t0, 0x48[s0]       ; X2 (portrait: 240 wide)
        sw    zero, 0x4C[s0]     ; Y1
        addi  t0, zero, 319
        sw    t0, 0x50[s0]       ; Y2 (320 tall)
        addi  t0, zero, 0x0010
        sw    t0, 0x54[s0]       ; colour
        addi  t0, zero, 1
        sw    t0, 0x40[s0]       ; draw (bit 0 = start)
        jal   ra, wait_lcd

        ; three coloured bars
        addi  s1, zero, 20       ; x
        lui   s2, 0x10000          ; colour 0xF800 (red)
        addi  s2, s2, -0x800
        jal   ra, bar
        addi  s1, zero, 90
        addi  s2, zero, 0x7E0    ; green
        jal   ra, bar
        addi  s1, zero, 160
        addi  s2, zero, 0x1F     ; blue
        jal   ra, bar

        ; LED matrix: a rainbow, index * 4
        lui   s3, 0x130000          ; LED matrix base
        addi  t1, zero, 0        ; i
        addi  t2, zero, 64
led_loop:
        slli  t3, t1, 2
        add   t4, s3, t3
        slli  t5, t1, 2          ; colour = i*4
        sw    t5, 0x100[t4]
        addi  t1, t1, 1
        blt   t1, t2, led_loop
        addi  t0, zero, 1
        sw    t0, 0[s3]          ; flush

        ; UART hello
        lui   s4, 0x120000
        addi  t1, zero, 0
hello_loop:
        lui   t6, 0
        addi  t6, t6, msg
        add   t6, t6, t1
        lbu   t0, 0[t6]
        beq   t0, zero, main_loop
tx_wait:
        lw    t5, 0[s4]          ; TX status: 1 = ready
        beq   t5, zero, tx_wait
        sw    t0, 4[s4]          ; TX data
        addi  t1, t1, 1
        jal   zero, hello_loop

        ; forever: blue LED follows SW1 (bit 4); SW5 (bit 0) plays a note
main_loop:
        lui   s5, 0x190000
        lw    t0, 0[s5]
        srli  t1, t0, 4
        andi  t1, t1, 1
        sw    t1, 4[s5]
        andi  t2, t0, 1
        beq   t2, zero, main_loop
        lui   s6, 0x1D0000
        lw    t3, 8[s6]
        bne   t3, zero, main_loop
        addi  t3, zero, 34       ; A4
        sw    t3, 0[s6]
        addi  t3, zero, 200      ; ms
        sw    t3, 4[s6]
        addi  t3, zero, 1
        sw    t3, 8[s6]
        jal   zero, main_loop

; draw a 60x200 bar at x=s1 in colour s2
bar:
        sw    s1, 0x44[s0]
        addi  t0, s1, 59
        sw    t0, 0x48[s0]
        addi  t0, zero, 60
        sw    t0, 0x4C[s0]
        addi  t0, zero, 259
        sw    t0, 0x50[s0]
        sw    s2, 0x54[s0]
        addi  t0, zero, 1
        sw    t0, 0x40[s0]
wait_lcd:
        lw    t0, 0[s0]
        bne   t0, zero, wait_lcd
        jalr  zero, 0[ra]

msg:    DEFB  "Hello from the emulated lab board!", 10, 0
