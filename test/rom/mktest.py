#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
# mktest.py FOLDER: the tests' card: stand-in ROMs in FOLDER/BIOS (the
# program is testrom.bin, from testrom.asm beside this) and a disk image of
# two tracks with one file in its directory in FOLDER/CPC/Test.dsk. None of
# it is Amstrad's.
import os, sys, zipfile

here, out = os.path.dirname(os.path.abspath(__file__)), sys.argv[1]
os.makedirs(out + "/BIOS", exist_ok=True)
os.makedirs(out + "/CPC", exist_ok=True)
rom = open(here + "/testrom.bin", "rb").read()
assert len(rom) == 0x4000
open(out + "/BIOS/cpc6128.rom", "wb").write(rom + b"\xff" * 0x4000)
open(out + "/BIOS/amsdos.rom", "wb").write(b"\xff" * 0x4000)

name = b"TEST    BIN"
directory = bytes([0]) + name + bytes([0, 0, 0, 1, 2]) + bytes(15)
directory += b"\xe5" * (512 - len(directory))
d = b"MV - CPCEMU Disk-File\r\nDisk-Info\r\n".ljust(0x30, b"\0") + bytes([2, 1]) + (0x1300).to_bytes(2, "little")
d = d.ljust(0x100, b"\0")
for t in range(2):
    h = b"Track-Info\r\n".ljust(0x10, b"\0") + bytes([t, 0, 0, 0, 2, 9, 0x4E, 0xE5])
    order = [0xC1, 0xC6, 0xC2, 0xC7, 0xC3, 0xC8, 0xC4, 0xC9, 0xC5]
    for s in order:
        h += bytes([t, 0, s, 2, 0, 0, 0, 2])
    d += h.ljust(0x100, b"\0")
    for s in order:
        d += directory if t == 0 and s == 0xC1 else b"\xe5" * 512
open(out + "/CPC/Test.dsk", "wb").write(d)
# and zipped, as most people's games are, in the plugin's folder
os.makedirs(out + "/Amstrad CPC", exist_ok=True)
with zipfile.ZipFile(out + "/Amstrad CPC/Zipped (1985).zip", "w", zipfile.ZIP_DEFLATED) as z:
    z.writestr(zipfile.ZipInfo("Zipped (1985).dsk"), d, zipfile.ZIP_DEFLATED)
