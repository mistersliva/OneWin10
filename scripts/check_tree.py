#!/usr/bin/env python3
"""check_tree.py: fails if a key, secret, full image pack, or oversized file is tracked by git. GitHub Actions runs it; run it before a commit, too."""
import os, re, subprocess, sys
os.chdir(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
HEADS = {b'MSCF': 'a cabinet', b'regf': 'a registry hive', b'Microsof': 'a PDB', b'\x7fELF': 'a Linux program'}
# Small Windows overlay binaries (.dll/.exe/.sys) under app/overlay/ are bundled into the APK
# so users receive driver/app/DLL fixes via APK updates instead of re-downloading the large windows.w10p image.
OVERLAY_PREFIX = 'app/overlay/'
OVERLAY_MAX_BYTES = 5 << 20
NON_OVERLAY_HEADS = {b'MZ': 'a Windows program outside app/overlay/'}
NAMES = re.compile(r'\.(jks|keystore|p12|pfx|pem|w10p|cab|winmd|pdb|apk|appx)$|(^|/)(password|\.env|local\.properties)$', re.I)
NON_OVERLAY_NAMES = re.compile(r'\.(dll|exe|sys)$', re.I)
SECRET = re.compile(rb'-----BEGIN [A-Z ]*PRIVATE KEY-----|gh[pousr]_[A-Za-z0-9]{36}|AKIA[0-9A-Z]{16}')
files = [f for f in subprocess.run(['git', 'ls-files', '-z'], check=True, capture_output=True, text=True).stdout.split('\0') if f and os.path.isfile(f)]
bad = []
for f in files:
    with open(f, 'rb') as h: data = h.read()
    in_overlay = f.startswith(OVERLAY_PREFIX)
    limit = OVERLAY_MAX_BYTES if in_overlay else (10 << 20)
    if len(data) > limit: bad.append((f, f'larger than {limit >> 20} MB'))
    bad += [(f, what) for head, what in HEADS.items() if data.startswith(head)]
    if not in_overlay:
        bad += [(f, what) for head, what in NON_OVERLAY_HEADS.items() if data.startswith(head)]
        if NON_OVERLAY_NAMES.search(f): bad.append((f, 'a Windows binary outside app/overlay/'))
    if NAMES.search(f): bad.append((f, 'a kind of file that stays out'))
    if SECRET.search(data): bad.append((f, 'a secret'))
for f, what in bad: print(f'{f}: {what}', file=sys.stderr)
print(f'[check] {len(files)} files, {len(bad) or "nothing"} that must not be here')
sys.exit(bool(bad))
