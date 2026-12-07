#!/usr/bin/env python3
# The CPU profile of every thread of a Chrome trace (bench-gfx.mjs PROFILE): self and inclusive time by function.
#   threads.py <trace.json.gz> [top N] [--thread <tid>] [--around "NAME|NAME"] [--callers "NAME|NAME"]
# --around: for each function whose name contains NAME, what it calls directly, by the time of the samples through it
# (its own time as "(self)"), in the threads shown.
# --callers: for each function whose name contains NAME, what calls it directly, by the time of the samples through
# its frame nearest the leaf.
import gzip, json, sys, subprocess
from collections import defaultdict
path = sys.argv[1]
top = int(sys.argv[2]) if len(sys.argv) > 2 and sys.argv[2].isdigit() else 30
only = sys.argv[sys.argv.index("--thread") + 1] if "--thread" in sys.argv else None
around = sys.argv[sys.argv.index("--around") + 1].split("|") if "--around" in sys.argv else []
callers_of = sys.argv[sys.argv.index("--callers") + 1].split("|") if "--callers" in sys.argv else []
data = json.load(gzip.open(path) if path.endswith(".gz") else open(path))
events = data["traceEvents"] if isinstance(data, dict) else data
threads = defaultdict(lambda: {"nodes": {}, "samples": [], "deltas": []})
for e in events:
    if e.get("name") == "ProfileChunk":
        t = threads[(e["pid"], e["tid"])]
        d = e["args"]["data"]
        cpu = d.get("cpuProfile", {})
        for n in cpu.get("nodes", []):
            t["nodes"][n["id"]] = n
        t["samples"] += cpu.get("samples", [])
        t["deltas"] += d.get("timeDeltas", [])
import os
cxx = os.path.expanduser("~/work/toolchain/emsdk/upstream/bin/llvm-cxxfilt")
def demangle(names):
    raw = sorted(set(names))
    out = subprocess.run([cxx], input="\n".join(r[1:] if r.startswith("$") else r for r in raw), capture_output=True, text=True).stdout.split("\n")
    return {r: (o or r) for r, o in zip(raw, out)}
for key, t in sorted(threads.items(), key=lambda kv: -len(kv[1]["samples"])):
    if only and str(key[1]) != only:
        continue
    nodes, samples = t["nodes"], t["samples"]
    times = t["deltas"][1:] + [0]
    total = sum(times) or 1
    nm = {i: (n.get("callFrame", {}).get("functionName") or "(anonymous)") for i, n in nodes.items()}
    dm = demangle(nm.values())
    name = lambda i: dm[nm[i]].split("(")[0][:110] if nm[i] not in ("(idle)", "(program)", "(garbage collector)", "(root)", "(anonymous)") else nm[i]
    selfus = defaultdict(float); incl = defaultdict(float)
    for s, dt in zip(samples, times):
        if s not in nodes: continue
        selfus[name(s)] += dt
        seen = set(); i = s
        while i is not None and i in nodes:
            f = name(i)
            if f not in seen:
                incl[f] += dt; seen.add(f)
            i = nodes[i].get("parent")
    idle = selfus.get("(idle)", 0) + sum(v for k, v in selfus.items() if "futex" in k or "atomics.wait" in k.lower() or "Atomics" in k)
    print(f"\n=== thread {key[1]}: {len(samples)} samples, {total/1e6:.2f} s, idle or waiting {100*idle/total:.1f}%")
    print("-- self")
    for k, v in sorted(selfus.items(), key=lambda kv: -kv[1])[:top]:
        print(f"{100*v/total:6.2f}%  {k}")
    print("-- inclusive")
    for k, v in sorted(incl.items(), key=lambda kv: -kv[1])[:top]:
        print(f"{100*v/total:6.2f}%  {k}")
    for target in around:
        callees = defaultdict(float); through = 0.0
        for s, dt in zip(samples, times):
            if s not in nodes: continue
            # the topmost frame of the stack that matches, and the frame below it
            chain = []; i = s
            while i is not None and i in nodes:
                chain.append(i); i = nodes[i].get("parent")
            hit = next((k for k in range(len(chain) - 1, -1, -1) if target in name(chain[k])), None)
            if hit is None: continue
            through += dt
            callees["(self)" if hit == 0 else name(chain[hit - 1])] += dt
        print(f"-- through {target}: {100*through/total:.2f}%")
        for k, v in sorted(callees.items(), key=lambda kv: -kv[1])[:top]:
            print(f"{100*v/total:6.2f}%  {k}")
    for target in callers_of:
        callers = defaultdict(float); through = 0.0
        for s, dt in zip(samples, times):
            if s not in nodes: continue
            chain = []; i = s
            while i is not None and i in nodes:
                chain.append(i); i = nodes[i].get("parent")
            # the frame nearest the leaf that matches, and the frame above it
            hit = next((k for k in range(len(chain)) if target in name(chain[k])), None)
            if hit is None: continue
            through += dt
            callers[name(chain[hit + 1]) if hit + 1 < len(chain) else "(root)"] += dt
        print(f"-- callers of {target}: {100*through/total:.2f}%")
        for k, v in sorted(callers.items(), key=lambda kv: -kv[1])[:top]:
            print(f"{100*v/total:6.2f}%  {k}")
