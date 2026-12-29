# SPDX-License-Identifier: GPL-2.0-only
"""The host test of PLATDRV.SYS at INT 19h (int19 and rst_unhook in dos/winstor.asm; design
record 0001, section 5): the poll ends, the core is told to stop once, and every far pointer
to a handler of the driver in DOS's memory goes back.

    python rstunhook.py [--nasm NASM.EXE]

The routines and their table are cut from the source, assembled with a stub of the names they
use and run on rm386.py's interpreter of the 386's real mode. Memory is given the vectors,
copies of them at even and odd addresses as MS-DOS's stacks keep them, and pointers that only
look like the driver's. Then the altered copies, each of which must fail. After rdc-usb-dos,
tests/dos-host/rstunhook.py."""

import argparse
import os
from pathlib import Path
import subprocess
import sys
import tempfile

import rm386

ROOT = Path(__file__).resolve().parents[4]
SOURCE = Path(__file__).resolve().parents[1] / "dos" / "winstor.asm"
BASE, STACK, TOP_KB = 0x60, 0x3800, 16
HOOKS = ("int08", "int13", "int28", "int2f", "int19")
OLDS = tuple("old" + n[3:] for n in HOOKS)
VARS = ("handover", "dos_poll", "irq_onstk", "irq_stack_top", "callcore")
NAMES = HOOKS + OLDS + VARS
DATA = 0x70                     # DOS's data begins there: vectors and the BIOS's lie below


def source(edit=None):
    text = SOURCE.read_text(encoding="ascii")
    first = text.index("\nint19:\n")
    body = text[first:text.index("; CF clear when the interrupted code", first)]
    if edit == (None, None):
        body = body.replace(" + 8000h,", ",").replace("        sub ax, 8000h\n", "")
    elif edit:
        old, new = edit
        assert body.count(old) == 1, old
        body = body.replace(old, new)
    number = [line for line in text.split("\n") if line.startswith("FN_SHUTDOWN")]
    return "\n".join(
        ["        cpu 386", "        bits 16", "        org 0", "        dw " + ", ".join(NAMES),
         "        times 800h db 0"]     # own_table: a segment above the BIOS's data
        + number + ["%s:  iret\n        times 3 nop" % n for n in HOOKS if n != "int19"]
        + ["%s  dd 0" % n for n in OLDS]
        + ["handover db 0", "dos_poll db 1", "irq_onstk db 0", "irq_ss dw 0", "irq_sp dw 0",
           "callcore: ret", body, "        align 4", "irq_stack: times 64 dw 0",
           "irq_stack_top:", ""])


class Case:
    def __init__(self, image, segment=BASE, top=TOP_KB, handover=0, inside=0):
        self.base = segment
        self.at = {n: image[2 * i] | image[2 * i + 1] << 8 for i, n in enumerate(NAMES)}
        c = self.c = rm386.CPU()
        c.limit = 4000000
        c.mem[segment * 16:segment * 16 + len(image)] = image
        self.free = (segment * 16 + len(image) + 0x1F) & ~0xF
        c.mem[0x413:0x415] = top.to_bytes(2, "little")
        self.byte("handover", handover)
        self.byte("irq_onstk", inside)
        self.asked = []
        c.calls[(segment, self.at["callcore"])] = self.core
        c.stops[(0xF000, 0x1900)] = "chained"
        for i, n in enumerate(HOOKS):
            self.old(n, 0xF0001000 + 0x100 * i)
            self.put(int(n[3:], 16) * 4, self.ours(n))
        self.old("int19", 0xF0001900)

    def core(self, c):
        assert not c.iflag, "the core is called with interrupts on"
        assert c.s[rm386.SS] == self.base, "the core is called on the caller's stack"
        self.asked.append((c.get(rm386.AX, 32), c.get(rm386.BX, 32),
                           self.c.mem[self.base * 16 + self.at["dos_poll"]]))
        c.put(rm386.AX, 32, 0xDEADBEEF)

    def byte(self, name, v):
        self.c.mem[self.base * 16 + self.at[name]] = v

    def put(self, at, v):
        self.c.mem[at:at + 4] = v.to_bytes(4, "little")

    def get(self, at):
        return int.from_bytes(self.c.mem[at:at + 4], "little")

    def ours(self, name):
        return self.base << 16 | self.at[name]

    def old(self, name, v):
        self.put(self.base * 16 + self.at["old" + name[3:]], v)

    def found(self, name):
        return self.get(self.base * 16 + self.at["old" + name[3:]])

    def run(self):
        """INT 19h, to the handler the driver found."""
        c = self.c
        c.s = [0x5555, self.base, STACK, 0x1234, 0, 0]
        for r in range(8):
            c.put(r, 32, 0x11110000 + 0x101 * r)
        c.put(rm386.SP, 16, 0x0800)
        c.iflag, c.df, c.cf = 1, 1, 1
        c.ip = self.at["int19"]
        try:
            c.run()
        except rm386.Stop as e:
            assert str(e) == "chained", "stopped: %s" % e
        assert [c.get(r, 32) for r in range(8) if r != rm386.SP] == \
            [0x11110000 + 0x101 * r for r in range(8) if r != rm386.SP], "a register is changed"
        assert c.get(rm386.SP, 16) == 0x0800 and c.s[rm386.SS] == STACK, "the stack is not given back"
        assert c.s[0] == 0x5555 and c.s[3] == 0x1234, "a segment register is changed"
        assert not c.iflag, "interrupts are on"


def vectors(image):
    """Every vector goes back, and the core is asked once to stop, with the poll off."""
    t = Case(image)
    t.run()
    for i, n in enumerate(HOOKS):
        want = 0xF0001900 if n == "int19" else 0xF0001000 + 0x100 * i
        assert t.get(int(n[3:], 16) * 4) == want, "%s is not put back" % n
    assert t.asked == [(5, 0, 0)], "the core was asked %r" % t.asked


def stacks(image):
    """MS-DOS's stacks hold INT 08h: the vector is theirs and stays, the copies they and
    DOS's INT 19h keep go back, at even and odd addresses."""
    t = Case(image)
    t.put(0x08 * 4, 0x02000010)
    places = [(t.free + 0x105 * i + 0x20, n) for i, n in enumerate(HOOKS)]
    places += [(t.free + 0x800, "int08"), (DATA * 16 - 0x18F, "int13")]
    for at, n in places:
        t.put(at, t.ours(n))
    t.run()
    assert t.get(0x08 * 4) == 0x02000010, "the stacks' own vector is changed"
    for at, n in places:
        assert t.get(at) == t.found(n), "a copy of %s is left at %05X" % (n, at)


def foreign(image):
    """What only looks like a handler of the driver's stays."""
    t = Case(image)
    o = t.at
    keep = [(BASE + 1) << 16 | o["int08"], (BASE - 1) << 16 | o["int13"],
            BASE << 16 | (o["int08"] + 1), BASE << 16 | (o["int2f"] - 1),
            BASE << 16 | o["old08"], 0x12340000 | o["int28"]]
    for i, v in enumerate(keep):
        t.put(t.free + 6 * i, v)
    t.put(0x28 * 4, 0x15000100)
    before = bytes(t.c.mem[t.free:TOP_KB * 1024])
    t.run()
    assert bytes(t.c.mem[t.free:TOP_KB * 1024]) == before, "a foreign pointer is changed"
    assert t.get(0x28 * 4) == 0x15000100, "a later program's vector is changed"


def bounds(image):
    """A pointer just before DOS's last paragraph goes back; one that reaches into the BIOS's
    data stays."""
    t = Case(image)
    top = TOP_KB * 1024
    t.put(top - 20, t.ours("int08"))
    t.put(top + 4, t.ours("int08"))
    t.put(top - 2, t.ours("int13"))
    t.run()
    assert t.get(top - 20) == t.found("int08"), "a pointer before the last paragraph is left"
    assert t.get(top - 2) == t.ours("int13"), "a pointer that reaches beyond is changed"
    assert t.get(top + 4) == t.ours("int08"), "the BIOS's data is changed"


def itself(image):
    """A handler that found itself ends the search all the same."""
    t = Case(image)
    t.old("int2f", t.ours("int2f"))
    t.run()
    assert t.get(0x2F * 4) == t.ours("int2f"), "INT 2Fh is changed"


def windows(image):
    """In a DOS box of enhanced mode: the vectors, no other memory, no call into the core, and
    the poll as it was for when Windows ends."""
    t = Case(image, handover=1)
    t.put(t.free, t.ours("int08"))
    before = bytes(t.c.mem[t.free:TOP_KB * 1024])
    t.run()
    assert t.get(0x08 * 4) == t.found("int08"), "INT 08h is not put back"
    assert bytes(t.c.mem[t.free:TOP_KB * 1024]) == before, "memory of every box is written"
    assert not t.asked, "the core is called under Windows"
    assert t.c.mem[t.base * 16 + t.at["dos_poll"]], "the poll is off when Windows ends"


def inside(image):
    """From inside a poll the core is not entered again and its stack is not taken."""
    t = Case(image, inside=1)
    t.run()
    assert not t.asked, "the core is entered twice"
    assert t.get(0x08 * 4) == t.found("int08"), "INT 08h is not put back"
    assert not t.c.mem[t.base * 16 + t.at["dos_poll"]], "the poll goes on"


def own_table(image):
    """At a segment equal to an old vector's offset no row of the table is a pointer."""
    for n in HOOKS:
        k = 2 * NAMES.index("old" + n[3:])
        at = image[k] | image[k + 1] << 8
        t = Case(image, segment=at, top=(at * 16 + len(image)) // 1024 + 2)
        t.put(t.free + 0x20, t.ours(n))
        t.run()
        assert t.get(t.free + 0x20) == t.found(n), "the copy of %s behind the driver is left" % n


CASES = (vectors, stacks, foreign, bounds, itself, windows, inside, own_table)
ALTERED = (
    ("the search is left out", "        call rst_unhook\n", "", vectors),
    ("the core is not stopped", "        call callcore\n", "", vectors),
    ("the poll goes on", "        mov byte [cs:dos_poll], 0\n", "", inside),
    ("the caller's stack is used", "        mov ss, [cs:irq_ss]\n", "", vectors),
    ("INT 13h is not in the table", "                dw int13 + 8000h, old13\n", "", vectors),
    ("INT 19h is not in the table", "                dw int19 + 8000h, old19\n", "", vectors),
    ("the vectors alone", "        cmp bx, bp\n", "        cmp bx, 40h\n", stacks),
    ("even addresses alone", "        jns .byte\n", "        dec di\n        jns .byte\n", stacks),
    ("the segment is not compared", "        cmp [es:di+2], ax\n        jne .next\n", "", foreign),
    ("the BIOS's data is searched", "        dec bp ", "        inc bp ", bounds),
    ("a pointer that found itself is taken for ever",
     "        cmp eax, [es:di]                ; found itself: left, not for ever\n"
     "        je .next\n", "", itself),
    ("the core is called under Windows", "        cmp byte [cs:handover], 0\n        jne .vectors\n", "",
     windows),
    ("memory is searched under Windows", "        mov bp, 40h\n", "", windows),
    ("the core is entered from a poll", "        cmp byte [cs:irq_onstk], 0\n", "        cmp ax, ax\n",
     inside),
    ("the rows are pointers themselves", None, None, own_table),
    ("a register is lost", "        popad\n", "        add sp, 32\n", vectors),
)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--nasm", type=Path,
                        default=Path(os.environ.get("NASM") or ROOT / "tools" / "nasm") / "nasm.exe")
    args = parser.parse_args()

    def assemble(folder, edit=None):
        asm, out = Path(folder) / "t.asm", Path(folder) / "t.bin"
        asm.write_text(source(edit), encoding="ascii")
        subprocess.run([str(args.nasm), "-f", "bin", "-o", str(out), str(asm)], check=True)
        return out.read_bytes()

    def attempt(case, image):
        try:
            case(image)
        except (AssertionError, rm386.Unsupported, rm386.Stop) as error:
            return str(error) or type(error).__name__
        return None

    failed = 0
    with tempfile.TemporaryDirectory(prefix="rstunhook-") as folder:
        image = assemble(folder)
        for case in CASES:
            bad = attempt(case, image)
            failed += bad is not None
            print("rstunhook: %s: %s" % (case.__name__, bad or "ok"))
        for name, old, new, case in ALTERED:
            bad = attempt(case, assemble(folder, (old, new)))
            failed += bad is None
            print("rstunhook copy %s: %s" % (name, "rejected: " + bad if bad else "NOT rejected"))
    print("rstunhook: %d cases, %d altered copies, %d failures" % (len(CASES), len(ALTERED), failed))
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
