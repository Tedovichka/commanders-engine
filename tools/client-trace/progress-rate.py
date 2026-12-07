#!/usr/bin/env python3
"""How smoothly the clock of a factory and a structure that rises move: from the PROGRESS lines of a trace
(ClientTrace's progress <template>), the drawn frames and game frames a second, and how many times a second the
construction percent and the production percent of each object changed, while they grew.
  tools/client-trace/progress-rate.py <trace> [<trace> ...]"""
import re
import sys

LINE = re.compile(r'^(\d+) PROGRESS rf=(\d+) ms=([\d.]+) id=(\d+) t=(\S+) cp=(-?[\d.]+) pp=(-?[\d.]+) pid=(-?\d+)')


def phase(rows, key, grows):
    """The stretch while the value grows: from its first value in (0, 100) to its last; the changes in it."""
    rows = [r for r in rows if grows(r[key])]
    if len(rows) < 2:
        return None
    seconds = (rows[-1]['ms'] - rows[0]['ms']) / 1000.0
    changes = sum(1 for a, b in zip(rows, rows[1:]) if a[key] != b[key])
    drawn = rows[-1]['rf'] - rows[0]['rf']
    frames = rows[-1]['frame'] - rows[0]['frame']
    steps = [b[key] - a[key] for a, b in zip(rows, rows[1:]) if a[key] != b[key]]
    return {
        'seconds': seconds, 'changes': changes, 'per_second': changes / seconds if seconds else 0.0,
        'drawn_per_second': drawn / seconds if seconds else 0.0, 'frames_per_second': frames / seconds if seconds else 0.0,
        'largest_step': max(steps) if steps else 0.0, 'backward': sum(1 for s in steps if s < 0),
        'from': rows[0][key], 'to': rows[-1][key],
    }


def report(path):
    objects = {}
    for text in open(path, errors='replace'):
        m = LINE.match(text)
        if not m:
            continue
        frame, rf, ms, oid, name, cp, pp, pid = m.groups()
        objects.setdefault((int(oid), name), []).append({'frame': int(frame), 'rf': int(rf), 'ms': float(ms),
                                                        'cp': float(cp), 'pp': float(pp), 'pid': int(pid)})
    print(f'## {path}')
    for (oid, name), rows in sorted(objects.items()):
        construction = phase(rows, 'cp', lambda v: 0.0 < v < 100.0)
        if construction:
            print(f'{name} {oid} construction: ' + ', '.join(f'{k} {v:.2f}' if isinstance(v, float) else f'{k} {v}' for k, v in construction.items()))
        for pid in sorted({r['pid'] for r in rows if r['pid'] >= 0}):
            production = phase([r for r in rows if r['pid'] == pid], 'pp', lambda v: 0.0 < v < 100.0)
            if production:
                print(f'{name} {oid} production {pid}: ' + ', '.join(f'{k} {v:.2f}' if isinstance(v, float) else f'{k} {v}' for k, v in production.items()))


for path in sys.argv[1:]:
    report(path)
