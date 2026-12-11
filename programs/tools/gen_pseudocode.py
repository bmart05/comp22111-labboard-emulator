#!/usr/bin/env python3
"""Collect the pseudocode comments of each program into programs/pseudocode/<name>.md.

Every function in the .s files has a comment block with C-like pseudocode just
above its label. This script gathers them per program, in source order, along
with the program's header notes, its constants and its data, so a program can
be read as one piece of pseudocode. The main flow of each game is written out
by hand below (MAIN), since that part of the source has inline comments only.

    python3 tools/gen_pseudocode.py           every .s file in programs/
    python3 tools/gen_pseudocode.py snake     just snake.s
"""
import re
import sys
from pathlib import Path

PROGRAMS = Path(__file__).resolve().parent.parent
OUT = PROGRAMS / "pseudocode"
SKIP = {"font", "synth_tables"}        # tables only, no code

DIVIDER = re.compile(r"^;\s*[-=]{3,}\s*(.*?)\s*[-=]*\s*$")
LABEL = re.compile(r"^([A-Za-z_][A-Za-z0-9_]*):")
EQU = re.compile(r"^([A-Za-z_]\w*)\s+EQU\s+([^;]+?)\s*(?:;\s*(.*))?$")
DATA = re.compile(r"^(?:([A-Za-z_]\w*):)?\s*(DEFW|DEFB|DEFS)\s+(.+)$")

# Hand-written main flow per program: what start: and the game loop do.
MAIN = {
"synth": """\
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
    }""",

"snake": """\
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
    goto new_game""",

"pong": """\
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
    goto new_match""",

"g2048": """\
start:
    sp = 0xFFFC
    lcd_init();  lcd_clear(C_BG)
    draw_string("2048", 60, 100, C_TITLE, 8)
    draw_string("PRESS A BUTTON", 37, 200, C_DARK, 3)
    wait_for_button()

new_game:
    setup_game()
    forever {                             // game_loop, FRAME_MS = 15 ms
        frame_start(FRAME_MS)
        dir = read_move()                 // 0 up, 1 right, 2 down, 3 left, or -1
        if (dir >= 0 && do_move(dir)) {   // do_move returns 1 if anything moved
            spawn_tile()
            draw_board();  draw_score()
            check_won()
            if (!can_move()) {            // board full and no merges left
                banner("GAME OVER")
                goto new_game
            }
        }
        frame_wait()
    }""",
}


def strip(line):
    """'; text' -> 'text', keeping the indentation after the first space."""
    s = line[1:]
    return s[1:] if s.startswith(" ") else s


def data_line(name, kind, args, comment, prev):
    """One data definition as C. prev is the open multi-line item, if any."""
    args = args.strip()
    c = f"  // {comment}" if comment else ""
    if kind == "DEFS":
        n = int(args, 0)
        return f"int  {name}[{n // 4}];{c}" if n % 4 == 0 else f"char {name}[{n}];{c}"
    if kind == "DEFB":
        parts = re.findall(r'"[^"]*"|[^,\s]+', args)
        if name and parts and parts[-1] == "0" and all(p.startswith('"') or p in ("13", "10") for p in parts[:-1]) \
                and parts.count("0") == 1:
            text = "".join(p[1:-1] if p.startswith('"') else ("\\r" if p == "13" else "\\n") for p in parts[:-1])
            return f'char {name}[] = "{text}";{c}'
        m = re.fullmatch(r'("(?:[^"\\]|\\.)*")\s*,\s*0', args)
        if m and name:
            return f"char {name}[] = {m.group(1)};{c}"
        return (f"char {name}[] = {{ {args} }};{c}" if name else f"               {{ {args} }}{c}")
    vals = [v.strip() for v in args.split(",")]
    if name and len(vals) == 1:
        return f"int  {name} = {vals[0]};{c}"
    if name:
        return f"int  {name}[] = {{ {', '.join(vals)} }};{c}"
    return f"                 {', '.join(vals)}{c}"


def parse(path):
    lines = path.read_text().splitlines()
    header, constants, data, sections = [], [], [], []
    i = 0
    while i < len(lines) and lines[i].startswith(";"):
        header.append(strip(lines[i]))
        i += 1
    while header and not header[-1].strip():
        header.pop()

    section = {"title": None, "notes": [], "funcs": []}
    sections.append(section)
    in_data = False
    block = []          # the comment lines just seen
    block_closed = False  # a blank line followed the block
    pending_comment = None

    for raw in lines[i:]:
        line = raw.rstrip()
        m = DIVIDER.match(line)
        if m:
            title = m.group(1).strip(" -=")
            in_data = title.lower() == "data"
            section = {"title": title or None, "notes": [], "funcs": []}
            sections.append(section)
            block, block_closed = [], False
            continue
        if line.startswith(";"):
            if block_closed:
                block, block_closed = [], False
            block.append(strip(line))
            continue
        if not line.strip():
            if block:
                if not section["funcs"] and not section["notes"] and not in_data:
                    section["notes"] = block
                    block = []
                else:
                    block_closed = True
            continue

        m = EQU.match(line)
        if m:
            name, val, com = m.groups()
            if block and not in_data:
                constants.append(("comment", " ".join(b.strip() for b in block)))
            constants.append((name, val.strip(), com or ""))
            block, block_closed = [], False
            continue

        dm = DATA.match(line.strip()) if not LABEL.match(line) or "DEF" in line else None
        if in_data or (dm and LABEL.match(line)):
            if block:
                for b in block:
                    data.append(f"// {b}")
                block = []
            s = line.strip()
            if s.startswith("ALIGN"):
                continue
            if s.startswith("INCLUDE"):
                continue
            code, _, com = s.partition(";")
            dm = DATA.match(code.strip())
            if dm:
                name, kind, args = dm.groups()
                if name is None and data and isinstance(data[-1], list):
                    data[-1][2] += ", " + args.strip()     # continuation line
                else:
                    data.append([name, kind, args.strip(), com.strip()])
            continue

        lm = LABEL.match(line)
        if lm and block and not block_closed:
            section["funcs"].append((lm.group(1), block))
        elif lm and block and block_closed and not section["notes"]:
            section["notes"] = block
        block, block_closed = [], False

    data = [d if isinstance(d, str) else data_line(*d, None) for d in data]
    return header, constants, data, [s for s in sections if s["funcs"] or s["notes"]]


def as_c(block):
    """A function's comment block as C: prose lines become // comments, the
    indented pseudocode loses its indent and its ; comments become //."""
    out = []
    for l in block:
        if not l.strip():
            out.append("")
        elif l.startswith("  "):
            code = l[2:]
            m = re.match(r"^(.*?\S)(\s+);\s?(.*)$", code)
            out.append(f"{m.group(1)}{m.group(2)}// {m.group(3)}" if m else code)
        else:
            out.append("// " + l)
    return out


def fence(lines, lang="c"):
    return [f"```{lang}"] + [l.rstrip() for l in lines] + ["```", ""]


def render(name):
    src = PROGRAMS / f"{name}.s"
    header, constants, data, sections = parse(src)
    out = [f"# {name}.s as pseudocode", "",
           f"Collected from the comments in [`{name}.s`](../{name}.s) by "
           "`tools/gen_pseudocode.py`. Each block below is the comment above a "
           "function, so it says what that function does; the assembly does the "
           "same thing a register at a time.", ""]
    if name != "lib":
        out += ["Library routines (`lcd_rect`, `draw_string`, `rand_below`, "
                "`frame_start` ...) are in [lib.md](lib.md).", ""]

    out += ["## Overview", ""] + fence(header, "text")

    if constants:
        out += ["## Constants", ""]
        body = []
        for c in constants:
            if c[0] == "comment":
                body.append(f"// {c[1]}")
            else:
                n, v, com = c
                body.append(f"#define {n:<10} {v}" + (f"   // {com}" if com else ""))
        out += fence(body)

    if data:
        out += ["## Data", "",
                "Globals live in memory after the code (`int` = one 32-bit word, "
                "`DEFW`; `char` = bytes, `DEFB`).", ""]
        out += fence(data)

    main = MAIN.get(name)
    if main:
        out += ["## Main flow", ""] + fence(main.splitlines())

    seen_main_divider = main is None
    for s in sections:
        if not seen_main_divider:
            # Before the first ===== section the code is the main flow, already shown.
            if s["title"] is None or "===" not in _divider_style(src, s["title"]):
                continue
            seen_main_divider = True
        if s["title"] and s["title"].lower() == "addresses":
            continue
        out += [f"## {s['title'][0].upper() + s['title'][1:]}" if s["title"] else "## Code", ""]
        if s["notes"]:
            out += fence(s["notes"], "text")
        for fname, block in s["funcs"]:
            out += [f"### {fname}", ""] + fence(as_c(block))

    OUT.mkdir(exist_ok=True)
    dest = OUT / f"{name}.md"
    dest.write_text("\n".join(out).rstrip() + "\n")
    return dest


_styles = {}


def _divider_style(src, title):
    if src not in _styles:
        _styles[src] = {}
        for line in src.read_text().splitlines():
            m = DIVIDER.match(line)
            if m:
                _styles[src][m.group(1).strip(" -=")] = line
    return _styles[src].get(title, "")


def main():
    names = sys.argv[1:] or sorted(p.stem for p in PROGRAMS.glob("*.s") if p.stem not in SKIP)
    for n in names:
        print(render(n).relative_to(PROGRAMS))
    # index of everything generated so far
    docs = sorted(p.stem for p in OUT.glob("*.md") if p.stem != "README")
    lines = ["# Lab board programs as pseudocode", "",
             "One file per program, made from the comments in the .s files by "
             "`python3 tools/gen_pseudocode.py` (run it again after changing a program).", ""]
    for d in docs:
        first = (PROGRAMS / f"{d}.s").read_text().splitlines()[0].lstrip("; ")
        lines.append(f"- [{d}.md]({d}.md): {first.split(' - ', 1)[-1]}")
    (OUT / "README.md").write_text("\n".join(lines) + "\n")


if __name__ == "__main__":
    main()
