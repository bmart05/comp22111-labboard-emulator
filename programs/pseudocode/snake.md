# snake.s as pseudocode

Collected from the comments in [`snake.s`](../snake.s) by `tools/gen_pseudocode.py`. Each block below is the comment above a function, so it says what that function does; the assembly does the same thing a register at a time.

Library routines (`lcd_rect`, `draw_string`, `rand_below`, `frame_start` ...) are in [lib.md](lib.md).

## Overview

```text
snake.s - snake on the lab board LCD.

Controls: joystick 1 (or arrow keys in the emulator), or the buttons
  SW1 left, SW2 up, SW3 down, SW4 right.
Eat the red food to grow; don't hit the walls or yourself. The game gets
faster as you grow. Press any button to start / play again.
The LED matrix fills up with one dot per food eaten.

The playing field is a 20 x 24 grid of 12-pixel cells under a score bar.
The snake is kept two ways:
  body[]  a circular buffer of cell positions, tail to head, so the tail
          can be removed in one step (pos = y << 8 | x)
  grid[]  one word per cell, 1 where the snake is, so "did I hit myself?"
          is a single load (index = y * 32 + x)

Assemble: riscasm -lk snake.kmd snake.s   (or ./build.sh snake)
```

## Constants

```c
#define COLS       20
#define ROWS       24
#define CELL       12
#define FIELD_Y    32   // y of the grid's top row
#define FRAME_MS   10
#define START_WAIT 14   // frames per step at the start (140 ms)
#define MIN_WAIT   5
#define BODY_MASK  511   // body[] holds 512 positions
#define C_BG       0x0000
#define C_BAR      0x18E3
#define C_SNAKE    0x07E0
#define C_HEAD     0xAFE5
#define C_FOOD     0xF800
#define C_TEXT     0xFFFF
#define C_GOLD     0xFEA0
```

## Data

Globals live in memory after the code (`int` = one 32-bit word, `DEFW`; `char` = bytes, `DEFB`).

```c
int  dir = 1;  // 0 up, 1 right, 2 down, 3 left
int  next_dir = 1;
int  dx[] = { 0, 1, 0, -1 };
int  dy[] = { -1, 0, 1, 0 };
int  head = 0;  // index into body of the head
int  tail = 0;  // index into body of the tail
int  food = 0;  // y << 8 | x
int  score = 0;
int  best = 0;
int  step_wait = START_WAIT;
int  step_timer = START_WAIT;
char title_text[] = "SNAKE";
char press_text[] = "PRESS A BUTTON";
char over_text[] = "GAME OVER";
char again_text[] = "PRESS A BUTTON";
char score_text[] = "SCORE";
char best_text[] = "BEST";
int  body[512];  // 512 positions
int  grid[768];  // 32 x 24 words
```

## Main flow

```c
start:
    sp = 0xFFFC
    lcd_init()

title:
    lcd_clear(C_BG)
    draw_string("SNAKE", 44, 100, C_SNAKE, 8)
    draw_string("PRESS A BUTTON", 37, 200, C_TEXT, 3)
    wait_for_button()                     // also seeds the random numbers

new_game:
    setup_game()
    forever {                             // game_loop, FRAME_MS = 10 ms
        frame_start(FRAME_MS)
        read_direction()                  // turn request -> next_dir
        if (--step_timer <= 0) {          // time for the snake to move
            step_timer = step_wait        // step_wait shrinks as the snake grows
            if (step_snake() == DEAD) goto game_over
        }
        frame_wait()
    }

game_over:
    buzz(1);  beep(C3, 400);  delay_ms(300);  buzz(0)
    if (score > best) { best = score;  draw_score() }
    lcd_rect(24, 130, 192, 60, C_BAR)
    draw_string("GAME OVER", 50, 140, C_FOOD, 4)
    draw_string("PRESS A BUTTON", 65, 170, C_TEXT, 2)
    delay_ms(500)                         // ignore buttons still held from playing
    wait_for_button()
    goto new_game
```

## The game

### setup_game

```c
// setup_game(): empty grid, a 3-cell snake in the middle heading right,
// score 0, food placed, screen drawn.
grid[] = 0;  head = 2;  tail = 0
body[0..2] = (8,12) (9,12) (10,12);  mark them in grid
dir = next_dir = RIGHT;  score = 0;  step_wait = START_WAIT
```

### read_direction

```c
// read_direction(): turn when a direction button / joystick is pushed, but
// never straight back into the snake's own neck.
want = -1
SW1 -> LEFT, SW2 -> UP, SW3 -> DOWN, SW4 -> RIGHT; else the joystick
if (want != -1 && want != (dir + 2) % 4) next_dir = want
```

### step_snake

```c
// step_snake() -> a0 = 1 if the snake died, else 0
dir = next_dir
(hx, hy) = body[head];  nx = hx + dx[dir];  ny = hy + dy[dir]
if (nx, ny) is off the field: return 1
grow = (nx, ny) == food
if (!grow) remove_tail()            // first, so chasing your tail is fine
if (grid[ny*32 + nx]) return 1
draw the old head as body;  add_head(nx, ny)
if (grow) { score++; faster; draw_score; place_food; beep }
return 0
```

### add_head

```c
// add_head(a0 = x, a1 = y): grow the snake's front by one cell and draw it
head = (head + 1) & BODY_MASK;  body[head] = y << 8 | x
grid[y*32 + x] = 1;  draw_cell(x, y, C_HEAD)
```

### remove_tail

```c
// remove_tail(): drop the last cell of the snake and erase it
(x, y) = body[tail];  tail = (tail + 1) & BODY_MASK
grid[y*32 + x] = 0;  draw_cell(x, y, C_BG)
```

### draw_neck

```c
// draw_neck(): repaint the current head cell in the body colour
```

### grid_addr

```c
// grid_addr(a0 = x, a1 = y) -> a0 = address of grid[y*32 + x]
// (Leaves a1 alone.)
```

### place_food

```c
// place_food(): put the food on a random empty cell and draw it
do { x = rand_below(COLS); y = rand_below(ROWS) } while (grid[y*32 + x])
food = y << 8 | x;  draw_cell(x, y, C_FOOD)
```

## Drawing

### draw_cell

```c
// draw_cell(a0 = x, a1 = y, a2 = colour): an 11x11 square (1 pixel gap)
lcd_rect(x*12, FIELD_Y + y*12, 11, 11, colour)       // 12 = 8 + 4
```

### draw_bar

```c
// draw_bar(): the score bar background and labels
```

### draw_score

```c
// draw_score(): rewrite the two numbers in the bar
```

### show_score_matrix

```c
// show_score_matrix(): light one matrix dot per point (up to 64)
if (score <= 64) { matrix_set(score - 1, colour by row); matrix_show() }
```

### wait_for_button

```c
// wait_for_button(): wait for any button to be pressed (and let go), counting
// frames meanwhile; the count seeds the random numbers, so every game differs.
n = 0
do { n++ } while (no button pressed)
rand_mix(n); wait until all buttons released
```
