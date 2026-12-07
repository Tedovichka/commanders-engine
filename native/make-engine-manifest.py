#!/usr/bin/env python3
"""The native engine for the site, beside the engine page of its build: site/engine/<commit>/windows/ of a kit, with the exe
as CommandersEngine.exe and files.json, which the shell reads (docs/native-client/DESIGN.md, Updates):
  {"exe": "CommandersEngine.exe", "files": {"CommandersEngine.exe": {"size": <bytes>, "sha256": "<hex>"}, ...}}
  make-engine-manifest.py <generalszh.exe of the build> <site/engine/<commit>/windows>
The files of the manifest are the programs of the folder, .exe and .dll (libwebgpu_dawn.dll, which the kit's build put
there): what else a run of the engine left beside it (a snapshot, device-lost.txt) is no part of the engine."""
import hashlib, json, os, shutil, sys

exe, folder = sys.argv[1], sys.argv[2]
os.makedirs(folder, exist_ok=True)
target = os.path.join(folder, "CommandersEngine.exe")
shutil.copyfile(exe, target)
files = {}
for name in sorted(os.listdir(folder)):
    path = os.path.join(folder, name)
    if not os.path.isfile(path) or os.path.splitext(name)[1].lower() not in (".exe", ".dll"):
        continue
    digest = hashlib.sha256()
    with open(path, "rb") as f:
        for chunk in iter(lambda: f.read(1 << 20), b""):
            digest.update(chunk)
    files[name] = {"size": os.path.getsize(path), "sha256": digest.hexdigest()}
with open(os.path.join(folder, "files.json"), "w") as f:
    json.dump({"exe": "CommandersEngine.exe", "files": files}, f, indent=1)
print(f"{folder}: " + ", ".join(f"{n} {v['size']} bytes" for n, v in files.items()))
