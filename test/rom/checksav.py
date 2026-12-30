#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
# checksav.py TEST.sav TEST.dsk ORIGINAL.dsk: the sector testrom.asm wrote is
# in the .sav, and the image is as it was
import sys

sav, dsk, was = (open(f, "rb").read() for f in sys.argv[1:4])
at = 0x100 + 0x1300 + 0x100                             # track 1's first sector, &C1
k = at // 512
ok = sav[:8] == b"CPCDSK_1" and int.from_bytes(sav[8:12], "little") == len(was)
ok = ok and len(sav) == 1024 + (len(was) + 511) // 512 * 512 and sav[512 + (k >> 3)] >> (k & 7) & 1
new = sav[1024 + at:1024 + at + 12]
ok = ok and new == b"\x5aTEST    BIN"
print("  Test.sav has the sector, the image is untouched" if ok and dsk == was else "  FAIL: Test.sav: %r, image %s" % (new, "untouched" if dsk == was else "CHANGED"))
sys.exit(0 if ok and dsk == was else 1)
