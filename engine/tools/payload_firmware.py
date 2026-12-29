#!/usr/bin/env python3
"""Checks that payloads start on every firmware Ghost Play supports.

    payload_firmware.py FILE...      (payload ELFs, or an SDK's target/lib/crt1.o)

The payload SDK's startup code (crt1.o) compares the console's firmware with every version it knows, and on any other it ends
the program before main(), with no message and no log line: no helper, so no drives, no network and no discs. This looks for those comparisons (cmp
with the version, not the number alone, which can be in other data by chance). After JohninNL's check in PS5VR 1.4.20.
Exits 0 when every file knows every version in NEEDED, 1 when one does not (and names what is missing), 2 on a wrong call.
"""
import re
import struct
import sys
from pathlib import Path

# 5.50 to 14.42, as the payload SDK lists them. A new firmware needs an SDK that has it, then its line here.
NEEDED = (0x0550, 0x0602, 0x0650, 0x0720, 0x0740, 0x0761, 0x0840, 0x0860, 0x0900, 0x0905, 0x0920, 0x0940, 0x0960,
          0x1001, 0x1020, 0x1040, 0x1060, 0x1100, 0x1140, 0x1160, 0x1200, 0x1202, 0x1220, 0x1240, 0x1260, 0x1270,
          0x1300, 0x1320, 0x1340, 0x1342, 0x1360, 0x1400, 0x1410, 0x1420, 0x1422, 0x1423, 0x1440, 0x1442)


def missing(data):
    """The versions of NEEDED that the file does not compare with: cmp eax (3d) or cmp r32 (81 /7) and the number."""
    return [fw for fw in NEEDED
            if not re.search(rb"(?:\x3d|\x81[\xf8-\xff])" + re.escape(struct.pack("<I", fw << 16)), data, re.S)]


def main(argv):
    if len(argv) < 2:
        print("usage: payload_firmware.py FILE...", file=sys.stderr)
        return 2
    rc = 0
    for name in argv[1:]:
        path = Path(name)
        data = path.read_bytes() if path.is_file() else b""
        if data[:4] != b"\x7fELF":
            print(f"payload_firmware.py: {name} is not an ELF file", file=sys.stderr)
            return 2
        lost = missing(data)
        if lost:
            versions = ", ".join(f"{fw >> 8:x}.{fw & 0xff:02x}" for fw in lost)
            print(f"payload_firmware.py: {path.name} does not start on firmware {versions}", file=sys.stderr)
            rc = 1
    return rc


if __name__ == "__main__":
    sys.exit(main(sys.argv))
