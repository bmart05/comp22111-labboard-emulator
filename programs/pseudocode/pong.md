# pong.s as pseudocode

Collected from the comments in [`pong.s`](../pong.s) by `tools/gen_pseudocode.py`. Each block below is the comment above a function, so it says what that function does; the assembly does the same thing a register at a time.

Library routines (`lcd_rect`, `draw_string`, `rand_below`, `frame_start` ...) are in [lib.md](lib.md).

## Overview

```text
pong.s - pong on the lab board LCD, you (bottom) against the board (top).

Controls: joystick 1 left/right (arrow keys in the emulator), SW1 / SW4,
  or touch the screen: the paddle slides towards your finger.
Move joystick 2 (WASD) during a game and a second player takes the top
paddle instead of the computer.
First to 7 wins. Press any button to serve a new match.
The LED matrix shows where the ball is, as an 8x8 mini-map.

Positions are fixed point: 1/16 of a pixel, so the ball can move at speeds
like 2.5 pixels a frame with integer maths. (x_fp >> 4) = pixel.

Assemble: riscasm -lk pong.kmd pong.s   (or ./build.sh pong)
```

## Constants

```c
#define FRAME_MS   15
#define BALL       6   // ball is 6x6
#define PAD_W      40
#define PAD_H      6
#define TOP_PAD_Y  26   // computer / player 2 paddle
#define BOT_PAD_Y  306   // your paddle
#define FIELD_TOP  20   // score bar is above this
#define PAD_SPEED  4   // pixels per frame
#define CPU_SPEED  3
#define CPU_SIGHT  170   // the computer only chases the ball above this y
#define WIN_SCORE  7
#define MAX_VY     112   // 7 px per frame, in 1/16 px
#define C_BG       0x0000
#define C_BAR      0x18E3
#define C_BALL     0xFFFF
#define C_YOU      0x07FF
#define C_CPU      0xF81F
#define C_TEXT     0xFFFF
```

## Data

Globals live in memory after the code (`int` = one 32-bit word, `DEFW`; `char` = bytes, `DEFB`).

```c
int  ball_x = 0;  // fixed point, 1/16 pixel
int  ball_y = 0;
int  ball_vx = 0;
int  ball_vy = 0;
int  pad_you = 100;  // left edge in pixels
int  pad_cpu = 100;
int  score_you = 0;
int  score_cpu = 0;
int  two_player = 0;
int  last_dot = 0;
char title_text[] = "PONG";
char press_text[] = "PRESS A BUTTON";
char you_text[] = "YOU ";
char cpu_text[] = "CPU ";
char p2_text[] = "P2 ";
char you_win_text[] = "YOU WIN";
char cpu_win_text[] = "CPU WINS";
char p2_win_text[] = "P2 WINS";
```

## Main flow

```c
start:
    sp = 0xFFFC
    lcd_init();  lcd_clear(C_BG)
    draw_string("PONG", 56, 110, C_YOU, 8)
    draw_string("PRESS A BUTTON", 37, 200, C_TEXT, 3)
    wait_for_button()

new_match:
    score_you = score_cpu = 0
    two_player = 0                        // becomes 1 when joystick 2 moves
    pad_you = pad_cpu = 100               // paddles centred
    lcd_clear(C_BG);  draw_scores();  draw_paddles()

new_rally:
    draw_paddles()                        // a missed ball may have cut through one
    serve()
    forever {                             // rally_loop, FRAME_MS = 15 ms
        frame_start(FRAME_MS)
        move_you()
        move_top()                        // computer, or player 2
        result = move_ball()              // 0 playing, 1 you scored, 2 top scored
        if (result != 0) goto point
        show_minimap()
        frame_wait()
    }

point:                                    // result = 1 you scored / 2 top scored
    if (result == 1) score_you++ else score_cpu++
    buzz(1);  beep(20, 250);  delay_ms(200);  buzz(0)    // a buzz and a low note
    erase_ball();  draw_scores()
    if (score_you == WIN_SCORE || score_cpu == WIN_SCORE) goto match_over
    delay_ms(600)
    goto new_rally

match_over:
    lcd_rect(30, 130, 180, 60, C_BAR)
    text = score_you == WIN_SCORE ? "YOU WIN"
         : two_player             ? "P2 WINS" : "CPU WINS"
    draw_string(text, 50, 140, C_TEXT, 4)
    delay_ms(800)
    wait_for_button()
    goto new_match
```

## The game

### serve

```c
// serve(): ball in the middle, moving towards a random paddle at a random angle
ball = centre;  vy = random sign * 40;  vx = random -24..24
```

### move_you

```c
// move_you(): your paddle. Touch wins, then joystick 1, then SW1 / SW4.
if (touching)  step = clamp(touch_x - (pad + 20), -6, 6)
else           step = PAD_SPEED * joystick direction (or SW1 left, SW4 right)
move_paddle(&pad_you, step, BOT_PAD_Y, C_YOU)
```

### move_top

```c
// move_top(): player 2 on joystick 2 if they have moved it this match,
// otherwise the computer, which chases the ball at CPU_SPEED.
(jx, jy) = joy_dir(1)
if (jx != 0) two_player = 1
if (two_player) step = jx * PAD_SPEED
else {                         // the computer: beatable, it only "sees"
    target = ball centre if the ball is coming up and above CPU_SIGHT,
             else the middle of the screen
    step = clamp(target - paddle centre, -CPU_SPEED, CPU_SPEED)
}
move_paddle(&pad_cpu, step, TOP_PAD_Y, C_CPU)
```

### move_paddle

```c
// move_paddle(a0 = address of paddle x, a1 = step, a2 = y, a3 = colour)
// Moves the paddle within 0..200 and redraws just the strip that changed:
// the strip it left is painted background, the strip it entered its colour.
old = *pad;  new = clamp(old + step, 0, 240 - PAD_W)
if (new == old) return
*pad = new
if (new > old) { lcd_rect(old, y, new-old, PAD_H, C_BG); lcd_rect(old+PAD_W, y, new-old, PAD_H, colour) }
else           { lcd_rect(new+PAD_W, y, old-new, PAD_H, C_BG); lcd_rect(new, y, old-new, PAD_H, colour) }
```

### move_ball

```c
// move_ball() -> a0 = 0 still in play, 1 you scored, 2 the top player scored
erase the ball;  x += vx;  y += vy
bounce off the side walls (vx = -vx)
if moving down and the ball's bottom crossed the top of your paddle
   while overlapping it: hit(your paddle)
if moving up and the ball's top crossed the bottom of the top paddle
   while overlapping it: hit(top paddle)
if the ball left the screen: return who scored
draw the ball
```

### paddle_hit

```c
// paddle_hit(a0 = address of paddle x, a1 = ball x (fixed point))
-> a0 = new vx, or 99999 if the ball misses the paddle
// Where the ball hits sets the angle: the further from the centre, the more
// sideways it goes (like the original game).
bx = a1 >> 4
if (bx + BALL <= pad || bx >= pad + PAD_W) return 99999
beep;  return ((bx + 3) - (pad + 20)) * 2        // -46..46
```

### erase_ball

```c
// erase_ball(): paint the ball's current square background
```

## Drawing

### draw_paddles

```c
// draw_paddles(): both paddles in full
```

### draw_scores

```c
// draw_scores(): the bar at the top: "CPU n" (or "P2 n") left, "YOU n" right
```

### show_minimap

```c
// show_minimap(): the ball's position on the 8x8 LED matrix.
// col = x * 8 / 240 and row = y * 8 / 320 without dividing:
col = (x * 17) >> 9      // 17/512 ~ 8/240
row = (y * 13) >> 9      // 13/512 ~ 8/320
if (row*8 + col != last) { clear the old dot, light the new one, show }
```

### wait_for_button

```c
// wait_for_button(): wait for a press and release; mixes the wait into the
// random numbers so every match is different
```
