; g2048.s - 2048 on the lab board LCD.
;
; Controls: swipe on the LCD, push joystick 1 (arrow keys in the emulator),
;   or SW1 left, SW2 up, SW3 down, SW4 right.
; Slide the tiles; two equal tiles that meet merge into one of double the
; value. Make 2048! Press any button to start again after a game over.
; The LED matrix mirrors the board (2x2 LEDs per tile, colour = value).
;
; The board is 16 words, row by row. A tile is stored as its exponent:
; 0 = empty, 1 = 2, 2 = 4, ... 11 = 2048. Doubling a tile is just +1, and
; its value is 1 << exponent.
;
; Assemble: riscasm -lk g2048.kmd g2048.s   (or ./build.sh g2048)

FRAME_MS  EQU 15
TILE      EQU 54
GAP       EQU 4
BOARD_X   EQU 2
BOARD_Y   EQU 64
SWIPE     EQU 30              ; pixels a finger must move to count as a swipe

C_BG      EQU 0xFFDB
C_BOARD   EQU 0xBD32
C_EMPTY   EQU 0xCE38
C_TITLE   EQU 0xF5A6
C_DARK    EQU 0x734D
C_WHITE   EQU 0xFFFF

start:
        li    sp, 0xFFFC
        call  lcd_init
        li    a0, C_BG
        call  lcd_clear
        la    a0, title_text
        li    a1, 60
        li    a2, 100
        li    a3, C_TITLE
        li    a4, 8
        call  draw_string
        la    a0, press_text
        li    a1, 37
        li    a2, 200
        li    a3, C_DARK
        li    a4, 3
        call  draw_string
        call  wait_for_button

new_game:
        call  setup_game
game_loop:
        li    a0, FRAME_MS
        call  frame_start
        call  read_move            ; a0 = direction 0..3, or -1
        blt   a0, zero, game_next
        call  do_move              ; a0 = 1 if anything moved
        beq   a0, zero, game_next
        call  spawn_tile
        call  draw_board
        call  draw_score
        call  check_won
        call  can_move             ; a0 = 0 when stuck
        beq   a0, zero, game_over
game_next:
        call  frame_wait
        j     game_loop

game_over:
        la    a0, over_text
        call  banner
        j     new_game

; ============================================================= the game ====

; setup_game(): empty board, score 0, two starting tiles, draw everything
setup_game:
        addi  sp, sp, -4
        sw    ra, 0[sp]
        la    t0, board
        la    t1, shown
        li    t2, 16
        li    t3, -1
setup_clear:
        sw    zero, 0[t0]
        sw    t3, 0[t1]            ; "unknown", so every tile gets drawn
        addi  t0, t0, 4
        addi  t1, t1, 4
        addi  t2, t2, -1
        bne   t2, zero, setup_clear
        la    t0, score
        sw    zero, 0[t0]
        la    t0, won
        sw    zero, 0[t0]
        li    a0, C_BG
        call  lcd_clear
        la    a0, title_text
        li    a1, 8
        li    a2, 12
        li    a3, C_TITLE
        li    a4, 5
        call  draw_string
        la    a0, score_text
        li    a1, 108
        li    a2, 8
        li    a3, C_DARK
        li    a4, 2
        call  draw_string
        la    a0, best_text
        li    a1, 180
        li    a2, 8
        li    a3, C_DARK
        li    a4, 2
        call  draw_string
        la    a0, hint_text
        li    a1, 42
        li    a2, 306
        li    a3, C_DARK
        li    a4, 2
        call  draw_string
        li    a0, BOARD_X          ; the board's frame
        li    a1, BOARD_Y - GAP
        li    a2, 4 * TILE + 5 * GAP
        li    a3, 4 * TILE + 5 * GAP
        li    a4, C_BOARD
        call  lcd_rect
        call  spawn_tile
        call  spawn_tile
        call  draw_board
        call  draw_score
        lw    ra, 0[sp]
        addi  sp, sp, 4
        ret

; read_move() -> a0 = 0 up, 1 right, 2 down, 3 left, or -1 for no move
; One move per push: the joystick must come back to the middle, a button
; must be let go, a finger must lift, before the next move.
;   buttons pressed this frame: SW1 left, SW2 up, SW3 down, SW4 right
;   joystick 1: a direction counts when it was centred last frame
;   touch: on lift, (dx, dy) = lift point - first touch point; the bigger
;          one decides, if it is at least SWIPE pixels
read_move:
        addi  sp, sp, -8
        sw    ra, 4[sp]
        sw    s0, 0[sp]
        li    s0, -1               ; s0 = result
        call  poll_buttons
        li    s0, 3
        andi  t0, a1, 1
        bne   t0, zero, read_move_done
        li    s0, 0
        andi  t0, a1, 2
        bne   t0, zero, read_move_done
        li    s0, 2
        andi  t0, a1, 4
        bne   t0, zero, read_move_done
        li    s0, 1
        andi  t0, a1, 8
        bne   t0, zero, read_move_done
        li    s0, -1

        li    a0, 0                ; joystick 1
        call  joy_dir
        la    t0, joy_was_centred
        lw    t1, 0[t0]
        or    t2, a0, a1
        li    t3, 1
        bne   t2, zero, read_move_pushed
        sw    t3, 0[t0]            ; centred now
        j     read_move_touch
read_move_pushed:
        sw    zero, 0[t0]
        beq   t1, zero, read_move_touch   ; still held from last time
        li    s0, 3
        blt   a0, zero, read_move_done
        li    s0, 1
        bgt   a0, zero, read_move_done
        li    s0, 0
        blt   a1, zero, read_move_done
        li    s0, 2
        j     read_move_done

read_move_touch:
        call  read_touch
        la    t0, touching
        lw    t1, 0[t0]            ; t1 = touching last frame
        sw    a0, 0[t0]
        beq   a0, zero, read_move_lift
        la    t0, touch_now        ; finger down: remember where it is
        sw    a1, 0[t0]
        sw    a2, 4[t0]
        bne   t1, zero, read_move_done
        la    t0, touch_start      ; ... and where it started
        sw    a1, 0[t0]
        sw    a2, 4[t0]
        j     read_move_done
read_move_lift:
        beq   t1, zero, read_move_done   ; wasn't touching either
        la    t0, touch_now
        la    t1, touch_start
        lw    t2, 0[t0]
        lw    t3, 0[t1]
        sub   t2, t2, t3           ; t2 = dx
        lw    t3, 4[t0]
        lw    t4, 4[t1]
        sub   t3, t3, t4           ; t3 = dy
        mv    t4, t2               ; t4 = |dx|
        bge   t4, zero, read_move_ax
        sub   t4, zero, t4
read_move_ax:
        mv    t5, t3               ; t5 = |dy|
        bge   t5, zero, read_move_ay
        sub   t5, zero, t5
read_move_ay:
        blt   t4, t5, read_move_vertical
        li    t6, SWIPE
        blt   t4, t6, read_move_done
        li    s0, 1
        bgt   t2, zero, read_move_done
        li    s0, 3
        j     read_move_done
read_move_vertical:
        li    t6, SWIPE
        blt   t5, t6, read_move_done
        li    s0, 2
        bgt   t3, zero, read_move_done
        li    s0, 0
read_move_done:
        mv    a0, s0
        lw    s0, 0[sp]
        lw    ra, 4[sp]
        addi  sp, sp, 8
        ret

; do_move(a0 = direction) -> a0 = 1 if any tile moved
; Every direction is four "lines" of four cells, listed starting from the
; edge the tiles slide towards; slide_line does the work on one line.
;   moved = 0
;   for (i = 0; i < 4; i++)
;       moved |= slide_line(line_start[dir][i], line_step[dir])
do_move:
        addi  sp, sp, -20
        sw    ra, 16[sp]
        sw    s0, 12[sp]
        sw    s1, 8[sp]
        sw    s2, 4[sp]
        sw    s3, 0[sp]
        add   t0, a0, a0
        add   t0, t0, t0           ; dir * 4
        la    t1, line_step
        add   t1, t1, t0
        lw    s1, 0[t1]            ; s1 = step between cells
        add   t0, t0, t0
        add   t0, t0, t0           ; dir * 16 (four starts per direction)
        la    s0, line_start
        add   s0, s0, t0           ; s0 = this direction's starts
        li    s2, 4                ; s2 = lines left
        li    s3, 0                ; s3 = moved
do_move_loop:
        lw    a0, 0[s0]
        mv    a1, s1
        call  slide_line
        or    s3, s3, a0
        addi  s0, s0, 4
        addi  s2, s2, -1
        bne   s2, zero, do_move_loop
        mv    a0, s3
        lw    s3, 0[sp]
        lw    s2, 4[sp]
        lw    s1, 8[sp]
        lw    s0, 12[sp]
        lw    ra, 16[sp]
        addi  sp, sp, 20
        ret

; slide_line(a0 = first cell 0..15, a1 = step) -> a0 = 1 if the line changed
; The heart of 2048. Cells first, first+step, first+2*step, first+3*step;
; tiles slide towards the first one.
;   out = [0, 0, 0, 0];  n = 0;  can_merge = 0
;   for (i = 0; i < 4; i++) {
;       v = cell[i];  if (v == 0) continue
;       if (can_merge && out[n-1] == v) {            ; equal neighbours merge
;           out[n-1] = v + 1;  score += 1 << (v + 1)
;           can_merge = 0                            ; only once: 2 2 4 -> 4 4
;           merged_into = max(merged_into, v + 1)
;       } else {
;           out[n] = v;  n++;  can_merge = 1
;       }
;   }
;   changed = 0
;   for (i = 0; i < 4; i++) { if (cell[i] != out[i]) changed = 1; cell[i] = out[i] }
;   return changed
slide_line:
        add   a1, a1, a1
        add   a1, a1, a1           ; step in bytes
        add   a0, a0, a0
        add   a0, a0, a0
        la    t0, board
        add   a0, a0, t0           ; a0 = address of the first cell
        la    t1, out              ; clear out[]
        sw    zero, 0[t1]
        sw    zero, 4[t1]
        sw    zero, 8[t1]
        sw    zero, 12[t1]
        mv    t2, t1               ; t2 = &out[n]
        li    t3, 0                ; t3 = can_merge
        mv    t0, a0               ; t0 = address of cell i
        li    t6, 4                ; cells left
slide_line_read:
        lw    t4, 0[t0]            ; t4 = v
        beq   t4, zero, slide_line_next
        beq   t3, zero, slide_line_place
        lw    t5, -4[t2]           ; out[n-1]
        bne   t5, t4, slide_line_place
        addi  t4, t4, 1            ; merge
        sw    t4, -4[t2]
        li    t3, 0
        la    t5, score            ; score += 1 << (v + 1)
        lw    a2, 0[t5]
        li    a3, 1
        sll   a3, a3, t4
        add   a2, a2, a3
        sw    a2, 0[t5]
        la    t5, best_merge       ; remember the biggest merge for the sound
        lw    a2, 0[t5]
        bge   a2, t4, slide_line_next
        sw    t4, 0[t5]
        j     slide_line_next
slide_line_place:
        sw    t4, 0[t2]
        addi  t2, t2, 4
        li    t3, 1
slide_line_next:
        add   t0, t0, a1
        addi  t6, t6, -1
        bne   t6, zero, slide_line_read
        ; write back, noticing changes
        mv    t0, a0
        la    t1, out
        li    t6, 4
        li    a2, 0                ; changed
slide_line_write:
        lw    t4, 0[t0]
        lw    t5, 0[t1]
        beq   t4, t5, slide_line_same
        li    a2, 1
        sw    t5, 0[t0]
slide_line_same:
        add   t0, t0, a1
        addi  t1, t1, 4
        addi  t6, t6, -1
        bne   t6, zero, slide_line_write
        mv    a0, a2
        ret

; spawn_tile(): a 2 (9 times in 10) or a 4 on a random empty cell, and a
; beep: higher for bigger merges since the last spawn.
;   if no empty cell: return
;   do i = rand_below(16) while (board[i] != 0)
;   board[i] = rand_below(10) == 0 ? 2 : 1
spawn_tile:
        addi  sp, sp, -8
        sw    ra, 4[sp]
        sw    s0, 0[sp]
        la    t0, best_merge       ; sound for the move just made
        lw    a0, 0[t0]
        sw    zero, 0[t0]
        beq   a0, zero, spawn_quiet
        add   t1, a0, a0           ; note = 30 + 3 * exponent
        add   a0, t1, a0
        addi  a0, a0, 30
        li    a1, 60
        call  beep
spawn_quiet:
        la    t0, board            ; any empty cell?
        li    t1, 16
spawn_any:
        lw    t2, 0[t0]
        beq   t2, zero, spawn_try
        addi  t0, t0, 4
        addi  t1, t1, -1
        bne   t1, zero, spawn_any
        j     spawn_done
spawn_try:
        li    a0, 16
        call  rand_below
        add   s0, a0, a0
        add   s0, s0, s0
        la    t0, board
        add   s0, s0, t0           ; s0 = address of the cell
        lw    t0, 0[s0]
        bne   t0, zero, spawn_try
        li    a0, 10
        call  rand_below
        li    t0, 1                ; a 2
        bne   a0, zero, spawn_set
        li    t0, 2                ; a 4
spawn_set:
        sw    t0, 0[s0]
spawn_done:
        lw    s0, 0[sp]
        lw    ra, 4[sp]
        addi  sp, sp, 8
        ret

; can_move() -> a0 = 1 if some move is possible, 0 when the game is over
;   if any cell is empty: return 1
;   for each cell: if it equals its right neighbour (not in the last column)
;                  or the one below (not in the last row): return 1
;   return 0
can_move:
        la    t0, board
        li    t1, 0                ; cell index
can_move_loop:
        lw    t2, 0[t0]
        beq   t2, zero, can_move_yes
        andi  t3, t1, 3
        li    t4, 3
        beq   t3, t4, can_move_down    ; last column: no right neighbour
        lw    t3, 4[t0]
        beq   t2, t3, can_move_yes
can_move_down:
        li    t4, 12
        bge   t1, t4, can_move_next    ; last row: nothing below
        lw    t3, 16[t0]
        beq   t2, t3, can_move_yes
can_move_next:
        addi  t0, t0, 4
        addi  t1, t1, 1
        li    t4, 16
        blt   t1, t4, can_move_loop
        li    a0, 0
        ret
can_move_yes:
        li    a0, 1
        ret

; check_won(): the first time a 2048 tile (exponent 11) appears, celebrate
check_won:
        addi  sp, sp, -4
        sw    ra, 0[sp]
        la    t0, won
        lw    t1, 0[t0]
        bne   t1, zero, check_won_done
        la    t2, board
        li    t3, 16
        li    t4, 11
check_won_loop:
        lw    t1, 0[t2]
        beq   t1, t4, check_won_yes
        addi  t2, t2, 4
        addi  t3, t3, -1
        bne   t3, zero, check_won_loop
        j     check_won_done
check_won_yes:
        li    t1, 1
        sw    t1, 0[t0]
        li    a0, 1
        call  buzz
        li    a0, 70
        li    a1, 300
        call  beep
        la    a0, win_text
        call  banner
        li    a0, 0
        call  buzz
        la    t0, shown            ; the banner covered tiles: redraw them
        li    t1, 16
        li    t2, -1
check_won_reset:
        sw    t2, 0[t0]
        addi  t0, t0, 4
        addi  t1, t1, -1
        bne   t1, zero, check_won_reset
        call  draw_board
check_won_done:
        lw    ra, 0[sp]
        addi  sp, sp, 4
        ret

; ============================================================= drawing =====

; draw_board(): redraw the tiles that changed since they were last drawn
; (keeps moves quick), then mirror the board on the LED matrix.
;   for (i = 0; i < 16; i++) if (board[i] != shown[i]) { draw_tile(i); shown[i] = board[i] }
draw_board:
        addi  sp, sp, -12
        sw    ra, 8[sp]
        sw    s0, 4[sp]
        sw    s1, 0[sp]
        li    s0, 0
draw_board_loop:
        add   s1, s0, s0
        add   s1, s1, s1           ; s1 = i * 4
        la    t0, board
        add   t0, t0, s1
        lw    t1, 0[t0]
        la    t0, shown
        add   t0, t0, s1
        lw    t2, 0[t0]
        beq   t1, t2, draw_board_next
        sw    t1, 0[t0]
        mv    a0, s0
        call  draw_tile
draw_board_next:
        addi  s0, s0, 1
        li    t0, 16
        blt   s0, t0, draw_board_loop
        call  board_to_matrix
        lw    s1, 0[sp]
        lw    s0, 4[sp]
        lw    ra, 8[sp]
        addi  sp, sp, 12
        ret

; draw_tile(a0 = cell 0..15): the square in its colour, and the number centred
;   col = i & 3;  row = i >> 2
;   x = BOARD_X + GAP + col * (TILE + GAP);  y = BOARD_Y + row * (TILE + GAP)
;   e = board[i]
;   lcd_rect(x, y, TILE, TILE, tile_colour[e])
;   if (e) draw_number(1 << e, x + (TILE - width[e]) / 2,
;                       y + (TILE - 5 * scale[e]) / 2, text colour, scale[e])
draw_tile:
        addi  sp, sp, -16
        sw    ra, 12[sp]
        sw    s0, 8[sp]
        sw    s1, 4[sp]
        sw    s2, 0[sp]
        add   t0, a0, a0
        add   t0, t0, t0
        la    t1, board
        add   t1, t1, t0
        lw    s2, 0[t1]            ; s2 = exponent
        andi  t0, a0, 3            ; col
        li    t1, 2
        srl   t2, a0, t1           ; row
        li    s0, BOARD_X + GAP    ; s0 = x
        li    t3, TILE + GAP
draw_tile_x:
        beq   t0, zero, draw_tile_y0
        add   s0, s0, t3
        addi  t0, t0, -1
        j     draw_tile_x
draw_tile_y0:
        li    s1, BOARD_Y          ; s1 = y (the frame's top gap is above BOARD_Y)
draw_tile_y:
        beq   t2, zero, draw_tile_draw
        add   s1, s1, t3
        addi  t2, t2, -1
        j     draw_tile_y
draw_tile_draw:
        li    t0, 15               ; exponents past 2^15 share the last colour
        ble   s2, t0, draw_tile_e
        mv    s2, t0
draw_tile_e:
        add   t0, s2, s2
        add   t0, t0, t0           ; e * 4
        la    t1, tile_colours
        add   t1, t1, t0
        lw    a4, 0[t1]
        mv    a0, s0
        mv    a1, s1
        li    a2, TILE
        li    a3, TILE
        call  lcd_rect
        beq   s2, zero, draw_tile_done
        add   t0, s2, s2
        add   t0, t0, t0
        la    t1, tile_scale
        add   t1, t1, t0
        lw    a4, 0[t1]            ; a4 = scale
        la    t1, tile_width
        add   t1, t1, t0
        lw    t2, 0[t1]            ; t2 = text width
        li    t3, TILE
        sub   t2, t3, t2
        li    t4, 1
        srl   t2, t2, t4           ; (TILE - width) / 2
        add   a1, s0, t2
        add   t5, a4, a4
        add   t5, t5, t5
        add   t5, t5, a4           ; 5 * scale = text height
        sub   t5, t3, t5
        srl   t5, t5, t4
        add   a2, s1, t5
        li    a3, C_WHITE
        li    t1, 2
        bgt   s2, t1, draw_tile_text   ; 2 and 4 get dark text
        li    a3, C_DARK
draw_tile_text:
        li    a0, 1
        sll   a0, a0, s2           ; the tile's value
        call  draw_number
draw_tile_done:
        lw    s2, 0[sp]
        lw    s1, 4[sp]
        lw    s0, 8[sp]
        lw    ra, 12[sp]
        addi  sp, sp, 16
        ret

; draw_score(): score and best (best = max(best, score))
draw_score:
        addi  sp, sp, -4
        sw    ra, 0[sp]
        la    t0, score
        lw    t1, 0[t0]
        la    t0, best
        lw    t2, 0[t0]
        bge   t2, t1, draw_score_text
        sw    t1, 0[t0]
draw_score_text:
        li    a0, 108
        li    a1, 26
        li    a2, 132
        li    a3, 20
        li    a4, C_BG
        call  lcd_rect
        la    t0, score
        lw    a0, 0[t0]
        li    a1, 108
        li    a2, 28
        li    a3, C_DARK
        li    a4, 3
        call  draw_number
        la    t0, best
        lw    a0, 0[t0]
        li    a1, 180
        li    a2, 28
        li    a3, C_TITLE
        li    a4, 3
        call  draw_number
        lw    ra, 0[sp]
        addi  sp, sp, 4
        ret

; board_to_matrix(): each tile lights a 2x2 block of LEDs, its colour a hue
; that changes with the tile's value; empty tiles are dark.
;   for each cell (row r, col c), e = board[cell]:
;       colour = e ? (e * 20) : M_OFF
;       pixels (2r, 2c), (2r, 2c+1), (2r+1, 2c), (2r+1, 2c+1) = colour
board_to_matrix:
        addi  sp, sp, -4
        sw    ra, 0[sp]
        call  matrix_wait
        la    t0, board
        li    t1, 0                ; cell
board_to_matrix_loop:
        lw    t2, 0[t0]
        li    t3, M_OFF
        beq   t2, zero, board_to_matrix_colour
        li    t3, 4
        sll   t3, t2, t3           ; e * 16
        add   t4, t2, t2
        add   t4, t4, t4
        add   t3, t3, t4           ; e * 20
board_to_matrix_colour:
        ; top-left LED = (2r) * 8 + 2c = (cell >> 2) * 16 + (cell & 3) * 2
        li    t4, 2
        srl   t5, t1, t4
        li    t4, 4
        sll   t5, t5, t4
        andi  t4, t1, 3
        add   t4, t4, t4
        add   t5, t5, t4           ; LED number
        add   t5, t5, t5
        add   t5, t5, t5           ; * 4 bytes
        li    t4, MATRIX
        add   t5, t5, t4
        sw    t3, 0x100[t5]
        sw    t3, 0x104[t5]
        sw    t3, 0x120[t5]        ; next row: 8 LEDs = 32 bytes on
        sw    t3, 0x124[t5]
        addi  t0, t0, 4
        addi  t1, t1, 1
        li    t4, 16
        blt   t1, t4, board_to_matrix_loop
        call  matrix_show
        lw    ra, 0[sp]
        addi  sp, sp, 4
        ret

; banner(a0 = message): show it over the board with "PRESS A BUTTON" and
; wait for one
banner:
        addi  sp, sp, -8
        sw    ra, 4[sp]
        sw    s0, 0[sp]
        mv    s0, a0
        li    a0, 10
        li    a1, 140
        li    a2, 220
        li    a3, 64
        li    a4, C_DARK
        call  lcd_rect
        mv    a0, s0
        li    a1, 50
        li    a2, 150
        li    a3, C_WHITE
        li    a4, 4
        call  draw_string
        la    a0, press_text
        li    a1, 65
        li    a2, 184
        li    a3, C_WHITE
        li    a4, 2
        call  draw_string
        li    a0, 500
        call  delay_ms
        call  wait_for_button
        lw    s0, 0[sp]
        lw    ra, 4[sp]
        addi  sp, sp, 8
        ret

; wait_for_button(): wait for a press and release; mixes the wait into the
; random numbers so every game is different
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
        call  poll_buttons         ; so the release isn't seen as a move
        lw    s0, 0[sp]
        lw    ra, 4[sp]
        addi  sp, sp, 8
        ret

; ================================================================ data =====
        ALIGN
board:          DEFS  64           ; 16 exponents, row by row
shown:          DEFS  64           ; what is on the screen
out:            DEFS  16           ; slide_line's work space
score:          DEFW  0
best:           DEFW  0
won:            DEFW  0
best_merge:     DEFW  0
touching:       DEFW  0
joy_was_centred: DEFW 1
touch_start:    DEFW  0, 0
touch_now:      DEFW  0, 0
; per direction (0 up, 1 right, 2 down, 3 left): first cell of each line
line_start:     DEFW  0, 1, 2, 3
                DEFW  3, 7, 11, 15
                DEFW  12, 13, 14, 15
                DEFW  0, 4, 8, 12
line_step:      DEFW  4, -1, -4, 1
; per exponent 0..15 (empty, 2, 4, 8, ... 32768)
tile_colours:   DEFW  C_EMPTY, 0xEF3B, 0xEF19, 0xF58F, 0xF4AC, 0xF3EB, 0xF2E7, 0xEE6E
                DEFW  0xEE6C, 0xEE4A, 0xEE27, 0xEE05, 0x3186, 0x3186, 0x3186, 0x3186
tile_scale:     DEFW  0, 5, 5, 5, 4, 4, 4, 3, 3, 3, 3, 3, 3, 3, 2, 2
tile_width:     DEFW  0, 15, 15, 15, 28, 28, 28, 33, 33, 33, 45, 45, 45, 45, 38, 38
title_text:     DEFB  "2048", 0
press_text:     DEFB  "PRESS A BUTTON", 0
score_text:     DEFB  "SCORE", 0
best_text:      DEFB  "BEST", 0
hint_text:      DEFB  "SWIPE OR SW1-4", 0
over_text:      DEFB  "GAME OVER", 0
win_text:       DEFB  "  2048!", 0

        INCLUDE lib.s
