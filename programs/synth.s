; synth.s - a one-voice synthesizer for the ACS lab board's audio DAC.
;
; Controls
;   Touch the piano keys (bottom of the LCD) to play, one octave C to C.
;   SW1..SW8 also play C D E F G A B C (keyboard keys 1-8 in the emulator).
;   Touch SIN / SQR / TRI / SAW / ORG to pick the waveform (or press the
;   joystick 1 button to step through them).
;   Touch - / + to change octave; touch HOLD/PLUCK to change the envelope
;   (or press the joystick 2 button).
;   Joystick 1 left/right bends the pitch (up to 2 semitones); pushing it up
;   adds vibrato.
;   The LED matrix scrolls a piano roll of what you play; the blue LEDs show
;   the octave in binary.
;
; How the DAC works: it plays a 32-sample waveform table (12-bit, 2048 = 0)
; over and over. PERIOD (ns) is the time for the whole table, so the note's
; frequency is 1e9 / PERIOD. AMPLITUDE 16/8/4/2/1/0 scales it to 1, 1/2 ...
; 1/32. STATUS 1 plays, 0 stops. One note at a time.
;
; Assemble: riscasm -lk synth.kmd synth.s   (or ./build.sh synth)

FRAME_MS   EQU 10              ; main loop runs 100 times a second
KEY_TOP    EQU 200             ; keyboard occupies y 200..319
BLACK_BOT  EQU 270             ; black keys end here
NO_NOTE    EQU -1
SILENT     EQU 6               ; amp_step value meaning "DAC stopped"

; colours (RGB565)
C_BG       EQU 0x10A2
C_TITLE    EQU 0xFFE0
C_BUTTON   EQU 0x4208
C_SELECTED EQU 0xFD20
C_TEXT     EQU 0xFFFF
C_SCOPE_BG EQU 0x0000
C_SCOPE    EQU 0x07E0
C_MIDLINE  EQU 0x3186
C_WHITEKEY EQU 0xFFFF
C_BLACKKEY EQU 0x0000
C_PRESSED  EQU 0x867D
C_BPRESSED EQU 0x041F
C_KEYBED   EQU 0x2104

start:
        li    sp, 0xFFFC
        call  lcd_init
        la    a0, help_text
        call  uart_puts

        ; DAC: stopped, full amplitude, sine table loaded
        li    t0, DAC
        sw    zero, 8[t0]
        li    a0, 0
        call  load_wave

        la    t0, roll             ; piano roll starts dark
        li    t1, 64
        li    t2, M_OFF
start_roll:
        sw    t2, 0[t0]
        addi  t0, t0, 4
        addi  t1, t1, -1
        bne   t1, zero, start_roll

        call  draw_screen
        call  show_octave_leds
        li    a0, M_OFF
        call  matrix_fill
        call  matrix_show

; ------------------------------------------------------------ main loop ----
; Each frame:
;   note = key under the finger, or else the first SW held, or else none
;   handle one-shot touches on the controls and the joystick buttons
;   start / change / release the note, step the envelope, apply bend+vibrato
;   every 4th frame scroll the piano roll
main_loop:
        li    a0, FRAME_MS
        call  frame_start
        la    t0, frame_count
        lw    t1, 0[t0]
        addi  t1, t1, 1
        sw    t1, 0[t0]

        call  poll_buttons
        mv    s0, a0               ; s0 = buttons held
        mv    s1, a1               ; s1 = buttons just pressed

        li    s5, NO_NOTE          ; s5 = note to play this frame
        call  read_touch
        mv    s2, a0               ; s2 = touching?
        beq   s2, zero, main_no_touch
        li    t0, KEY_TOP
        blt   a2, t0, main_control_touch
        mv    a0, a1               ; touching the keyboard
        mv    a1, a2
        call  key_at
        mv    s5, a0
        j     main_touch_done
main_control_touch:                ; touching the top half: act once per touch
        la    t0, prev_touch
        lw    t0, 0[t0]
        bne   t0, zero, main_touch_done
        mv    a0, a1
        mv    a1, a2
        call  control_touch
        j     main_touch_done
main_no_touch:
main_touch_done:
        la    t0, prev_touch
        sw    s2, 0[t0]

        ; no key touched: first switch held, SW1 first
        li    t0, NO_NOTE
        bne   s5, t0, main_have_note
        mv    a0, s0
        call  switch_note
        mv    s5, a0
main_have_note:

        ; joystick buttons (once per press)
        andi  t0, s1, 0x100
        beq   t0, zero, main_no_j1
        la    t0, wave
        lw    a0, 0[t0]
        addi  a0, a0, 1
        li    t1, 5
        blt   a0, t1, main_wave_ok
        li    a0, 0
main_wave_ok:
        call  set_wave
main_no_j1:
        andi  t0, s1, 0x200
        beq   t0, zero, main_no_j2
        call  toggle_envelope
main_no_j2:

        mv    a0, s5
        call  update_note
        call  update_envelope
        call  update_pitch

        la    t0, frame_count
        lw    t0, 0[t0]
        andi  t0, t0, 3
        bne   t0, zero, main_no_roll
        call  update_roll
main_no_roll:

        call  frame_wait
        j     main_loop

; ============================================================ the sound ====

; switch_note(a0 = buttons held) -> a0 = note for the first SW held, or NO_NOTE
;   for (i = 0; i < 8; i++) if (buttons & (1 << i)) return sw_notes[i]
;   return NO_NOTE
switch_note:
        la    t0, sw_notes
        li    t1, 8                ; switches left to check
switch_note_loop:
        andi  t2, a0, 1
        bne   t2, zero, switch_note_found
        li    t2, 1
        srl   a0, a0, t2           ; next switch into bit 0
        addi  t0, t0, 4
        addi  t1, t1, -1
        bne   t1, zero, switch_note_loop
        li    a0, NO_NOTE
        ret
switch_note_found:
        lw    a0, 0[t0]
        ret

; note_period(a0 = note 0..12) -> a0 = DAC period in ns for that note in the
; current octave. Note 12 is the C an octave up.
;   oct = octave
;   if (note == 12) { note = 0; oct++ }
;   return periods[note] >> oct
note_period:
        la    t0, octave
        lw    t1, 0[t0]
        li    t2, 12
        blt   a0, t2, note_period_lookup
        li    a0, 0
        addi  t1, t1, 1
note_period_lookup:
        add   a0, a0, a0
        add   a0, a0, a0           ; note * 4
        la    t0, periods
        add   t0, t0, a0
        lw    a0, 0[t0]
        srl   a0, a0, t1           ; one octave up halves the period
        ret

; update_note(a0 = note wanted now, or NO_NOTE)
;   if (note == cur_note) return
;   if (cur_note != NO_NOTE) draw_key(cur_note, not pressed)
;   cur_note = note
;   if (note == NO_NOTE) { releasing = 1; return }     ; fade out
;   draw_key(note, pressed)
;   base_period = note_period(note); DAC.period = base_period
;   amp_step = 0; DAC.amplitude = 16; releasing = 0; env_timer = 0
;   DAC.status = 1
update_note:
        addi  sp, sp, -8
        sw    ra, 4[sp]
        sw    s0, 0[sp]
        mv    s0, a0               ; s0 = new note
        la    t0, cur_note
        lw    t1, 0[t0]
        beq   s0, t1, update_note_done
        li    t2, NO_NOTE
        beq   t1, t2, update_note_set
        mv    a0, t1               ; un-highlight the old key
        li    a1, 0
        call  draw_key
update_note_set:
        la    t0, cur_note
        sw    s0, 0[t0]
        li    t2, NO_NOTE
        bne   s0, t2, update_note_on
        la    t0, releasing        ; key let go: let the envelope fade it
        li    t1, 1
        sw    t1, 0[t0]
        j     update_note_done
update_note_on:
        mv    a0, s0
        li    a1, 1
        call  draw_key
        mv    a0, s0
        call  note_period
        la    t0, base_period
        sw    a0, 0[t0]
        li    t0, DAC
        sw    a0, 0[t0]            ; period
        li    t1, 16
        sw    t1, 4[t0]            ; full amplitude
        li    t1, 1
        sw    t1, 8[t0]            ; play
        la    t0, amp_step
        sw    zero, 0[t0]
        la    t0, releasing
        sw    zero, 0[t0]
        la    t0, env_timer
        sw    zero, 0[t0]
update_note_done:
        lw    s0, 0[sp]
        lw    ra, 4[sp]
        addi  sp, sp, 8
        ret

; update_envelope(): fade the note out in steps. The DAC only has six
; volumes (16, 8, 4, 2, 1, 0 = full .. 1/32), so step through them.
;   if (amp_step == SILENT) return
;   rate = releasing ? 3 : (envelope == PLUCK ? 12 : 0)     ; frames per step
;   if (rate == 0) return                                   ; HOLD: sustain
;   if (++env_timer < rate) return
;   env_timer = 0; amp_step++
;   if (amp_step == SILENT) DAC.status = 0
;   else DAC.amplitude = amp_values[amp_step]
update_envelope:
        la    t0, amp_step
        lw    t1, 0[t0]
        li    t2, SILENT
        beq   t1, t2, update_envelope_done
        li    t3, 3                ; release rate
        la    t4, releasing
        lw    t4, 0[t4]
        bne   t4, zero, update_envelope_tick
        la    t4, envelope
        lw    t4, 0[t4]
        beq   t4, zero, update_envelope_done   ; HOLD and key still down
        li    t3, 12               ; pluck: slower decay while held
update_envelope_tick:
        la    t4, env_timer
        lw    t5, 0[t4]
        addi  t5, t5, 1
        sw    t5, 0[t4]
        blt   t5, t3, update_envelope_done
        sw    zero, 0[t4]
        addi  t1, t1, 1            ; next volume step
        sw    t1, 0[t0]
        li    t0, DAC
        bne   t1, t2, update_envelope_amp
        sw    zero, 8[t0]          ; faded out: stop
        ret
update_envelope_amp:
        add   t1, t1, t1
        add   t1, t1, t1
        la    t3, amp_values
        add   t3, t3, t1
        lw    t3, 0[t3]
        sw    t3, 4[t0]
update_envelope_done:
        ret

; update_pitch(): pitch bend and vibrato from joystick 1.
; bend = X - centre (-16383..16384, small values ignored) moves up to
; +-2 semitones (12.5%); vibrato is a triangle wave (period 24 frames, about
; 4 Hz) whose depth is how far the stick is pushed up.
;   if (amp_step == SILENT) return
;   bend  = deadzone(JOY.X1 - 0x3FFF)
;   depth = deadzone(0x3FFF - JOY.Y1), or 0 if pushed down
;   lfo   = (lfo + 1) % 24;  tri = lfo < 12 ? lfo - 6 : 18 - lfo     ; -6..6
;   offset = bend + tri * (depth >> 4)
;   period = base_period - ((base_period >> 9) * offset >> 8)
;   DAC.period = period            ; positive offset = shorter period = higher
update_pitch:
        addi  sp, sp, -8
        sw    ra, 4[sp]
        sw    s0, 0[sp]
        la    t0, amp_step
        lw    t0, 0[t0]
        li    t1, SILENT
        beq   t0, t1, update_pitch_done
        li    t0, JOYSTICK
        lw    t1, 0[t0]            ; X1
        lw    t2, 4[t0]            ; Y1
        li    t3, 0x3FFF
        sub   s0, t1, t3           ; s0 = bend
        mv    a0, s0
        call  deadzone
        mv    s0, a0
        li    t0, JOYSTICK
        lw    t2, 4[t0]
        li    t3, 0x3FFF
        sub   a0, t3, t2           ; up = positive
        call  deadzone
        bge   a0, zero, update_pitch_depth
        li    a0, 0                ; pushed down: no vibrato
update_pitch_depth:
        li    t1, 4
        sra   a1, a0, t1           ; a1 = depth >> 4 (0..1023)
        la    t0, lfo
        lw    t1, 0[t0]
        addi  t1, t1, 1
        li    t2, 24
        blt   t1, t2, update_pitch_lfo
        li    t1, 0
update_pitch_lfo:
        sw    t1, 0[t0]
        li    t2, 12
        blt   t1, t2, update_pitch_rise
        li    t2, 18
        sub   a0, t2, t1           ; falling half: 18 - lfo
        j     update_pitch_tri
update_pitch_rise:
        addi  a0, t1, -6           ; rising half: lfo - 6
update_pitch_tri:
        call  mul                  ; a0 = tri * depth
        add   s0, s0, a0           ; s0 = offset
        la    t0, base_period
        lw    a0, 0[t0]
        li    t1, 9
        srl   a0, a0, t1           ; base >> 9
        mv    a1, s0
        call  mul
        li    t1, 8
        sra   a0, a0, t1           ; change in period
        la    t0, base_period
        lw    t1, 0[t0]
        sub   t1, t1, a0
        li    t0, DAC
        sw    t1, 0[t0]
update_pitch_done:
        lw    s0, 0[sp]
        lw    ra, 4[sp]
        addi  sp, sp, 8
        ret

; deadzone(a0 = joystick offset from centre) -> a0, or 0 if |a0| < 0x800
deadzone:
        li    t0, 0x800
        bge   a0, t0, deadzone_keep
        li    t0, -0x800
        ble   a0, t0, deadzone_keep
        li    a0, 0
deadzone_keep:
        ret

; load_wave(a0 = waveform 0..4): copy its 32 samples into the DAC's table.
;   src = waves + wave * 128
;   for (i = 0; i < 32; i++) DAC.table[i] = src[i]
load_wave:
        li    t1, 7
        sll   t0, a0, t1           ; wave * 128 bytes
        la    t1, waves
        add   t0, t0, t1           ; t0 = source
        li    t1, DAC
        addi  t1, t1, 0x100        ; t1 = destination
        li    t2, 32
load_wave_loop:
        lw    t3, 0[t0]
        sw    t3, 0[t1]
        addi  t0, t0, 4
        addi  t1, t1, 4
        addi  t2, t2, -1
        bne   t2, zero, load_wave_loop
        ret

; set_wave(a0 = waveform): remember it, load it into the DAC, redraw
set_wave:
        addi  sp, sp, -4
        sw    ra, 0[sp]
        la    t0, wave
        sw    a0, 0[t0]
        call  load_wave
        call  draw_wave_buttons
        call  draw_scope
        lw    ra, 0[sp]
        addi  sp, sp, 4
        ret

; toggle_envelope(): HOLD <-> PLUCK
toggle_envelope:
        addi  sp, sp, -4
        sw    ra, 0[sp]
        la    t0, envelope
        lw    t1, 0[t0]
        xori  t1, t1, 1
        sw    t1, 0[t0]
        call  draw_status
        lw    ra, 0[sp]
        addi  sp, sp, 4
        ret

; change_octave(a0 = -1 or +1): octave stays within 0..6 (C1..C7)
;   octave = clamp(octave + a0, 0, 6)
;   if a note is playing, retune it
change_octave:
        addi  sp, sp, -4
        sw    ra, 0[sp]
        la    t0, octave
        lw    t1, 0[t0]
        add   t1, t1, a0
        blt   t1, zero, change_octave_done
        li    t2, 6
        bgt   t1, t2, change_octave_done
        sw    t1, 0[t0]
        la    t0, cur_note
        lw    a0, 0[t0]
        li    t1, NO_NOTE
        beq   a0, t1, change_octave_draw
        call  note_period
        la    t0, base_period
        sw    a0, 0[t0]
change_octave_draw:
        call  draw_status
        call  show_octave_leds
change_octave_done:
        lw    ra, 0[sp]
        addi  sp, sp, 4
        ret

; show_octave_leds(): blue LEDs = octave number (1..7) in binary
show_octave_leds:
        addi  sp, sp, -4
        sw    ra, 0[sp]
        la    t0, octave
        lw    a0, 0[t0]
        addi  a0, a0, 1
        call  set_leds
        lw    ra, 0[sp]
        addi  sp, sp, 4
        ret

; ========================================================= touch input =====

; key_at(a0 = x, a1 = y) -> a0 = note 0..12 under that point of the keyboard
;   if (y < BLACK_BOT)                       ; black keys are only up top
;       for n in black notes: if (key_x[n] <= x < key_x[n] + 18) return n
;   i = 0; while (i < 7 && x >= (i + 1) * 30) i++
;   return white_notes[i]
key_at:
        li    t0, BLACK_BOT
        bge   a1, t0, key_at_white
        la    t1, black_notes
        li    t2, 5                ; five black keys
key_at_black:
        lw    t3, 0[t1]            ; t3 = note number
        add   t4, t3, t3
        add   t4, t4, t4
        la    t5, key_x
        add   t5, t5, t4
        lw    t5, 0[t5]            ; t5 = left edge
        blt   a0, t5, key_at_next
        addi  t5, t5, 18
        bge   a0, t5, key_at_next
        mv    a0, t3
        ret
key_at_next:
        addi  t1, t1, 4
        addi  t2, t2, -1
        bne   t2, zero, key_at_black
key_at_white:
        li    t0, 0                ; i
        li    t1, 30               ; right edge of key i
        li    t2, 7
key_at_white_loop:
        bge   t0, t2, key_at_white_found
        blt   a0, t1, key_at_white_found
        addi  t0, t0, 1
        addi  t1, t1, 30
        j     key_at_white_loop
key_at_white_found:
        add   t0, t0, t0
        add   t0, t0, t0
        la    t1, white_notes
        add   t1, t1, t0
        lw    a0, 0[t1]
        ret

; control_touch(a0 = x, a1 = y): a new touch above the keyboard
;   wave buttons (y 34..73): set_wave(x / 48)
;   status row (y 180..199): x < 36 octave down, 100 <= x < 140 octave up,
;                            x >= 150 toggle the envelope
control_touch:
        addi  sp, sp, -4
        sw    ra, 0[sp]
        li    t0, 34
        blt   a1, t0, control_touch_done
        li    t0, 74
        bge   a1, t0, control_touch_status
        li    t0, 0                ; wave = how many 48s fit in x
        li    t1, 48
control_touch_wave:
        blt   a0, t1, control_touch_set_wave
        addi  t0, t0, 1
        addi  t1, t1, 48
        j     control_touch_wave
control_touch_set_wave:
        li    t1, 4
        ble   t0, t1, control_touch_wave_ok
        mv    t0, t1
control_touch_wave_ok:
        mv    a0, t0
        call  set_wave
        j     control_touch_done
control_touch_status:
        li    t0, 180
        blt   a1, t0, control_touch_done
        li    t0, 36
        bge   a0, t0, control_touch_not_down
        li    a0, -1
        call  change_octave
        j     control_touch_done
control_touch_not_down:
        li    t0, 100
        blt   a0, t0, control_touch_done
        li    t0, 140
        bge   a0, t0, control_touch_not_up
        li    a0, 1
        call  change_octave
        j     control_touch_done
control_touch_not_up:
        li    t0, 150
        blt   a0, t0, control_touch_done
        call  toggle_envelope
control_touch_done:
        lw    ra, 0[sp]
        addi  sp, sp, 4
        ret

; ============================================================== drawing ====

; draw_screen(): everything, from scratch
draw_screen:
        addi  sp, sp, -4
        sw    ra, 0[sp]
        li    a0, C_BG
        call  lcd_clear
        la    a0, title_text
        li    a1, 67
        li    a2, 8
        li    a3, C_TITLE
        li    a4, 3
        call  draw_string
        call  draw_wave_buttons
        call  draw_scope
        call  draw_status
        call  draw_keyboard
        lw    ra, 0[sp]
        addi  sp, sp, 4
        ret

; draw_wave_buttons(): five 46x40 buttons at x = i*48 + 1, the chosen one orange
;   for (i = 0; i < 5; i++) {
;       lcd_rect(i*48 + 1, 34, 46, 40, i == wave ? C_SELECTED : C_BUTTON)
;       draw_string(wave_names + i*4, i*48 + 7, 46, C_TEXT, 3)
;   }
draw_wave_buttons:
        addi  sp, sp, -16
        sw    ra, 12[sp]
        sw    s0, 8[sp]
        sw    s1, 4[sp]
        sw    s2, 0[sp]
        li    s0, 0                ; s0 = i
        li    s1, 1                ; s1 = x
        la    s2, wave_names       ; s2 = name of button i
draw_wave_buttons_loop:
        la    t0, wave
        lw    t0, 0[t0]
        li    a4, C_BUTTON
        bne   t0, s0, draw_wave_buttons_colour
        li    a4, C_SELECTED
draw_wave_buttons_colour:
        mv    a0, s1
        li    a1, 34
        li    a2, 46
        li    a3, 40
        call  lcd_rect
        mv    a0, s2
        addi  a1, s1, 6
        li    a2, 46
        li    a3, C_TEXT
        li    a4, 3
        call  draw_string
        addi  s0, s0, 1
        addi  s1, s1, 48
        addi  s2, s2, 4            ; names are 3 letters + 0 = one word each
        li    t0, 5
        blt   s0, t0, draw_wave_buttons_loop
        lw    s2, 0[sp]
        lw    s1, 4[sp]
        lw    s0, 8[sp]
        lw    ra, 12[sp]
        addi  sp, sp, 16
        ret

; draw_scope(): plot the 32 samples of the current waveform as bars around
; a centre line at y = 128 (2048 = centre; +-2047 -> about +-47 pixels).
;   clear the scope area
;   for (i = 0; i < 32; i++) {
;       d = sample[i] - 2048
;       h = (d >> 6) + (d >> 7)            ; arithmetic shifts: d * 3/128
;       if (h >= 0) lcd_rect(8 + 7i, 128 - h, 6, h + 1, C_SCOPE)
;       else        lcd_rect(8 + 7i, 128, 6, 1 - h, C_SCOPE)
;   }
draw_scope:
        addi  sp, sp, -16
        sw    ra, 12[sp]
        sw    s0, 8[sp]
        sw    s1, 4[sp]
        sw    s2, 0[sp]
        li    a0, 0
        li    a1, 78
        li    a2, 240
        li    a3, 100
        li    a4, C_SCOPE_BG
        call  lcd_rect
        li    a0, 4
        li    a1, 128
        li    a2, 232
        li    a3, 1
        li    a4, C_MIDLINE
        call  lcd_rect
        la    t0, wave
        lw    t0, 0[t0]
        li    t1, 7
        sll   t0, t0, t1
        la    s0, waves
        add   s0, s0, t0           ; s0 = pointer to the samples
        li    s1, 8                ; s1 = x
        li    s2, 32               ; s2 = samples left
draw_scope_loop:
        lw    t0, 0[s0]
        addi  t0, t0, -2048        ; d
        li    t1, 6
        sra   t2, t0, t1
        li    t1, 7
        sra   t3, t0, t1
        add   t2, t2, t3           ; h
        mv    a0, s1
        li    a2, 6
        li    a4, C_SCOPE
        blt   t2, zero, draw_scope_below
        li    a1, 128
        sub   a1, a1, t2
        addi  a3, t2, 1
        j     draw_scope_bar
draw_scope_below:
        li    a1, 128
        li    a3, 1
        sub   a3, a3, t2
draw_scope_bar:
        call  lcd_rect
        addi  s0, s0, 4
        addi  s1, s1, 7
        addi  s2, s2, -1
        bne   s2, zero, draw_scope_loop
        lw    s2, 0[sp]
        lw    s1, 4[sp]
        lw    s0, 8[sp]
        lw    ra, 12[sp]
        addi  sp, sp, 16
        ret

; draw_status(): [-] OCT n [+]      [HOLD] or [PLUCK]
draw_status:
        addi  sp, sp, -4
        sw    ra, 0[sp]
        li    a0, 0                ; clear the row
        li    a1, 180
        li    a2, 240
        li    a3, 18
        li    a4, C_BG
        call  lcd_rect
        li    a0, 2                ; [-]
        li    a2, 34
        li    a4, C_BUTTON
        call  lcd_rect
        li    a0, 102              ; [+]
        call  lcd_rect
        li    a0, 150              ; envelope button
        li    a2, 88
        call  lcd_rect
        li    a0, 45               ; '-'
        li    a1, 15
        li    a2, 184
        li    a3, C_TEXT
        li    a4, 2
        call  draw_char
        li    a0, 43               ; '+'  (draw_char changes a0-a4, so set them all)
        li    a1, 115
        li    a2, 184
        li    a3, C_TEXT
        li    a4, 2
        call  draw_char
        la    a0, oct_text
        li    a1, 44
        li    a2, 184
        li    a3, C_TITLE
        li    a4, 2
        call  draw_string          ; returns x after "OCT "
        mv    a1, a0
        la    t0, octave
        lw    a0, 0[t0]
        addi  a0, a0, 1            ; octave 3 shows as 4: C4 is middle C
        li    a2, 184
        li    a3, C_TITLE
        li    a4, 2
        call  draw_number
        la    a0, hold_text
        li    a1, 179
        la    t0, envelope
        lw    t0, 0[t0]
        beq   t0, zero, draw_status_env
        la    a0, pluck_text
        li    a1, 175
draw_status_env:
        li    a2, 184
        li    a3, C_TEXT
        li    a4, 2
        call  draw_string
        lw    ra, 0[sp]
        addi  sp, sp, 4
        ret

; draw_keyboard(): the key bed, then all 13 keys unpressed
;   for (n = 0; n <= 12; n++) draw_key(n, 0)       ; white keys never cover black
draw_keyboard:
        addi  sp, sp, -8
        sw    ra, 4[sp]
        sw    s0, 0[sp]
        li    a0, 0
        li    a1, KEY_TOP
        li    a2, 240
        li    a3, 120
        li    a4, C_KEYBED
        call  lcd_rect
        li    s0, 0
draw_keyboard_loop:
        mv    a0, s0
        li    a1, 0
        call  draw_key
        addi  s0, s0, 1
        li    t0, 13
        blt   s0, t0, draw_keyboard_loop
        lw    s0, 0[sp]
        lw    ra, 4[sp]
        addi  sp, sp, 8
        ret

; draw_key(a0 = note 0..12, a1 = 1 pressed / 0 not)
; A black key is one rectangle. A white key is drawn as two rectangles, a
; full-width bottom and a narrower top that fits between its black
; neighbours, so it never paints over them.
;   if (key_black[n]) lcd_rect(key_x[n], 200, 18, 70, pressed ? C_BPRESSED : C_BLACKKEY)
;   else {
;       colour = pressed ? C_PRESSED : C_WHITEKEY
;       lcd_rect(key_x[n], 270, 29, 49, colour)
;       lcd_rect(top_x[n], 200, top_w[n], 70, colour)
;   }
draw_key:
        addi  sp, sp, -8
        sw    ra, 4[sp]
        sw    s0, 0[sp]
        add   s0, a0, a0
        add   s0, s0, s0           ; s0 = note * 4 (table offset)
        la    t0, key_black
        add   t0, t0, s0
        lw    t0, 0[t0]
        beq   t0, zero, draw_key_white
        li    a4, C_BLACKKEY
        beq   a1, zero, draw_key_black_colour
        li    a4, C_BPRESSED
draw_key_black_colour:
        la    t0, key_x
        add   t0, t0, s0
        lw    a0, 0[t0]
        li    a1, KEY_TOP
        li    a2, 18
        li    a3, 70
        call  lcd_rect
        j     draw_key_done
draw_key_white:
        li    a4, C_WHITEKEY
        beq   a1, zero, draw_key_white_colour
        li    a4, C_PRESSED
draw_key_white_colour:
        la    t0, key_x
        add   t0, t0, s0
        lw    a0, 0[t0]
        li    a1, BLACK_BOT
        li    a2, 29
        li    a3, 49
        call  lcd_rect             ; bottom part (a4 kept)
        la    t0, top_x
        add   t0, t0, s0
        lw    a0, 0[t0]
        la    t0, top_w
        add   t0, t0, s0
        lw    a2, 0[t0]
        li    a1, KEY_TOP
        li    a3, 70
        call  lcd_rect             ; top part
draw_key_done:
        lw    s0, 0[sp]
        lw    ra, 4[sp]
        addi  sp, sp, 8
        ret

; update_roll(): scroll the LED matrix piano roll one step left and put the
; sounding note (if any) in the right-hand column, higher notes higher up.
;   for each row r, for c in 0..6: roll[r][c] = roll[r][c+1]
;   for each row r: roll[r][7] = M_OFF
;   if (amp_step != SILENT) roll[note_row[last note]][7] = wave_colours[wave]
;   copy roll to the matrix and show it
update_roll:
        addi  sp, sp, -4
        sw    ra, 0[sp]
        la    t0, roll             ; scroll: every pixel takes its right neighbour
        li    t1, 63               ; 63 moves; pixel 7 of each row gets row+1's
        li    t3, M_OFF            ; pixel 0, fixed below
update_roll_shift:
        lw    t2, 4[t0]
        sw    t2, 0[t0]
        addi  t0, t0, 4
        addi  t1, t1, -1
        bne   t1, zero, update_roll_shift
        la    t0, roll             ; clear column 7
        addi  t0, t0, 28
        li    t1, 8
update_roll_clear:
        sw    t3, 0[t0]
        addi  t0, t0, 32
        addi  t1, t1, -1
        bne   t1, zero, update_roll_clear
        la    t0, amp_step
        lw    t0, 0[t0]
        li    t1, SILENT
        beq   t0, t1, update_roll_copy
        la    t0, last_note
        la    t1, cur_note
        lw    t1, 0[t1]
        li    t2, NO_NOTE
        beq   t1, t2, update_roll_last
        sw    t1, 0[t0]            ; remember the note for the release
update_roll_last:
        lw    t1, 0[t0]
        add   t1, t1, t1
        add   t1, t1, t1
        la    t2, note_row
        add   t2, t2, t1
        lw    t2, 0[t2]            ; t2 = row 0..7
        li    t1, 5
        sll   t2, t2, t1           ; row * 32 bytes
        la    t1, roll
        add   t1, t1, t2
        la    t2, wave
        lw    t2, 0[t2]
        add   t2, t2, t2
        add   t2, t2, t2
        la    t3, wave_colours
        add   t3, t3, t2
        lw    t3, 0[t3]
        sw    t3, 28[t1]
update_roll_copy:
        call  matrix_wait
        la    t1, roll
        li    t0, MATRIX
        addi  t0, t0, 0x100
        li    t2, 64
update_roll_copy_loop:
        lw    t3, 0[t1]
        sw    t3, 0[t0]
        addi  t0, t0, 4
        addi  t1, t1, 4
        addi  t2, t2, -1
        bne   t2, zero, update_roll_copy_loop
        call  matrix_show
        lw    ra, 0[sp]
        addi  sp, sp, 4
        ret

; ================================================================ data =====
        ALIGN
wave:           DEFW  0            ; 0 sine, 1 square, 2 triangle, 3 saw, 4 organ
octave:         DEFW  3            ; 0..6; periods >> octave, 3 = middle C
envelope:       DEFW  0            ; 0 HOLD, 1 PLUCK
cur_note:       DEFW  -1           ; note being held, or NO_NOTE
last_note:      DEFW  0            ; last note held (shown while it fades)
base_period:    DEFW  0            ; period before bend / vibrato
amp_step:       DEFW  6            ; index into amp_values, 6 = SILENT
releasing:      DEFW  0
env_timer:      DEFW  0
lfo:            DEFW  0
prev_touch:     DEFW  0
frame_count:    DEFW  0
amp_values:     DEFW  16, 8, 4, 2, 1, 0
sw_notes:       DEFW  0, 2, 4, 5, 7, 9, 11, 12      ; SW1..SW8 = C D E F G A B C
white_notes:    DEFW  0, 2, 4, 5, 7, 9, 11, 12
black_notes:    DEFW  1, 3, 6, 8, 10
; per note C C# D D# E F F# G G# A A# B C
key_black:      DEFW  0, 1, 0, 1, 0, 0, 1, 0, 1, 0, 1, 0, 0
key_x:          DEFW  0, 21, 30, 51, 60, 90, 111, 120, 141, 150, 171, 180, 210
top_x:          DEFW  0, 0, 39, 0, 69, 90, 0, 129, 0, 159, 0, 189, 210
top_w:          DEFW  21, 0, 12, 0, 21, 21, 0, 12, 0, 12, 0, 21, 29
note_row:       DEFW  7, 7, 6, 6, 5, 4, 4, 3, 3, 2, 2, 1, 0
wave_colours:   DEFW  M_GREEN, M_RED, M_CYAN, M_YELLOW, M_MAGENTA
roll:           DEFS  256          ; 64 words: the piano roll picture
title_text:     DEFB  "LAB SYNTH", 0
                ALIGN
wave_names:     DEFB  "SIN", 0, "SQR", 0, "TRI", 0, "SAW", 0, "ORG", 0
oct_text:       DEFB  "OCT ", 0
hold_text:      DEFB  "HOLD", 0
pluck_text:     DEFB  "PLUCK", 0
help_text:      DEFB  "Lab synth: touch the keys or hold SW1-8 to play.", 13, 10
                DEFB  "Joystick 1: left/right bends, up adds vibrato. J1 button = waveform,", 13, 10
                DEFB  "J2 button = HOLD/PLUCK. Touch - / + for the octave.", 13, 10, 0

        INCLUDE synth_tables.s
        INCLUDE lib.s
