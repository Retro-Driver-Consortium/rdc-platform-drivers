# hdrcheck.py <snapshot core/usb.h>: the host's usb.h must hold the snapshot's
# core/usb.h lines 293-345 (the HID mouse, gesture engine, ps2tp, kbc and smbtp
# declarations) with the same text, so the modules include it unchanged.
# The snapshot path is given on the command line; line endings are ignored.
from pathlib import Path
import os
import re
import sys


def check_infs(here):
    path = Path(here, "..", "inf", "PLATDEV.INF")
    for number, line in enumerate(path.read_text(encoding="ascii").splitlines(), 1):
        line = line.split(";", 1)[0].strip().lower()
        if re.match(r'^"?(system|win)\.ini"?\s*,', line) and re.search(r'\bwin4g\b', line):
            print("INF check: %s:%d: WIN4G startup belongs to PLATINST" % (path.name, number),
                  file=sys.stderr)
            return 1
    infs = sorted(Path(here, "..", "inf").glob("*.INF"))
    for path in infs:
        for number, line in enumerate(path.read_text(encoding="ascii").splitlines(), 1):
            line = line.split(";", 1)[0]
            if re.search(r'\b(?:PLAT\.PDR|PLATDSK\.INF|IOSUBSYS)\b', line, re.I):
                print("INF check: %s:%d: obsolete IOS package entry" % (path.name, number),
                      file=sys.stderr)
                return 1
    print("INF check: 1 startup entry check passed, package scan covered %d INF file(s)" % len(infs))
    return 0


def check_retired_files(here):
    setup = Path(here, "..", "setup")
    path = setup / "retired-files.txt"
    source = (setup / "winsetup.c").read_text(encoding="ascii")
    package = re.search(r'\bpkgfiles\[\]\s*=\s*\{(.*?)\n\};', source, re.S)
    uninstall = re.findall(r'^#ifdef UNINST\n(.*?)^#endif', package[1], re.M | re.S) if package else []
    recognised = set(re.findall(r'\{\s*"([^"]+)"', "\n".join(uninstall)))
    names = set()
    for number, line in enumerate(path.read_text(encoding="ascii").splitlines(), 1):
        fields = line.split("#", 1)[0].split()
        if not fields:
            continue
        if len(fields) != 4:
            print("Retired files check: %s:%d: expected four columns" % (path.name, number),
                  file=sys.stderr)
            return 1
        name, size, digest, _ = fields
        if (name.upper() in names or not re.fullmatch(r'[0-9]+|-', size)
                or not re.fullmatch(r'[0-9a-f]{64}|-', digest)):
            print("Retired files check: %s:%d: duplicate name or invalid size or hash" %
                  (path.name, number), file=sys.stderr)
            return 1
        if name not in recognised:
            print("Retired files check: %s:%d: %s missing from uninstall package list" %
                  (path.name, number, name), file=sys.stderr)
            return 1
        names.add(name.upper())
    if not names:
        print("Retired files check: no entries", file=sys.stderr)
        return 1
    print("Retired files check: %d entries passed" % len(names))
    return 0


def main(argv):
    here = os.path.dirname(os.path.abspath(argv[0]))
    driver = Path(here, "..", "dos", "winstor.asm").read_text(encoding="ascii")
    name = re.search(r"^%define[ \t]+HDRNAME[ \t]+'([^']+)'", driver, re.M)
    if (not name or len(name[1]) != 8 or "$" not in name[1]
            or not re.search(r"^[ \t]+db[ \t]+HDRNAME[ \t]*(?:;.*)?$", driver, re.M)):
        print("Header check: winstor.asm must emit an eight-byte device name containing '$'",
              file=sys.stderr)
        return 1
    print("Header check: DOS character device name is %s" % name[1])
    if check_retired_files(here):
        return 1
    if len(argv) < 2:
        return check_infs(here)
    host = os.path.join(here, "..", "core", "usb.h")
    with open(host, "r", errors="replace") as f:
        host_lines = f.read().splitlines()
    with open(argv[1], "r", errors="replace") as f:
        snap_lines = f.read().splitlines()
    if len(snap_lines) < 345:
        print("Header check: %s is shorter than 345 lines" % argv[1], file=sys.stderr)
        return 1
    # the host usb.h body: from the first declaration to the last one
    if "struct hiddev;" not in host_lines or "int smbtp_active(void);" not in host_lines:
        print("Header check: the host usb.h body is not there", file=sys.stderr)
        return 1
    start = host_lines.index("struct hiddev;")
    end = host_lines.index("int smbtp_active(void);")
    body = host_lines[start:end + 1]
    want = snap_lines[292:345]      # core/usb.h lines 293-345, 1-based
    if len(body) != len(want):
        print("Header check: %d declaration lines in the host usb.h, %d in the snapshot" %
              (len(body), len(want)), file=sys.stderr)
        return 1
    bad = 0
    for i, (a, b) in enumerate(zip(body, want)):
        if a != b:
            bad += 1
            print("Header check: line %d differs" % (start + i + 1), file=sys.stderr)
            print("  host:     " + a, file=sys.stderr)
            print("  snapshot: " + b, file=sys.stderr)
    if bad:
        print("Header check: %d line(s) differ" % bad, file=sys.stderr)
        return 1
    print("Header check: usb.h matches core/usb.h lines 293-345")
    return check_infs(here)


if __name__ == "__main__":
    sys.exit(main(sys.argv))
