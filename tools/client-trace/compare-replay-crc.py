#!/usr/bin/env python3
"""Compares the log of a match of the authoritative server with the log of the playback of its replay, both with crcLog=1
(see docs/authoritative-server/server.example.cfg): the first logic frame whose CRC of the world differs, and on the first
frame of crcObjectsEvery where the states of the objects differ, the objects that differ, are missing or are extra.

    compare-replay-crc.py match/server.cfg.log playback/server.cfg.log [--out report.md] [--most 40]

The lines it reads:
    crc of logic frame <frame>: <crc>
    state of object <id> <template> on logic frame <frame>: <hash>

A match without crcLog, as on a node, still logs lines that name objects and orders as the logic met them: the searches that
found their goal enclosed or used up their lines, the orders of special powers, the orders that came to nothing and the
results. The playback must log the same ones in the same order; the first that differs, with the logic frame of the line of
statistics before it, bounds where the two part.
"""

import argparse
import re
import sys

CRC = re.compile(r"crc of logic frame (\d+): ([0-9a-f]+)")
FRAME = re.compile(r"logic frame (\d+), ")
PRINT = re.compile(r"(enclosed goal: .*?) which reaches|(long search: .*?), \d+ cells taken|(player \d+ orders .*)|(player \d+: the order .*)"
                   r"|(game result: .*)")
STATE = re.compile(r"state of object (\d+) (\S+) on logic frame (\d+): ([0-9a-f]+)")


def read(path):
    crcs = {}
    states = {}
    prints = []
    frame = 0
    with open(path, errors="replace") as log:
        for line in log:
            match = FRAME.search(line)
            if match:
                frame = int(match.group(1))
                continue
            match = PRINT.search(line)
            if match:
                prints.append((frame, next(group for group in match.groups() if group).strip()))
                continue
            match = CRC.search(line)
            if match:
                crcs[int(match.group(1))] = match.group(2)
                continue
            match = STATE.search(line)
            if match:
                at = int(match.group(3))
                states.setdefault(at, {})[int(match.group(1))] = (match.group(2), match.group(4))
    return crcs, states, prints


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("match")
    parser.add_argument("playback")
    parser.add_argument("--out")
    parser.add_argument("--most", type=int, default=40)
    args = parser.parse_args()
    match_crcs, match_states, match_prints = read(args.match)
    play_crcs, play_states, play_prints = read(args.playback)
    lines = []
    common_prints = min(len(match_prints), len(play_prints))
    parted = next((i for i in range(common_prints) if match_prints[i][1] != play_prints[i][1]), None)
    lines.append(f"lines that name objects and orders: {len(match_prints)} in the match, {len(play_prints)} in the playback")
    if parted is None:
        last = play_prints[common_prints - 1][0] if common_prints else 0
        lines.append(f"the same {common_prints} in the same order, the last after logic frame {last}")
    else:
        lines.append(f"line {parted + 1} differs, after logic frame {match_prints[parted][0]} of the match and {play_prints[parted][0]} of the playback:")
        lines.append(f"  match:    {match_prints[parted][1][:200]}")
        lines.append(f"  playback: {play_prints[parted][1][:200]}")
    common = sorted(set(match_crcs) & set(play_crcs))
    lines.append(f"CRC of the world: {len(match_crcs)} frames in the match, {len(play_crcs)} in the playback, {len(common)} in both")
    first = next((frame for frame in common if match_crcs[frame] != play_crcs[frame]), None)
    if first is None:
        lines.append(f"the same at every common frame, the last {common[-1] if common else 'none'}")
    else:
        before = [frame for frame in common if frame < first]
        lines.append(f"first different at logic frame {first} (match {match_crcs[first]}, playback {play_crcs[first]}), "
                     f"the same up to {before[-1] if before else 'no frame before'}")
    frames = sorted(set(match_states) & set(play_states))
    lines.append(f"states of the objects: {len(match_states)} frames in the match, {len(play_states)} in the playback, {len(frames)} in both")
    for frame in frames:
        ours = match_states[frame]
        theirs = play_states[frame]
        differ = sorted(i for i in set(ours) & set(theirs) if ours[i] != theirs[i])
        missing = sorted(set(ours) - set(theirs))
        extra = sorted(set(theirs) - set(ours))
        if not differ and not missing and not extra:
            continue
        lines.append(f"first frame of states that differ: {frame}, {len(ours)} objects in the match, {len(theirs)} in the playback; "
                     f"{len(differ)} differ, {len(missing)} only in the match, {len(extra)} only in the playback")
        for i in differ[:args.most]:
            name = ours[i][0] if ours[i][0] == theirs[i][0] else f"{ours[i][0]} / {theirs[i][0]}"
            lines.append(f"  differs: {i} {name}")
        for i in missing[:args.most]:
            lines.append(f"  only in the match: {i} {ours[i][0]}")
        for i in extra[:args.most]:
            lines.append(f"  only in the playback: {i} {theirs[i][0]}")
        break
    else:
        lines.append("the states of the objects are the same at every common frame")
    text = "\n".join(lines) + "\n"
    sys.stdout.write(text)
    if args.out:
        with open(args.out, "w") as out:
            out.write(text)
    return 0 if first is None and parted is None else 1


if __name__ == "__main__":
    sys.exit(main())
