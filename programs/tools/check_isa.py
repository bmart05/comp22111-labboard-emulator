#!/usr/bin/env python3
"""Check that an assembled .kmd uses only instructions the COMP22111 core has.

    python3 tools/check_isa.py synth.kmd [more.kmd ...]

Data (DEFW/DEFB/DEFS) is skipped. Prints each instruction outside the subset
and exits 1 if there are any. The emulator's "COMP22111 ISA only" switch
(--course-isa) applies the same rule while the program runs.
"""
import re
import sys

LINE = re.compile(r"^([0-9A-Fa-f]{8}):\s+([0-9A-Fa-f]{8})\s+;(.*)$")
STMT = re.compile(r"^\s*(?:[A-Za-z_.][\w.]*:)?\s*([A-Za-z_.]\w*)?")


def outside(insn):
    op, f3, f7 = insn & 0x7F, (insn >> 12) & 7, insn >> 25
    if op in (0x37, 0x17, 0x6F):          # lui, auipc, jal
        return False
    if op == 0x67:                        # jalr
        return f3 != 0
    if op in (0x03, 0x23):                # lw / sw only
        return f3 != 2
    if op == 0x63:                        # beq bne blt bge
        return f3 not in (0, 1, 4, 5)
    if op == 0x13:                        # addi xori ori andi
        return f3 not in (0, 4, 6, 7)
    if op == 0x33:
        if f7 == 0x00:
            return f3 in (2, 3)           # slt, sltu
        if f7 == 0x20:
            return f3 not in (0, 5)       # sub, sra
        return True                       # M extension
    if op == 0x73:
        return insn != 0x00100073         # ebreak allowed (breakpoints)
    return True


def check(path):
    bad, in_data, last = 0, False, ""
    for n, raw in enumerate(open(path, errors="replace"), 1):
        m = LINE.match(raw.rstrip("\n"))
        src = raw.split(";", 1)[1] if ";" in raw else ""
        code = src.split(";", 1)[0]
        word = STMT.match(code)
        if word and word.group(1):        # a new statement starts on this line
            in_data = word.group(1).upper().startswith("DEF")
            last = code.strip()
        if not m or in_data:
            continue
        insn = int(m.group(2), 16)
        if outside(insn):
            bad += 1
            print(f"{path}:{n}: {m.group(1)} {m.group(2)}  {last}")
    return bad


if __name__ == "__main__":
    total = sum(check(p) for p in sys.argv[1:])
    if total:
        print(f"{total} instruction(s) outside the COMP22111 subset")
        sys.exit(1)
    print("ok: only COMP22111 instructions")
