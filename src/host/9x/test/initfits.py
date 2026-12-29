# SPDX-License-Identifier: GPL-2.0-only
"""PLATDRV.SYS loaded into an upper memory block smaller than its file (design record 0001,
section 5).

FreeDOS's DEVICEHIGH reads the file past the end of the block; what lies there may be no
memory, and INIT's part is then missing. The driver as built is put into a memory whose bytes
from the end of the block on read as zeros, or as FFh, and keep no write, and its strategy and
interrupt entries are called with an INIT request by rm386.py's interpreter. init_fits
(dos/winstor.asm) must answer it itself and leave FreeDOS's memory chain whole, and must go on
to is386, with nothing changed, wherever the block holds the driver or DOS gave no end. The
altered copies must each fail.

    python initfits.py [--nasm NASM.EXE]

After rdc-usb-dos, tests/dos-host/initfits.py."""
import argparse
import os
import subprocess
import sys
import tempfile
from pathlib import Path

from capcheck import identity_switch, publication_switch
import rm386

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[3]
SOURCE = HERE.parent / "dos" / "winstor.asm"

AX, CX, DX, BX, SP, BP, SI, DI = range(8)
ES, CS, SS, DS = range(4)
SEG = 0xCD0A                            # as FreeDOS 1.4 loads the first driver high
REQ = 0x2000
STACK = 0x3000
LINK = b"M\x08\x00\x00\x08\x00\x00\x00SC\x00\x00\x00\x00\x00\x00"
ENDED = b"Z\x08\x00\x00\x00SC\x00\x00"        # its bytes that mean something: 0 to 4 and 8 to 11
TEXT = ("PLATDRV: not loaded, too little upper memory: use DEVICE= on this line,\r\n"
        "or NOEMS on the line of JEMM386\r\n$")
REGS = [0x11111111, 0x22222222, 0x33333333, 0x44444444, 0, 0x55555555, 0x66666666, 0x77777777]


def build(nasm, text, work):
    asm = work / "winstor.asm"
    asm.write_text(text, encoding="ascii")
    cmd = [str(nasm), "-f", "bin", "-DPKG_PLAT", "-DPLAT_NO_INTREE_I2C",
           "-DPLAT_I2C_SUFFIX_PUBLISHED=%s" % publication_switch(),
           "-DPLAT_ACPI_IDS_PUBLISHED=%s" % identity_switch(),
           "-I%s/" % SOURCE.parent.as_posix(), "-I%s/" % (HERE.parent / "inc").as_posix(),
           "--before", "[map symbols %s]" % (work / "f.map").as_posix(),
           "-o", str(work / "f.sys"), str(asm)]
    subprocess.run(cmd, check=True, capture_output=True, cwd=SOURCE.parent)
    symbols = {}
    for row in (work / "f.map").read_text().splitlines():
        cols = row.split()
        if len(cols) == 3 and cols[0] == cols[1]:
            symbols.setdefault(cols[2], int(cols[0], 16))
    return (work / "f.sys").read_bytes(), symbols


def mcb(kind, owner, size):
    return kind + owner.to_bytes(2, "little") + size.to_bytes(2, "little") + bytes(11)


class Cut(rm386.CPU):
    """No memory in GAP: its bytes stay as they are."""
    gap = range(0)

    def wr(self, seg, off, bits, v):
        for i in range(bits // 8):
            at = self.lin(seg, off + i)
            if at not in self.gap:
                self.mem[at] = (v >> (8 * i)) & 0xFF


def call(shell, sym, end, present=None, blocks=(), seg=SEG, fill=0, oem=0xFD):
    """One call of the driver's entries. END is the request's (segment, offset); of the file only
    PRESENT bytes are in memory, at SEG:0, and FILL is read for the rest; BLOCKS are (segment, 16
    bytes) put there after the file; OEM is what DOS says of itself."""
    c = Cut()
    c.limit = 20000
    c.iflag = 1
    base = seg * 16
    image = shell if present is None else shell[:present] + bytes([fill]) * (len(shell) - present)
    if present is not None:
        c.gap = range(base + present, base + len(shell))
    c.mem[base:base + len(image)] = image
    for segment, data in blocks:
        c.mem[segment * 16:segment * 16 + 16] = data
    request = bytearray(32)
    request[0], request[2], request[0x0D] = 31, 0, 0x77
    request[0x0E:0x12] = end[1].to_bytes(2, "little") + end[0].to_bytes(2, "little")
    c.mem[REQ * 16:REQ * 16 + 32] = request
    said = []

    def dos(m):
        if m.get(4, 8) == 0x30:
            m.put(AX, 16, 0x0A07)
            m.put(BX, 16, oem << 8)
            m.put(CX, 16, 0)
            return
        if m.get(4, 8) != 9:
            raise rm386.Stop("INT 21h %02X" % m.get(4, 8))
        at = m.s[DS] * 16 + m.get(DX, 16)
        said.append(bytes(m.mem[at:at + 300]).split(b"$")[0].decode("latin-1") + "$")

    c.ints[0x21] = dos
    c.stops[(seg, sym["is386"])] = "is386"
    c.stops[(0x0900, 0)] = "back"
    how = None
    before = bytes(c.mem)
    try:
        for entry in ("strategy", "interrupt"):
            c.s = [REQ, seg, STACK, 0x5A5A, 0, 0]
            for n, value in enumerate(REGS):
                c.put(n, 32, value)
            c.put(BX, 16, 0)
            c.put(SP, 16, 0x800)
            c.push(0x0900, 16)
            c.push(0, 16)
            c.ip = sym[entry]
            c.stops[(0x0900, 0)] = "back"
            try:
                c.run()
            except rm386.Stop as stop:
                how = stop.args[0] if stop.args else stop.why
                if how != "back":
                    break
    except Exception as error:                      # it ran into what is not there
        how = "%s: %s" % (type(error).__name__, error)
    return c, how, said, before


def case(shell, sym, name, end, goes_on, **more):
    """What is wrong with this case, or None."""
    seg = more.get("seg", SEG)
    link = more.pop("link", None)                   # the link block's bytes expected afterwards
    c, how, said, before = call(shell, sym, end, **more)
    after = bytes(c.mem)
    base = seg * 16
    regs = [c.get(n, 32) for n in range(8) if n != SP]
    want = [v if n != BX else v & 0xFFFF0000 for n, v in enumerate(REGS) if n != SP]
    if regs != want:
        return "%s: the registers were changed: %s (%s)" % (name, how, [hex(r) for r in regs])
    # the low part the driver keeps its entry's words and its stack in may change, nothing else
    own = range(base, base + sym["irq_stack"])
    spots = [i for i in range(0, len(before), 16) if before[i:i + 16] != after[i:i + 16]
             and i not in own
             and i // 16 not in range(STACK, STACK + 0x81) and i // 16 not in (REQ, REQ + 1)]
    request = after[REQ * 16:REQ * 16 + 32]
    if goes_on:
        if how != "is386" or said or spots or request != before[REQ * 16:REQ * 16 + 32]:
            return "%s: does not go on to is386: %s, %s, %s" % (name, how, said, spots)
        sp = c.get(SP, 16)                          # is386 returns to interrupt.asked, over ES and DS
        words = [int.from_bytes(after[c.s[SS] * 16 + sp + i:][:2], "little") for i in (2, 4)]
        if words != [REQ, 0x5A5A]:
            return "%s: DOS's ES and DS are not on the stack: %s" % (name, words)
        return None
    if how != "back":
        return "%s: not refused: %s" % (name, how)
    if c.s[DS] != 0x5A5A or c.s[ES] != REQ or c.get(SP, 16) != 0x800:
        return "%s: DOS's segments or stack were changed" % name
    if said != [TEXT]:
        return "%s: said %r" % (name, said)
    if request[3:5] != b"\x0c\x81" or request[0x0D] or request[0x0E:0x12] != b"\0\0" + seg.to_bytes(2, "little"):
        return "%s: the answer is %s" % (name, request.hex())
    at = (end[0] + (end[1] >> 4) - 1) * 16
    if link is None and spots or link is not None and (after[at:at + 5] + after[at + 8:at + 12] != link or [i for i in spots if i != at]):
        return "%s: memory changed at %s, the link block %s" % (name, [hex(i) for i in spots], after[at:at + 16].hex())
    return None


def cases(shell, sym):
    paras = (len(shell) + 15) // 16
    size = len(shell)
    block = SEG + 0x280                             # 10 KB
    room = (block - SEG) * 16
    low = (sym["msg_noroom"] + len(TEXT) + 15) // 16 * 16   # as little as INIT's question needs
    cut = dict(present=room)
    first = (SEG - 2, mcb(b"M", 0, block - 1 - SEG + 1))    # the free block, its next the last paragraph
    later = (SEG - 1, mcb(b"M", 0, block - 1 - SEG))
    junk = (block - 1, shell[room - 16:room])
    yield "the whole file, with room", (SEG + paras + 0x500, 0), True, {}
    yield "the whole file, one paragraph over", (SEG + paras + 1, 0), True, {}
    yield "the whole file, nothing over", (SEG + paras, 0), False, {}
    yield "the whole file over FreeDOS's link", (SEG + paras, 0), False, dict(
        blocks=[(SEG - 2, mcb(b"M", 0, paras))], link=ENDED)
    yield "the end as segment and offset", (SEG, (paras + 1) * 16), True, {}
    yield "DEVLOAD's end", (SEG, 0xFFFC), True, {}
    yield "an end past 1 MB", (0xFFFF, 0xFFFF), True, {}
    yield "an end past 1 MB, the driver low", (0xFFFF, 0xFFFF), True, dict(seg=0xC00)
    yield "no end given: 0", (0, 0), True, {}
    yield "no end given: the driver's start", (SEG, 0), True, {}
    yield "one paragraph short", (SEG + paras - 1, 0), False, {}
    yield "one paragraph short, by the offset", (SEG, (paras - 1) * 16), False, {}
    yield "a small block", (block, 0), False, cut
    yield "a small block, one block of memory", (block, 0), False, dict(
        cut, blocks=[(SEG - 2, mcb(b"Z", 0, block - SEG + 1))])
    yield "two blocks, the first driver", (block, 0), False, dict(cut, blocks=[first], link=ENDED)
    yield "two blocks, a later driver", (block, 0), False, dict(cut, blocks=[later], link=ENDED)
    yield "two blocks, the link starts as one", (block, 0), False, dict(
        cut, blocks=[first, (block - 1, b"M" + junk[1][1:])], link=ENDED)
    yield "two blocks, the link whole", (block, 0), False, dict(cut, blocks=[first, (block - 1, LINK)])
    yield "the block before is the last", (block, 0), False, dict(
        cut, blocks=[(SEG - 1, mcb(b"Z", 0, block - 1 - SEG))])
    yield "the block before is a program's", (block, 0), False, dict(
        cut, blocks=[(SEG - 1, mcb(b"M", 0x1234, block - 1 - SEG))])
    yield "the block before leads elsewhere", (block, 0), False, dict(
        cut, blocks=[(SEG - 1, mcb(b"M", 0, block - 2 - SEG))])
    yield "two blocks, a link with another name", (block, 0), False, dict(
        cut, blocks=[first, (block - 1, LINK[:8] + b"XY" + LINK[10:])], link=ENDED)
    yield "another DOS", (block, 0), False, dict(cut, blocks=[first], oem=0xFF)
    yield "conventional memory", (0x1300, 0), False, dict(
        present=0x3000, seg=0x1000, blocks=[(0x0FFE, mcb(b"M", 0, 0x1300 - 1 - 0x1000 + 1))])
    kept = (sym["resident_end"] + 15) // 16
    yield "a block for the resident part alone", (SEG + kept, 0), False, dict(present=kept * 16)
    for fill in (0, 0xFF):
        yield "as little as the question needs, %02Xh after it" % fill, (SEG + low // 16, 0), False, dict(
            present=low, fill=fill)
        yield "a page, %02Xh after it" % fill, (SEG + 0x300, 0), False, dict(present=0x3000, fill=fill)


def failures(shell, sym):
    return [bad for name, end, goes_on, more in cases(shell, sym)
            for bad in [case(shell, sym, name, end, goes_on, **more)] if bad]


ALTERED = [
    ("INIT does not ask", "        jmp init_fits ", "        call is386\n        jmp interrupt.asked "),
    ("a file one paragraph too long is taken", "(initbuf - $$ + 15) / 16", "(initbuf - $$ + 15) / 16 - 1"),
    ("a file over FreeDOS's link is taken", "        ja .yes  ", "        jae .yes "),
    ("a block with one paragraph over is refused", "+ 15) / 16", "+ 15) / 16 + 1"),
    ("an end not given is taken for one", "        cmp ax, dx\n        jbe .yes", "        cmp ax, dx\n        jb .yes"),
    ("the end's offset is left out", "        shr ax, cl\n        add ax, [es:bx+10h]", "        mov ax, [es:bx+10h]"),
    ("an end past 1 MB wraps", "; the end, in paragraphs\n        jc .yes", "; the end, in paragraphs"),
    ("the chain is left broken", "je .link", "je .next"),
    ("the first driver's block is not looked at", "mov cx, 2 ", "mov cx, 1 "),
    ("a program's block is taken for a free one", "cmp word [es:1], 0\n", "cmp word [es:1], ax\n        cmp ax, ax\n"),
    ("a block that leads elsewhere is taken", "        cmp dx, ax\n        jne .next", "        cmp dx, ax"),
    ("the last block is taken for one with a next", "cmp byte [es:0], 'M'\n        jne .next", "cmp byte [es:0], 'M'"),
    ("a link that is whole is ended", "cmp word [es:8], 'SC'\n        je .say", "cmp word [es:8], 'SC'"),
    ("a first byte alone makes a link whole", "jne .end\n        cmp word [es:1], 8\n        jne .end\n        cmp word [es:8], 'SC'\n", "jne .end\n        cmp ax, ax\n"),
    ("a link by its type and owner alone is whole", "        cmp word [es:8], 'SC'\n        je .say\n", "        je .say\n"),
    ("the chain of another DOS is written", "cmp bh, 0FDh\n        jne .say\n", "cmp bh, 0FDh\n"),
    ("the chain is written in conventional memory", "cmp dx, 0A000h\n        jb .say\n", "cmp dx, 0A000h\n"),
    ("the caller's stack is kept too high", None, "stack"),
    ("the end is not given back", "mov [es:bx+10h], cs\n        mov word [es:bx+3], 810Ch       ; error, done, general failure\n        pop dx\n        pop cx",
     "mov word [es:bx+3], 810Ch       ; error, done, general failure\n        pop dx\n        pop cx"),
    ("the question lies in INIT's part", None, None),
]


def alter(text, old, new):
    if new == "stack":                              # its words behind the stacks again
        words = "rq_ss           dw 0\nrq_sp           dw 0\n"
        assert text.count(words) == 1 and text.count("irq_stack_top:\n") == 1
        return text.replace(words, "").replace("irq_stack_top:\n", "irq_stack_top:\n" + words)
    if old is None:                                 # the routine moved behind the resident part
        first, last = text.index("        cpu 8086\ninit_fits:"), text.index("                times 1024 - ($ - irq_stack) db 0")
        body = text[first:last]
        text = text[:first] + text[last:]
        mark = "init_ok         db 0\n"
        assert text.count(mark) == 1
        return text.replace(mark, mark + body)
    assert text.count(old) == 1, (old, text.count(old))
    return text.replace(old, new)


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--nasm", type=Path,
                    default=Path(os.environ.get("NASM") or ROOT / "tools" / "nasm") / "nasm.exe")
    a = ap.parse_args()
    with tempfile.TemporaryDirectory(prefix="initfits-") as folder:
        work = Path(folder)
        text = SOURCE.read_text(encoding="ascii")
        shell, sym = build(a.nasm, text, work)
        if not sym["irq_stack"] <= sym["init_fits"] < sym["irq_stack_top"]:
            print("initfits: INIT's question is not in the interrupt's stack")
            return 1
        bad = failures(shell, sym)
        for line in bad:
            print("initfits: FAILED: " + line)
        for name, old, new in ALTERED:
            if not failures(*build(a.nasm, alter(text, old, new), work)):
                bad.append(name)
                print("initfits: FAILED: the altered copy passes: " + name)
        print("initfits: %d cases, %d altered copies, %d failures; INIT's question ends at %04Xh"
              % (len(list(cases(shell, sym))), len(ALTERED), len(bad), sym["irq_stack_top"]))
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main())
