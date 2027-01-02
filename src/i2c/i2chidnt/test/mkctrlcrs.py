#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Write ctrlcrs.inc: SSDTs with I2C controllers in ACPI mode whose address
_CRS fetches from the firmware's NVS memory at run time.

The Bay Trail and the Haswell device have the shape coreboot gives them
(src/soc/intel/baytrail/acpi/lpss.asl, src/southbridge/intel/lynxpoint/acpi/
serialio.asl, GPL-2.0): the same objects and the same statements, written here
anew. The Sunrise Point device follows the same pattern with the field created
beside the buffer. Each controller has one HID over I2C device.

  python mkctrlcrs.py [file.inc]          the host test's tables
  python mkctrlcrs.py --aml FILE NVS [fail|baytrail] [irqN]   one table for a guest;
          the address stands in the second dword of NVS, that of the second window
          in the third; irqN in place of the line real firmware gives
"""
import struct
import sys
from pathlib import Path
from uuid import UUID

ONES, ONE, ZERO = b"\xFF", b"\x01", b"\x00"


def pkg(op, body):
    if len(body) + 1 <= 0x3F:
        return op + bytes([len(body) + 1]) + body
    for n in (1, 2, 3):
        size = len(body) + 1 + n
        if size < 1 << (4 + 8 * n):
            return op + bytes([n << 6 | size & 15]) + (size >> 4).to_bytes(n, "little") + body
    raise ValueError("package too large")


def dw(v): return b"\x0C" + struct.pack("<I", v)
def by(v): return b"\x0A" + bytes([v])
def text(s): return b"\x0D" + s.encode() + b"\0"
def name(n, v): return b"\x08" + n + v
def buf(d): return pkg(b"\x11", by(len(d)) + d)
def device(n, body): return pkg(b"\x5B\x82", n + body)
def scope(n, body): return pkg(b"\x10", n + body)
def method(n, body, flags=0): return pkg(b"\x14", n + bytes([flags]) + body)
def when(cond, body): return pkg(b"\xA0", cond + body)
def equal(a, b): return b"\x93" + a + b
def differs(a, b): return b"\x92\x93" + a + b
def store(a, b): return b"\x70" + a + b
def ret(a): return b"\xA4" + a
def create_dword(b, at, n): return b"\x8A" + b + by(at) + n
def region(n, space, base, size): return b"\x5B\x80" + n + bytes([space]) + base + by(size)


def field(n, units, access=3):
    body = n + bytes([access])
    for unit, bits in units:
        size = bytes([bits]) if bits < 64 else bytes([0x40 | bits & 15, bits >> 4])
        body += (unit or b"\0") + size
    return pkg(b"\x5B\x81", body)


def memory(base, size): return b"\x86\x09\x00\x01" + struct.pack("<II", base, size)
LINE = []


def irq(n, shared=False):
    """Level triggered and active low, as the firmware of each describes it."""
    return b"" if LINE == [0] else b"\x89\x06\x00" + bytes([0x0D if shared else 0x05]) + b"\x01" + \
        struct.pack("<I", LINE[0] if LINE else n)


def dma(a, b): return b"\x55" + struct.pack("<HHB", a, b, 2)


END = b"\x79\x00"
HID_DSM = UUID("3cdff6f7-4267-4555-ad05-b30a3d8938de").bytes_le


def pad(route, address=0x2C):
    path = route.encode() + b"\0"
    bus = struct.pack("<BBBBHBHIH", 1, 0, 1, 2, 0, 1, 6, 400000, address) + path
    dsm = when(equal(b"\x68", buf(HID_DSM)), when(equal(b"\x6A", ONE), ret(by(0x20))))
    return device(b"TPD0", name(b"_HID", text("PNP0C50")) +
                  name(b"_CRS", buf(b"\x8E" + struct.pack("<H", len(bus)) + bus + END)) +
                  method(b"_DSM", dsm + ret(buf(b"\0")), 4))


def nvs(base):
    """S1EN, S1B0, S1B1 and a second base, as the fields of a global NVS area."""
    return region(b"GNVS", 0, dw(base), 0x40) + field(
        b"GNVS", [(b"S1EN", 32), (b"S1B0", 32), (b"S1B1", 32), (b"S0EN", 32)])


def present():
    return method(b"_STA", when(equal(b"\\S1EN", ONE), ret(by(15))) + ret(ZERO))


def power(pointer):
    return (region(b"KEYS", 0, pointer, 0xFF) + field(b"KEYS", [(None, 0x84 * 8), (b"PSAT", 32)]) +
            method(b"_PS0", b"\x7B" + b"PSAT" + dw(0xFFFFFFFC) + b"PSAT") +
            method(b"_PS3", b"\x7D" + b"PSAT" + by(3) + b"PSAT"))


def baytrail(crs=b""):
    body = name(b"_HID", text("80860F41")) + name(b"_UID", ONE)
    body += name(b"SSCN", pkg(b"\x12", b"\x03" + b"\x0B\x00\x02" * 2 + by(6)))
    body += name(b"RBUF", buf(memory(0, 0x1000) + irq(32) + dma(0x10, 0) + dma(0x11, 1) + END))
    body += method(b"_CRS", create_dword(b"^RBUF", 4, b"RBAS") + (crs or store(b"\\S1B0", b"RBAS")) +
                   ret(b"^RBUF"))
    return device(b"I2C1", body + present() + power(b"S1B1") + pad("\\_SB.I2C1"))


def haswell():
    body = method(b"_HID", ret(text("INT33C2"))) + name(b"_CID", text("INT33C2")) + name(b"_UID", ONE)
    body += name(b"RBUF", buf(memory(0, 0) + irq(7, True) + END))
    body += name(b"DBUF", buf(dma(0x18, 4) + dma(0x19, 5) + END))
    fill = create_dword(b"^RBUF", 4, b"B0AD") + create_dword(b"^RBUF", 8, b"B0LN")
    fill += store(b"\\S1B0", b"B0AD") + store(b"\x0B\x00\x10", b"B0LN")
    both = pkg(b"\xA0", differs(b"\\S0EN", ZERO) + ret(b"\x84" + b"RBUF" + b"DBUF" + ZERO))
    body += method(b"_CRS", when(differs(b"\\S1B0", ZERO), fill) + both + ret(b"RBUF"))
    body += region(b"SPRT", 0, b"\x72\\S1B1" + by(0x84) + ZERO, 4) + field(b"SPRT", [(b"SPCS", 32)])
    body += method(b"_PS0", b"^^LPD0\x71SPCS", 8) + method(b"_PS3", b"^^LPD3\x71SPCS", 8)
    # the helpers stand beside the device; each changes what its argument refers to
    helpers = method(b"LPD0", b"\x7B\x83\x68" + dw(0xFFFFFFFC) + b"\x68", 9)
    helpers += method(b"LPD3", b"\x7D\x83\x68" + by(3) + b"\x68", 9)
    return helpers + device(b"I2C0", body + present() + pad("\\_SB.I2C0"))


def sunrise():
    body = name(b"_HID", text("INT3447")) + name(b"_UID", ONE)
    body += name(b"RBUF", buf(memory(0, 0x1000) + irq(16) + END))
    body += create_dword(b"RBUF", 4, b"BVAL")
    body += method(b"_CRS", store(b"S1B0", b"BVAL") + ret(b"RBUF"))
    return device(b"I2C1", body + present() + pad("\\_SB.I2C1"))


def ports():
    """_CRS that asks a chipset port for the address: refused, no result."""
    body = region(b"SMIO", 1, by(0xB2), 2) + field(b"SMIO", [(b"SMIC", 8)], 1)
    return body + baytrail(store(b"SMIC", b"RBAS"))


def endless():
    return baytrail(pkg(b"\xA2", ONE + b"\x75\x60") + store(b"\\S1B0", b"RBAS"))


def table(devices, base, title=b"CTRLCRS "):
    aml = nvs(base) + scope(b"\\_SB_", devices)
    head = bytearray(struct.pack("<4sIBB6s8sI4sI", b"SSDT", 36 + len(aml), 1, 0, b"RDC   ", title, 1, b"RDC ", 1))
    head[9] = -(sum(head) + sum(aml)) & 0xFF
    return bytes(head) + aml


def main(args):
    if args and args[0] == "--aml":
        base = int(args[2], 0)
        LINE.extend(int(a[3:]) for a in args[3:] if a.startswith("irq"))       # irq0: no interrupt
        device_aml = ports() if "fail" in args[3:] else baytrail() if "baytrail" in args[3:] else \
            haswell() if "haswell" in args[3:] else sunrise()
        Path(args[1]).write_bytes(table(device_aml, base))
        return
    out = ["/* SPDX-License-Identifier: GPL-2.0-or-later */",
           "/* Generated by mkctrlcrs.py; do not edit. */"]
    for label, body in (("CrsBayTrail", baytrail()), ("CrsHaswell", haswell()), ("CrsSunrise", sunrise()),
                        ("CrsPorts", ports()), ("CrsEndless", endless())):
        data = table(body, 0x0F000000)
        out.append("static UCHAR %s[%d] = {" % (label, len(data)))
        for i in range(0, len(data), 16):
            out.append("    " + ", ".join("0x%02X" % b for b in data[i:i + 16]) + ",")
        out.append("};")
    target = Path(args[0]) if args else Path(__file__).with_name("ctrlcrs.inc")
    target.write_bytes(("\r\n".join(out) + "\r\n").encode("ascii"))


main(sys.argv[1:])
