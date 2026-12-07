#!/usr/bin/env python3
"""Compares two client traces of the same game (see Core/GameEngine/Include/Common/ClientTrace.h):
A, the normal game, which played the replay of the game, and B, the client of the authoritative
server. Reports what B plays and shows differently from A, worst first.

    compare-client-trace.py normal.trace server-client.trace [--source <repo>] [--server-log server.cfg.log]
                            [--out report.md] [--window 20] [--settle 90]

The traces are keyed by the frame of the game. B shows the game of the server a few frames late
and catches up in jumps, so events pair within --window frames, snapshots with the nearest one.
"""

import argparse
import bisect
import collections
import itertools
import math
import os
import re
import sys


# The frames of the logic in a second; main() takes it from the traces.
FPS = 30

def parse_fields(text):
    fields = {}
    for part in text.split(" "):
        if "=" in part:
            key, value = part.split("=", 1)
            fields[key] = value
    return fields


def parse_at(text):
    if text is None or text == "-":
        return None
    try:
        x, y, z = (float(v) for v in text.split(","))
        return (x, y, z)
    except ValueError:
        return None


def distance(a, b):
    if a is None or b is None:
        return None
    return math.sqrt(sum((p - q) ** 2 for p, q in zip(a, b)))


class Trace:
    """One trace: its events by kind, its snapshots by frame."""

    def __init__(self, path):
        self.path = path
        self.start = None
        self.end = None
        self.start_fields = {}
        self.events = collections.defaultdict(list)  # tag -> [(frame, fields)]
        self.live = []    # [(frame, listener, [fields of each sound])]
        self.draws = []   # [(frame, {id: fields})]
        self.messages = []  # [(frame, tag, text)]
        self.cameras = []
        live = None
        draws = None
        with open(path, encoding="latin-1") as file:
            for raw in file:
                raw = raw.rstrip("\n")
                if not raw:
                    continue
                head, _, rest = raw.partition(" ")
                try:
                    frame = int(head)
                except ValueError:
                    continue
                tag, _, text = rest.partition(" ")
                if tag == "MSG":
                    self.messages.append((frame, "MSG", text))
                    continue
                fields = parse_fields(text)
                if tag == "START":
                    self.start = frame
                    self.start_fields = fields
                elif tag == "END":
                    self.end = frame
                elif tag == "LIVE":
                    live = (frame, parse_at(fields.get("listener")), [])
                    self.live.append(live)
                elif tag == "LV" and live is not None:
                    live[2].append(fields)
                elif tag == "DRAWS":
                    draws = (frame, {})
                    self.draws.append(draws)
                elif tag == "DRAW" and draws is not None:
                    draws[1][fields.get("id", "0") + "/" + fields.get("t", "")] = fields
                elif tag in ("SUB", "EVA"):
                    self.messages.append((frame, tag, fields.get("label") or fields.get("name", "")))
                elif tag == "CAM":
                    self.cameras.append((frame, fields))
                else:
                    self.events[tag].append((frame, fields))
        if self.end is None:
            last = max([f for tag in self.events for f, _ in self.events[tag]] + [s[0] for s in self.live] + [0])
            self.end = last


def condition_names(source):
    """The names of the model condition bits, from the list in the source of the game."""
    if not source:
        return []
    path = os.path.join(source, "GeneralsMD/Code/GameEngine/Source/Common/BitFlags.cpp")
    try:
        text = open(path, encoding="latin-1").read()
    except OSError:
        return []
    start = text.find("ModelConditionFlags::s_bitNameList[]")
    if start < 0:
        return []
    block = text[start:text.find("};", start)]
    return re.findall(r'"([A-Z0-9_]+)"', block)


def condition_bits(text):
    value = int(text, 16) if text else 0
    return {bit for bit in range(128) if value >> bit & 1}


class Report:
    def __init__(self):
        self.sections = []

    def section(self, title, lines, severity):
        if lines:
            self.sections.append((severity, title, lines))

    def text(self, header):
        out = [header, ""]
        for severity, title, lines in sorted(self.sections, key=lambda s: -s[0]):
            out.append("## " + title)
            out.append("")
            out.extend(lines)
            out.append("")
        if not self.sections:
            out.append("No differences found.")
        return "\n".join(out) + "\n"


def in_window(frame, lo, hi):
    return lo <= frame <= hi


def is_input_response(name):
    """A sound of the interface or of a unit that answers the player: a click, a selection, an
    order. Only a game that a player plays has them, not its replay."""
    name = name or ""
    return name.startswith("GUI") or "Voice" in name and not name.endswith("VoiceCreate") and "Die" not in name \
        or name.endswith("Select") or name.endswith("Click")


def is_map_ambient(name):
    """The ambient sounds of the map (wind, birds): each client picks their times at random, in a
    normal game too, so they compare by how often they play, not one by one."""
    return (name or "").startswith("Amb_")


def music_names(*traces):
    return {f.get("name") for t in traces for _, f in t.events["SND"] if f.get("type") == "music"}


def pair_events(a_events, b_events, window, key):
    """Pairs each event of A with the nearest unpaired event of B with the same key within the
    window. Returns the pairs and the events of each side that found no partner."""
    by_key = collections.defaultdict(list)
    for index, (frame, fields) in enumerate(b_events):
        by_key[key(fields)].append((frame, index))
    for frames in by_key.values():
        frames.sort()
    used = set()
    pairs = []
    only_a = []
    for frame, fields in a_events:
        candidates = by_key.get(key(fields), [])
        position = bisect.bisect_left(candidates, (frame - window, -1))
        best = None
        while position < len(candidates) and candidates[position][0] <= frame + window:
            b_frame, b_index = candidates[position]
            if b_index not in used and (best is None or abs(b_frame - frame) < abs(best[0] - frame)):
                best = (b_frame, b_index)
            position += 1
        if best is None:
            only_a.append((frame, fields))
        else:
            used.add(best[1])
            pairs.append(((frame, fields), b_events[best[1]]))
    only_b = [event for index, event in enumerate(b_events) if index not in used]
    return pairs, only_a, only_b


def nearest(snapshots, frame, limit):
    frames = [s[0] for s in snapshots]
    position = bisect.bisect_left(frames, frame)
    best = None
    for candidate in (position - 1, position):
        if 0 <= candidate < len(snapshots) and abs(frames[candidate] - frame) <= limit:
            if best is None or abs(frames[candidate] - frame) < abs(frames[best] - frame):
                best = candidate
    return snapshots[best] if best is not None else None


def table(rows, header):
    if not rows:
        return []
    lines = ["| " + " | ".join(header) + " |", "|" + "---|" * len(header)]
    for row in rows:
        lines.append("| " + " | ".join(str(c) for c in row) + " |")
    return lines


def compare_sound_starts(a, b, lo, hi, window, report):
    # Music has its own sections; the ambient sounds of the map their own count.
    music = music_names(a, b)
    # A game that the player plays has the answers to the player's clicks, which its replay does not.
    played = b.start_fields.get("camera") == "player"
    paired = lambda e: in_window(e[0], lo, hi) and e[1].get("ok") == "1" and e[1].get("name") not in music \
        and not is_map_ambient(e[1].get("name")) and not (played and is_input_response(e[1].get("name")))
    a_play = [e for e in a.events["PLAY"] if paired(e)]
    b_play = [e for e in b.events["PLAY"] if paired(e)]
    if played:
        answers = collections.Counter(e[1].get("name") for e in b.events["PLAY"] if in_window(e[0], lo, hi)
                                      and e[1].get("ok") == "1" and is_input_response(e[1].get("name")))
        if answers:
            report.section("B: answers to the clicks of the player (only a played game has them)",
                ["%d sounds, most: %s." % (sum(answers.values()), ", ".join("%s %d" % kv for kv in answers.most_common(8)))], 5)
    pairs, only_a, only_b = pair_events(a_play, b_play, window, lambda f: f.get("name"))

    # Sounds that the player hears in one game and not in the other.
    audible = lambda f: float(f.get("vol", "0")) >= 0.05
    rows = []
    counts_a = collections.Counter(f.get("name") for _, f in only_a if audible(f))
    counts_b = collections.Counter(f.get("name") for _, f in only_b if audible(f))
    total_a = collections.Counter(f.get("name") for _, f in a_play)
    total_b = collections.Counter(f.get("name") for _, f in b_play)
    for name in sorted(set(counts_a) | set(counts_b), key=lambda n: -(counts_a[n] + counts_b[n])):
        rows.append((name, total_a[name], total_b[name], counts_a[name], counts_b[name]))
    if rows:
        report.section("Sounds that start in one game only (audible, vol >= 0.05)",
            ["A is the normal game, B the client of the server. Starts of A without a start of the same "
             "sound in B within %d frames, and the other way round." % window, ""] +
            table(rows[:60], ["sound", "starts A", "starts B", "only A", "only B"]) +
            ([] if len(rows) <= 60 else ["", "%d more sounds." % (len(rows) - 60)]), 90)

    # The same sound, but 2D in one game and 3D in the other: a sound of the world that B plays
    # without its place is heard everywhere at full volume.
    kinds = collections.Counter()
    examples = {}
    for (fa, ea), (fb, eb) in pairs:
        if ea.get("kind") != eb.get("kind"):
            key = (ea.get("name"), ea.get("kind"), eb.get("kind"))
            kinds[key] += 1
            examples.setdefault(key, (fa, ea, eb))
    rows = []
    for key, count in kinds.most_common(40):
        fa, ea, eb = examples[key]
        rows.append((key[0], key[1], key[2], count, fa, ea.get("vol"), eb.get("vol"), ea.get("at"), eb.get("at")))
    report.section("The same sound, 2D in one game and 3D in the other",
        table(rows, ["sound", "kind A", "kind B", "times", "first frame", "vol A", "vol B", "at A", "at B"]), 100)

    # The same sound much louder or quieter, or far from where A plays it.
    louder = collections.defaultdict(list)
    moved = collections.defaultdict(list)
    for (fa, ea), (fb, eb) in pairs:
        if ea.get("kind") != eb.get("kind"):
            continue
        va, vb = float(ea.get("vol", "0")), float(eb.get("vol", "0"))
        if abs(va - vb) >= 0.15:
            louder[ea.get("name")].append((fa, va, vb))
        d = distance(parse_at(ea.get("at")), parse_at(eb.get("at")))
        if d is not None and d > 40:
            moved[ea.get("name")].append((fa, d))
    rows = []
    for name, items in sorted(louder.items(), key=lambda kv: -len(kv[1]))[:40]:
        mean_a = sum(i[1] for i in items) / len(items)
        mean_b = sum(i[2] for i in items) / len(items)
        rows.append((name, len(items), items[0][0], "%.2f" % mean_a, "%.2f" % mean_b))
    report.section("The same sound at another volume at the listener (difference >= 0.15)",
        table(rows, ["sound", "times", "first frame", "mean vol A", "mean vol B"]), 70)
    rows = []
    for name, items in sorted(moved.items(), key=lambda kv: -len(kv[1]))[:40]:
        rows.append((name, len(items), items[0][0], "%.0f" % max(i[1] for i in items)))
    report.section("The same sound at another place (more than 40 units apart)",
        table(rows, ["sound", "times", "first frame", "largest distance"]), 60)

    # Why the sounds of A or B did not play: the results of addAudioEvent.
    refusals = {}
    for side, trace in (("A", a), ("B", b)):
        counts = collections.defaultdict(collections.Counter)
        for fr, f in trace.events["REFUSE"]:
            if in_window(fr, lo, hi):
                counts[f.get("name")][f.get("why")] += 1
        refusals[side] = counts
    why = lambda trace, name: " ".join("%s %d" % kv for kv in refusals["A" if trace is a else "B"][name].most_common(3)) or "-"

    # A sound without a name is a sound that the game has none for: the server does not send them.
    counted = lambda fr, f: in_window(fr, lo, hi) and f.get("name") not in ("", None, "NoSound") and not is_map_ambient(f.get("name"))
    results_a = collections.Counter((f.get("name"), f.get("res")) for fr, f in a.events["SND"] if counted(fr, f))
    results_b = collections.Counter((f.get("name"), f.get("res")) for fr, f in b.events["SND"] if counted(fr, f))
    # A sound that one game turns away and the other never gets is not heard in either.
    names_a = {name for name, _ in results_a}
    names_b = {name for name, _ in results_b}
    rows = []
    for key in set(results_a) | set(results_b):
        ca, cb = results_a[key], results_b[key]
        if key[0] not in names_a or key[0] not in names_b:
            continue
        # Turned away in both and played in neither: nobody hears it either way.
        if results_a[(key[0], "queued")] == 0 and results_b[(key[0], "queued")] == 0:
            continue
        # Too far or under the fog in both: the one that gets fewer just gets fewer of the unheard ones.
        far = lambda trace: set(refusals["A" if trace is a else "B"][key[0]]) <= {"distance", "shroud"}
        if key[1] == "nosound" and far(a) and far(b):
            continue
        if key[1] != "queued" and abs(ca - cb) >= max(3, 0.3 * max(ca, cb)):
            rows.append((key[0], key[1], ca, cb, why(a, key[0]), why(b, key[0])))
    rows.sort(key=lambda r: -abs(r[2] - r[3]))
    if rows:
        report.section("Sounds that the audio manager turns away more often in one game",
            ["res: notforlocal (not for this player), nosound (too far, under the shroud, over the limit, no channel), "
             "muted. why: the reasons of the sound manager, most first.", ""] +
            table(rows[:40], ["sound", "result", "A", "B", "why A", "why B"]), 40)

    owners_a = collections.Counter()
    for fr, f in a.events["SND"]:
        if in_window(fr, lo, hi) and f.get("world") == "1" and f.get("owner") == "none" and f.get("res") == "queued":
            owners_a[f.get("name")] += 1
    # A sound that the normal game plays without a place as well is how the game has it.
    owners = collections.Counter()
    for fr, f in b.events["SND"]:
        if in_window(fr, lo, hi) and f.get("world") == "1" and f.get("owner") == "none" and f.get("res") == "queued" \
                and f.get("name") not in owners_a:
            owners[f.get("name")] += 1
    rows = [(name, count) for name, count in owners.most_common(40)]
    report.section("B: sounds of the world without a place or an owner (they play as 2D, everywhere)",
        table(rows, ["sound", "times"]), 95)
    report.section("A: sounds of the world without a place or an owner",
        table([(n, c) for n, c in owners_a.most_common(40)], ["sound", "times"]), 30)


def compare_live_audio(a, b, lo, hi, report):
    """What plays at the moment, snapshot by snapshot: what one player hears and the other does not,
    and music that plays twice."""
    only = collections.defaultdict(lambda: [0, 0, 0.0, 0.0, None])  # name -> [snaps only A, only B, vol A, vol B, first]
    music = {"A": [], "B": []}
    ambient = {"A": collections.Counter(), "B": collections.Counter()}
    compared = 0
    for frame, listener, sounds in a.live:
        if not in_window(frame, lo, hi):
            continue
        other = nearest(b.live, frame, 10)
        if other is None:
            continue
        compared += 1
        heard_a = collections.defaultdict(float)
        heard_b = collections.defaultdict(float)
        for side, items, heard in (("A", sounds, heard_a), ("B", other[2], heard_b)):
            tracks = [s.get("name") for s in items if s.get("kind") == "music"]
            if len(tracks) > 1:
                music[side].append((frame, tracks))
            for s in items:
                vol = float(s.get("vol", "0"))
                if vol >= 0.05 and s.get("kind") != "music":
                    name = s.get("name")
                    if is_map_ambient(name):
                        ambient[side][name] += 1
                    else:
                        heard[name] = max(heard[name], vol)
        for name in set(heard_a) | set(heard_b):
            if (name in heard_a) != (name in heard_b):
                entry = only[name]
                if name in heard_a:
                    entry[0] += 1
                    entry[2] += heard_a[name]
                else:
                    entry[1] += 1
                    entry[3] += heard_b[name]
                if entry[4] is None:
                    entry[4] = frame
    rows = []
    for name, entry in sorted(only.items(), key=lambda kv: -(kv[1][0] + kv[1][1])):
        if entry[0] + entry[1] < 2:
            continue
        rows.append((name, entry[0], "%.2f" % (entry[2] / entry[0]) if entry[0] else "-", entry[1],
            "%.2f" % (entry[3] / entry[1]) if entry[1] else "-", entry[4]))
    if rows:
        report.section("Heard in one game only, snapshot by snapshot (%d snapshots, every half second)" % compared,
            ["A sound counts when it plays at the moment of the snapshot with vol >= 0.05 at the listener.", ""] +
            table(rows[:60], ["sound", "snapshots only A", "mean vol A", "snapshots only B", "mean vol B", "first frame"]), 85)
    lines = []
    for side in ("A", "B"):
        if music[side]:
            frame, tracks = music[side][0]
            lines.append("- %s: %d snapshots with more than one music track at once, first at frame %d: %s"
                % ("A (normal game)" if side == "A" else "B (client of the server)", len(music[side]), frame, ", ".join(tracks)))
    report.section("Music: more than one track at once", lines, 99)

    # The ambient sounds of the map: only a large difference in how often they are heard counts.
    rows = []
    for name in sorted(set(ambient["A"]) | set(ambient["B"])):
        x, y = ambient["A"][name], ambient["B"][name]
        if abs(x - y) >= max(6, 0.6 * max(x, y)):
            rows.append((name, x, y))
    if rows:
        report.section("Ambient sounds of the map heard much more often in one game",
            ["Snapshots in which the sound is heard. Their times are random in every client, so only "
             "a large difference counts.", ""] + table(rows, ["sound", "A", "B"]), 30)

    tracks_a = collections.Counter(s.get("name") for f, _, items in a.live if in_window(f, lo, hi) for s in items if s.get("kind") == "music")
    tracks_b = collections.Counter(s.get("name") for f, _, items in b.live if in_window(f, lo, hi) for s in items if s.get("kind") == "music")
    # A track that starts a frame later in one game misses a snapshot or two.
    rows = [(name, tracks_a[name], tracks_b[name]) for name in sorted(set(tracks_a) | set(tracks_b))
            if abs(tracks_a[name] - tracks_b[name]) > max(2, 0.1 * max(tracks_a[name], tracks_b[name]))]
    report.section("Music tracks that play (snapshots)", table(rows, ["track", "A", "B"]), 50)


def compare_counts(a, b, tag, lo, hi, report, title, severity, minimum=4):
    ca = collections.Counter(f.get("name") for fr, f in a.events[tag] if in_window(fr, lo, hi))
    cb = collections.Counter(f.get("name") for fr, f in b.events[tag] if in_window(fr, lo, hi))
    rows = []
    for name in set(ca) | set(cb):
        x, y = ca[name], cb[name]
        if abs(x - y) >= max(minimum, 0.25 * max(x, y)):
            rows.append((name, x, y))
    rows.sort(key=lambda r: -abs(r[1] - r[2]))
    report.section(title, table(rows[:50], ["name", "A", "B"]) + ([] if len(rows) <= 50 else ["", "%d more." % (len(rows) - 50)]), severity)


def compare_messages(a, b, lo, hi, window, report):
    a_list = [(f, {"name": tag + " " + text}) for f, tag, text in a.messages if in_window(f, lo, hi)]
    b_list = [(f, {"name": tag + " " + text}) for f, tag, text in b.messages if in_window(f, lo, hi)]
    _, only_a, only_b = pair_events(a_list, b_list, window * 3, lambda f: f["name"])
    lines = []
    for frame, fields in only_a[:30]:
        lines.append("- A only, frame %d: %s" % (frame, fields["name"]))
    for frame, fields in only_b[:30]:
        lines.append("- B only, frame %d: %s" % (frame, fields["name"]))
    report.section("Messages, subtitles and EVA in one game only", lines, 65)


def compare_script_ui(a, b, lo, hi, window, report, decal_hi=None):
    """What the scripts of the map show: the timers and counters, their values, the popups; and the
    decals that the logic puts under units, like that of a horde with nationalism."""
    lines = []
    for tag, key in (("TIMER", lambda f: " ".join("%s=%s" % kv for kv in f.items() if kv[0] != "secs" and kv[0] != "frames")),
                     ("POPUP", lambda f: f.get("label", ""))):
        a_list = [(fr, {"name": key(f)}) for fr, f in a.events[tag] if in_window(fr, lo, hi) and "secs" not in f]
        b_list = [(fr, {"name": key(f)}) for fr, f in b.events[tag] if in_window(fr, lo, hi) and "secs" not in f]
        _, only_a, only_b = pair_events(a_list, b_list, window * 3, lambda f: f["name"])
        lines += ["- A only, frame %d: %s %s" % (fr, tag, f["name"]) for fr, f in only_a[:20]]
        lines += ["- B only, frame %d: %s %s" % (fr, tag, f["name"]) for fr, f in only_b[:20]]
    # The value of a timer as each game shows it: B gets the counters every half second.
    values_b = collections.defaultdict(list)
    for fr, f in b.events["TIMER"]:
        if "secs" in f:
            values_b[f.get("name")].append((fr, f.get("secs")))
    shown = collections.Counter()
    wrong = collections.Counter()
    examples = {}
    for fr, f in a.events["TIMER"]:
        if "secs" not in f or not in_window(fr, lo, hi):
            continue
        name = f.get("name")
        shown[name] += 1
        if not any(abs(fb - fr) <= FPS and secs == f.get("secs") for fb, secs in values_b[name]):
            wrong[name] += 1
            examples.setdefault(name, "frame %d: A shows %s" % (fr, f.get("secs")))
    for name in sorted(set(shown) | set(values_b)):
        if wrong[name] or not shown[name]:
            lines.append("- timer %s: A showed %d values, %d of them not in B within a second%s; B showed %d" % (
                name, shown[name], wrong[name], " (" + examples[name] + ")" if name in examples else "", len(values_b[name])))
    # The decal that each object ends with, also after a defeat, when the player sees everything. The
    # client of the server has no objects of others under the fog, the normal game has them all: only
    # the objects that B showed count. Model states reset decals, so the counts of changes differ.
    decal_hi = hi if decal_hi is None else decal_hi
    seen_b = {key.split("/")[0] for _, draws in b.draws for key in draws}
    def last_decals(trace):
        last = {}
        for fr, f in trace.events["DECAL"]:
            if in_window(fr, lo, decal_hi) and f.get("obj") in seen_b:
                last[f.get("obj")] = (f.get("t"), f.get("type"))
        return last
    last_a, last_b = last_decals(a), last_decals(b)
    wrong = collections.Counter()
    for obj in set(last_a) | set(last_b):
        ta, tb = last_a.get(obj), last_b.get(obj)
        if ta != tb:
            wrong[((ta or tb)[0], ta[1] if ta else "-", tb[1] if tb else "-")] += 1
    rows = [(t, x, y, n) for (t, x, y), n in wrong.most_common(30)]
    if rows:
        lines += ["", "Objects that end with another decal under them (TerrainDecalType, - for none set):", ""] + table(rows, ["unit", "A", "B", "objects"])
    report.section("Timers, popups and decals of the logic in one game only", lines, 70)


def compare_clips(a, b, lo, hi, window, report):
    """The projectiles that a launcher shows on its model, like the rocket of a Scorpion: each change
    of the rounds left in one game should come in the other within the window."""
    a_list = [(fr, {"name": "%s %s slot %s: %s of %s" % (f.get("t"), f.get("obj"), f.get("slot"), f.get("left"), f.get("of"))})
              for fr, f in a.events["CLIP"] if in_window(fr, lo, hi)]
    b_list = [(fr, {"name": "%s %s slot %s: %s of %s" % (f.get("t"), f.get("obj"), f.get("slot"), f.get("left"), f.get("of"))})
              for fr, f in b.events["CLIP"] if in_window(fr, lo, hi)]
    if not a_list and not b_list:
        return
    pairs, only_a, only_b = pair_events(a_list, b_list, window * 3, lambda f: f["name"])
    lines = ["%d changes in A, %d in B, %d paired." % (len(a_list), len(b_list), len(pairs))]
    lines += ["- A only, frame %d: %s" % (fr, f["name"]) for fr, f in only_a[:25]]
    lines += ["- B only, frame %d: %s" % (fr, f["name"]) for fr, f in only_b[:25]]
    report.section("Projectiles shown on launchers that change in one game only", lines if only_a or only_b else [], 60)


def defeat_frame(trace):
    """The frame at which the local player of the trace was defeated, or None."""
    local = trace.start_fields.get("local")
    for frame, tag, text in trace.messages:
        if tag == "MSG" and local and text.startswith(local + " has been Defeated"):
            return frame
    return None


def compare_drawables(a, b, lo, hi, names, report):
    # After the defeat of the player the normal game shows the whole map, as to an observer.
    defeat = defeat_frame(a)
    missing_after_defeat = collections.Counter()
    missing = collections.Counter()
    fogged = {"A": collections.Counter(), "B": collections.Counter()}  # visible in one, under the fog in the other
    fog_examples = []
    extra = collections.Counter()
    moved = collections.defaultdict(list)
    conditions = collections.Counter()
    hidden = collections.Counter()
    compared = 0
    for frame, draws in a.draws:
        if not in_window(frame, lo, hi):
            continue
        other = nearest(b.draws, frame, 45)
        if other is None:
            continue
        compared += 1
        b_draws = other[1]
        for key, fa in draws.items():
            if fa.get("id", "0") == "0":
                continue
            # Not under the shroud, not hidden, and not faded out: a stealthed enemy has opacity 0.
            visible_a = fa.get("o") == "0" and fa.get("h") == "0" and float(fa.get("op", "1")) > 0.05
            fb = b_draws.get(key)
            if fb is None:
                if visible_a:
                    if defeat is not None and frame > defeat:
                        missing_after_defeat[fa.get("t")] += 1
                    else:
                        missing[fa.get("t")] += 1
                continue
            d = distance(parse_at(fa.get("at")), parse_at(fb.get("at")))
            if d is not None and d > 25:
                moved[fa.get("t")].append(d)
            visible_b = fb.get("o") == "0" and fb.get("h") == "0" and float(fb.get("op", "1")) > 0.05
            if defeat is None or frame <= defeat:
                for side, seen, other in (("B", visible_a, fb), ("A", visible_b, fa)):
                    if seen and other.get("o") == "1":
                        fogged[side][fa.get("t")] += 1
                        if len(fog_examples) < 12:
                            fog_examples.append("- frame %d: %s %s at %s is under the fog in %s only"
                                % (frame, fa.get("t"), fa.get("id"), fa.get("at"), side))
            if visible_a and fb.get("o") == "0":
                diff = condition_bits(fa.get("c")) ^ condition_bits(fb.get("c"))
                for bit in diff:
                    name = names[bit] if bit < len(names) else "bit%d" % bit
                    side = "A" if bit in condition_bits(fa.get("c")) else "B"
                    conditions[(fa.get("t"), name, side)] += 1
                if fa.get("h") != fb.get("h"):
                    hidden[(fa.get("t"), "hidden A" if fa.get("h") == "1" else "hidden B")] += 1
        for key, fb in b_draws.items():
            if fb.get("id", "0") != "0" and key not in draws and fb.get("o") == "0" and fb.get("h") == "0" \
                    and float(fb.get("op", "1")) > 0.05:
                extra[fb.get("t")] += 1
    rows = [(t, n) for t, n in missing.most_common(40)]
    report.section("Objects that A shows and B does not have (%d snapshots)" % compared, table(rows, ["template", "object-snapshots"]), 75)
    if missing_after_defeat:
        total = sum(missing_after_defeat.values())
        report.section("After the defeat of the player (frame %d): objects that A shows and B does not" % defeat,
            ["A defeated player of a normal game watches on and sees the whole map; B shows only what the "
             "player's objects see, which is nothing. %d object-snapshots, most:" % total, ""] +
            table(missing_after_defeat.most_common(10), ["template", "object-snapshots"]), 88)
    rows = [(t, n) for t, n in extra.most_common(40)]
    report.section("Objects that B shows and A does not have", table(rows, ["template", "object-snapshots"]), 55)
    rows = [(t, fogged["B"][t], fogged["A"][t]) for t in sorted(set(fogged["A"]) | set(fogged["B"]),
            key=lambda t: -(fogged["A"][t] + fogged["B"][t]))][:30]
    if rows:
        report.section("Objects that both games have, under the fog in one of them",
            ["What one player sees and the other has under the fog: the vision of the player differs there.", ""] +
            table(rows, ["template", "fog in B only", "fog in A only"]) + [""] + fog_examples, 92)
    rows = [(t, len(v), "%.0f" % max(v)) for t, v in sorted(moved.items(), key=lambda kv: -len(kv[1]))[:30]]
    report.section("Objects at another place (more than 25 units)", table(rows, ["template", "times", "largest"]), 50)
    rows = [(t, n, side, c) for (t, n, side), c in conditions.most_common(50)]
    if rows:
        report.section("Model conditions set in one game only (visible objects)",
            ["side: the game that has the condition.", ""] + table(rows, ["template", "condition", "side", "object-snapshots"]), 60)
    rows = [(t, s, c) for (t, s), c in hidden.most_common(30)]
    report.section("Objects hidden in one game only", table(rows, ["template", "which", "object-snapshots"]), 58)


def report_actions(a, b, report):
    """The actions of the scenario that the client of the server played, and what came of them: a
    button that the bar did not show or did not enable took no click."""
    actions = b.events["ACTION"]
    if not actions:
        return
    lines = []
    failed = 0
    for frame, f in actions:
        text = " ".join("%s=%s" % kv for kv in f.items())
        bad = ("enabled" in f and f.get("enabled") != "1") or f.get("id") == "0" or "unknown" in f
        failed += 1 if bad else 0
        lines.append("- frame %d: %s%s" % (frame, text, "   <-- no effect" if bad else ""))
    messages = sorted({text for frame, tag, text in a.messages + b.messages if tag == "MSG" and "Upgrade Complete" in text})
    for text in messages:
        in_a = any(t == text for _, tag, t in a.messages if tag == "MSG")
        in_b = any(t == text for _, tag, t in b.messages if tag == "MSG")
        lines.append("- %s: %s" % (text, "both" if in_a and in_b else "A only" if in_a else "B only"))
    report.section("Actions of the scenario", lines, 96 if failed else 15)


def angle_apart(p, q):
    d = abs(p - q) % 360
    return min(d, 360 - d)


def compare_fx_places(a, b, lo, hi, window, report):
    """Where the same effect plays: a shot comes out of the barrel and points where the barrel
    points, so a barrel that does not follow its turret moves the muzzle flash and turns the tracer."""
    places = collections.defaultdict(list)
    for frame, f in b.events["FX"]:
        if in_window(frame, lo - window, hi + window):
            places[f.get("name")].append((frame, parse_at(f.get("at")), int(f.get("dir", "-1"))))
    for name in places:
        places[name].sort(key=lambda e: e[0])
    rows = []
    examples = []
    for name in sorted({f.get("name") for _, f in a.events["FX"]}):
        others = places.get(name)
        if not others:
            continue
        frames = [e[0] for e in others]
        moved = []
        turned = []
        count = 0
        cases = []
        for frame, f in a.events["FX"]:
            if f.get("name") != name or not in_window(frame, lo, hi):
                continue
            at = parse_at(f.get("at"))
            if at is None:
                continue
            first = bisect.bisect_left(frames, frame - window)
            best = None
            for other in others[first:bisect.bisect_right(frames, frame + window)]:
                d = distance(at, other[1])
                if d is not None and (best is None or d < best[0]):
                    best = (d, other)
            if best is None:
                continue
            count += 1
            moved.append(best[0])
            direction = int(f.get("dir", "-1"))
            if direction >= 0 and best[1][2] >= 0:
                turned.append(angle_apart(direction, best[1][2]))
            if (best[0] > 8 or (direction >= 0 and turned and turned[-1] > 20)) and len(cases) < 4:
                cases.append("- frame %d: %s at %s dir %s in A, at %s dir %d in B" % (frame, name, f.get("at"),
                    f.get("dir", "-"), ",".join("%.0f" % v for v in best[1][1]), best[1][2]))
        far = sum(1 for d in moved if d > 8)
        wrong = sum(1 for d in turned if d > 20)
        if count >= 4 and (far + wrong) * 10 >= count:
            moved.sort()
            rows.append((name, count, far, "%.0f" % moved[len(moved) // 2], "%.0f" % moved[-1], wrong))
            examples.extend(cases)
    rows.sort(key=lambda r: -(r[2] + r[5]))
    if rows:
        report.section("Effects at another place or pointing another way",
            ["The same effect within %d frames, the nearest of B to each of A. A shot comes out of the barrel and "
             "points where the barrel points: when it moves and turns in B, the barrel of B is not the one of A." % window, ""]
            + table(rows[:30], ["effect", "compared", "more than 8 away", "median", "largest", "more than 20 degrees"])
            + [""] + examples[:12], 85)


def compare_turrets(a, b, lo, hi, report):
    """The angle of the main turret of the objects that both games show."""
    turned = collections.defaultdict(list)
    for frame, draws in a.draws:
        if not in_window(frame, lo, hi):
            continue
        other = nearest(b.draws, frame, 45)
        if other is None:
            continue
        for key, fa in draws.items():
            fb = other[1].get(key)
            if fb is None or fa.get("o") != "0" or fb.get("o") != "0" or fa.get("h") != "0":
                continue
            ta = int(fa.get("tu", "-1"))
            tb = int(fb.get("tu", "-1"))
            if ta >= 0 and tb >= 0:
                turned[fa.get("t")].append(angle_apart(ta, tb))
    rows = []
    for name, apart in turned.items():
        wrong = sum(1 for d in apart if d > 20)
        if wrong and wrong * 10 >= len(apart):
            apart.sort()
            rows.append((name, len(apart), wrong, apart[len(apart) // 2], apart[-1]))
    rows.sort(key=lambda r: -r[2])
    if rows:
        report.section("Turrets that point another way (more than 20 degrees)",
            table(rows[:30], ["template", "object-snapshots", "turned", "median", "largest"]), 80)


def compare_end_of_game(a, b, defeat, report):
    """The end of the game for the player: the music, the voices and the messages of the 15 seconds
    after the defeat, which a normal game plays from its multiplayer scripts."""
    if defeat is None:
        return
    window = (defeat, defeat + 15 * FPS)
    wanted = re.compile(r"^(End_|Eva|UI_AllCheer|Game_Silent|GUIMessageReceived)")
    lines = []
    for side, trace in (("A", a), ("B", b)):
        played = []
        for frame, f in trace.events["SND"]:
            if window[0] <= frame <= window[1] and wanted.match(f.get("name") or "") and f.get("res") == "queued":
                played.append("%s +%.1fs" % (f.get("name"), (frame - defeat) / float(FPS)))
        evas = collections.Counter(text for frame, tag, text in trace.messages if tag == "EVA" and window[0] <= frame <= window[1])
        lines.append("- %s: %s; EVA: %s" % (side, ", ".join(played) or "nothing",
            ", ".join("%s %d" % kv for kv in evas.most_common()) or "nothing"))
    names_a = {x.split(" ")[0] for x in lines[0].split(": ", 1)[1].split("; EVA")[0].split(", ")}
    names_b = {x.split(" ")[0] for x in lines[1].split(": ", 1)[1].split("; EVA")[0].split(", ")}
    if names_a != names_b:
        report.section("The end of the game: music and voices after the defeat differ",
            ["Sounds of the end that started, with the seconds after the defeat at frame %d." % defeat, ""] + lines, 80)


def compare_shroud(a, b, lo, hi, report):
    """The fog over the map, cell by cell: where one player sees the ground and the other does not."""
    a_snaps = [s for s in a.events["SHROUD"] if in_window(s[0], lo, hi)]
    b_snaps = b.events["SHROUD"]
    if not a_snaps or not b_snaps:
        return
    worse = {"B": [], "A": []}  # (cells, frame, box) where that game sees less
    compared = 0
    for frame, fa in a_snaps:
        other = nearest(b_snaps, frame, 45)
        if other is None:
            continue
        fb = other[1]
        da, db = fa.get("d", ""), fb.get("d", "")
        if len(da) != len(db) or not da:
            continue
        compared += 1
        cols, step = int(fa.get("cols")), float(fa.get("step"))
        x0, y0 = float(fa.get("x")), float(fa.get("y"))
        for side, mine, theirs in (("B", db, da), ("A", da, db)):
            cells = [i for i in range(len(mine)) if theirs[i] == "0" and mine[i] != "0"]
            if len(cells) >= 4:
                xs = [x0 + (i % cols + 0.5) * step for i in cells]
                ys = [y0 + (i // cols + 0.5) * step for i in cells]
                worse[side].append((len(cells), frame, "%.0f,%.0f-%.0f,%.0f" % (min(xs), min(ys), max(xs), max(ys))))
    lines = ["%d snapshots of the fog compared. A cell counts when one game sees its ground and the other does not." % compared]
    for side, name in (("B", "B (the client of the server) sees less"), ("A", "A (the normal game) sees less")):
        items = worse[side]
        if items:
            biggest = max(items)
            lines.append("- %s: in %d snapshots, at most %d cells (%.0f units a cell), at frame %d, in %s; first at frame %d"
                % (name, len(items), biggest[0], float(a_snaps[0][1].get("step")), biggest[1], biggest[2], items[0][1]))
    report.section("The fog of war over the map", lines if worse["A"] or worse["B"] else [], 93)


def compare_picks(a, b, lo, hi, report):
    a_picks = collections.defaultdict(dict)
    for frame, f in a.events["PICK"]:
        if in_window(frame, lo, hi):
            a_picks[frame][f.get("want")] = f
    b_by_frame = collections.defaultdict(dict)
    for frame, f in b.events["PICK"]:
        b_by_frame[frame][f.get("want")] = f
    b_frames = sorted(b_by_frame)
    misses = collections.Counter()
    examples = []
    total = 0
    for frame, picks in a_picks.items():
        position = bisect.bisect_left(b_frames, frame)
        candidates = [b_frames[i] for i in (position - 1, position) if 0 <= i < len(b_frames) and abs(b_frames[i] - frame) <= 10]
        if not candidates:
            continue
        b_picks = b_by_frame[min(candidates, key=lambda x: abs(x - frame))]
        for want, fa in picks.items():
            fb = b_picks.get(want)
            if fb is None:
                continue
            total += 1
            hit_a = fa.get("got") == want
            hit_b = fb.get("got") == want
            if hit_a != hit_b:
                misses["A picks it, B does not" if hit_a else "B picks it, A does not"] += 1
                if len(examples) < 20:
                    examples.append("- frame %d, object %s at %s,%s: A picked %s, B picked %s"
                        % (frame, want, fa.get("sx"), fa.get("sy"), fa.get("got"), fb.get("got")))
    lines = ["%d clicks at objects that both games show at the same point of the screen." % total]
    for what, count in misses.most_common():
        lines.append("- %s: %d" % (what, count))
    report.section("Clicks at objects", lines + [""] + examples if misses else [], 80)


def compare_player_clicks(a, b, hi, report):
    """--play: each click of the player in B, and the click at the same point of the screen with the
    same camera in A, which followed B. A different pick is a click that the normal game would have
    taken another way."""
    b_clicks = [e for e in b.events["CLICK"] if e[0] <= hi]
    a_clicks = [e for e in a.events["CLICKAT"] if int(e[1].get("clickFrame", e[0])) <= hi]
    if not b_clicks:
        return
    lines = []
    if len(a_clicks) < len(b_clicks):
        lines.append("A replayed %d of the %d clicks of the player (the replay ended or did not follow)."
            % (len(a_clicks), len(b_clicks)))
    differ = collections.Counter()
    examples = []
    for (bf, fb), (af, fa) in zip(b_clicks, a_clicks):
        for key, what in (("sel", "the unit or building that a selection takes"), ("all", "anything that can be clicked at")):
            if fb.get(key) != fa.get(key):
                differ[what] += 1
                if len(examples) < 30:
                    examples.append("| %d | %s | %s,%s | %s | %s | %s | %s |" % (bf, fb.get("b"), fb.get("sx"), fb.get("sy"), key,
                        fb.get(key), fa.get(key), fb.get("over")))
    lines.insert(0, "%d clicks of the player at the world; A clicked at the same points with the same camera." % len(b_clicks))
    for what, count in differ.most_common():
        lines.append("- another pick of %s: %d clicks" % (what, count))
    if examples:
        lines += ["", "b: l left, d double, r right. Object ids; 0 is nothing; over is what the interface of B had under the cursor.", "",
            "| frame | b | screen | pick | B | A | over B |", "|---|---|---|---|---|---|---|"] + examples
    report.section("Clicks of the player", lines, 98 if differ else 10)


def compare_player_commands(a, b, hi, report):
    """--play: the commands that the player gave in B, and the commands of that player that the
    normal game ran: the replay, which the server wrote. A command that the game never ran is a
    click or a key that did nothing."""
    # A command near the end may run after it.
    sent = [e for e in b.events["CMD"] if e[0] <= hi - 10 * FPS]
    if not sent:
        return
    local = a.start_fields.get("localIndex")
    # The game runs a command a few frames after the player gave it.
    ran = [(f, e) for f, e in a.events["EXEC"] if e.get("player") == local and f <= hi - 10 * FPS + 2 * FPS]
    pairs, lost, extra = pair_events_after(sent, ran, 10 * FPS, lambda e: e.get("type"))
    lines = ["%d commands of the player in B, %d commands of the player that the game ran." % (len(sent), len(ran))]
    delays = sorted(fa - fb for (fb, _), (fa, _) in pairs)
    if delays:
        lines.append("Frames from the command to the game: median %d, largest %d." % (delays[len(delays) // 2], delays[-1]))
    counts = collections.Counter(e.get("type") for _, e in lost)
    if counts:
        lines += ["", "Commands that the game never ran:", ""] + table(counts.most_common(30), ["command", "times"])
        lines += [""] + ["- frame %d: %s" % (f, " ".join("%s=%s" % kv for kv in e.items())) for f, e in lost[:20]]
    counts = collections.Counter(e.get("type") for _, e in extra)
    if counts:
        lines += ["", "Commands of the player that the game ran without the player giving them:", ""] + table(counts.most_common(20), ["command", "times"])
    report.section("Commands of the player", lines, 97 if lost else 10)


RADAR_EVENTS = {1: "construction", 2: "upgrade", 3: "under attack", 4: "information", 5: "beacon pulse",
    6: "infiltration", 7: "battle plan", 8: "stealth discovered", 9: "stealth neutralized", 10: "fake"}


def compare_radar_events(a, b, lo, hi, report):
    """The events of the radar, which flash at a place of the map and which the space key jumps to.
    Each event of A pairs with the nearest of B of its kind within a few seconds; one far from it
    flashes at another place, like at the corner of the map."""
    events_a = [(f, e) for f, e in a.events["RADAR"] if lo <= f <= hi]
    events_b = [(f, e) for f, e in b.events["RADAR"] if lo <= f <= hi]
    if not events_a and not events_b:
        return
    window = 3 * FPS
    used = set()
    lost = []
    misplaced = []
    for fa, ea in events_a:
        best = None
        for index, (fb, eb) in enumerate(events_b):
            if index in used or eb.get("type") != ea.get("type") or abs(fb - fa) > window:
                continue
            d = distance(parse_at(ea.get("at")), parse_at(eb.get("at")))
            if d is not None and (best is None or d < best[0]):
                best = (d, index)
        if best is None:
            lost.append((fa, ea))
            continue
        used.add(best[1])
        if best[0] > 50:
            misplaced.append((fa, ea, events_b[best[1]][1], best[0]))
    extra = [events_b[i] for i in range(len(events_b)) if i not in used]
    name = lambda e: RADAR_EVENTS.get(int(e.get("type", "0")), e.get("type"))
    counts = collections.Counter((name(e), "A") for _, e in events_a) + collections.Counter((name(e), "B") for _, e in events_b)
    kinds = sorted({k for k, _ in counts})
    lines = table([(k, counts[(k, "A")], counts[(k, "B")]) for k in kinds], ["event", "A", "B"])
    if misplaced:
        lines += ["", "Events of B at another place than in A:", "", "| frame | event | A at | B at | apart |", "|---|---|---|---|---|"]
        lines += ["| %d | %s | %s | %s | %.0f |" % (f, name(ea), ea.get("at"), eb.get("at"), d) for f, ea, eb, d in misplaced[:20]]
    if lost:
        lines += ["", "Events of A that B lacks:", ""] + ["- frame %d: %s at %s" % (f, name(e), e.get("at")) for f, e in lost[:20]]
    if extra:
        lines += ["", "Events of B that A lacks:", ""] + ["- frame %d: %s at %s" % (f, name(e), e.get("at")) for f, e in extra[:20]]
    report.section("Radar events", lines, 91 if misplaced or lost or extra else 10)


def compare_streams(a, b, lo, hi, report):
    """The lines of the streams, like the flames of a Dragon Tank or the beam of a hacker: in how many
    snapshots each stream drew a line, and through how many projectiles."""
    def streams(trace):
        drawn = collections.Counter()
        points = collections.Counter()
        for frame, draws in trace.draws:
            if not lo <= frame <= hi:
                continue
            for fields in draws.values():
                if "pts" in fields:
                    count = int(fields["pts"])
                    drawn[fields.get("t")] += 1 if count > 0 else 0
                    points[fields.get("t")] += count
        return drawn, points
    drawn_a, points_a = streams(a)
    drawn_b, points_b = streams(b)
    names = sorted(set(drawn_a) | set(drawn_b))
    if not names:
        return
    rows = [(t, drawn_a[t], drawn_b[t], points_a[t], points_b[t]) for t in names]
    lost = any(drawn_a[t] > 0 and drawn_b[t] * 2 < drawn_a[t] for t in names)
    report.section("Lines of the streams of projectiles (snapshots)",
        table(rows, ["stream", "snapshots with a line A", "B", "projectiles A", "B"]), 82 if lost else 10)


def angle_step(before, after):
    """The turn from one angle to the next in degrees, the short way round."""
    return (after - before + 180.0) % 360.0 - 180.0


def compare_watched(a, b, lo, hi, report):
    """The objects that the actions of the scenario watch, frame by frame (WATCH): how far the body moves
    and turns, how often it turns back, how it tilts, how the turret sweeps and how many points the line
    of its stream goes through; and the objects counted every frame (WATCHN): how many, how far across."""
    def series(trace):
        objects = collections.defaultdict(list)
        for frame, fields in trace.events["WATCH"]:
            if lo <= frame <= hi:
                objects[fields.get("id", "0") + "/" + fields.get("t", "")].append((frame, fields))
        return objects
    def motion(rows):
        """Path, back-and-forth steps and turning of the body, tilts, the sweep of the turret, the stream."""
        path = turned = tilted = suspended = 0.0
        backs = turn_backs = sweeps = 0
        last_step = last_turn = last_sweep = None
        pts = [int(f.get("pts", "-1")) for _, f in rows]
        turrets = [float(f.get("tu", "-999")) for _, f in rows]
        for (fa, ea), (fb, eb) in zip(rows, rows[1:]):
            if fb != fa + 1:
                last_step = last_turn = last_sweep = None
                continue
            pa, pb = parse_at(ea.get("at")), parse_at(eb.get("at"))
            step = (pb[0] - pa[0], pb[1] - pa[1])
            length = math.hypot(*step)
            path += length
            if length > 0.01:
                if last_step is not None and step[0] * last_step[0] + step[1] * last_step[1] < 0:
                    backs += 1
                last_step = step
            turn = angle_step(float(ea["an"]), float(eb["an"]))
            turned += abs(turn)
            if abs(turn) > 0.05:
                if last_turn is not None and turn * last_turn < 0:
                    turn_backs += 1
                last_turn = turn
            ta, tb = [float(v) for v in ea["tl"].split(",")], [float(v) for v in eb["tl"].split(",")]
            tilted += abs(tb[0] - ta[0]) + abs(tb[1] - ta[1])
            sa, sb = [float(v) for v in ea["su"].split(",")], [float(v) for v in eb["su"].split(",")]
            suspended += abs(sb[0] - sa[0]) + abs(sb[1] - sa[1])
            if float(ea["tu"]) > -900 and float(eb["tu"]) > -900:
                sweep = angle_step(float(ea["tu"]), float(eb["tu"]))
                if abs(sweep) > 0.2:
                    if last_sweep is not None and sweep * last_sweep < 0:
                        sweeps += 1
                    last_sweep = sweep
        firing = [p for p in pts if p > 0]
        # The angles of the turret unwrapped, so that 359 and -1 are one degree apart.
        valid = []
        for t in turrets:
            if t > -900:
                valid.append(t if not valid else valid[-1] + angle_step(valid[-1], t))
        return {
            "frames": len(rows), "path": path, "backs": backs, "turned": turned, "turn_backs": turn_backs,
            "tilt": tilted, "suspension": suspended, "sweeps": sweeps,
            "turret range": (max(valid) - min(valid)) if valid else 0.0,
            "stream frames": len(firing), "stream points": (sum(firing) / len(firing)) if firing else 0.0,
        }
    wa, wb = series(a), series(b)
    keys = sorted(set(wa) | set(wb))
    lines = []
    worst = 10
    if keys:
        names = ["frames", "path", "backs", "turned", "turn_backs", "tilt", "suspension", "sweeps", "turret range",
                 "stream frames", "stream points"]
        rows = []
        for key in keys:
            ma = motion(wa.get(key, [])) if len(wa.get(key, [])) > 1 else None
            mb = motion(wb.get(key, [])) if len(wb.get(key, [])) > 1 else None
            for name in names:
                va = ma[name] if ma else "-"
                vb = mb[name] if mb else "-"
                fmt = lambda v: ("%.1f" % v) if isinstance(v, float) else str(v)
                rows.append((key, name, fmt(va), fmt(vb)))
            if ma and mb:
                if mb["backs"] + mb["turn_backs"] > 3 * (ma["backs"] + ma["turn_backs"]) + 10:
                    worst = max(worst, 83)
                if mb["tilt"] + mb["suspension"] > 3 * (ma["tilt"] + ma["suspension"]) + 30:
                    worst = max(worst, 83)
                if ma["stream frames"] > 0 and mb["stream frames"] * 2 < ma["stream frames"]:
                    worst = max(worst, 84)
        lines += ["Path and turning in world units and degrees; backs: steps against the step before; turn_backs: turns",
                  "against the turn before; tilt and suspension: degrees of pitch and roll changed; sweeps: turns back of",
                  "the turret.", ""]
        lines += table(rows, ["object", "measure", "A", "B"])
        # Side by side, a frame each half second, where both games have the object.
        for key in keys:
            fa = dict(wa.get(key, []))
            fb = dict(wb.get(key, []))
            common = sorted(set(fa) & set(fb))
            if not common:
                continue
            step = max(1, FPS // 2)
            sample = [f for f in common if (f - common[0]) % step == 0][:120]
            lines += ["", "%s, every half second:" % key, "",
                      "| frame | at A | at B | apart | an A | an B | tu A | tu B | pts A | pts B |", "|---|---|---|---|---|---|---|---|---|---|"]
            for f in sample:
                pa, pb = parse_at(fa[f].get("at")), parse_at(fb[f].get("at"))
                apart = math.hypot(pa[0] - pb[0], pa[1] - pb[1])
                lines.append("| %d | %s | %s | %.1f | %s | %s | %s | %s | %s | %s |" % (f, fa[f].get("at"), fb[f].get("at"), apart,
                    fa[f].get("an"), fb[f].get("an"), fa[f].get("tu"), fb[f].get("tu"), fa[f].get("pts"), fb[f].get("pts")))
    def counts(trace):
        out = collections.defaultdict(dict)
        for frame, fields in trace.events["WATCHN"]:
            if lo <= frame <= hi:
                out[fields.get("t")][frame] = fields
        return out
    ca, cb = counts(a), counts(b)
    templates = sorted(set(ca) | set(cb))
    if templates:
        def summary(frames):
            if not frames:
                return (0, 0, 0, 0.0)
            ns = [int(f["n"]) for f in frames.values()]
            spans = []
            for f in frames.values():
                l, h = parse_at(f["lo"]), parse_at(f["hi"])
                spans.append(math.hypot(h[0] - l[0], h[1] - l[1]))
            return (len(frames), sum(ns), max(ns), sum(spans) / len(spans))
        rows = []
        for t in templates:
            sa, sb = summary(ca.get(t, {})), summary(cb.get(t, {}))
            rows.append((t, sa[0], sb[0], sa[1], sb[1], sa[2], sb[2], "%.1f" % sa[3], "%.1f" % sb[3]))
            if sa[1] > 0 and sb[1] * 2 < sa[1]:
                worst = max(worst, 84)
        lines += ["", "Counted objects: frames with any, the objects over all frames, most at once, and how far across",
                  "they reach on average (the diagonal of their box).", ""]
        lines += table(rows, ["template", "frames A", "B", "objects A", "B", "most A", "B", "across A", "B"])
    if lines:
        report.section("Watched objects frame by frame", lines, worst)


ICONS = {"H": "healing", "E": "enthusiastic", "S": "subliminal"}


def compare_icons(a, b, lo, hi, report):
    """The icons over the objects: the cross of healing, and the cross of a propaganda tower near it,
    which the bonuses of the tower show even at full health. Per template, in how many snapshots of
    its objects each icon shows."""
    def icons(trace):
        shown = collections.Counter()
        for frame, draws in trace.draws:
            if not lo <= frame <= hi:
                continue
            for fields in draws.values():
                for letter in fields.get("ic", ""):
                    shown[(fields.get("t"), letter)] += 1
        return shown
    shown_a, shown_b = icons(a), icons(b)
    keys = sorted(set(shown_a) | set(shown_b))
    if not keys:
        return
    rows = [(t, ICONS.get(letter, letter), shown_a[(t, letter)], shown_b[(t, letter)]) for t, letter in keys]
    lost = any(shown_a[k] > 0 and shown_b[k] * 2 < shown_a[k] for k in keys)
    report.section("Icons over the objects (snapshots)", table(rows, ["template", "icon", "A", "B"]), 81 if lost else 10)


def compare_selections(a, b, lo, hi, report):
    """What the player has selected on the screen. The actions of a scenario select the same in both
    games; the logic of the normal game selects for its local player too, like a Spectre Gunship as it
    comes, which the client of the server can only learn from the server, a little later."""
    def changes(trace):
        return [(f, e) for f, e in trace.events["SELECTION"] if lo <= f <= hi]
    sa, sb = changes(a), changes(b)
    if not sa and not sb:
        return
    names = lambda e: ",".join(sorted(e.get("t", "-").split(",")))
    pairs, lost, extra = pair_events_after(sa, sb, 2 * FPS, names)
    lines = ["%d changes of the selection in A, %d in B." % (len(sa), len(sb))]
    if pairs:
        delays = sorted(fb - fa for (fa, _), (fb, _) in pairs)
        lines.append("Frames from A to B: median %d, largest %d." % (delays[len(delays) // 2], delays[-1]))
    if lost:
        lines += ["", "Selections of A that B never made (within 2 seconds):", ""]
        lines += ["- frame %d: %s" % (f, names(e)) for f, e in lost[:20]]
    if extra:
        lines += ["", "Selections of B that A never made:", ""]
        lines += ["- frame %d: %s" % (f, names(e)) for f, e in extra[:20]]
    report.section("Selections on the screen", lines, 92 if lost or extra else 10)


def compare_action_commands(a, b, report):
    """The actions of a scenario run at the same frames in both games: what the interface of each made
    of a click at the ground, and the commands that it gave. Another command is a click that the
    normal game takes another way."""
    clicks_a = [(f, e) for f, e in a.events["ACTION"] if e.get("msg")]
    clicks_b = [(f, e) for f, e in b.events["ACTION"] if e.get("msg")]
    commands_a = collections.Counter(e.get("type") for _, e in a.events["CMD"])
    commands_b = collections.Counter(e.get("type") for _, e in b.events["CMD"])
    if not clicks_b and not commands_b:
        return
    lines = []
    differ = 0
    if clicks_a or clicks_b:
        lines += ["Clicks of the scenario at the ground:", "", "| frame | at | A | B |", "|---|---|---|---|"]
        for (fa, ea), (fb, eb) in itertools.zip_longest(clicks_a, clicks_b, fillvalue=(None, {})):
            differ += 1 if ea.get("msg") != eb.get("msg") else 0
            lines.append("| %s | %s | %s | %s |" % (fb if fb is not None else fa, eb.get("at", ea.get("at")), ea.get("msg", "-"), eb.get("msg", "-")))
        lines.append("")
    rows = [(t, commands_a.get(t, 0), commands_b.get(t, 0)) for t in sorted(set(commands_a) | set(commands_b))]
    lines += ["Commands that the interface gave (CMD), A in the replay, B to the server:", ""] + table(rows, ["command", "A", "B"])
    report.section("Commands of the actions of the scenario", lines, 93 if differ else 12)


def pair_events_after(first, second, window, key):
    """Pairs each event of the first list with the earliest unpaired event of the second list with
    the same key, at the same frame or up to window frames later."""
    by_key = collections.defaultdict(list)
    for index, (frame, fields) in enumerate(second):
        by_key[key(fields)].append((frame, index))
    used = set()
    pairs = []
    lost = []
    for frame, fields in first:
        match = None
        for b_frame, index in by_key.get(key(fields), []):
            if index not in used and frame <= b_frame <= frame + window:
                match = index
                break
        if match is None:
            lost.append((frame, fields))
        else:
            used.add(match)
            pairs.append(((frame, fields), second[match]))
    extra = [event for index, event in enumerate(second) if index not in used]
    return pairs, lost, extra


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("normal")
    parser.add_argument("server")
    parser.add_argument("--source", default="")
    parser.add_argument("--server-log", default="")
    parser.add_argument("--out", default="")
    parser.add_argument("--window", type=int, default=0, help="frames; default two thirds of a second")
    parser.add_argument("--settle", type=int, default=0, help="frames; default 3 seconds")
    parser.add_argument("--until", type=int, default=0, help="compare up to this frame only")
    args = parser.parse_args()

    a = Trace(args.normal)
    b = Trace(args.server)
    if a.start is None or b.start is None:
        sys.exit("a trace has no START line: %s" % (args.normal if a.start is None else args.server))
    # The frames of the logic in a second, which the trace writes; the original game has 30.
    global FPS
    FPS = int(a.start_fields.get("fps") or b.start_fields.get("fps") or 30)
    if not args.window:
        args.window = max(1, FPS * 2 // 3)
    if not args.settle:
        args.settle = 3 * FPS
    lo = max(a.start, b.start) + args.settle
    hi = min(a.end, b.end)
    if args.until:
        hi = min(hi, args.until)
    # The replay is the game of the server only while the CRCs of their worlds match.
    server_crc = {}
    if args.server_log and os.path.exists(args.server_log):
        for line in open(args.server_log, encoding="latin-1"):
            match = re.search(r"crc of logic frame (\d+): ([0-9a-f]+)", line)
            if match:
                server_crc[int(match.group(1))] = match.group(2)
    crc_checked = 0
    diverged = None
    for frame, f in a.events["CRC"]:
        if frame in server_crc:
            crc_checked += 1
            if server_crc[frame] != f.get("crc"):
                diverged = frame
                break
    names = condition_names(args.source)
    # A defeated player of a normal game watches the whole map, as an observer; the client of the
    # server shows what the player's objects see. The comparison ends there, the objects after it
    # have a section of their own.
    defeat = defeat_frame(a)
    if diverged is not None and diverged < hi:
        hi = diverged
    end_all = hi
    if defeat is not None and lo < defeat < hi:
        hi = defeat - 1

    report = Report()
    compare_sound_starts(a, b, lo, hi, args.window, report)
    compare_live_audio(a, b, lo, hi, report)
    compare_counts(a, b, "FX", lo, hi, report, "Effects (FXList) that one game shows more often", 45)
    compare_counts(a, b, "PSYS", lo, hi, report, "Particle systems that one game creates more often", 35, minimum=6)
    compare_messages(a, b, lo, hi, args.window, report)
    compare_script_ui(a, b, lo, hi, args.window, report, end_all)
    compare_clips(a, b, lo, hi, args.window, report)
    compare_drawables(a, b, lo, end_all, names, report)
    compare_turrets(a, b, lo, hi, report)
    compare_fx_places(a, b, lo, hi, args.window, report)
    compare_picks(a, b, lo, hi, report)
    compare_shroud(a, b, lo, hi, report)
    report_actions(a, b, report)
    compare_action_commands(a, b, report)
    compare_selections(a, b, lo, hi, report)
    compare_radar_events(a, b, lo, hi, report)
    compare_streams(a, b, lo, end_all, report)
    compare_icons(a, b, lo, end_all, report)
    compare_watched(a, b, lo, end_all, report)
    compare_end_of_game(a, b, defeat if diverged is None or (defeat is not None and defeat < diverged) else None, report)
    compare_player_clicks(a, b, hi, report)
    compare_player_commands(a, b, hi, report)

    cams_a = [f.get("at") for _, f in a.cameras]
    cams_b = [f.get("at") for _, f in b.cameras]
    lines = []
    # Both follow the camera script by the frames of the game: a switch at another frame means that
    # the frames of B are not those of the game.
    switches_a = [f for f, _ in a.cameras]
    switches_b = [f for f, _ in b.cameras]
    shifts = [fb - fa for fa, fb in zip(switches_a[1:], switches_b[1:])]
    if shifts and max(abs(x) for x in shifts) > 5:
        lines.append("The camera script switches %d frames apart in B: the frames of the two traces do not match." % shifts[0])
    if [c for c in cams_a[:3]] != [c for c in cams_b[:3]][:len(cams_a[:3])]:
        lines.append("The camera script differs: A %s, B %s. The listener is not the same, sounds compare badly." % (cams_a[:3], cams_b[:3]))
    if b.start_fields.get("camera") == "player" and a.start_fields.get("camera") != "follow":
        lines.append("B is a game of the player, but A did not follow its camera: the listener is not the same.")
    if a.start_fields.get("localIndex") != b.start_fields.get("localIndex"):
        lines.append("The local player differs: A %s (%s), B %s (%s)." % (a.start_fields.get("local"), a.start_fields.get("localIndex"),
            b.start_fields.get("local"), b.start_fields.get("localIndex")))
    report.section("The two runs do not show the same", lines, 200)
    if args.server_log and os.path.exists(args.server_log):
        refused = []
        for line in open(args.server_log, encoding="latin-1"):
            match = re.search(r"slot \d+: .*?(\d+) commands accepted, (\d+) refused, (\d+) over the rate limit", line)
            if match and (int(match.group(2)) or int(match.group(3))):
                refused.append("- " + line.strip())
        report.section("Commands that the server refused", refused[:20], 20)

    header = "\n".join([
        "# Client A/B: the normal game (A) and the client of the server (B)",
        "",
        "- A: %s, %s, local player %s, frames %d-%d" % (args.normal, a.start_fields.get("mode"), a.start_fields.get("local"), a.start, a.end),
        "- B: %s, %s, local player %s, frames %d-%d" % (args.server, b.start_fields.get("mode"), b.start_fields.get("local"), b.start, b.end),
        "- compared frames %d-%d (%.0f s at %d frames a second), events paired within %d frames" % (lo, hi, (hi - lo) / float(FPS), FPS, args.window),
    ] + (["- the player was defeated at frame %d: the comparison of the events ends there, the objects go on" % defeat]
         if hi != end_all else []) + (
        ["- THE REPLAY IS NOT THE GAME OF THE SERVER from frame %d on (CRC of the world differs): nothing after it compares"
         % diverged] if diverged is not None else
        ["- the replay is the game of the server: %d CRCs of the world match" % crc_checked] if crc_checked else
        ["- no CRCs of the world to check that the replay is the game of the server (deterministic=1 and -clientTraceServerRules)"]) + [
    ])
    text = report.text(header)
    if args.out:
        with open(args.out, "w") as out:
            out.write(text)
    sys.stdout.write(text)


if __name__ == "__main__":
    main()
