# synth.s as pseudocode

Collected from the comments in [`synth.s`](../synth.s) by `tools/gen_pseudocode.py`. Each block below is the comment above a function, so it says what that function does; the assembly does the same thing a register at a time.

Library routines (`lcd_rect`, `draw_string`, `rand_below`, `frame_start` ...) are in [lib.md](lib.md).

## Overview

```text
synth.s - a one-voice synthesizer for the ACS lab board's audio DAC.

Controls
  Touch the piano keys (bottom of the LCD) to play, one octave C to C.
  SW1..SW8 also play C D E F G A B C (keyboard keys 1-8 in the emulator).
  Touch SIN / SQR / TRI / SAW / ORG to pick the waveform (or press the
  joystick 1 button to step through them).
  Touch - / + to change octave; touch HOLD/PLUCK to change the envelope
  (or press the joystick 2 button).
  Joystick 1 left/right bends the pitch (up to 2 semitones); pushing it up
  adds vibrato.
  The LED matrix scrolls a piano roll of what you play; the blue LEDs show
  the octave in binary.

How the DAC works: it plays a 32-sample waveform table (12-bit, 2048 = 0)
over and over. PERIOD (ns) is the time for the whole table, so the note's
frequency is 1e9 / PERIOD. AMPLITUDE 16/8/4/2/1/0 scales it to 1, 1/2 ...
1/32. STATUS 1 plays, 0 stops. One note at a time.

Assemble: riscasm -lk synth.kmd synth.s   (or ./build.sh synth)
```

## Constants

```c
#define FRAME_MS   10   // main loop runs 100 times a second
#define KEY_TOP    200   // keyboard occupies y 200..319
#define BLACK_BOT  270   // black keys end here
#define NO_NOTE    -1
#define SILENT     6   // amp_step value meaning "DAC stopped"
// colours (RGB565)
#define C_BG       0x10A2
#define C_TITLE    0xFFE0
#define C_BUTTON   0x4208
#define C_SELECTED 0xFD20
#define C_TEXT     0xFFFF
#define C_SCOPE_BG 0x0000
#define C_SCOPE    0x07E0
#define C_MIDLINE  0x3186
#define C_WHITEKEY 0xFFFF
#define C_BLACKKEY 0x0000
#define C_PRESSED  0x867D
#define C_BPRESSED 0x041F
#define C_KEYBED   0x2104
```

## Data

Globals live in memory after the code (`int` = one 32-bit word, `DEFW`; `char` = bytes, `DEFB`).

```c
int  wave = 0;  // 0 sine, 1 square, 2 triangle, 3 saw, 4 organ
int  octave = 3;  // 0..6; periods >> octave, 3 = middle C
int  envelope = 0;  // 0 HOLD, 1 PLUCK
int  cur_note = -1;  // note being held, or NO_NOTE
int  last_note = 0;  // last note held (shown while it fades)
int  base_period = 0;  // period before bend / vibrato
int  amp_step = 6;  // index into amp_values, 6 = SILENT
int  releasing = 0;
int  env_timer = 0;
int  lfo = 0;
int  prev_touch = 0;
int  frame_count = 0;
int  amp_values[] = { 16, 8, 4, 2, 1, 0 };
int  sw_notes[] = { 0, 2, 4, 5, 7, 9, 11, 12 };  // SW1..SW8 = C D E F G A B C
int  white_notes[] = { 0, 2, 4, 5, 7, 9, 11, 12 };
int  black_notes[] = { 1, 3, 6, 8, 10 };
// per note C C# D D# E F F# G G# A A# B C
int  key_black[] = { 0, 1, 0, 1, 0, 0, 1, 0, 1, 0, 1, 0, 0 };
int  key_x[] = { 0, 21, 30, 51, 60, 90, 111, 120, 141, 150, 171, 180, 210 };
int  top_x[] = { 0, 0, 39, 0, 69, 90, 0, 129, 0, 159, 0, 189, 210 };
int  top_w[] = { 21, 0, 12, 0, 21, 21, 0, 12, 0, 12, 0, 21, 29 };
int  note_row[] = { 7, 7, 6, 6, 5, 4, 4, 3, 3, 2, 2, 1, 0 };
int  wave_colours[] = { M_GREEN, M_RED, M_CYAN, M_YELLOW, M_MAGENTA };
int  roll[64];  // 64 words: the piano roll picture
char title_text[] = "LAB SYNTH";
char wave_names[] = { "SIN", 0, "SQR", 0, "TRI", 0, "SAW", 0, "ORG", 0 };
char oct_text[] = "OCT ";
char hold_text[] = "HOLD";
char pluck_text[] = "PLUCK";
char help_text[] = "Lab synth: touch the keys or hold SW1-8 to play.\r\nJoystick 1: left/right bends, up adds vibrato. J1 button = waveform,\r\nJ2 button = HOLD/PLUCK. Touch - / + for the octave.\r\n";
```

## Main flow

```c
start:
    sp = 0xFFFC
    lcd_init()
    uart_puts(help_text)                  // controls, sent to the terminal
    DAC.status = 0;  load_wave(SINE)      // stopped, sine table loaded
    roll[0..63] = M_OFF                   // piano roll starts dark
    draw_screen();  show_octave_leds()
    matrix_fill(M_OFF);  matrix_show()

main_loop:                                // FRAME_MS = 10 ms, 100 frames a second
    forever {
        frame_start(FRAME_MS)
        frame_count++
        held, pressed = poll_buttons()

        note = NO_NOTE
        touching, x, y = read_touch()
        if (touching) {
            if (y >= KEY_TOP) note = key_at(x, y)              // on the keyboard
            else if (!prev_touch) control_touch(x, y)          // a control: once per touch
        }
        prev_touch = touching
        if (note == NO_NOTE) note = switch_note(held)          // else the first SW held

        if (pressed & J1_BUTTON) set_wave((wave + 1) % 5)
        if (pressed & J2_BUTTON) toggle_envelope()

        update_note(note)                 // start / change / release
        update_envelope()                 // fade per HOLD / PLUCK / release
        update_pitch()                    // joystick bend + vibrato
        if (frame_count % 4 == 0) update_roll()

        frame_wait()
    }
```

## The sound

### switch_note

```c
// switch_note(a0 = buttons held) -> a0 = note for the first SW held, or NO_NOTE
for (i = 0; i < 8; i++) if (buttons & (1 << i)) return sw_notes[i]
return NO_NOTE
```

### note_period

```c
// note_period(a0 = note 0..12) -> a0 = DAC period in ns for that note in the
// current octave. Note 12 is the C an octave up.
oct = octave
if (note == 12) { note = 0; oct++ }
return periods[note] >> oct
```

### update_note

```c
// update_note(a0 = note wanted now, or NO_NOTE)
if (note == cur_note) return
if (cur_note != NO_NOTE) draw_key(cur_note, not pressed)
cur_note = note
if (note == NO_NOTE) { releasing = 1; return }     // fade out
draw_key(note, pressed)
base_period = note_period(note); DAC.period = base_period
amp_step = 0; DAC.amplitude = 16; releasing = 0; env_timer = 0
DAC.status = 1
```

### update_envelope

```c
// update_envelope(): fade the note out in steps. The DAC only has six
// volumes (16, 8, 4, 2, 1, 0 = full .. 1/32), so step through them.
if (amp_step == SILENT) return
rate = releasing ? 3 : (envelope == PLUCK ? 12 : 0)     // frames per step
if (rate == 0) return                                   // HOLD: sustain
if (++env_timer < rate) return
env_timer = 0; amp_step++
if (amp_step == SILENT) DAC.status = 0
else DAC.amplitude = amp_values[amp_step]
```

### update_pitch

```c
// update_pitch(): pitch bend and vibrato from joystick 1.
// bend = X - centre (-16383..16384, small values ignored) moves up to
// +-2 semitones (12.5%); vibrato is a triangle wave (period 24 frames, about
// 4 Hz) whose depth is how far the stick is pushed up.
if (amp_step == SILENT) return
bend  = deadzone(JOY.X1 - 0x3FFF)
depth = deadzone(0x3FFF - JOY.Y1), or 0 if pushed down
lfo   = (lfo + 1) % 24;  tri = lfo < 12 ? lfo - 6 : 18 - lfo     // -6..6
offset = bend + tri * (depth >> 4)
period = base_period - ((base_period >> 9) * offset >> 8)
DAC.period = period            // positive offset = shorter period = higher
```

### deadzone

```c
// deadzone(a0 = joystick offset from centre) -> a0, or 0 if |a0| < 0x800
```

### load_wave

```c
// load_wave(a0 = waveform 0..4): copy its 32 samples into the DAC's table.
src = waves + wave * 128
for (i = 0; i < 32; i++) DAC.table[i] = src[i]
```

### set_wave

```c
// set_wave(a0 = waveform): remember it, load it into the DAC, redraw
```

### toggle_envelope

```c
// toggle_envelope(): HOLD <-> PLUCK
```

### change_octave

```c
// change_octave(a0 = -1 or +1): octave stays within 0..6 (C1..C7)
octave = clamp(octave + a0, 0, 6)
if a note is playing, retune it
```

### show_octave_leds

```c
// show_octave_leds(): blue LEDs = octave number (1..7) in binary
```

## Touch input

### key_at

```c
// key_at(a0 = x, a1 = y) -> a0 = note 0..12 under that point of the keyboard
if (y < BLACK_BOT)                       // black keys are only up top
    for n in black notes: if (key_x[n] <= x < key_x[n] + 18) return n
i = 0; while (i < 7 && x >= (i + 1) * 30) i++
return white_notes[i]
```

### control_touch

```c
// control_touch(a0 = x, a1 = y): a new touch above the keyboard
wave buttons (y 34..73): set_wave(x / 48)
status row (y 180..199): x < 36 octave down, 100 <= x < 140 octave up,
                         x >= 150 toggle the envelope
```

## Drawing

### draw_screen

```c
// draw_screen(): everything, from scratch
```

### draw_wave_buttons

```c
// draw_wave_buttons(): five 46x40 buttons at x = i*48 + 1, the chosen one orange
for (i = 0; i < 5; i++) {
    lcd_rect(i*48 + 1, 34, 46, 40, i == wave ? C_SELECTED : C_BUTTON)
    draw_string(wave_names + i*4, i*48 + 7, 46, C_TEXT, 3)
}
```

### draw_scope

```c
// draw_scope(): plot the 32 samples of the current waveform as bars around
// a centre line at y = 128 (2048 = centre; +-2047 -> about +-47 pixels).
clear the scope area
for (i = 0; i < 32; i++) {
    d = sample[i] - 2048
    h = (d >> 6) + (d >> 7)            // arithmetic shifts: d * 3/128
    if (h >= 0) lcd_rect(8 + 7i, 128 - h, 6, h + 1, C_SCOPE)
    else        lcd_rect(8 + 7i, 128, 6, 1 - h, C_SCOPE)
}
```

### draw_status

```c
// draw_status(): [-] OCT n [+]      [HOLD] or [PLUCK]
```

### draw_keyboard

```c
// draw_keyboard(): the key bed, then all 13 keys unpressed
for (n = 0; n <= 12; n++) draw_key(n, 0)       // white keys never cover black
```

### draw_key

```c
// draw_key(a0 = note 0..12, a1 = 1 pressed / 0 not)
// A black key is one rectangle. A white key is drawn as two rectangles, a
// full-width bottom and a narrower top that fits between its black
// neighbours, so it never paints over them.
if (key_black[n]) lcd_rect(key_x[n], 200, 18, 70, pressed ? C_BPRESSED : C_BLACKKEY)
else {
    colour = pressed ? C_PRESSED : C_WHITEKEY
    lcd_rect(key_x[n], 270, 29, 49, colour)
    lcd_rect(top_x[n], 200, top_w[n], 70, colour)
}
```

### update_roll

```c
// update_roll(): scroll the LED matrix piano roll one step left and put the
// sounding note (if any) in the right-hand column, higher notes higher up.
for each row r, for c in 0..6: roll[r][c] = roll[r][c+1]
for each row r: roll[r][7] = M_OFF
if (amp_step != SILENT) roll[note_row[last note]][7] = wave_colours[wave]
copy roll to the matrix and show it
```
