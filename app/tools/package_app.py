#!/usr/bin/env python3
"""Release zip for Ghost Play, after engine/scripts/build-native-mac.sh.

usage: package_app.py <version>

Zips the built title folder (one PPSA99461 folder: eboot, helper, modules, sce_sys) into
releases/<version>/ with a SHA256SUMS file, and refuses to if any file still carries a path
from this Mac or an email address.
"""
import hashlib
import os
import re
import subprocess
import sys
import zipfile

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), '..', '..'))
TITLE = 'PPSA99461'
APP = os.path.join(ROOT, 'engine', 'build-mac', 'app', TITLE)
HOME = os.path.expanduser('~').encode()
# A home folder or a full email address (Jellyfin's /Users/ API routes and the keyboard's "@gmail.com"
# key are fine), plus any names listed in GP_LEAK_MARKS (comma-separated).
LEAKS = (HOME, re.compile(rb'/Users/[^/\s"]+/(?:Developer|Desktop|Documents|Downloads)'),
         re.compile(rb'[A-Za-z0-9._%+-]+@(?:gmail|hotmail|outlook|protonmail|icloud)\.'),
         *(mark.encode() for mark in os.environ.get('GP_LEAK_MARKS', '').split(',') if mark))


def main():
    version = sys.argv[1]
    out_dir = os.path.join(ROOT, 'releases', version)
    os.makedirs(out_dir, exist_ok=True)
    out = os.path.join(out_dir, f'Ghost-Play-{TITLE}.zip')
    integrity = subprocess.run([os.path.join(ROOT, 'engine', 'build-mac', 'host', 'ps5-native-tool'), 'self',
                                '--inspect', '--file', os.path.join(APP, 'eboot.bin')], capture_output=True, text=True)
    if integrity.returncode != 0:
        sys.exit('eboot.bin failed the SELF check:\n' + integrity.stdout + integrity.stderr)
    # A helper built with an older SDK ends before main() on newer firmware and says nothing.
    if subprocess.run([sys.executable, '-I', os.path.join(ROOT, 'engine', 'tools', 'payload_firmware.py'),
                       os.path.join(APP, 'ghostplay-helper.elf')]).returncode != 0:
        sys.exit('the helper does not start on every firmware: build it with a newer SDK (GP_HELPER_SDK)')
    leaks = []
    tmp = out + '.tmp'
    with zipfile.ZipFile(tmp, 'w', zipfile.ZIP_DEFLATED) as package:
        for root, dirs, files in os.walk(APP):
            dirs.sort()
            for name in sorted(files):
                if name.startswith('.'):
                    continue
                path = os.path.join(root, name)
                data = open(path, 'rb').read()
                if any((mark.search(data) if hasattr(mark, "search") else mark in data) for mark in LEAKS):
                    leaks.append(os.path.relpath(path, APP))
                package.write(path, os.path.relpath(path, os.path.dirname(APP)))
        # The licence and third-party notices (PS5 React's attribution among them) go with the binary.
        for name in ('LICENSE', 'THIRD_PARTY_NOTICES.md'):
            package.write(os.path.join(ROOT, name), f'{TITLE}/{name}')
    if leaks:
        os.remove(tmp)
        sys.exit('identifying strings left in: ' + ', '.join(leaks))
    os.replace(tmp, out)
    digest = hashlib.sha256(open(out, 'rb').read()).hexdigest()
    open(os.path.join(out_dir, 'SHA256SUMS'), 'w').write(f'{digest}  {os.path.basename(out)}\n')
    print(out)
    print(digest)


if __name__ == '__main__':
    main()
