#!/usr/bin/env python3
"""The profile of a thread of the Android app's engine (AndroidProfiler.cpp) by function: the stacks of its files
(COMMANDERS_PROFILE=<path> gives <path>.<thread>.0, <path>.<thread>.1, ... every 10 s, the threads engine and render)
through llvm-symbolizer of the build's unstripped libcommanders.so, as the time of each function itself, the time with all
it calls, the callers of the hottest, and the lines that call the system's code.

  android/tools/symbolize-profile.py <build folder with libcommanders.so> <profile file>...
"""
import collections
import json
import struct
import subprocess
import sys

NDK_BIN = "/srv/games/commanders/android/sdk/ndk/30.0.16248370/toolchains/llvm/prebuilt/linux-x86_64/bin"


SYSTEM_BASE = 1 << 31


def read_stacks(paths):
    # A leaf in the system's code is 2 + the number of its name in the file's .names; here SYSTEM_BASE + an index of all names.
    stacks, system = [], []
    for path in paths:
        try:
            with open(path + ".names") as f:
                names = f.read().splitlines()
        except OSError:
            names = []
        with open(path, "rb") as f:
            count, depth = struct.unpack("<II", f.read(8))
            data = f.read(count * depth * 4)
        for i in range(count):
            stack = list(struct.unpack_from("<%dI" % depth, data, i * depth * 4))
            if 2 <= stack[0] < 2 + len(names):
                name = names[stack[0] - 2]
                if name not in system:
                    system.append(name)
                stack[0] = SYSTEM_BASE + system.index(name)
            stacks.append(stack)
    return stacks, system


def symbolize(library, offsets):
    # A return address points past its call: the call itself is 4 bytes earlier (the leaf's own pc is exact).
    query = "\n".join("0x%x" % o for o in offsets) + "\n"
    out = subprocess.run([NDK_BIN + "/llvm-symbolizer", "--obj=" + library, "--output-style=JSON", "--functions=short",
                          "--demangle"], input=query, capture_output=True, text=True, check=True).stdout
    names = {}
    for line, offset in zip(out.splitlines(), offsets):
        entry = json.loads(line)
        symbols = entry.get("Symbol") or [{}]
        outer = symbols[-1]
        leaf = symbols[0]
        names[offset] = (outer.get("FunctionName") or "?", "%s:%s" % (leaf.get("FileName", "?").split("/")[-1], leaf.get("Line", 0)))
    return names


def main():
    build, paths = sys.argv[1], sys.argv[2:]
    stacks, system = read_stacks(paths)
    total = len(stacks)
    if total == 0:
        print("no samples")
        return
    offsets = set()
    for stack in stacks:
        for i, address in enumerate(stack):
            if address > 1 and not (i == 0 and address >= SYSTEM_BASE):
                offsets.add(address if i == 0 else address - 4)
    names = symbolize(build + "/libcommanders.so", sorted(offsets))

    def frames(stack):
        # The stack's functions from the leaf up, the system's code as one name, repeats of one function folded.
        out = []
        for i, address in enumerate(stack):
            if address == 0:
                break
            if address == 1:
                name = "(system)"
            elif i == 0 and address >= SYSTEM_BASE:
                name = "(system) " + system[address - SYSTEM_BASE]
            else:
                name = names[address if i == 0 else address - 4][0]
            if not out or out[-1] != name:
                out.append(name)
        return out

    own = collections.Counter()
    within = collections.Counter()
    callers = collections.defaultdict(collections.Counter)
    lines = collections.Counter()
    system_calls = collections.Counter()
    for stack in stacks:
        chain = frames(stack)
        if not chain:
            continue
        own[chain[0]] += 1
        if 1 < stack[0] < SYSTEM_BASE:
            lines[names[stack[0]][1]] += 1
        for name in set(chain):
            within[name] += 1
        # The system's code is called by the first function of the engine above it.
        caller = next((name for name in chain[1:] if name != chain[0] and name != "(system)"), "(top)")
        callers[chain[0]][caller] += 1
        # The line of the engine that called into the system's code: the first return address of the engine.
        if stack[0] == 1 or stack[0] >= SYSTEM_BASE:
            for i, address in enumerate(stack[1:], 1):
                if address == 0:
                    break
                if address > 1:
                    entry = names[address - 4]
                    system_calls["%s  (%s)" % (entry[1], entry[0])] += 1
                    break

    def pct(n):
        return "%5.1f%%" % (100.0 * n / total)

    print("%d samples (ms of the engine thread's CPU)\n" % total)
    print("== The time with all it calls ==")
    for name, n in within.most_common(45):
        print(pct(n), name)
    print("\n== The function's own time, and its callers ==")
    for name, n in own.most_common(35):
        top = ", ".join("%s %s" % (c, pct(k).strip()) for c, k in callers[name].most_common(3))
        print(pct(n), name, " <- ", top)
    print("\n== The lines that call the system's code (the GL driver, libc) ==")
    for line, n in system_calls.most_common(30):
        print(pct(n), line)
    print("\n== The hottest lines ==")
    for line, n in lines.most_common(25):
        print(pct(n), line)


main()
