; pong.s - pong on the lab board LCD, you (bottom) against the board (top).
;
; Controls: joystick 1 left/right (arrow keys in the emulator), SW1 / SW4,
;   or touch the screen: the paddle slides towards your finger.
; Move joystick 2 (WASD) during a game and a second player takes the top
; paddle instead of the computer.
; First to 7 wins. Press any button to serve a new match.
; The LED matrix shows where the ball is, as an 8x8 mini-map.
;
; Positions are fixed point: 1/16 of a pixel, so the ball can move at speeds
; like 2.5 pixels a frame with integer maths. (x_fp >> 4) = pixel.
;
; Assemble: riscasm -lk pong.kmd pong.s   (or ./build.sh pong)

FRAME_MS  EQU 15
BALL      EQU 6               ; ball is 6x6
PAD_W     EQU 40
PAD_H     EQU 6
TOP_PAD_Y EQU 26              ; computer / player 2 paddle
BOT_PAD_Y EQU 306             ; your paddle
FIELD_TOP EQU 20              ; score bar is above this
PAD_SPEED EQU 4               ; pixels per frame
CPU_SPEED EQU 3
CPU_SIGHT EQU 170             ; the computer only chases the ball above this y
WIN_SCORE EQU 7
MAX_VY    EQU 112             ; 7 px per frame, in 1/16 px

C_BG      EQU 0x0000
C_BAR     EQU 0x18E3
C_BALL    EQU 0xFFFF
C_YOU     EQU 0x07FF
C_CPU     EQU 0xF81F
C_TEXT    EQU 0xFFFF

start:
        li    sp, 0xFFFC
        call  lcd_init
        li    a0, C_BG
        call  lcd_clear
        la    a0, title_text
        li    a1, 56
        li    a2, 110
        li    a3, C_YOU
        li    a4, 8
        call  draw_string
        la    a0, press_text
        li    a1, 37
        li    a2, 200
        li    a3, C_TEXT
        li    a4, 3
        call  draw_string
        call  wait_for_button

new_match:
        la    t0, score_you
        sw    zero, 0[t0]
        la    t0, score_cpu
        sw    zero, 0[t0]
        la    t0, two_player
        sw    zero, 0[t0]
        li    t1, 100              ; paddles centred
        la    t0, pad_you
        sw    t1, 0[t0]
        la    t0, pad_cpu
        sw    t1, 0[t0]
        li    a0, C_BG
        call  lcd_clear
        call  draw_scores
        call  draw_paddles

; ----------------------------------------------------------- one rally ----
new_rally:
        call  draw_paddles         ; a missed ball may have cut through one
        call  serve
rally_loop:
        li    a0, FRAME_MS
        call  frame_start
        call  move_you
        call  move_top
        call  move_ball            ; a0 = 0 playing, 1 you scored, 2 top scored
        bne   a0, zero, point
        call  show_minimap
        call  frame_wait
        j     rally_loop

; point(a0 = 1 you scored / 2 the top player scored)
point:
        la    t0, score_you
        li    t1, 1
        beq   a0, t1, point_add
        la    t0, score_cpu
point_add:
        lw    t1, 0[t0]
        addi  t1, t1, 1
        sw    t1, 0[t0]
        li    a0, 1                ; a buzz and a low note for a miss
        call  buzz
        li    a0, 20
        li    a1, 250
        call  beep
        li    a0, 200
        call  delay_ms
        li    a0, 0
        call  buzz
        call  erase_ball
        call  draw_scores
        la    t0, score_you
        lw    t1, 0[t0]
        li    t2, WIN_SCORE
        beq   t1, t2, match_over
        la    t0, score_cpu
        lw    t1, 0[t0]
        beq   t1, t2, match_over
        li    a0, 600
        call  delay_ms
        j     new_rally

match_over:
        li    a0, 30
        li    a1, 130
        li    a2, 180
        li    a3, 60
        li    a4, C_BAR
        call  lcd_rect
        ; "YOU WIN" if you reached 7, else "CPU WINS" / "P2 WINS"
        la    a0, you_win_text
        la    t0, score_you
        lw    t1, 0[t0]
        li    t2, WIN_SCORE
        beq   t1, t2, match_text
        la    a0, cpu_win_text
        la    t0, two_player
        lw    t0, 0[t0]
        beq   t0, zero, match_text
        la    a0, p2_win_text
match_text:
        li    a1, 50
        li    a2, 140
        li    a3, C_TEXT
        li    a4, 4
        call  draw_string
        li    a0, 800
        call  delay_ms
        call  wait_for_button
        j     new_match

; ============================================================= the game ====

; serve(): ball in the middle, moving towards a random paddle at a random angle
;   ball = centre;  vy = random sign * 40;  vx = random -24..24
serve:
        addi  sp, sp, -4
        sw    ra, 0[sp]
        li    t0, 117              ; (240 - 6) / 2
        li    t1, 4
        sll   t0, t0, t1
        la    t2, ball_x
        sw    t0, 0[t2]
        li    t0, 167              ; middle of the field
        sll   t0, t0, t1
        la    t2, ball_y
        sw    t0, 0[t2]
        call  rand
        andi  t0, a0, 1
        li    t1, 40
        beq   t0, zero, serve_down
        li    t1, -40
serve_down:
        la    t0, ball_vy
        sw    t1, 0[t0]
        li    a0, 49
        call  rand_below
        addi  a0, a0, -24
        la    t0, ball_vx
        sw    a0, 0[t0]
        li    a0, 500
        call  delay_ms
        lw    ra, 0[sp]
        addi  sp, sp, 4
        ret

; move_you(): your paddle. Touch wins, then joystick 1, then SW1 / SW4.
;   if (touching)  step = clamp(touch_x - (pad + 20), -6, 6)
;   else           step = PAD_SPEED * joystick direction (or SW1 left, SW4 right)
;   move_paddle(&pad_you, step, BOT_PAD_Y, C_YOU)
move_you:
        addi  sp, sp, -4
        sw    ra, 0[sp]
        call  read_touch
        beq   a0, zero, move_you_stick
        la    t0, pad_you
        lw    t0, 0[t0]
        addi  t0, t0, 20           ; paddle centre
        sub   a1, a1, t0           ; how far the finger is from it
        li    t0, 6
        ble   a1, t0, move_you_t1
        mv    a1, t0
move_you_t1:
        li    t0, -6
        bge   a1, t0, move_you_go
        mv    a1, t0
        j     move_you_go
move_you_stick:
        li    a0, 0
        call  joy_dir
        mv    t3, a0               ; -1, 0, 1
        call  read_buttons
        andi  t0, a0, 1
        beq   t0, zero, move_you_sw4
        li    t3, -1
move_you_sw4:
        andi  t0, a0, 8
        beq   t0, zero, move_you_speed
        li    t3, 1
move_you_speed:
        li    a1, 0                ; a1 = t3 * PAD_SPEED
        beq   t3, zero, move_you_go
        li    a1, PAD_SPEED
        bgt   t3, zero, move_you_go
        li    a1, -PAD_SPEED
move_you_go:
        la    a0, pad_you
        li    a2, BOT_PAD_Y
        li    a3, C_YOU
        call  move_paddle
        lw    ra, 0[sp]
        addi  sp, sp, 4
        ret

; move_top(): player 2 on joystick 2 if they have moved it this match,
; otherwise the computer, which chases the ball at CPU_SPEED.
;   (jx, jy) = joy_dir(1)
;   if (jx != 0) two_player = 1
;   if (two_player) step = jx * PAD_SPEED
;   else {                         ; the computer: beatable, it only "sees"
;       target = ball centre if the ball is coming up and above CPU_SIGHT,
;                else the middle of the screen
;       step = clamp(target - paddle centre, -CPU_SPEED, CPU_SPEED)
;   }
;   move_paddle(&pad_cpu, step, TOP_PAD_Y, C_CPU)
move_top:
        addi  sp, sp, -4
        sw    ra, 0[sp]
        li    a0, 1
        call  joy_dir
        la    t0, two_player
        beq   a0, zero, move_top_mode
        li    t1, 1
        sw    t1, 0[t0]
move_top_mode:
        lw    t1, 0[t0]
        beq   t1, zero, move_top_cpu
        li    a1, 0
        beq   a0, zero, move_top_go
        li    a1, PAD_SPEED
        bgt   a0, zero, move_top_go
        li    a1, -PAD_SPEED
        j     move_top_go
move_top_cpu:
        li    t0, 120              ; target: the middle...
        la    t1, ball_vy
        lw    t1, 0[t1]
        bge   t1, zero, move_top_aim
        la    t1, ball_y
        lw    t1, 0[t1]
        li    t2, 4
        sra   t1, t1, t2
        li    t2, CPU_SIGHT
        bge   t1, t2, move_top_aim
        la    t0, ball_x           ; ...or the ball, once it is close
        lw    t0, 0[t0]
        li    t1, 4
        sra   t0, t0, t1
        addi  t0, t0, 3            ; ball centre
move_top_aim:
        la    t1, pad_cpu
        lw    t1, 0[t1]
        addi  t1, t1, 20           ; paddle centre
        sub   a1, t0, t1
        li    t0, CPU_SPEED
        ble   a1, t0, move_top_c1
        mv    a1, t0
move_top_c1:
        li    t0, -CPU_SPEED
        bge   a1, t0, move_top_go
        mv    a1, t0
move_top_go:
        la    a0, pad_cpu
        li    a2, TOP_PAD_Y
        li    a3, C_CPU
        call  move_paddle
        lw    ra, 0[sp]
        addi  sp, sp, 4
        ret

; move_paddle(a0 = address of paddle x, a1 = step, a2 = y, a3 = colour)
; Moves the paddle within 0..200 and redraws just the strip that changed:
; the strip it left is painted background, the strip it entered its colour.
;   old = *pad;  new = clamp(old + step, 0, 240 - PAD_W)
;   if (new == old) return
;   *pad = new
;   if (new > old) { lcd_rect(old, y, new-old, PAD_H, C_BG); lcd_rect(old+PAD_W, y, new-old, PAD_H, colour) }
;   else           { lcd_rect(new+PAD_W, y, old-new, PAD_H, C_BG); lcd_rect(new, y, old-new, PAD_H, colour) }
move_paddle:
        addi  sp, sp, -16
        sw    ra, 12[sp]
        sw    s0, 8[sp]
        sw    s1, 4[sp]
        sw    s2, 0[sp]
        lw    s0, 0[a0]            ; s0 = old x
        add   s1, s0, a1           ; s1 = new x
        bge   s1, zero, move_paddle_lo
        li    s1, 0
move_paddle_lo:
        li    t0, 200              ; 240 - PAD_W
        ble   s1, t0, move_paddle_hi
        mv    s1, t0
move_paddle_hi:
        beq   s1, s0, move_paddle_done
        sw    s1, 0[a0]
        mv    s2, a3               ; s2 = colour
        mv    a1, a2               ; a1 = y for lcd_rect
        li    a3, PAD_H
        blt   s1, s0, move_paddle_left
        mv    a0, s0               ; moved right
        sub   a2, s1, s0
        li    a4, C_BG
        call  lcd_rect
        addi  a0, s0, PAD_W
        mv    a4, s2
        call  lcd_rect
        j     move_paddle_done
move_paddle_left:
        addi  a0, s1, PAD_W
        sub   a2, s0, s1
        li    a4, C_BG
        call  lcd_rect
        mv    a0, s1
        mv    a4, s2
        call  lcd_rect
move_paddle_done:
        lw    s2, 0[sp]
        lw    s1, 4[sp]
        lw    s0, 8[sp]
        lw    ra, 12[sp]
        addi  sp, sp, 16
        ret

; move_ball() -> a0 = 0 still in play, 1 you scored, 2 the top player scored
;   erase the ball;  x += vx;  y += vy
;   bounce off the side walls (vx = -vx)
;   if moving down and the ball's bottom crossed the top of your paddle
;      while overlapping it: hit(your paddle)
;   if moving up and the ball's top crossed the bottom of the top paddle
;      while overlapping it: hit(top paddle)
;   if the ball left the screen: return who scored
;   draw the ball
move_ball:
        addi  sp, sp, -20
        sw    ra, 16[sp]
        sw    s0, 12[sp]
        sw    s1, 8[sp]
        sw    s2, 4[sp]
        sw    s3, 0[sp]
        call  erase_ball
        li    s3, 4                ; s3 = 4, for >> 4 and << 4
        la    t0, ball_x
        lw    s0, 0[t0]
        la    t1, ball_vx
        lw    t1, 0[t1]
        add   s0, s0, t1           ; s0 = new x (fixed point)
        la    t0, ball_y
        lw    s1, 0[t0]            ; s1 = old y (fixed point)
        la    t1, ball_vy
        lw    t1, 0[t1]
        add   s2, s1, t1           ; s2 = new y (fixed point)

        ; side walls: 0 .. 234 pixels
        bge   s0, zero, move_ball_right
        sub   s0, zero, s0         ; reflect back in
        j     move_ball_flipx
move_ball_right:
        li    t0, 234
        sll   t0, t0, s3
        ble   s0, t0, move_ball_paddles
        sub   s0, t0, s0
        add   s0, s0, t0           ; x = 2*limit - x
move_ball_flipx:
        la    t0, ball_vx
        lw    t1, 0[t0]
        sub   t1, zero, t1
        sw    t1, 0[t0]
        li    a0, 70               ; tick
        li    a1, 10
        call  beep

move_ball_paddles:
        la    t0, ball_vy
        lw    t0, 0[t0]
        blt   t0, zero, move_ball_up
        ; going down: did the bottom edge cross y = BOT_PAD_Y?
        sra   t1, s1, s3
        addi  t1, t1, BALL         ; old bottom
        li    t2, BOT_PAD_Y
        bgt   t1, t2, move_ball_out   ; already past the paddle
        sra   t1, s2, s3
        addi  t1, t1, BALL         ; new bottom
        blt   t1, t2, move_ball_store
        la    a0, pad_you
        mv    a1, s0
        call  paddle_hit           ; a0 = vx to use, or 99999 for a miss
        li    t0, 99999
        beq   a0, t0, move_ball_store
        la    t0, ball_vx
        sw    a0, 0[t0]
        li    t0, BOT_PAD_Y - BALL ; sit on the paddle
        sll   s2, t0, s3
        la    t0, ball_vy          ; reverse and speed up
        lw    t1, 0[t0]
        addi  t1, t1, 4
        li    t2, MAX_VY
        ble   t1, t2, move_ball_vy_down
        mv    t1, t2
move_ball_vy_down:
        sub   t1, zero, t1
        sw    t1, 0[t0]
        j     move_ball_store
move_ball_up:
        ; going up: did the top edge cross y = TOP_PAD_Y + PAD_H?
        sra   t1, s1, s3           ; old top
        li    t2, TOP_PAD_Y + PAD_H
        blt   t1, t2, move_ball_out
        sra   t1, s2, s3           ; new top
        bge   t1, t2, move_ball_store
        la    a0, pad_cpu
        mv    a1, s0
        call  paddle_hit
        li    t0, 99999
        beq   a0, t0, move_ball_store
        la    t0, ball_vx
        sw    a0, 0[t0]
        li    t0, TOP_PAD_Y + PAD_H
        sll   s2, t0, s3
        la    t0, ball_vy
        lw    t1, 0[t0]
        addi  t1, t1, -4
        li    t2, -MAX_VY
        bge   t1, t2, move_ball_vy_up
        mv    t1, t2
move_ball_vy_up:
        sub   t1, zero, t1
        sw    t1, 0[t0]
        j     move_ball_store

move_ball_out:
        ; past a paddle: point when it leaves the field
        sra   t1, s2, s3
        li    a0, 1                ; off the top: you scored
        blt   t1, zero, move_ball_done
        li    t2, 320
        li    a0, 2                ; off the bottom: top player scored
        bge   t1, t2, move_ball_done
move_ball_store:
        la    t0, ball_x
        sw    s0, 0[t0]
        la    t0, ball_y
        sw    s2, 0[t0]
        sra   a0, s0, s3
        sra   a1, s2, s3
        li    a2, BALL
        li    a3, BALL
        li    a4, C_BALL
        li    t0, FIELD_TOP        ; don't draw over the score bar
        blt   a1, t0, move_ball_hidden
        li    t0, 320 - BALL       ; or off the bottom of the screen
        bgt   a1, t0, move_ball_hidden
        call  lcd_rect
move_ball_hidden:
        li    a0, 0
move_ball_done:
        lw    s3, 0[sp]
        lw    s2, 4[sp]
        lw    s1, 8[sp]
        lw    s0, 12[sp]
        lw    ra, 16[sp]
        addi  sp, sp, 20
        ret

; paddle_hit(a0 = address of paddle x, a1 = ball x (fixed point))
;   -> a0 = new vx, or 99999 if the ball misses the paddle
; Where the ball hits sets the angle: the further from the centre, the more
; sideways it goes (like the original game).
;   bx = a1 >> 4
;   if (bx + BALL <= pad || bx >= pad + PAD_W) return 99999
;   beep;  return ((bx + 3) - (pad + 20)) * 2        ; -46..46
paddle_hit:
        lw    t0, 0[a0]            ; paddle left
        li    t1, 4
        sra   t1, a1, t1           ; ball left
        addi  t2, t1, BALL
        bge   t0, t2, paddle_hit_miss
        addi  t2, t0, PAD_W
        bge   t1, t2, paddle_hit_miss
        addi  t1, t1, 3
        addi  t0, t0, 20
        sub   t1, t1, t0
        add   a0, t1, t1
        li    t0, BUZZER           ; a short high beep (inline: we are a leaf)
        li    t1, 58               ; A6
        sw    t1, 0[t0]
        li    t1, 25
        sw    t1, 4[t0]
        li    t1, 1
        sw    t1, 8[t0]
        ret
paddle_hit_miss:
        li    a0, 99999
        ret

; erase_ball(): paint the ball's current square background
erase_ball:
        addi  sp, sp, -4
        sw    ra, 0[sp]
        la    t0, ball_x
        lw    a0, 0[t0]
        la    t0, ball_y
        lw    a1, 0[t0]
        li    t0, 4
        sra   a0, a0, t0
        sra   a1, a1, t0
        li    a2, BALL
        li    a3, BALL
        li    a4, C_BG
        li    t0, FIELD_TOP
        blt   a1, t0, erase_ball_done
        li    t0, 320 - BALL
        bgt   a1, t0, erase_ball_done
        call  lcd_rect
erase_ball_done:
        lw    ra, 0[sp]
        addi  sp, sp, 4
        ret

; ============================================================= drawing =====

; draw_paddles(): both paddles in full
draw_paddles:
        addi  sp, sp, -4
        sw    ra, 0[sp]
        la    t0, pad_you
        lw    a0, 0[t0]
        li    a1, BOT_PAD_Y
        li    a2, PAD_W
        li    a3, PAD_H
        li    a4, C_YOU
        call  lcd_rect
        la    t0, pad_cpu
        lw    a0, 0[t0]
        li    a1, TOP_PAD_Y
        li    a4, C_CPU
        call  lcd_rect
        lw    ra, 0[sp]
        addi  sp, sp, 4
        ret

; draw_scores(): the bar at the top: "CPU n" (or "P2 n") left, "YOU n" right
draw_scores:
        addi  sp, sp, -4
        sw    ra, 0[sp]
        li    a0, 0
        li    a1, 0
        li    a2, 240
        li    a3, FIELD_TOP - 2
        li    a4, C_BAR
        call  lcd_rect
        la    a0, cpu_text
        la    t0, two_player
        lw    t0, 0[t0]
        beq   t0, zero, draw_scores_top
        la    a0, p2_text
draw_scores_top:
        li    a1, 6
        li    a2, 4
        li    a3, C_CPU
        li    a4, 2
        call  draw_string          ; -> a0 = x after the label
        mv    a1, a0
        la    t0, score_cpu
        lw    a0, 0[t0]
        li    a2, 4
        li    a3, C_CPU
        li    a4, 2
        call  draw_number
        la    a0, you_text
        li    a1, 180
        li    a2, 4
        li    a3, C_YOU
        li    a4, 2
        call  draw_string
        mv    a1, a0
        la    t0, score_you
        lw    a0, 0[t0]
        li    a2, 4
        li    a3, C_YOU
        li    a4, 2
        call  draw_number
        lw    ra, 0[sp]
        addi  sp, sp, 4
        ret

; show_minimap(): the ball's position on the 8x8 LED matrix.
; col = x * 8 / 240 and row = y * 8 / 320 without dividing:
;   col = (x * 17) >> 9      ; 17/512 ~ 8/240
;   row = (y * 13) >> 9      ; 13/512 ~ 8/320
;   if (row*8 + col != last) { clear the old dot, light the new one, show }
show_minimap:
        addi  sp, sp, -8
        sw    ra, 4[sp]
        sw    s0, 0[sp]
        la    t0, ball_x
        lw    t0, 0[t0]
        li    t1, 4
        sra   t0, t0, t1           ; x pixels
        sll   t2, t0, t1           ; x * 16
        add   t0, t2, t0           ; x * 17
        li    t1, 9
        srl   t0, t0, t1           ; col
        la    t1, ball_y
        lw    t1, 0[t1]
        li    t2, 4
        sra   t1, t1, t2           ; y pixels
        bge   t1, zero, show_minimap_y
        li    t1, 0
show_minimap_y:
        li    t2, 3
        sll   t3, t1, t2           ; y * 8
        add   t3, t3, t1           ; y * 9
        add   t3, t3, t1
        add   t3, t3, t1
        add   t3, t3, t1           ; y * 13
        li    t2, 9
        srl   t3, t3, t2           ; row
        li    t2, 7
        ble   t3, t2, show_minimap_row
        mv    t3, t2
show_minimap_row:
        li    t2, 3
        sll   t3, t3, t2
        add   s0, t3, t0           ; s0 = row * 8 + col
        la    t0, last_dot
        lw    a0, 0[t0]
        beq   a0, s0, show_minimap_done
        sw    s0, 0[t0]
        li    a1, M_OFF
        call  matrix_set
        mv    a0, s0
        li    a1, M_WHITE
        call  matrix_set
        call  matrix_show
show_minimap_done:
        lw    s0, 0[sp]
        lw    ra, 4[sp]
        addi  sp, sp, 8
        ret

; wait_for_button(): wait for a press and release; mixes the wait into the
; random numbers so every match is different
wait_for_button:
        addi  sp, sp, -8
        sw    ra, 4[sp]
        sw    s0, 0[sp]
        li    s0, 0
wait_for_button_down:
        addi  s0, s0, 1
        call  read_buttons
        beq   a0, zero, wait_for_button_down
        mv    a0, s0
        call  rand_mix
wait_for_button_up:
        call  read_buttons
        bne   a0, zero, wait_for_button_up
        lw    s0, 0[sp]
        lw    ra, 4[sp]
        addi  sp, sp, 8
        ret

; ================================================================ data =====
        ALIGN
ball_x:         DEFW  0            ; fixed point, 1/16 pixel
ball_y:         DEFW  0
ball_vx:        DEFW  0
ball_vy:        DEFW  0
pad_you:        DEFW  100          ; left edge in pixels
pad_cpu:        DEFW  100
score_you:      DEFW  0
score_cpu:      DEFW  0
two_player:     DEFW  0
last_dot:       DEFW  0
title_text:     DEFB  "PONG", 0
press_text:     DEFB  "PRESS A BUTTON", 0
you_text:       DEFB  "YOU ", 0
cpu_text:       DEFB  "CPU ", 0
p2_text:        DEFB  "P2 ", 0
you_win_text:   DEFB  "YOU WIN", 0
cpu_win_text:   DEFB  "CPU WINS", 0
p2_win_text:    DEFB  "P2 WINS", 0

        INCLUDE lib.s
