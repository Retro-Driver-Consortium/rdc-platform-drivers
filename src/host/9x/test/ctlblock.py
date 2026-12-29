# SPDX-License-Identifier: GPL-2.0-only
"""Check the DOS control block and mailbox refusal.

The AL=0Bh assembly text is pinned to an exact normalized listing.
A Python model exercises the peer publication semantics.
"""

import argparse
from dataclasses import dataclass, replace
from pathlib import Path
import re
import sys

from capcheck import WIN_DOS_VERSION, check_dos_word, step_a_words
from isrchain import SOURCE, load_listing, require
from ioscan import asm_listing

RESERVED = {"cb_kqhead": 2000, "cb_kqtail": 2001, "cb_kq": 2002, "cb_peer": 448}
AUX = r"\bcbf_(?:auxwin|auxbios|mbox|wheel4|winstd)\b"


def check_layout(source):
    for name, offset in RESERVED.items():
        require(re.search(rf"^\s*{name}\s+equ\s+{offset}\s*$", source, re.M),
                f"{name} must stay at {offset}")
    for line in source.splitlines():
        if re.search(r"\bequ\b", line):
            continue
        require(not re.search(AUX, line), f"obsolete aux flag use: {line}")
        require(not re.search(r"\bcb_kq(?:head|tail)?\b", line), f"reserved KQ use: {line}")


def handler(lines, index, function):
    matches = [i for i, asm in enumerate(lines) if asm == f"cmp al, {function:02x}h"]
    require(len(matches) == 1, f"expected one INT 2Fh AL={function:02X}h dispatch")
    start = matches[0]
    branch = re.fullmatch(r"jne (?:short |near )?(\.\w+)", lines[start + 1])
    require(branch is not None, f"missing AL={function:02X}h dispatch branch")
    end = index.get("int2f" + branch[1], -1)
    require(end > start + 2, f"invalid AL={function:02X}h dispatch branch")
    return start + 2, end


def check_mailbox(body):
    require(body in (["mov ax, 0ffffh", "iret"], ["mov ax, -1", "iret"]),
            "AL=03h must return FFFFh directly without writes")


def check_mailbox_bytes(body):
    require(body == bytes.fromhex("b8 ff ff cf"),
            "built AL=03h must return FFFFh and IRET without stores")


PEER_LISTING = """
.nb: cmp al, 0bh
jne .unknown
push ecx
push edx
push eax
movzx edx, bx
shl ecx, 16
or ecx, edx
mov edx, [cs:cb+cb_peer+8]
test edx, edx
jz .request
cmp ecx, edx
jne .refuse
.request:
mov eax, esi
or eax, edi
jz .publish
test ecx, ecx
jz .refuse
cmp esi, 400h
jb .refuse
cmp edi, 16
jb .refuse
cmp edi, 8192
ja .refuse
mov eax, esi
add eax, edi
jc .refuse
cmp eax, 400000h
ja .refuse
test edx, edx
jz .new_owner
cmp esi, [cs:cb+cb_peer+12]
jne .new_owner
cmp edi, [cs:cb+cb_peer+16]
je .success
.new_owner:
mov eax, ecx
.publish:
inc dword [cs:cb+cb_peer+20]
mov [cs:cb+cb_peer+8], eax
mov [cs:cb+cb_peer+12], esi
mov [cs:cb+cb_peer+16], edi
inc dword [cs:cb+cb_peer+20]
.success:
pop eax
pop edx
pop ecx
xor ax, ax
iret
.refuse:
pop eax
pop edx
pop ecx
.unknown:
mov ax, 0ffffh
iret
.winstart:
"""


def check_peer(lines, labels):
    expected, positions = asm_listing("int2f:\n" + PEER_LISTING)
    start = labels.get("int2f.nb", -1)
    require(start >= 0, "AL=0Bh missing .nb label")
    for label, position in positions.items():
        if label != "int2f":
            require(labels.get(label) == start + position, f"AL=0Bh moved {label}")
    end = labels["int2f.winstart"]
    require(lines[start:end] == [asm for _, _, _, asm in expected],
            "AL=0Bh differs from the pinned handler")


WINUSB_LISTING = [
    "push ds",
    "push es",
    "mov ah, winusb_mplex",
    "xor al, al",
    "xor bx, bx",
    "xor cx, cx",
    "xor di, di",
    "mov es, di",
    "int 2fh",
    "mov si, es",
    "pop es",
    "pop ds",
    "cmp al, 0ffh",
    "jne .nowinusb",
    "cmp bx, winusb_mx_bx",
    "jne .nowinusb",
    "cmp cx, rdcu_wapi_cx",
    "je .nowinusb",
    "push es",
    "mov es, si",
    "cmp di, 0fffeh - cb_drvseg",
    "ja .theirs",
    "cmp dword [es:di], 42433357h",
    "jne .theirs",
    "mov es, [es:di+cb_drvseg]",
    "cmp dword [es:rdcu_hdr_name], rdcu_name_lo",
    "jne .theirs",
    "cmp word [es:rdcu_hdr_name+4], rdcu_name_hi",
    "pop es",
    "je .nowinusb",
    "or dword [cb+cb_opts], opt_noi2c",
    "or word [cb+cb_opts2], opt2_notp | opt2_nops2 | opt2_nosmb",
]


def check_winusb(lines, theirs):
    require(WINUSB_LISTING == lines[:len(WINUSB_LISTING)],
            "WINUSB.SYS check must publish the coexistence bits")
    require(theirs == WINUSB_LISTING.index("cmp word [es:rdcu_hdr_name+4], rdcu_name_hi") + 1,
            "WINUSB.SYS check must leave its stack level")


@dataclass(frozen=True)
class Peer:
    owner: int = 0
    linear: int = 0
    length: int = 0
    generation: int = 0


def publish(slot, bx, cx, linear, length):
    owner = (cx << 16) | bx
    if slot.owner not in (0, owner):
        return 0xffff, (slot,)
    if not (linear or length):
        owner = 0
    elif not (owner and linear >= 0x400 and
              16 <= length <= 8192 and linear + length <= 0x400000):
        return 0xffff, (slot,)
    if owner and (owner, linear, length) == (slot.owner, slot.linear, slot.length):
        return 0, (slot,)
    busy = replace(slot, generation=(slot.generation + 1) & 0xffffffff)
    writing = replace(busy, owner=owner, linear=linear, length=length)
    stable = replace(writing, generation=(writing.generation + 1) & 0xffffffff)
    return 0, (busy, writing, stable)


def peer_cases(update):
    owner_bytes = b"RDCH"  # The little-endian winhid 1.1 owner constant.
    bx = int.from_bytes(owner_bytes[:2], "little")
    cx = int.from_bytes(owner_bytes[2:], "little")
    ax, states = update(Peer(), bx, cx, 0x400, 16)
    require(ax == 0 and states[-1].owner.to_bytes(4, "little") == owner_bytes,
            "peer owner bytes must read RDCH")
    peer_slot_cases(update, bx, cx, int.from_bytes(owner_bytes, "little"))


def peer_slot_cases(update, bx, cx, owner):
    empty = Peer()
    live = Peer(owner, 0x400, 16, 2)
    invalid = replace(live, linear=0x3ff)
    for slot, req_bx, req_cx, address, size, wanted in (
            (empty, bx, cx, 0x400, 16, live),
            (live, bx, cx, 0x400, 16, live),
            (live, bx, cx, 0x401, 16, replace(live, linear=0x401, generation=4)),
            (live, bx, cx, 0x400, 17, replace(live, length=17, generation=4)),
            (live, bx, cx, 0x3fe000, 8192, Peer(live.owner, 0x3fe000, 8192, 4)),
            (invalid, bx, cx, 0x3ff, 16, None),
            (live, 0, 0, 0, 0, None),
            (live, bx, cx + 1, 0, 0, None),
            (live, bx, cx, 0, 0, Peer(generation=4)),
            (empty, 0, 0, 0, 0, Peer(generation=2)),
            (Peer(generation=4), bx, cx, 0, 0, Peer(generation=6)),
            (replace(live, generation=0xfffffffe), bx, cx, 0, 0, empty),
            (empty, 0, 0, 0x400, 16, None),
            (empty, 1, 2, 0x3ff, 16, None),
            (empty, 1, 2, 0x400, 0, None),
            (empty, 1, 2, 0, 16, None),
            (empty, 1, 2, 0x400, 15, None),
            (empty, 1, 2, 0x400, 8193, None),
            (empty, 1, 2, 0x3fe001, 8192, None),
            (empty, 1, 2, 0xfffffff8, 16, None),
            (live, bx, cx + 1, 0x400, 16, None)):
        ax, states = update(slot, req_bx, req_cx, address, size)
        if wanted is None:
            require(ax == 0xffff and states == (slot,), "peer refusal changed the slot or AX")
        elif wanted == slot:
            require(ax == 0 and states == (slot,), "idempotent peer request changed the slot or AX")
        else:
            require(ax == 0 and states[-1] == wanted, "peer success state or AX differs")
            odd = (wanted.generation - 1) & 0xffffffff
            require(states[:-1] == (replace(slot, generation=odd),
                                    replace(wanted, generation=odd)),
                    "peer fields must change under an odd generation")


def source_checks(source):
    clean = "\n".join(line.split(";", 1)[0].strip().lower() for line in source.splitlines())
    check_layout(clean)
    listing, labels = asm_listing(source)
    lines = [line for _, _, _, line in listing]
    winusb = lines.index("mov ah, winusb_mplex", labels["do_init"],
                         labels["do_init.nowinusb"]) - 2
    check_winusb(lines[winusb:labels["do_init.nowinusb"]], labels["do_init.theirs"] - winusb)
    start = labels["int2f"]
    winstart = labels["int2f.winstart"]
    require(not any(re.match(r"^\[?\s*bits\b", asm) for asm in lines[start:winstart]),
            "INT 2Fh must have no BITS directive before .winstart")
    stop = next(i for i in range(start + 1, len(listing)) if listing[i][1] != "int2f")
    local = {name: at - start for name, at in labels.items() if name.startswith("int2f.")}
    lines = lines[start:stop]
    lo, hi = handler(lines, local, 3)
    check_mailbox(lines[lo:hi])
    check_peer(lines, local)
    require(re.search(r"mov word\s+\[cb\s*\+\s*4\],\s*win_dos_version\b", clean),
            "DOS version store must use WIN_DOS_VERSION")
    require(re.search(r"mov dword\s+\[cb\+cb_caps\],\s*plat_caps_dos(?:_prefix)?\b", clean),
            "DOS caps store must use the DOS word")


# 16-bit mode: save ECX/EDX/EAX, zero-extend BX, shift ECX, merge EDX.
PEER_OWNER_CODE = bytes.fromhex("66 51 66 52 66 50 66 0f b7 d3 66 c1 e1 10 66 09 d1")


def check_peer_owner_bytes(body):
    require(body.startswith(PEER_OWNER_CODE), "built AL=0Bh must combine CX above BX in 16-bit mode")


def built_checks(path):
    image, labels, instructions = load_listing(path)
    check_dos_word(image, WIN_DOS_VERSION, step_a_words()["PLAT_CAPS_DOS"], allow_prefix=True)
    mux = [(at, asm) for at, asm, scope in instructions if scope == "int2f"]
    lines = [asm for _, asm in mux]
    local = {name: next((i for i, (at, _) in enumerate(mux) if at == offset), -1)
             for name, offset in labels.items() if name.startswith("int2f.")}
    lo, hi = handler(lines, local, 3)
    check_mailbox_bytes(image[mux[lo][0]:mux[hi][0]])
    lo, hi = handler(lines, local, 0x0b)
    check_peer_owner_bytes(image[mux[lo][0]:mux[hi][0]])
    check_peer(lines, local)


def self_test():
    layout = "\n".join(f"{name} equ {offset}" for name, offset in RESERVED.items())
    check_layout(layout)
    check_mailbox(["mov ax, 0ffffh", "iret"])
    check_mailbox_bytes(bytes.fromhex("b8 ff ff cf"))
    check_peer_owner_bytes(PEER_OWNER_CODE)
    peer_cases(publish)

    def old_owner_order(slot, bx, cx, linear, length):
        return publish(slot, cx, bx, linear, length)

    def clear_without_owner(slot, bx, cx, linear, length):
        if not (linear or length) and slot.owner:
            return publish(slot, slot.owner & 0xffff, slot.owner >> 16, 0, 0)
        return publish(slot, bx, cx, linear, length)

    def bad_generation(*args):
        ax, states = publish(*args)
        return ax, states[-1:]

    def skip_empty_clear(slot, bx, cx, linear, length):
        if not (slot.owner or linear or length):
            return 0, (slot,)
        return publish(slot, bx, cx, linear, length)

    def peer_fixture(text):
        listing, labels = asm_listing("int2f:\n" + text)
        check_peer([asm for _, _, _, asm in listing], labels)

    peer_fixture(PEER_LISTING)
    winusb = WINUSB_LISTING
    theirs = winusb.index("je .nowinusb", winusb.index("push es", 2)) - 1
    check_winusb(winusb, theirs)
    source = SOURCE.read_text(encoding="ascii")
    mode_mutant = source.replace(".nb:    cmp al, 0Bh", "        bits 32\n.nb:    cmp al, 0Bh")
    mode_mutant = mode_mutant.replace(".winstart:", ".winstart: [bits 16]")
    bracketed_mode_mutant = mode_mutant.replace("bits 32\n.nb:", "[bits 32]\n.nb:")
    for check, arg, expected in (
            (source_checks, mode_mutant, "no BITS directive"),
            (source_checks, bracketed_mode_mutant, "no BITS directive"),
            (check_layout, layout.replace("2000", "1999"), "cb_kqhead"),
            (check_layout, layout + "\nor word [cs:cb+cb_flags], cbf_mbox", "aux flag"),
            (check_mailbox, ["xor ax, ax", "iret"], "AL=03h"),
            (check_mailbox_bytes, bytes.fromhex("b8 00 00 cf"), "built AL=03h"),
            (check_mailbox, ["mov ax, -1", "mov [bx], ax", "iret"], "without writes"),
            (peer_fixture, PEER_LISTING.replace("ja .refuse", "jae .refuse"), "AL=0Bh"),
            (peer_fixture, PEER_LISTING.replace("jne .refuse", "je .refuse"), "AL=0Bh"),
            (peer_fixture, PEER_LISTING.replace("je .success\n.new_owner",
                                                "je .new_owner\n.new_owner"), "AL=0Bh"),
            (peer_fixture, PEER_LISTING.replace("jne .new_owner", "jne .success"), "AL=0Bh"),
            (peer_fixture, PEER_LISTING.replace("cmp ecx, edx\njne .refuse",
                                                "cmp ecx, edx\njne .new_owner"), "AL=0Bh"),
            (peer_fixture, PEER_LISTING.replace("push ecx", "push cx"), "AL=0Bh"),
            (peer_fixture, PEER_LISTING.replace("pop ecx\n", ""), "AL=0Bh"),
            (peer_fixture, PEER_LISTING.replace("inc dword [cs:cb+cb_peer+20]\n", ""),
             "AL=0Bh"),
            (peer_fixture, PEER_LISTING.replace("jne .refuse\n.request:",
                                                "jne .publish\n.request:"), "AL=0Bh"),
            (lambda at: check_winusb(winusb, at), theirs + 1, "stack level"),
            (lambda at: check_winusb(winusb, at), theirs - 1, "stack level"),
            # Same prologue, with the BX and CX roles reversed.
            (check_peer_owner_bytes,
             bytes.fromhex("66 51 66 52 66 50 66 0f b7 d1 66 c1 e3 10 66 09 d3"),
             "built AL=0Bh"),
            # The same instructions assembled in 32-bit mode.
            (check_peer_owner_bytes, bytes.fromhex("51 52 50 0f b7 d3 c1 e1 10 09 d1"),
             "built AL=0Bh"),
            (peer_cases, old_owner_order, "peer owner bytes"),
            (peer_cases, clear_without_owner, "peer refusal"),
            (peer_cases, bad_generation, "odd generation"),
            (peer_cases, skip_empty_clear, "peer success state")):
        try:
            check(arg)
        except ValueError as error:
            require(expected in str(error), f"wrong mutation failure: {error}")
        else:
            raise ValueError("control-block mutation escaped")
    for index in range(len(winusb)):
        for mutant in (winusb[:index] + winusb[index + 1:],
                       winusb[:index] + ["nop"] + winusb[index + 1:]):
            try:
                check_winusb(mutant, theirs)
            except ValueError as error:
                require("coexistence bits" in str(error), f"wrong mutation failure: {error}")
            else:
                raise ValueError("WINUSB.SYS check mutation escaped")
    print("DOS control-block mutation tests passed")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("image", type=Path, nargs="?")
    parser.add_argument("--self-test", action="store_true")
    parser.add_argument("--fixtures-only", action="store_true")
    args = parser.parse_args()
    if args.self_test:
        self_test()
    if not args.fixtures_only:
        source_checks(SOURCE.read_text(encoding="ascii"))
        c = SOURCE.with_name("platdos.c").read_text(encoding="ascii").lower()
        c = re.sub(r"/\*.*?\*/|//[^\n]*", "", c, flags=re.S)
        require(not re.search(AUX, c), "obsolete aux flag use in platdos.c")
        peer_cases(publish)
        if args.image:
            built_checks(args.image)
        print("DOS control block and peer slot passed")


if __name__ == "__main__":
    try:
        main()
    except (OSError, ValueError) as error:
        sys.exit(f"DOS control block: {error}")
