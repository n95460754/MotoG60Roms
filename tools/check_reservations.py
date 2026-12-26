#!/usr/bin/env python3
"""
Every fixed carve-out of the phone's Android tree must be reserved in U-Boot's tree too, or the kernel could be placed on it;
the UFS and SD hosts must be off; HakiOS's payload area must touch no carve-out.

usage: check_reservations.py PHONE.dtb U-BOOT.dtb
"""
import re, subprocess, sys


def regions(path):
    text = subprocess.run(['dtc', '-I', 'dtb', '-O', 'dts', path], capture_output=True, text=True, check=True).stdout
    start = text.index('reserved-memory {')
    depth, end = 0, start
    while True:
        depth += {'{': 1, '}': -1}.get(text[end], 0)
        end += 1
        if depth == 0 and text[end - 1] == '}':
            break
    found = []
    for name, body in re.findall(r'\n\t\t([^\s{]+) \{(.*?)\n\t\t\};', text[start:end], re.S):
        reg = re.search(r'\breg = <([^>]+)>', body)
        if reg:
            c = [int(x, 16) for x in reg[1].split()]
            found.append((name, c[0] << 32 | c[1], c[2] << 32 | c[3]))
    return text, found


_, phone = regions(sys.argv[1])
text, ours = regions(sys.argv[2])
bad = 0
print(f'{len(phone)} fixed carve-outs on the phone, {len(ours)} regions in U-Boot')
for name, base, size in phone:
    at = base                                   # covered by one of ours, or by several end to end
    for _, b, s in sorted(ours, key=lambda r: r[1]):
        if b <= at < b + s:
            at = b + s
    ok = at >= base + size
    bad += not ok
    print('ok  ' if ok else 'FAIL', f'{base:#x}+{size:#x}', name)
    if base < 0xF4000000 and base + size > 0xF0000000:
        bad += 1
        print('FAIL the payload area overlaps', name)
for node in ('ufshc@1d84000', 'mmc@7c4000', 'mmc@8804000'):
    body = re.search(re.escape(node) + r' \{(.*?)\n\t\t\};', text, re.S)
    off = body is None or 'status = "disabled"' in body[1]
    bad += not off
    print('ok  ' if off else 'FAIL', node, 'is off')
sys.exit(bool(bad))
