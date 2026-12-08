#!/usr/bin/env python3
"""symbolize_reports.py <symbolizer> <log> > <summary>

The reports of a run made with symbolize=0 (run_sanitizers.sh: symbolized in the run, a report took minutes):
their stack frames, "(module+0xoffset)", symbolized after the run, and
one line per distinct report - its kind, where (UBSan: the file:line it carries; ASan: the first frames of the
game's own code) - with its count.
"""
import collections
import os
import re
import subprocess
import sys

SRC_MARK = 'daikatana-restoration-project/'
FRAME = re.compile(r'^\s*#(\d+) 0x[0-9a-f]+ +\(([^+()]+)\+(0x[0-9a-f]+)\)')

symbolizer, log = sys.argv[1], sys.argv[2]
lines = open(log, errors='replace').read().splitlines()

# every (module, offset) of every frame, symbolized in one llvm-symbolizer run per module
wanted = collections.defaultdict(set)
for line in lines:
    m = FRAME.match(line)
    if m:
        wanted[m.group(2)].add(m.group(3))
symbols = {}
# no debuginfod: Ubuntu sets DEBUGINFOD_URLS, and llvm-symbolizer then fetches the system libraries' debug info
# over the network, frame after frame (minutes per report)
env = dict(os.environ)
env.pop('DEBUGINFOD_URLS', None)
for module, offsets in wanted.items():
    # the game's own libraries only (not libc, Mesa, SDL)
    if module.startswith('/usr/') or module.startswith('/lib'):
        continue
    offsets = sorted(offsets)
    try:
        out = subprocess.run([symbolizer, '--obj=' + module, '--demangle', '--no-inlines'] + offsets,
                             capture_output=True, text=True, timeout=600, env=env).stdout
    except (OSError, subprocess.TimeoutExpired):
        continue
    # one block per address: function, file:line:col, blank line
    blocks = [b.splitlines() for b in out.strip().split('\n\n')]
    for off, block in zip(offsets, blocks):
        if len(block) >= 2 and SRC_MARK in block[1]:
            # the game's own code (not the sanitizers' interceptors, not libc)
            symbols[(module, off)] = '%s %s' % (block[0], block[1].split(SRC_MARK)[-1])


def frame_text(line):
    """the frame as function file:line when it is the game's own code, else None"""
    m = FRAME.match(line)
    if not m:
        return None
    return symbols.get((m.group(2), m.group(3)))


reports = collections.Counter()
i = 0
while i < len(lines):
    line = lines[i]
    if ': runtime error: ' in line:
        text = line.split(SRC_MARK)[-1]
        text = re.sub(r'0x[0-9a-f]+', 'ADDR', text)
        text = re.sub(r'(for type [^,]*),.*', r'\1', text)
        reports['UBSAN ' + text] += 1
    elif 'ERROR: AddressSanitizer' in line:
        kind = re.sub(r'^.*AddressSanitizer: ', '', line)
        kind = re.sub(r' on address.*| memory ranges.*', '', kind)
        frames = []
        j = i + 1
        # the first frames of the game's own code under the report (its access, then the allocation's stack)
        while j < len(lines) and 'SUMMARY' not in lines[j] and 'ERROR: AddressSanitizer' not in lines[j]:
            f = frame_text(lines[j])
            if f and len(frames) < 4:
                frames.append(f)
            j += 1
        reports['ASAN %s | %s' % (kind, ' <- '.join(frames))] += 1
        i = j
        continue
    i += 1

for text, count in reports.most_common():
    print('%5d %s' % (count, text))
