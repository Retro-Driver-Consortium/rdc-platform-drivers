#!/usr/bin/env python3
"""Post-process an Open Watcom LE VxD for the Windows 3.1 WIN386 loader (ADDHDR-like):
   - data pages start on a 512-byte boundary
   - preload page count filled in
   - entry point flags = exported + shared
   - MZ image size covers the whole file
   - optionally append the Win16 Windows resource record to the LE image"""
import argparse
from pathlib import Path
import struct

parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument("image", type=Path)
parser.add_argument("--dynamic", action="store_true")  # Windows 95 VXDLDR: entry flags only
parser.add_argument("--version-resource", type=Path)
args = parser.parse_args()
p = args.image
dynamic = args.dynamic
d = bytearray(p.read_bytes())
le = struct.unpack_from("<I", d, 0x3C)[0]
assert d[le:le+2] == b"LE"
datapg = struct.unpack_from("<I", d, le + 0x80)[0]
nonres = struct.unpack_from("<I", d, le + 0x88)[0]
pad = (-datapg) % 512
if dynamic:
    pad = 0
if pad:
    d[datapg:datapg] = bytes(pad)
    struct.pack_into("<I", d, le + 0x80, datapg + pad)
    if nonres:
        struct.pack_into("<I", d, le + 0x88, nonres + pad)
objtab = struct.unpack_from("<I", d, le + 0x40)[0] + le
nobj = struct.unpack_from("<I", d, le + 0x44)[0]
pre = 0
for i in range(nobj):
    vsize, base, flags, pidx, pcnt, _ = struct.unpack_from("<6I", d, objtab + i * 24)
    if flags & 0x40:
        pre += pcnt
    if not dynamic:
        struct.pack_into("<I", d, objtab + i * 24 + 8, flags | 0x0004)
if not dynamic:
    struct.pack_into("<I", d, le + 0x84, pre)
ent = struct.unpack_from("<I", d, le + 0x5C)[0] + le
cnt, typ = d[ent], d[ent + 1]
if typ == 3:
    for i in range(cnt):
        d[ent + 4 + i * 5] |= 0x02
if args.version_resource:
    resource = bytearray(args.version_resource.read_bytes())
    # Microsoft-format Win16 .RES holds the same ordinal record as IMAGE_VXD_HEADER.
    if len(resource) < 84:
        parser.error("truncated Win16 version resource")
    type_tag, kind, name_tag, name, _, size = struct.unpack_from("<BHBHHI", resource)
    if (type_tag, kind, name_tag, name, size) != (0xff, 16, 0xff, 1, len(resource) - 12):
        parser.error("expected a single Win16 RT_VERSION resource with id 1")
    if struct.unpack_from("<II", d, le + 0xb8) != (0, 0):
        parser.error("LE Windows resource table is already present")
    # The resource compiler may supply file dates. Leave both fields zero.
    struct.pack_into("<II", resource, 32 + 44, 0, 0)
    struct.pack_into("<II", d, le + 0xb8, len(d), len(resource))
    d.extend(resource)
n = len(d)
struct.pack_into("<HH", d, 2, n % 512, (n + 511) // 512)
p.write_bytes(d)
print("%s: pad %d, %d preload pages" % (p, pad, pre))
