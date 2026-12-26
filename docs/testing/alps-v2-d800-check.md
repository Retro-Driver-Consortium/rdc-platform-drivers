# ALPS v2 pad check on a Dell Latitude D800 (or D600)

The NT input code described here moved to rdc-winhid (record 0018, slice P-NT).

What this checks: the ALPS v2 DualPoint pad (touch pad and pointing stick) of
a Latitude D800 (the pad answers the E7 report 63 03 C8; a D600 answers
22 02 14) is taken over by the PLAT PS/2 drivers in its native absolute mode,
and falls back to a plain mouse if anything goes wrong. Only the maintainers'
emulated readings exist so far; this is the first reading on the real
machine.

Before you start: make a note of the Windows installed on the laptop (the
steps are for Windows 98 SE or Me with the 9x host, or Windows 2000 or XP with
the PS/2 filter). Keep a USB or second PS/2 mouse, or the keyboard, at hand.

## Windows 98 SE and Me

1. Run `PLATINST` from the PLAT package, then restart.
2. After the restart check, in this order: the pointer moves with the touch
   pad; the pointing stick moves it too; the left, right and middle buttons
   (both the pad's and the stick's) click; a tap on the pad clicks; dragging
   along the right edge of the pad scrolls a window. Press a button while
   pushing the stick and release it while touching the pad. Then press while
   touching the pad and release while pushing the stick. The button must
   release in both cases.
3. To go back, run `PLATUNIN` and restart; the pad is a plain mouse again.

## Windows 2000 and XP

Follow the rdc-winhid instructions for installing and removing its PS/2
filter. With the filter installed, check the same input functions as above.

## What to report

Write down for each item whether it worked: pointer by pad, pointer by stick,
three buttons, tap, edge scrolling, speed and any jumpy or frozen pointer, and
whether the pad is dead after a restart (it should never be: the stock mouse
driver must still work). If the pointer by pad is the same as before the install
(slow, no edge scrolling, no tap) the pad probably stayed in mouse emulation;
that is also a result worth reporting, with the laptop's model and the BIOS
version. Setting `DebugLevel` to 3 and `DebugPort` to a serial port base (NT
line) writes the detection line, which starts with "ALPS v2" when the pad was
taken over.
