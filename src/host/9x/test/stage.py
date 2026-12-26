#!/usr/bin/env python3
"""stage.py - build the staging tree that mirrors WINUSB 1.4's layout.

Reads layout.txt (this folder): one line per file with this repository's
path, WINUSB 1.4's path under src/, and the SHA-256 of the file here. The
hash is of the file's bytes with CRLF normalised to LF, so it is the same
whatever line endings a checkout gives the working tree. Every file is
hashed before it is copied; a file changed here without layout.txt being
updated stops the run, naming the file and its hash.

The tree is written under out/host/9x/stage/src/ (never outside out/). The
three test folders each carry an identical tp.h; they stage as the one
src/tests/host/tp/tp.h. The module sources include usb.h unguarded, and the
host's usb.h is written new later (record 0001, section 3.3), so a
placeholder src/core/usb.h with an empty body is written here; tp.h defines
USB_H, so that body is never read."""

import hashlib
import pathlib
import sys

HERE = pathlib.Path(__file__).resolve().parent
REPO = HERE.parents[3]
STAGE = REPO / "out" / "host" / "9x" / "stage"
SRC = STAGE / "src"
LAYOUT = HERE / "layout.txt"

USB_H_STUB = (
    "/* usb.h - placeholder for the staged module tests. tp.h defines USB_H,\n"
    "   so the host's usb.h (written new, record 0001 section 3.3) is never\n"
    "   read here; the module sources include this name unguarded, so the\n"
    "   staged tree holds a file under it with an empty body. */\n"
    "#ifndef USB_H\n"
    "#define USB_H\n"
    "#endif\n"
)


def hash_lf(data):
    return hashlib.sha256(data.replace(b"\r\n", b"\n")).hexdigest()


def read_map():
    entries = []
    for line in LAYOUT.read_text(encoding="ascii").splitlines():
        s = line.strip()
        if not s or s.startswith("#"):
            continue
        parts = s.split()
        if len(parts) != 3:
            raise SystemExit("layout.txt: expected three columns: %s" % line)
        repo_path, win_path, want = parts
        if len(want) != 64 or any(c not in "0123456789abcdef" for c in want):
            raise SystemExit("layout.txt: bad hash on line: %s" % line)
        entries.append((repo_path, win_path, want))
    if not entries:
        raise SystemExit("layout.txt: no files listed")
    return entries


def stage():
    entries = read_map()
    SRC.mkdir(parents=True, exist_ok=True)
    written = {}
    for repo_path, win_path, want in entries:
        src = REPO / repo_path
        if not src.is_file():
            raise SystemExit("missing here: %s" % repo_path)
        data = src.read_bytes()
        got = hash_lf(data)
        if got != want:
            raise SystemExit(
                "hash mismatch: %s\n"
                "  in layout.txt: %s\n"
                "  here:          %s\n"
                "update layout.txt if the change is intended" % (repo_path, want, got))
        dst = STAGE / win_path
        if dst.resolve().is_relative_to(STAGE.resolve()) is False:
            raise SystemExit("layout.txt: path escapes out/: %s" % win_path)
        norm = data.replace(b"\r\n", b"\n")
        if win_path in written:
            # several folders here carry the same WINUSB file (tp.h): they must agree
            if written[win_path] != norm:
                raise SystemExit("layout.txt: %s is mapped from files that differ" % win_path)
            continue
        dst.parent.mkdir(parents=True, exist_ok=True)
        dst.write_bytes(norm)
        written[win_path] = norm
    (SRC / "core" / "usb.h").parent.mkdir(parents=True, exist_ok=True)
    (SRC / "core" / "usb.h").write_bytes(USB_H_STUB.encode("ascii"))
    return SRC


if __name__ == "__main__":
    try:
        out = stage()
    except SystemExit as e:
        print(str(e), file=sys.stderr)
        sys.exit(1)
    print("staged under %s" % out)
