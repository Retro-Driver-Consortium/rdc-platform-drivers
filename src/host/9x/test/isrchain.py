# SPDX-License-Identifier: GPL-2.0-only
"""Check the DOS INIT hook set against source and the built image."""

import argparse
import os
from pathlib import Path
import re
import subprocess
import sys
import tempfile

from capcheck import identity_switch, publication_switch
from ioscan import asm_listing


HOST = Path(__file__).resolve().parents[1]
SOURCE = HOST / "dos" / "winstor.asm"
ROOT = HOST.parents[2]


def require(condition, message):
    if not condition:
        raise ValueError(message)


VECTORS = ("08", "13", "28", "2f", "19")
REMOVED = re.compile(r"\b(?:int|old)(?:09|15|74)\b")


def check_hooks(lines):
    hooks = []
    for index, line in enumerate(lines):
        if re.fullmatch(r"(?:call|jmp)\s+(?:near\s+)?hook", line):
            require(line == "call hook" and index >= 3, "unexpected transfer to hook")
            setup = re.fullmatch(r"mov al, ([0-9a-f]{2})h", lines[index - 3])
            require(setup is not None, "INIT hook must set the vector")
            vector = setup[1]
            require(lines[index - 2:index] == [f"mov di, old{vector}", f"mov dx, int{vector}"],
                    f"INIT hook {vector}h has wrong vector storage or handler")
            hooks.append(vector)
    require(tuple(hooks) == VECTORS, f"INIT hooks {hooks}, expected {list(VECTORS)}")


HOOK_BODY = """
push es
push bx
push ax
mov ah, 35h
int 21h
mov [di], bx
mov [di+2], es
pop ax
push ax
mov ah, 25h
int 21h
pop ax
pop bx
pop es
ret
""".strip().splitlines()


def check_hook(body):
    require(body == HOOK_BODY, "INIT hook differs from the pinned vector routine")


def check_init(source):
    lines = [" ".join(line.split(";", 1)[0].lower().split()) for line in source.splitlines()]
    lines = [re.sub(r",\s*", ", ", line) for line in lines if line]
    require(not any(REMOVED.search(line) for line in lines), "obsolete INT 09h/15h/74h symbol")
    require("do_init:" in lines and "init_fail:" in lines, "INIT boundaries missing")
    start, end = lines.index("do_init:"), lines.index("init_fail:")
    check_hooks(lines[start + 1:end])
    listing, _ = asm_listing(source)
    check_hook([asm for _, scope, _, asm in listing if scope == "hook"])


def assemble_listing(client_free=True):
    nasm = Path(os.environ.get("NASM") or ROOT / "tools" / "nasm") / "nasm.exe"
    with tempfile.TemporaryDirectory(prefix="isrchain-", dir=ROOT / "out") as temp:
        listing = Path(temp) / "winstor.lst"
        binary = Path(temp) / "PLATDRV.SYS"
        defines = ["-DPLAT_NO_INTREE_I2C"] if client_free else []
        result = subprocess.run(
            [str(nasm), f"-DPLAT_I2C_SUFFIX_PUBLISHED={publication_switch()}",
             f"-DPLAT_ACPI_IDS_PUBLISHED={identity_switch()}",
             *defines, "-f", "bin", "-DPKG_PLAT", "-I", str(SOURCE.parent) + os.sep,
             "-I", str(HOST / "inc") + os.sep, "-Le", "-l", str(listing),
             "-o", str(binary), str(SOURCE)],
            capture_output=True, text=True)
        require(result.returncode == 0, f"NASM listing assembly failed: {result.stderr.strip()}")
        return binary.read_bytes(), listing.read_text(encoding="ascii")


def parse_listing(listing, image_size):
    # -Le marks assembler input with ;;;, including expanded macro labels.
    # Source-only rows can repeat that input or show inactive code.
    identifier = r"[a-z_.$?][\w.$?@]*"
    label = re.compile(rf"^({identifier})(?::\s*|\s+(?=(?:d[bwdqt]|res[bwdqt]|times|incbin)\b)|$)")
    labels = {}
    instructions = []
    pending = []
    scope = ""
    for line in listing.splitlines():
        if not line[:6].strip().isdigit():
            continue
        expanded = line[40:].lstrip()
        if not expanded.startswith(";;;"):
            continue
        asm = " ".join(expanded[3:].split(";", 1)[0].lower().split())
        asm = re.sub(r",\s*", ", ", asm)
        address = line[7:15].strip()
        definition = label.match(asm)
        if definition and (not address or definition.end() < len(asm) or asm.endswith(":")):
            name = definition[1]
            if name.startswith("..@"):
                pending.append(name)
            elif name.startswith("."):
                pending.append(scope + name)
            else:
                scope = name
                pending.append(name)
            asm = asm[definition.end():]
        # A standalone label takes the next emitted offset. Keep insertion
        # order even when several definitions share that address.
        if address:
            offset = int(address, 16)
            labels.update((name, offset) for name in pending)
            pending.clear()
            instructions.append((offset, asm, scope))
    labels.update((name, image_size) for name in pending)
    for name in ("reqptr", "resident_end", "do_init", "init_fail"):
        require(name in labels, f"{name} label missing from NASM listing")
    return labels, instructions



def load_listing(path):
    image = path.read_bytes()
    assembled, listing = assemble_listing()
    require(assembled == image, "listing assembly differs from built PLATDRV.SYS")
    return image, *parse_listing(listing, len(image))


def self_test():
    calls = [f"mov al, {v}h\nmov di, old{v}\nmov dx, int{v}\ncall hook\n" for v in VECTORS]
    source = "do_init:\n" + "".join(calls) + "init_fail:\n"
    source += "hook:\n" + "\n".join(HOOK_BODY) + "\n"
    check_init(source)
    for mutant, expected in (
            (source + "int74: iret\n", "obsolete"),
            (source.replace("mov ah, 25h", "mov ax, 2509h"), "pinned vector routine"),
            (source.replace("28h", "09h").replace("old28", "old09").replace("int28", "int09"),
             "obsolete"),
            (source.replace(calls[2], ""), "INIT hooks"),
            (source.replace("int13", "int08"), "wrong vector storage or handler"),
            (source.replace(calls[0], calls[0] * 2), "INIT hooks")):
        try:
            check_init(mutant)
        except ValueError as error:
            require(expected in str(error), f"wrong mutation failure: {error}")
        else:
            raise ValueError("INIT hook mutation escaped")
    print("DOS INIT hook mutation tests passed")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("image", type=Path, nargs="?")
    parser.add_argument("--self-test", action="store_true")
    parser.add_argument("--fixtures-only", action="store_true")
    args = parser.parse_args()
    if args.self_test:
        self_test()
    if not args.fixtures_only:
        check_init(SOURCE.read_text(encoding="ascii"))
        if args.image:
            _, labels, instructions = load_listing(args.image)
            check_hook([asm for _, asm, scope in instructions if scope == "hook"])
            require(not REMOVED.search(" ".join(labels)), "obsolete assembled ISR symbol")
            check_hooks([asm for at, asm, _ in instructions
                         if labels["do_init"] <= at < labels["init_fail"]])
        print("DOS INIT hooks: 08h, 13h, 28h, 2Fh")


if __name__ == "__main__":
    try:
        main()
    except (OSError, ValueError) as error:
        sys.exit(f"DOS INIT hooks: {error}")
