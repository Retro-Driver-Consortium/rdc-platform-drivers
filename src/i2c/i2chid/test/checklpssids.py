# SPDX-License-Identifier: GPL-2.0-or-later
# The class 11h id list of dwi2c.c (lpss_i2c_ids, with clocks) must be the NT driver's list
# (lpssids.h), and the 9x package INF must bind exactly those ids.
import re, sys, pathlib
here = pathlib.Path(__file__).resolve().parent
nt = dict((int(a, 16), int(b)) for a, b in re.findall(r'DW_PCI\(([0-9A-F]{4}), *(\d+)\)',
          (here / '../../i2chidnt/lpssids.h').read_text()))
src = (here / '../dwi2c.c').read_text()
body = src[src.index('lpss_i2c_ids[] = {'):]
body = body[:body.index('};')]
x9 = dict((int(a, 16), int(b)) for a, b in re.findall(r'\{0x([0-9A-F]{4}),(\d+)\}', body))
bad = 0
if nt != x9:
    print('lpss id lists differ: only NT %s, only 9x %s, clock differs %s' % (
        sorted(set(nt) - set(x9)), sorted(set(x9) - set(nt)),
        sorted(i for i in set(nt) & set(x9) if nt[i] != x9[i])))
    bad = 1
for inf in sys.argv[1:]:
    ids = set(int(i, 16) for i in re.findall(r'PCI\\VEN_8086&DEV_([0-9A-F]{4})\s*$',
              pathlib.Path(inf).read_text(), re.M))
    if ids != set(nt):
        print('%s binds a different set: missing %s, extra %s' % (inf, sorted(set(nt) - ids), sorted(ids - set(nt))))
        bad = 1
if not bad:
    print('lpss id lists match (%d ids)' % len(nt))
sys.exit(bad)
