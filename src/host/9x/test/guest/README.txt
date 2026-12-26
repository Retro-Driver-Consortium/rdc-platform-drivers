Windows 3.x enhanced-mode presence probes
========================================

PRES3X.386 and PRES1684.COM are test-only. build.cmd assembles and links
them into out\host\9x\guest. The host test gate compiles them. The
broadcast, DDB walk, API lookup and nested V86 readings require Windows
3.0 and 3.1 guests.

On each version, add device=PRES3X.386 to [386Enh] in the guest's
SYSTEM.INI, using a full guest path if needed. Capture debug port E9h
and boot enhanced mode twice, once with PLAT.386 initialized and once
without PLAT.386 loaded. PRES3X.386 starts after PLAT.386. Use the same
guest configuration for both boots apart from loading PLAT.386. The
nested V86 route works without PLATDRV.SYS.

Read the lines beginning with "pres3x:".

- The first line gives Get_VMM_Version as VMM=0300 or VMM=030A.
- "query" and "unknown" are informational. The private System_Control
  query replaced in design record 0006, sections 3 and 9, returned ESI=00000000 with
  PLAT.386 loaded on both guests. Both messages returned CF=1 on VMM
  0300 and CF=0 on VMM 030A. Keep the raw register, carry and table
  readings for comparison.
- "ddb self", "ddb prev" and "ddb next" give the device IDs seen as
  Init_Complete walks from PRES3X's own DDB. The combined limit is
  64 nodes. Each direction stops at a null pointer or a rejected link.
  The walk checks address bounds and page presence before reading a
  candidate DDB. A predecessor must point forward to the current DDB.
- The DDB and svc0/svc1 readings are informational. Both guests
  previously showed "ddb 6D41 absent" even with PLAT.386 loaded. If
  the walk does find PLAT, it prints the service-table pointer (sd)
  and count and tries direct calls to near entries 0 and 1.
- "v86route entry" reports the 1684h ES:DI entry and the result of
  calling it with AX=0020h in nested V86 execution from the system VM.
  With PLAT.386 loaded, require eax=00000000, nonzero edx,
  ecx=50434452, and "v86route table" with size at least 0000002C and
  version 00000001. Require a pass on each validation line: signature,
  header, size, version, table_mapped and functions_mapped.
  Without PLAT.386, require "v86route absent".
- Require the final "pres3x: pres3x done" line and a successful boot.

The Windows 3.0 and 3.1 DDK VMM.INC VxD_Desc_Block defines Next at
00h, the required device ID at 06h, and the service table pointer and
count at 30h and 34h. Its size is 38h. The Windows 95 DDK VMM.INC and
PLAT's vxd/vxdent.asm put Prev at 3Ch, after a Win32 service-table slot.
PRES3X reserves those two slots and initializes Prev with the Windows
95 marker. The 3.x headers do not declare Prev. The backward walk tests
whether VMM fills that slot on the guests.

In an enhanced-mode DOS box on each boot, run PRES1684.COM. Its first
line reports id 6D4Eh, the test-only PRES3X V86 API, and its second line
reports id 6D41h, the PLAT V86 API. The first should show an ES:DI
entry on both boots. The second should show an entry with PLAT.386
loaded and "no entry" with it absent. The helper only looks up the
entries and exits with status 0.

DOS event ring and extension probe
==================================

build.cmd assembles the test-only RINGPROBE.COM alongside the presence
probes. Run it at a DOS prompt with PLATDRV.SYS loaded. It finds the
PLAT multiplex id and prints the control block marker, event ring and
extension fields, and the result of an unknown function, to the console
and debug port E9h. Expect ring version 1, extension version 1 and size
32, a nonzero extension instance, ext_sum=00000000 and
unknown_fn=0000FFFF. The extension table pointer should be zero in DOS
before starting and after leaving enhanced-mode Windows. The instance
should stay the same across the Windows session.
