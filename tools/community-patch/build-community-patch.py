#!/usr/bin/env python3
"""Builds the core game files of the Community Patch of TheSuperHackers (GeneralsGamePatch) as BIG files.

The patch is game data on top of Zero Hour 1.04: INI files, textures, models, windows, maps, sounds and
texts. Its own Mod Builder runs on Windows only; this script builds the same core items from the same
bundle files of the patch (Patch104pZH/ModBundle*.json), on any system:

    build-community-patch.py --patch <checkout of GeneralsGamePatch> --out <dir> \
        --crunch "<command of crunch_x64.exe>" --gametextcompiler "<command of gametextcompiler.exe>" \
        [--wine-paths] [--languages English,Russian | all] [--jobs 8]

It writes the BIG file 600_900_SuperPatch_<item>.big of every core item to <out>/Items, and for every
language a folder <out>/<language> with the BIG files of the pack Core<language>, linked to those of
Items, and the loose files of CoreMisc (the cursors of the game and the read-me files of the patch) in
<out>/<language>/Loose. A game loads the pack of its language over its own data with -mod
<out>/<language>. One folder holds one language: the sounds of the Russian pack take the place of the
English ones, for example.

As the Mod Builder does: text files lose comments, extra whitespace and the optional sections, and get
CRLF line endings; PSD and TIF images become TGA; TGA images become DDS with crunch (-quality and
-mipmode from the bundle, DXT5 with alpha, else DXT1); STR texts become CSF with gametextcompiler. It does
not leave out the files that equal those of the game, which the Mod Builder does with its file hash
registry. crunch_x64.exe and gametextcompiler.exe are the tools of TheSuperHackers/GeneralsTools; under
Wine, --wine-paths hands them the paths as Z:\\... .
"""

import argparse
import concurrent.futures
import fnmatch
import json
import os
import shlex
import shutil
import struct
import subprocess
import sys
import tempfile

from PIL import Image

TEXT_EXTENSIONS = {".ini", ".wnd", ".str", ".txt", ".md"}
IMAGE_SOURCES = {".psd", ".tga", ".tif", ".tiff"}


def load_bundles(patch_dir):
    root = os.path.join(patch_dir, "Patch104pZH")
    items = {}
    prefixes = {}
    for name in ("ModBundleCoreItems.json", "ModBundleCoreAudioItems.json", "ModBundleCoreLanguageItems.json"):
        bundles = json.load(open(os.path.join(root, name)))["bundles"]
        for item in bundles["items"]:
            items[item["name"]] = item
            prefixes[item["name"]] = (bundles.get("itemsPrefix", ""), bundles.get("itemsSuffix", ""))
    packs = {pack["name"]: pack["itemNames"] for pack in json.load(open(os.path.join(root, "ModBundleCorePacks.json")))["bundles"]["packs"]}
    return root, items, prefixes, packs


def list_files(parent):
    """Every file under parent, by its path relative to parent with forward slashes."""
    out = []
    for directory, _, files in os.walk(parent):
        for name in files:
            out.append(os.path.relpath(os.path.join(directory, name), parent).replace(os.sep, "/"))
    return sorted(out)


def match(pattern, path):
    """A glob of the bundles: * within a folder, ** over folders, without regard to case."""
    pattern = pattern.lower()
    path = path.lower()
    if "**" in pattern:
        head, tail = pattern.split("**", 1)
        tail = tail.lstrip("/")
        if not path.startswith(head):
            return False
        rest = path[len(head):]
        parts = rest.split("/")
        return any(fnmatch.fnmatchcase("/".join(parts[i:]), tail) for i in range(len(parts)))
    return fnmatch.fnmatchcase(path, pattern) and pattern.count("/") == path.count("/")


def target_of(source_pattern, target_pattern, source):
    """The target of a source of a sourceTargetList: * of the file name takes the name of the source."""
    target_dir, target_name = os.path.split(target_pattern)
    source_name = os.path.basename(source)
    stem, extension = os.path.splitext(source_name)
    name, target_extension = os.path.splitext(target_name)
    if name == "*":
        name = stem
    if target_extension == ".*":
        target_extension = extension
    return (target_dir + "/" if target_dir else "") + name + target_extension


def item_files(root, item):
    """(source path, target path in the game, params) of every file of an item."""
    out = {}
    for entry in item["files"]:
        parent = os.path.join(root, entry["sourceParent"])
        available = list_files(parent)
        params = entry.get("params", {})
        for pattern in entry.get("sourceList", []):
            for path in available:
                if match(pattern, path):
                    out[path.lower()] = (os.path.join(parent, path), path, params)
        for pair in entry.get("sourceTargetList", []):
            for path in available:
                if match(pair["source"], path):
                    target = target_of(pair["source"], pair["target"], path) if "*" in pair["target"] else pair["target"]
                    out[target.lower()] = (os.path.join(parent, path), target, params)
    return sorted(out.values(), key=lambda value: value[1].lower())


def transform_text(source, params):
    """The text transformations of the Mod Builder (TextTransform in generalsmodbuilder/build/copy.py)."""
    encoding = params.get("sourceEncoding", "utf-8")
    with open(source, "r", encoding=encoding, newline="") as handle:
        raw = handle.read().splitlines(keepends=True)
    lines = []
    for line in raw:
        text = line.rstrip("\r\n")
        lines.append([text, line[len(text):]])
    if lines and not lines[-1][1]:
        lines[-1][1] = lines[-2][1] if len(lines) > 1 else "\n"
    markers = params.get("excludeMarkersList", [])
    if markers:
        kept = []
        counts = [0] * len(markers)
        for line in lines:
            was_open = any(counts)
            opens = False
            for index, (begin, end) in enumerate(markers):
                if begin in line[0]:
                    counts[index] += 1
                    opens = True
                if end in line[0]:
                    counts[index] -= 1
                    if counts[index] < 0:
                        raise ValueError("%s closes %s that was never opened" % (source, end))
            if not was_open and not opens and not any(counts):
                kept.append(line)
        if any(counts):
            raise ValueError("%s leaves an exclusion marker open" % source)
        lines = kept
    comment = params.get("deleteComments")
    if comment:
        for line in lines:
            line[0] = line[0].split(comment, 1)[0]
    if params.get("deleteWhitespace"):
        for line in lines:
            line[0] = " ".join(line[0].split())
        lines = [line for line in lines if line[0]]
    eol = params.get("forceEOL")
    if eol:
        for line in lines:
            line[1] = eol
    return "".join(text + end for text, end in lines).encode(params.get("targetEncoding", encoding))


def is_text_params(params):
    return any(key in params for key in ("forceEOL", "deleteComments", "deleteWhitespace", "excludeMarkersList"))


def tool_path(path, wine_paths):
    if not wine_paths:
        return path
    return "Z:" + os.path.abspath(path).replace("/", "\\")


def run_tool(command, arguments):
    result = subprocess.run(shlex.split(command) + arguments, stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
    if result.returncode != 0:
        raise RuntimeError("%s failed (%d): %s" % (command, result.returncode, result.stdout.decode("latin-1", "replace")[-2000:]))


def build_file(source, target, params, work, options):
    """The bytes of a file of the game, made from its source as the Mod Builder makes it."""
    source_extension = os.path.splitext(source)[1].lower()
    target_extension = os.path.splitext(target)[1].lower()
    if target_extension == ".csf" and source_extension == ".str":
        text_source = source
        if is_text_params(params) or params.get("excludeMarkersList"):
            text_source = os.path.join(work, os.path.basename(target) + ".tmp.str")
            with open(text_source, "wb") as handle:
                handle.write(transform_text(source, dict(params, sourceEncoding=params.get("sourceEncoding", "utf-8"))))
        csf = os.path.join(work, os.path.basename(target))
        arguments = ["-LOAD_STR", tool_path(text_source, options.wine_paths), "-SAVE_CSF", tool_path(csf, options.wine_paths)]
        if params.get("language"):
            arguments += ["-LOAD_STR_LANGUAGES", params["language"]]
        run_tool(options.gametextcompiler, arguments)
        return open(csf, "rb").read()
    if source_extension in IMAGE_SOURCES and target_extension in (".dds", ".tga") and source_extension != target_extension:
        image = Image.open(source)
        if image.mode not in ("RGB", "RGBA"):
            image = image.convert("RGBA" if "A" in image.mode else "RGB")
        tga = os.path.join(work, os.path.basename(target) + ".tga")
        image.save(tga, compression=None)
        if target_extension == ".tga":
            return open(tga, "rb").read()
        dds = os.path.join(work, os.path.basename(target))
        arguments = ["-file", tool_path(tga, options.wine_paths), "-out", tool_path(dds, options.wine_paths), "-fileformat", "dds", "-noprogress", "-quiet"]
        for key, value in params.items():
            if key.startswith("-"):
                arguments += [key] if value is True else [key, str(value)]
        if not any(key.upper().startswith("-DXT") for key in params):
            arguments.append("-DXT5" if image.mode == "RGBA" else "-DXT1")
        run_tool(options.crunch, arguments)
        return open(dds, "rb").read()
    if source_extension in TEXT_EXTENSIONS and is_text_params(params):
        return transform_text(source, params)
    return open(source, "rb").read()


def write_big(path, files):
    """A BIG archive as the game reads it (BIGFileSystem.cpp): names with backslashes."""
    entries = [(name.replace("/", "\\").encode("ascii"), data) for name, data in files]
    index = sum(8 + len(name) + 1 for name, _ in entries)
    first = 16 + index + 8
    offset = first
    header = bytearray()
    for name, data in entries:
        header += struct.pack(">II", offset, len(data)) + name + b"\0"
        offset += len(data)
    with open(path, "wb") as handle:
        handle.write(b"BIGF" + struct.pack("<I", offset) + struct.pack(">II", len(entries), first))
        handle.write(header)
        handle.write(b"L253" + b"\0" * 4)
        for _, data in entries:
            handle.write(data)


def main():
    parser = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    parser.add_argument("--patch", required=True, help="a checkout of TheSuperHackers/GeneralsGamePatch")
    parser.add_argument("--out", required=True)
    parser.add_argument("--languages", default="English", help="the languages of the packs Core<language>, or all")
    parser.add_argument("--crunch", required=True, help="the command that runs crunch_x64.exe")
    parser.add_argument("--gametextcompiler", required=True, help="the command that runs gametextcompiler.exe")
    parser.add_argument("--wine-paths", action="store_true", help="hand the tools Windows paths, for Wine")
    parser.add_argument("--jobs", type=int, default=os.cpu_count() or 4)
    options = parser.parse_args()

    root, items, prefixes, packs = load_bundles(options.patch)
    names = []
    languages = [name[len("Core"):] for name in packs] if options.languages == "all" else options.languages.split(",")
    for language in languages:
        for name in packs["Core" + language.strip()]:
            if name not in names:
                names.append(name)
    items_dir = os.path.join(options.out, "Items")
    os.makedirs(items_dir, exist_ok=True)
    work = tempfile.mkdtemp(prefix="community-patch-", dir=options.out)
    made = {}
    try:
        for name in names:
            item = items[name]
            files = item_files(root, item)
            with concurrent.futures.ThreadPoolExecutor(max_workers=options.jobs) as pool:
                built = list(pool.map(lambda f: (f[1], build_file(f[0], f[1], f[2], work, options)), files))
            if item.get("big", True):
                prefix, suffix = prefixes[name]
                big = os.path.join(items_dir, prefix + name + suffix + ".big")
                write_big(big, built)
                made[name] = big
                print("%s: %d files, %d bytes" % (os.path.basename(big), len(built), os.path.getsize(big)))
            else:
                loose = os.path.join(items_dir, "Loose-" + name)
                for target, data in built:
                    path = os.path.join(loose, target)
                    os.makedirs(os.path.dirname(path), exist_ok=True)
                    with open(path, "wb") as handle:
                        handle.write(data)
                made[name] = loose
                print("%s: %d loose files" % (name, len(built)))
    finally:
        shutil.rmtree(work, ignore_errors=True)

    for language in languages:
        pack = os.path.join(options.out, language.strip())
        shutil.rmtree(pack, ignore_errors=True)
        os.makedirs(pack)
        for name in packs["Core" + language.strip()]:
            source = made[name]
            if os.path.isdir(source):
                shutil.copytree(source, os.path.join(pack, "Loose"), dirs_exist_ok=True, copy_function=os.link)
            else:
                os.link(source, os.path.join(pack, os.path.basename(source)))
        print("%s: %s" % (pack, ", ".join(sorted(os.listdir(pack)))))


if __name__ == "__main__":
    sys.exit(main())
