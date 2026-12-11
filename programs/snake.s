; snake.s - snake on the lab board LCD.
;
; Controls: joystick 1 (or arrow keys in the emulator), or the buttons
;   SW1 left, SW2 up, SW3 down, SW4 right.
; Eat the red food to grow; don't hit the walls or yourself. The game gets
; faster as you grow. Press any button to start / play again.
; The LED matrix fills up with one dot per food eaten.
;
; The playing field is a 20 x 24 grid of 12-pixel cells under a score bar.
; The snake is kept two ways:
;   body[]  a circular buffer of cell positions, tail to head, so the tail
;           can be removed in one step (pos = y << 8 | x)
;   grid[]  one word per cell, 1 where the snake is, so "did I hit myself?"
;           is a single load (index = y * 32 + x)
;
; Assemble: riscasm -lk snake.kmd snake.s   (or ./build.sh snake)

COLS       EQU 20
ROWS       EQU 24
CELL       EQU 12
FIELD_Y    EQU 32             ; y of the grid's top row
FRAME_MS   EQU 10
START_WAIT EQU 14             ; frames per step at the start (140 ms)
MIN_WAIT   EQU 5
BODY_MASK  EQU 511            ; body[] holds 512 positions

C_BG       EQU 0x0000
C_BAR      EQU 0x18E3
C_SNAKE    EQU 0x07E0
C_HEAD     EQU 0xAFE5
C_FOOD     EQU 0xF800
C_TEXT     EQU 0xFFFF
C_GOLD     EQU 0xFEA0

start:
        li    sp, 0xFFFC
        call  lcd_init

; --------------------------------------------------------------- title -----
title:
        li    a0, C_BG
        call  lcd_clear
        la    a0, title_text
        li    a1, 44
        li    a2, 100
        li    a3, C_SNAKE
        li    a4, 8
        call  draw_string
        la    a0, press_text
        li    a1, 37
        li    a2, 200
        li    a3, C_TEXT
        li    a4, 3
        call  draw_string
        call  wait_for_button      ; also seeds the random numbers

; ---------------------------------------------------------------- game -----
new_game:
        call  setup_game
game_loop:
        li    a0, FRAME_MS
        call  frame_start
        call  read_direction       ; turn request -> next_dir
        la    t0, step_timer
        lw    t1, 0[t0]
        addi  t1, t1, -1
        sw    t1, 0[t0]
        bgt   t1, zero, game_wait
        la    t2, step_wait        ; time for the snake to move
        lw    t2, 0[t2]
        sw    t2, 0[t0]
        call  step_snake           ; a0 = 0 still alive, 1 dead
        bne   a0, zero, game_over
game_wait:
        call  frame_wait
        j     game_loop

game_over:
        li    a0, 1
        call  buzz
        li    a0, 13               ; C3
        li    a1, 400
        call  beep
        li    a0, 300
        call  delay_ms
        li    a0, 0
        call  buzz
        ; best = max(best, score)
        la    t0, score
        lw    t1, 0[t0]
        la    t0, best
        lw    t2, 0[t0]
        bge   t2, t1, game_over_text
        sw    t1, 0[t0]
        call  draw_score
game_over_text:
        li    a0, 24
        li    a1, 130
        li    a2, 192
        li    a3, 60
        li    a4, C_BAR
        call  lcd_rect
        la    a0, over_text
        li    a1, 50
        li    a2, 140
        li    a3, C_FOOD
        li    a4, 4
        call  draw_string
        la    a0, again_text
        li    a1, 65
        li    a2, 170
        li    a3, C_TEXT
        li    a4, 2
        call  draw_string
        li    a0, 500              ; ignore buttons still held from playing
        call  delay_ms
        call  wait_for_button
        j     new_game

; ============================================================ the game =====

; setup_game(): empty grid, a 3-cell snake in the middle heading right,
; score 0, food placed, screen drawn.
;   grid[] = 0;  head = 2;  tail = 0
;   body[0..2] = (8,12) (9,12) (10,12);  mark them in grid
;   dir = next_dir = RIGHT;  score = 0;  step_wait = START_WAIT
setup_game:
        addi  sp, sp, -8
        sw    ra, 4[sp]
        sw    s0, 0[sp]
        la    t0, grid             ; clear 32*24 words
        li    t1, 768
setup_clear:
        sw    zero, 0[t0]
        addi  t0, t0, 4
        addi  t1, t1, -1
        bne   t1, zero, setup_clear
        li    a0, C_BG
        call  lcd_clear
        li    a0, M_OFF
        call  matrix_fill
        call  matrix_show
        la    t0, score
        sw    zero, 0[t0]
        la    t0, step_wait
        li    t1, START_WAIT
        sw    t1, 0[t0]
        la    t0, step_timer
        sw    t1, 0[t0]
        li    t1, 1                ; heading right
        la    t0, dir
        sw    t1, 0[t0]
        la    t0, next_dir
        sw    t1, 0[t0]
        la    t0, tail
        sw    zero, 0[t0]
        la    t0, head
        li    t1, -1
        sw    t1, 0[t0]            ; add_head moves it to 0, 1, 2
        li    s0, 8                ; x of the first cell
setup_snake:
        mv    a0, s0
        li    a1, 12
        call  add_head
        addi  s0, s0, 1
        li    t0, 11
        blt   s0, t0, setup_snake
        call  draw_bar
        call  draw_score
        call  place_food
        lw    s0, 0[sp]
        lw    ra, 4[sp]
        addi  sp, sp, 8
        ret

; read_direction(): turn when a direction button / joystick is pushed, but
; never straight back into the snake's own neck.
;   want = -1
;   SW1 -> LEFT, SW2 -> UP, SW3 -> DOWN, SW4 -> RIGHT; else the joystick
;   if (want != -1 && want != (dir + 2) % 4) next_dir = want
read_direction:
        addi  sp, sp, -4
        sw    ra, 0[sp]
        call  read_buttons
        li    t0, 3                ; LEFT
        andi  t1, a0, 1
        bne   t1, zero, read_direction_got
        li    t0, 0                ; UP
        andi  t1, a0, 2
        bne   t1, zero, read_direction_got
        li    t0, 2                ; DOWN
        andi  t1, a0, 4
        bne   t1, zero, read_direction_got
        li    t0, 1                ; RIGHT
        andi  t1, a0, 8
        bne   t1, zero, read_direction_got
        li    a0, 0                ; joystick 1
        call  joy_dir
        li    t0, 3
        blt   a0, zero, read_direction_got
        li    t0, 1
        bgt   a0, zero, read_direction_got
        li    t0, 0
        blt   a1, zero, read_direction_got
        li    t0, 2
        bgt   a1, zero, read_direction_got
        j     read_direction_done  ; nothing pushed
read_direction_got:
        la    t1, dir
        lw    t1, 0[t1]
        addi  t1, t1, 2
        andi  t1, t1, 3            ; the reverse of the way we are going
        beq   t0, t1, read_direction_done
        la    t1, next_dir
        sw    t0, 0[t1]
read_direction_done:
        lw    ra, 0[sp]
        addi  sp, sp, 4
        ret

; step_snake() -> a0 = 1 if the snake died, else 0
;   dir = next_dir
;   (hx, hy) = body[head];  nx = hx + dx[dir];  ny = hy + dy[dir]
;   if (nx, ny) is off the field: return 1
;   grow = (nx, ny) == food
;   if (!grow) remove_tail()            ; first, so chasing your tail is fine
;   if (grid[ny*32 + nx]) return 1
;   draw the old head as body;  add_head(nx, ny)
;   if (grow) { score++; faster; draw_score; place_food; beep }
;   return 0
step_snake:
        addi  sp, sp, -16
        sw    ra, 12[sp]
        sw    s0, 8[sp]
        sw    s1, 4[sp]
        sw    s2, 0[sp]
        la    t0, next_dir
        lw    t1, 0[t0]
        la    t0, dir
        sw    t1, 0[t0]
        add   t1, t1, t1
        add   t1, t1, t1           ; dir * 4
        la    t0, head
        lw    t2, 0[t0]
        add   t2, t2, t2
        add   t2, t2, t2
        la    t0, body
        add   t0, t0, t2
        lw    t2, 0[t0]            ; t2 = head position
        andi  s0, t2, 0xFF         ; s0 = x
        li    t3, 8
        srl   s1, t2, t3           ; s1 = y
        la    t0, dx
        add   t0, t0, t1
        lw    t0, 0[t0]
        add   s0, s0, t0           ; s0 = new x
        la    t0, dy
        add   t0, t0, t1
        lw    t0, 0[t0]
        add   s1, s1, t0           ; s1 = new y
        blt   s0, zero, step_dead
        li    t0, COLS
        bge   s0, t0, step_dead
        blt   s1, zero, step_dead
        li    t0, ROWS
        bge   s1, t0, step_dead
        li    t3, 8
        sll   t0, s1, t3
        or    t0, t0, s0           ; t0 = new position
        la    t1, food
        lw    t1, 0[t1]
        sub   s2, t0, t1           ; s2 = 0 when eating
        beq   s2, zero, step_eat
        call  remove_tail
step_eat:
        mv    a0, s0
        mv    a1, s1
        call  grid_addr
        lw    t0, 0[a0]
        bne   t0, zero, step_dead  ; ran into the snake
        call  draw_neck            ; old head -> body colour
        mv    a0, s0
        mv    a1, s1
        call  add_head
        bne   s2, zero, step_alive
        ; ate the food
        la    t0, score
        lw    t1, 0[t0]
        addi  t1, t1, 1
        sw    t1, 0[t0]
        la    t0, step_wait        ; every 4 points, one frame faster
        andi  t1, t1, 3
        bne   t1, zero, step_no_speedup
        lw    t1, 0[t0]
        li    t2, MIN_WAIT
        ble   t1, t2, step_no_speedup
        addi  t1, t1, -1
        sw    t1, 0[t0]
step_no_speedup:
        li    a0, 46               ; A5
        li    a1, 40
        call  beep
        call  draw_score
        call  show_score_matrix
        call  place_food
step_alive:
        li    a0, 0
        j     step_done
step_dead:
        li    a0, 1
step_done:
        lw    s2, 0[sp]
        lw    s1, 4[sp]
        lw    s0, 8[sp]
        lw    ra, 12[sp]
        addi  sp, sp, 16
        ret

; add_head(a0 = x, a1 = y): grow the snake's front by one cell and draw it
;   head = (head + 1) & BODY_MASK;  body[head] = y << 8 | x
;   grid[y*32 + x] = 1;  draw_cell(x, y, C_HEAD)
add_head:
        addi  sp, sp, -12
        sw    ra, 8[sp]
        sw    s0, 4[sp]
        sw    s1, 0[sp]
        mv    s0, a0
        mv    s1, a1
        la    t0, head
        lw    t1, 0[t0]
        addi  t1, t1, 1
        andi  t1, t1, BODY_MASK
        sw    t1, 0[t0]
        add   t1, t1, t1
        add   t1, t1, t1
        la    t0, body
        add   t0, t0, t1
        li    t2, 8
        sll   t1, s1, t2
        or    t1, t1, s0
        sw    t1, 0[t0]
        call  grid_addr            ; a0, a1 still x, y
        li    t0, 1
        sw    t0, 0[a0]
        mv    a0, s0
        mv    a1, s1
        li    a2, C_HEAD
        call  draw_cell
        lw    s1, 0[sp]
        lw    s0, 4[sp]
        lw    ra, 8[sp]
        addi  sp, sp, 12
        ret

; remove_tail(): drop the last cell of the snake and erase it
;   (x, y) = body[tail];  tail = (tail + 1) & BODY_MASK
;   grid[y*32 + x] = 0;  draw_cell(x, y, C_BG)
remove_tail:
        addi  sp, sp, -12
        sw    ra, 8[sp]
        sw    s0, 4[sp]
        sw    s1, 0[sp]
        la    t0, tail
        lw    t1, 0[t0]
        addi  t2, t1, 1
        andi  t2, t2, BODY_MASK
        sw    t2, 0[t0]
        add   t1, t1, t1
        add   t1, t1, t1
        la    t0, body
        add   t0, t0, t1
        lw    t1, 0[t0]
        andi  s0, t1, 0xFF
        li    t2, 8
        srl   s1, t1, t2
        mv    a0, s0
        mv    a1, s1
        call  grid_addr
        sw    zero, 0[a0]
        mv    a0, s0
        mv    a1, s1
        li    a2, C_BG
        call  draw_cell
        lw    s1, 0[sp]
        lw    s0, 4[sp]
        lw    ra, 8[sp]
        addi  sp, sp, 12
        ret

; draw_neck(): repaint the current head cell in the body colour
draw_neck:
        addi  sp, sp, -4
        sw    ra, 0[sp]
        la    t0, head
        lw    t1, 0[t0]
        add   t1, t1, t1
        add   t1, t1, t1
        la    t0, body
        add   t0, t0, t1
        lw    t1, 0[t0]
        andi  a0, t1, 0xFF
        li    t2, 8
        srl   a1, t1, t2
        li    a2, C_SNAKE
        call  draw_cell
        lw    ra, 0[sp]
        addi  sp, sp, 4
        ret

; grid_addr(a0 = x, a1 = y) -> a0 = address of grid[y*32 + x]
; (Leaves a1 alone.)
grid_addr:
        li    t0, 5
        sll   t0, a1, t0           ; y * 32
        add   t0, t0, a0
        add   t0, t0, t0
        add   t0, t0, t0           ; * 4 bytes
        la    a0, grid
        add   a0, a0, t0
        ret

; place_food(): put the food on a random empty cell and draw it
;   do { x = rand_below(COLS); y = rand_below(ROWS) } while (grid[y*32 + x])
;   food = y << 8 | x;  draw_cell(x, y, C_FOOD)
place_food:
        addi  sp, sp, -12
        sw    ra, 8[sp]
        sw    s0, 4[sp]
        sw    s1, 0[sp]
place_food_try:
        li    a0, COLS
        call  rand_below
        mv    s0, a0
        li    a0, ROWS
        call  rand_below
        mv    s1, a0
        mv    a0, s0
        mv    a1, s1
        call  grid_addr
        lw    t0, 0[a0]
        bne   t0, zero, place_food_try
        li    t2, 8
        sll   t0, s1, t2
        or    t0, t0, s0
        la    t1, food
        sw    t0, 0[t1]
        mv    a0, s0
        mv    a1, s1
        li    a2, C_FOOD
        call  draw_cell
        lw    s1, 0[sp]
        lw    s0, 4[sp]
        lw    ra, 8[sp]
        addi  sp, sp, 12
        ret

; ============================================================= drawing =====

; draw_cell(a0 = x, a1 = y, a2 = colour): an 11x11 square (1 pixel gap)
;   lcd_rect(x*12, FIELD_Y + y*12, 11, 11, colour)       ; 12 = 8 + 4
draw_cell:
        addi  sp, sp, -4
        sw    ra, 0[sp]
        mv    a4, a2
        li    t2, 2
        sll   t0, a0, t2           ; x * 4
        add   a0, t0, t0           ; x * 8
        add   a0, a0, t0           ; x * 12
        sll   t0, a1, t2
        add   a1, t0, t0
        add   a1, a1, t0           ; y * 12
        addi  a1, a1, FIELD_Y
        li    a2, 11
        li    a3, 11
        call  lcd_rect
        lw    ra, 0[sp]
        addi  sp, sp, 4
        ret

; draw_bar(): the score bar background and labels
draw_bar:
        addi  sp, sp, -4
        sw    ra, 0[sp]
        li    a0, 0
        li    a1, 0
        li    a2, 240
        li    a3, 30
        li    a4, C_BAR
        call  lcd_rect
        la    a0, score_text
        li    a1, 6
        li    a2, 8
        li    a3, C_TEXT
        li    a4, 3
        call  draw_string
        la    a0, best_text
        li    a1, 138
        li    a2, 8
        li    a3, C_GOLD
        li    a4, 3
        call  draw_string
        lw    ra, 0[sp]
        addi  sp, sp, 4
        ret

; draw_score(): rewrite the two numbers in the bar
draw_score:
        addi  sp, sp, -4
        sw    ra, 0[sp]
        li    a0, 78               ; clear old digits
        li    a1, 8
        li    a2, 56
        li    a3, 15
        li    a4, C_BAR
        call  lcd_rect
        li    a0, 192
        li    a2, 48
        call  lcd_rect
        la    t0, score
        lw    a0, 0[t0]
        li    a1, 78
        li    a2, 8
        li    a3, C_TEXT
        li    a4, 3
        call  draw_number
        la    t0, best
        lw    a0, 0[t0]
        li    a1, 192
        li    a2, 8
        li    a3, C_GOLD
        li    a4, 3
        call  draw_number
        lw    ra, 0[sp]
        addi  sp, sp, 4
        ret

; show_score_matrix(): light one matrix dot per point (up to 64)
;   if (score <= 64) { matrix_set(score - 1, colour by row); matrix_show() }
show_score_matrix:
        addi  sp, sp, -4
        sw    ra, 0[sp]
        la    t0, score
        lw    a0, 0[t0]
        li    t1, 64
        bgt   a0, t1, show_score_done
        addi  a0, a0, -1
        andi  a1, a0, 0x38         ; row * 8: 0, 8, .. 56
        add   a1, a1, a1
        add   a1, a1, a1           ; row * 32: a different hue per row
        call  matrix_set
        call  matrix_show
show_score_done:
        lw    ra, 0[sp]
        addi  sp, sp, 4
        ret

; wait_for_button(): wait for any button to be pressed (and let go), counting
; frames meanwhile; the count seeds the random numbers, so every game differs.
;   n = 0
;   do { n++ } while (no button pressed)
;   rand_mix(n); wait until all buttons released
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
dir:            DEFW  1            ; 0 up, 1 right, 2 down, 3 left
next_dir:       DEFW  1
dx:             DEFW  0, 1, 0, -1
dy:             DEFW  -1, 0, 1, 0
head:           DEFW  0            ; index into body of the head
tail:           DEFW  0            ; index into body of the tail
food:           DEFW  0            ; y << 8 | x
score:          DEFW  0
best:           DEFW  0
step_wait:      DEFW  START_WAIT
step_timer:     DEFW  START_WAIT
title_text:     DEFB  "SNAKE", 0
press_text:     DEFB  "PRESS A BUTTON", 0
over_text:      DEFB  "GAME OVER", 0
again_text:     DEFB  "PRESS A BUTTON", 0
score_text:     DEFB  "SCORE", 0
best_text:      DEFB  "BEST", 0
                ALIGN
body:           DEFS  2048         ; 512 positions
grid:           DEFS  3072         ; 32 x 24 words

        INCLUDE lib.s
