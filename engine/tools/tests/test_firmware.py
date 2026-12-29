#!/usr/bin/env python3
"""No firmware may get lost: the helper starts on every one from 5.50 to 14.42, and the table for closing the app stays.

A payload built with an older SDK ends before main() on a newer firmware (Ghost Play 1.2.0's helper on 14.xx).
GP_APP=<app folder> also checks the helper of a finished build. SPDX-License-Identifier: GPL-3.0-or-later
"""
import os
import re
import struct
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

ENGINE = Path(__file__).resolve().parents[2]
TOOL = ENGINE / "tools/payload_firmware.py"
sys.path.insert(0, str(ENGINE / "tools"))
from payload_firmware import NEEDED  # noqa: E402

FW14 = (0x1400, 0x1410, 0x1420, 0x1422, 0x1423, 0x1440, 0x1442)
# libSceSystemService's tables: (sceShellCoreUtilExitApp, anchor address), read from those firmwares' libraries.
EXIT_APP = {1442: (0x10a00, 0x38f4c), 1360: (0x10ab0, 0x38d8c), 1240: (0x10af0, 0x38bfc), 1040: (0x10bd0, 0x345dc),
            1001: (0x10bd0, 0x3459c), 550: (0x10550, 0x3c053)}


def compare(fw):
    return b"\x41\x81\xfe" + struct.pack("<I", fw << 16)


class Payload(unittest.TestCase):
    def check(self, data):
        with tempfile.TemporaryDirectory() as folder:
            file = Path(folder) / "payload.elf"
            file.write_bytes(data)
            r = subprocess.run([sys.executable, "-I", str(TOOL), str(file)], capture_output=True, text=True)
            return r.returncode, r.stderr

    def test_the_list_only_grows(self):
        self.assertEqual((min(NEEDED), max(NEEDED), len(NEEDED)), (0x0550, 0x1442, 38))
        self.assertLessEqual(set(FW14), set(NEEDED))

    def test_a_new_sdk_passes(self):
        self.assertEqual(self.check(b"\x7fELF" + b"".join(map(compare, NEEDED)))[0], 0)

    def test_an_sdk_that_ends_at_13_60(self):
        rc, said = self.check(b"\x7fELF" + b"".join(compare(fw) for fw in NEEDED if fw <= 0x1360))
        self.assertEqual(rc, 1)
        self.assertIn("firmware 14.00, 14.10, 14.20, 14.22, 14.23, 14.40, 14.42", said)

    def test_the_number_alone_does_not_count(self):
        self.assertEqual(self.check(b"\x7fELF" + b"".join(b"\0" + struct.pack("<I", fw << 16) for fw in NEEDED))[0], 1)

    def test_builds_and_the_package_ask(self):
        build = (ENGINE / "scripts/build.sh").read_text()
        checks = re.findall(r'^"\$\{KNOWS_FW\[@\]\}" (.*)$', build, re.M)
        self.assertEqual(len(checks), 2)
        self.assertIn("crt1.o", checks[0])
        self.assertIn("ghostplay-helper.elf", checks[1])
        for line in checks:
            self.assertIn("|| die ", line)
        self.assertIn("payload_firmware.py", (ENGINE.parent / "app/tools/package_app.py").read_text())

    @unittest.skipUnless(os.environ.get("GP_APP"), "GP_APP names no build")
    def test_a_finished_build(self):
        self.assertEqual(self.check((Path(os.environ["GP_APP"]) / "ghostplay-helper.elf").read_bytes()), (0, ""))


class Tables(unittest.TestCase):
    def test_closing_the_app(self):
        source = ENGINE / "src"
        text = "".join(path.read_text() for path in source.glob("vr_exports_*.h"))
        listed = re.findall(r"^    EXPORT_TABLE\((\d+), libSceSystemService\),$", (source / "vr_exports.h").read_text(), re.M)
        have = {}
        for fw in listed:
            offset = re.search(rf'Exports_{fw}\[\] = \{{\s*\{{"sceShellCoreUtilExitApp", (0x\w+)\}}', text)[1]
            anchor = re.search(rf"klibSceSystemServiceAnchor_{fw} = \{{(0x\w+),", text)[1]
            have[int(fw)] = (int(offset, 16), int(anchor, 16))
        self.assertEqual(have, EXIT_APP)


if __name__ == "__main__":
    unittest.main()
