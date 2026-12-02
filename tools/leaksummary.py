#!/usr/bin/env python3
"""Summarize a LeakSanitizer report: one line per allocation site with at
least MIN objects (default 1), most objects first. A per-iteration leak in a
program that loops N times shows up with a count of about N.
Usage: tools/leaksummary.py [MIN] < report"""
import re, sys
mn = int(sys.argv[1]) if len(sys.argv) > 1 else 1
rows, cur = [], None
for line in sys.stdin:
    m = re.match(r'(Direct|Indirect) leak of (\d+) byte\(s\) in (\d+) object', line)
    if m:
        cur = [m.group(1), int(m.group(3)), int(m.group(2)), []]
        rows.append(cur)
        continue
    m = re.match(r'\s+#(\d+) 0x[0-9a-f]+ in (\S+)(?: (\S+))?', line)
    if m and cur is not None and 1 <= int(m.group(1)) <= 4:
        loc = (m.group(3) or '').split('/')[-1]
        if loc.startswith('('): loc = ''
        cur[3].append(f"{m.group(2)}{'@'+loc if loc else ''}")
for kind, n, b, fr in sorted(rows, key=lambda r: -r[1]):
    if n >= mn:
        print(f"{kind[0]} {n:6d} obj {b:8d} B  " + ' <- '.join(fr))
