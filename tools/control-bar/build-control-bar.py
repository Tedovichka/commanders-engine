#!/usr/bin/env python3
"""Builds Control Bar Pro of TheSuperHackers (GeneralsControlBar) as archives that load over the Community Patch.

Control Bar Pro is another control bar for Zero Hour: the radar, the buttons and the portrait in the corners and the
middle of the bottom of the screen, smaller than the original bar, with the world under them. Its releases are archives
for the folder of the game, one set for each size of the screen (720, 900, 1080, 1440 and 2160 lines), which the author's
Mod Builder makes from the textures and windows of the repository. This script takes those release archives
(ControlBarProZH/Release/ControlBarProZH_v<version>_<size>.zip) and makes of them archives that a game loads after the
Community Patch, in the folder of -mod:

    build-control-bar.py --controlbar <checkout of GeneralsControlBar> --patch <folder of the patch's archives> --out <dir>

The folder of the patch is the one that tools/community-patch/build-community-patch.py made: the archives
600_900_SuperPatch_<item>.big of every language, and VERSION.txt. Into <dir>:

    340_ControlBarPro.big              ControlBarPro.txt, the license of the add-on, and GenTool\\fullviewport.dat, by
                                       which the engine draws the world under the whole bar and sizes the fonts in the
                                       classic way (AddonCompat.cpp), as GenTool did
    340_ControlBarProData<lines>.big   the windows and INI files of the bar in a match, for the textures of 1080 or 2160
                                       lines
    340_ControlBarProArt<lines>.big    the textures, as the release has them
    340_ControlBarProLang<size>.big    HeaderTemplate.ini and Language.ini of each language of the add-on, with the sizes
                                       of the fonts of a preset (720, 1080, 1440, 2160: the 900 of the release is the 720)
    controlbar.json                    the archives of each preset, which the kit lists in an index beside the patch's
    VERSION.txt, LICENSE.txt

In the folder of -mod, as in the folder of the game, a file is read from the archive whose name comes first: 340_, the
add-on's own prefix, comes before the patch's 600_900_, so the bar's files are the ones read (seen in a skirmish of the
engine page, 9 Nov: named 700_ the bar lost every file to the patch, named 500_ it won). Some of them the patch changes
too; those take the patch's changes with them:

- A window file that the patch changed from the retail one (Pro's GameFilesOriginal) gets the patch's change of each field
  of each window, by the name of the window: the patch makes some buttons of ControlBar.wnd and GeneralsExpPoints.wnd act
  when the mouse goes down. Where both changed a field, the flags of STATUS that the patch adds or removes go into Pro's,
  and a field of the place or the look of a window (LOOK_FIELDS) stays Pro's, whose layout it is: the patch moves a button
  of GeneralsExpPoints.wnd a few pixels in the retail layout. Any other field both changed, or a window or field the
  patch added or removed, is an error: such a change needs a look by hand.
- Another file of the bar that the patch changed (an INI file) is an error.
- The language files (HeaderTemplate.ini and Language.ini of each language, and the 9x ones) are the patch's, merged key
  by key with the add-on's sources (GameFilesEditedLanguage) over the retail ones (GameFilesOriginal): a template or key
  that only the add-on changed or added takes the add-on's line (its ControlBarProScrollListBox templates, the smaller
  LabelSmall of Chinese and Korean), one that the patch changed keeps the patch's (its fonts of each language). Brazilian,
  of which the add-on has no retail file, takes only what the add-on added. DrawGroupInfoFont is as large as the add-on's
  in every language (v1.2: "Increased font size of group numbers"), since the retail German file of the add-on is another
  one. The sizes of all the fonts of a preset other than 1080 are then scaled as the add-on's ModifyFontSizes.py scales
  them. The menus of the shell that the add-on's language archives also carry are left out: the lobby has them.

The license of GeneralsControlBar (MIT) goes into 340_ControlBarPro.big and beside the archives. The first line of
VERSION.txt names a hash of the archives, which the kit's VERSION.txt carries: deploy-parts.py sends a bar whose line
changed. Python 3 only, no tools.
"""

import argparse
import datetime
import hashlib
import json
import os
import re
import struct
import subprocess
import sys
import zipfile

# Before the patch's 600_900_: in the folder of -mod the archive whose name comes first has the file.
PREFIX = "340_ControlBarPro"
LICENSE_NAME = "ControlBarPro-LICENSE.txt"


# ---- BIG archives ----

def read_big(data, what):
    """The files of a BIG archive in its order, as (name with backslashes, bytes)."""
    if data[:4] not in (b"BIGF", b"BIG4"):
        raise SystemExit(f"{what} is no BIG archive")
    count, = struct.unpack(">I", data[8:12])
    position = 16
    files = []
    for _ in range(count):
        offset, size = struct.unpack(">II", data[position:position + 8])
        end = data.index(b"\0", position + 8)
        files.append((data[position + 8:end].decode("ascii"), data[offset:offset + size]))
        position = end + 1
    return files


def write_big(path, files):
    """A BIG archive as the game reads it (BIGFileSystem.cpp), as build-community-patch.py writes it."""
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


def key(name):
    """A path in an archive as a key: forward slashes, lower case."""
    return name.replace("\\", "/").lower()


# ---- text ----

def normal(data):
    """A text file of the game without what the game ignores: comments, the kind and amount of white space, empty lines."""
    out = []
    for line in data.decode("latin-1").replace("\r\n", "\n").replace("\r", "\n").split("\n"):
        line = re.sub(r"(;|//).*$", "", line)
        line = re.sub(r"\s+", " ", line).strip()
        if line:
            out.append(line)
    return "\n".join(out)


def crlf(text):
    return text.replace("\r\n", "\n").replace("\n", "\r\n")


# ---- windows ----

WND_WORDS = {"WINDOW", "CHILD", "END", "ENDALLCHILDREN", "STARTLAYOUTBLOCK", "ENDLAYOUTBLOCK"}
# The fields of where a window is and how it looks, which the add-on lays out anew: its value stays where both changed one.
LOOK_FIELDS = {"SCREENRECT", "FONT", "HEADERTEMPLATE", "TEXTCOLOR", "ENABLEDDRAWDATA", "DISABLEDDRAWDATA", "HILITEDRAWDATA"}
WORD = re.compile(r"[A-Za-z_][A-Za-z0-9_]*")
SPACE = re.compile(r"\s+")


def wnd_statements(text, what):
    """The statements of a window file: ('word', WORD, None, start, end) for its structure, ('field', KEY, value, start,
    end) for KEY = value; where end is past the ';'."""
    out = []
    i = 0
    while i < len(text):
        space = SPACE.match(text, i)
        if space:
            i = space.end()
            continue
        word = WORD.match(text, i)
        if not word:
            raise SystemExit(f"{what}: unexpected {text[i:i + 30]!r}")
        j = word.end()
        while j < len(text) and text[j] in " \t":
            j += 1
        if j < len(text) and text[j] == "=":
            end = j + 1
            quoted = False
            while end < len(text) and (quoted or text[end] != ";"):
                if text[end] == '"':
                    quoted = not quoted
                end += 1
            if end >= len(text):
                raise SystemExit(f"{what}: no ; after {word.group()}")
            out.append(("field", word.group(), text[j + 1:end], i, end + 1))
            i = end + 1
        else:
            if word.group() not in WND_WORDS:
                raise SystemExit(f"{what}: unknown word {word.group()}")
            out.append(("word", word.group(), None, i, word.end()))
            i = word.end()
    return out


def wnd_windows(text, what):
    """The windows of a window file, each {'name', 'fields': [(KEY, value, start, end)]}, in order; the fields before the
    first window are those of a window named '' (FILE_VERSION and the layout block)."""
    top = {"name": "", "fields": []}
    windows = [top]
    stack = []
    for kind, word, value, start, end in wnd_statements(text, what):
        if kind == "word":
            if word == "WINDOW":
                window = {"name": None, "fields": []}
                windows.append(window)
                stack.append(window)
            elif word == "END":
                if not stack:
                    raise SystemExit(f"{what}: END without WINDOW")
                window = stack.pop()
                if window["name"] is None:
                    raise SystemExit(f"{what}: a window without NAME")
            continue
        window = stack[-1] if stack else top
        window["fields"].append((word, value, start, end))
        if word == "NAME" and stack:
            window["name"] = value.strip().strip('"')
    if stack:
        raise SystemExit(f"{what}: WINDOW without END")
    return windows


def by_name(windows):
    """The windows by (name, how many of that name came before it)."""
    out = {}
    seen = {}
    for window in windows:
        index = seen.get(window["name"], 0)
        seen[window["name"]] = index + 1
        out[(window["name"], index)] = window
    return out


def field_map(window, what):
    out = {}
    for name, value, start, end in window["fields"]:
        if name in out:
            raise SystemExit(f"{what}: the window {window['name']} has {name} twice")
        out[name] = (" ".join(value.split()), start, end)
    return out


def flags(value):
    return [flag.strip() for flag in value.split("+") if flag.strip()]


def merge_wnd(base_data, theirs_data, ours_data, what):
    """Ours (the add-on's window file) with the changes of theirs (the patch's) from base (the retail one), field by field
    of the windows of each name. Returns the merged bytes and the list of what was taken."""
    base = by_name(wnd_windows(base_data.decode("latin-1"), what + " (retail)"))
    theirs = by_name(wnd_windows(theirs_data.decode("latin-1"), what + " (patch)"))
    ours_text = ours_data.decode("latin-1")
    ours = by_name(wnd_windows(ours_text, what + " (add-on)"))
    if set(base) != set(theirs):
        raise SystemExit(f"{what}: the patch added or removed windows: {sorted(set(base) ^ set(theirs))}")
    edits = []
    taken = []
    for window_key, base_window in base.items():
        base_fields = field_map(base_window, what)
        their_fields = field_map(theirs[window_key], what)
        if set(base_fields) != set(their_fields):
            raise SystemExit(f"{what}: the patch added or removed fields of {window_key[0]}: {sorted(set(base_fields) ^ set(their_fields))}")
        changed = [name for name in base_fields if base_fields[name][0] != their_fields[name][0]]
        if not changed:
            continue
        if window_key not in ours:
            raise SystemExit(f"{what}: the patch changed the window {window_key[0]}, which the add-on has not")
        our_fields = field_map(ours[window_key], what)
        for name in changed:
            if name not in our_fields:
                raise SystemExit(f"{what}: the patch changed {name} of {window_key[0]}, which the add-on's window has not")
            was, now, mine = base_fields[name][0], their_fields[name][0], our_fields[name][0]
            if mine == was or mine == now:
                value = now
            elif name == "STATUS":
                added = [flag for flag in flags(now) if flag not in flags(was)]
                removed = [flag for flag in flags(was) if flag not in flags(now)]
                value = "+".join([flag for flag in flags(mine) if flag not in removed] + [flag for flag in added if flag not in flags(mine)])
            elif name in LOOK_FIELDS:
                taken.append(f"{window_key[0]} {name}: the add-on's kept, the patch has {now}")
                continue
            else:
                raise SystemExit(f"{what}: both the patch and the add-on changed {name} of {window_key[0]}")
            if value != mine:
                _, start, end = our_fields[name]
                edits.append((start, end, f"{name} = {value};"))
                taken.append(f"{window_key[0]} {name}: {mine} -> {value}")
    for start, end, statement in sorted(edits, reverse=True):
        ours_text = ours_text[:start] + statement + ours_text[end:]
    return ours_text.encode("latin-1"), taken


# ---- languages ----

# The size of DrawGroupInfoFont: the first number before Yes or No, as ModifyFontSizes.py finds it.
GROUP_FONT = re.compile(r"^([ \t]*DrawGroupInfoFont[ \t]*=[^\n]*?[ \t])(\d+)(?=[ \t]+(?:Yes|No)\b)", re.M)
BLOCK_START = re.compile(r"^[ \t]*(Language|HeaderTemplate)\b[ \t]*([^\s;]*)")
BLOCK_END = re.compile(r"^[ \t]*End\b")


def ini_value(value):
    """A value of an INI line as the game reads it: without its comment, quotes and the amount of white space."""
    return " ".join(value.split(";", 1)[0].replace('"', " ").split())


def ini_blocks(lines):
    """The blocks of a Language.ini or HeaderTemplate.ini, as lines (with their ends): {(type, name): {'start', 'end'
    (the index of its End line), 'keys': {key: [(value, index of the line)]}}}, in order."""
    blocks = {}
    block = None
    for index, line in enumerate(lines):
        body = line.split(";", 1)[0]
        if block is None:
            start = BLOCK_START.match(body)
            if start:
                block = {"start": index, "end": None, "keys": {}}
                blocks[(start.group(1), start.group(2))] = block
        elif BLOCK_END.match(body):
            block["end"] = index
            block = None
        elif "=" in body:
            key, value = body.split("=", 1)
            block["keys"].setdefault(key.strip(), []).append((ini_value(value), index))
    if block is not None:
        raise SystemExit("a block without End")
    return blocks


def merge_language(base_data, theirs_data, ours_data, what):
    """The patch's language file (theirs) with the changes the add-on (ours) made to the retail one (base), key by key of
    each block: a key only the add-on changed takes its line, with the notes of ModifyFontSizes.py on it; one the patch
    changed, or both, keeps the patch's; a block or key that only the add-on added is added. Without a retail file (the
    add-on has none for Brazilian), only what the add-on added. Returns the text and what was taken."""
    theirs_lines = theirs_data.decode("latin-1").splitlines(keepends=True)
    ours_lines = ours_data.decode("latin-1").splitlines(keepends=True)
    base = ini_blocks(base_data.decode("latin-1").splitlines(keepends=True)) if base_data is not None else None
    theirs = ini_blocks(theirs_lines)
    ours = ini_blocks(ours_lines)
    replace = {}
    insert = {}
    appended = []
    taken = []
    for block_key, our_block in ours.items():
        their_block = theirs.get(block_key)
        base_block = base.get(block_key) if base is not None else None
        if their_block is None:
            if base is None or base_block is None:
                appended.append("".join(ours_lines[our_block["start"]:our_block["end"] + 1]))
                taken.append(f"{' '.join(block_key)}: the add-on's block")
            continue
        for name, our_values in our_block["keys"].items():
            their_values = their_block["keys"].get(name)
            base_values = base_block["keys"].get(name) if base_block is not None else None
            if their_values is None:
                if base is None or base_values is None:
                    insert.setdefault(their_block["end"], []).extend(ours_lines[index] for _, index in our_values)
                    taken.append(f"{' '.join(block_key)} {name}: the add-on's")
                continue
            if base is None or base_values is None or len(our_values) != 1 or len(their_values) != 1 or len(base_values) != 1:
                continue
            mine, now, was = our_values[0][0], their_values[0][0], base_values[0][0]
            if mine != was and now == was:
                replace[their_values[0][1]] = ours_lines[our_values[0][1]]
                taken.append(f"{' '.join(block_key)} {name}: {now} -> {mine}")
            elif mine != was and mine != now:
                taken.append(f"{' '.join(block_key)} {name}: the patch's {now} kept over the add-on's {mine}")
    out = []
    for index, line in enumerate(theirs_lines):
        for added in insert.get(index, []):
            out.append(added if added.endswith("\n") else added + "\n")
        out.append(replace.get(index, line))
    text = "".join(out)
    if appended:
        text = text.rstrip() + "\n\n; Control Bar Pro of TheSuperHackers (GeneralsControlBar, MIT)\n\n" + "\n".join(
            block.rstrip() + "\n" for block in appended)
    return text, taken


def scale_line(line, pattern, scale):
    """A line with the size its pattern finds scaled as ModifyFontSizes.py of the add-on does: not with NoScale, and with
    UpScaleMult=<m> an upscale of 1 + (scale - 1) * m."""
    if "NoScale" in line:
        return line
    found = pattern.search(line)
    if not found:
        return line
    factor = scale
    if factor > 1.0:
        mult = re.search(r"UpScaleMult=([0-9.]+)", line)
        if mult:
            factor = 1.0 + (factor - 1.0) * float(mult.group(1))
    size = round(int(found.group(2)) * factor)
    return line[:found.start(2)] + str(size) + line[found.end(2):]


POINT = re.compile(r"(Point[ \t]*=[ \t]*)(\d+)")
FONT_SIZE = re.compile(r"(\s)(\d+)(?=[ \t]+(?:Yes|No)\b)")


def scale_fonts(text, header_template, scale):
    if scale == 1.0:
        return text
    pattern = POINT if header_template else FONT_SIZE
    return "".join(scale_line(line, pattern, scale) for line in text.splitlines(keepends=True))


def language_file(name, base_data, patch_data, source_data, scale, what):
    """A HeaderTemplate.ini or Language.ini of a language: the patch's, merged with the add-on's (merge_language), its
    DrawGroupInfoFont as large as the add-on's (v1.2), in the sizes of a preset. Latin-1 as read: the 9x files of Chinese
    and Korean name fonts in their code pages. Returns the bytes and what was taken."""
    text, taken = merge_language(base_data, patch_data, source_data, what)
    header_template = name.lower().startswith("headertemplate")
    if header_template:
        if "ControlBarProScrollListBox" not in text:
            raise SystemExit(f"{what}: the add-on's ControlBarProScrollListBox templates are missing")
    else:
        mine = GROUP_FONT.search(source_data.decode("latin-1"))
        theirs = GROUP_FONT.search(text)
        if not mine or not theirs:
            raise SystemExit(f"{what}: no DrawGroupInfoFont")
        if theirs.group(2) != mine.group(2):
            taken.append(f"DrawGroupInfoFont: {theirs.group(2)} -> {mine.group(2)}")
            text = text[:theirs.start(2)] + mine.group(2) + text[theirs.end(2):]
    return crlf(scale_fonts(text, header_template, scale)).encode("latin-1"), taken


# ---- the build ----

def git_commit(folder):
    try:
        return subprocess.run(["git", "-C", folder, "rev-parse", "HEAD"], check=True, capture_output=True, text=True).stdout.strip()
    except (OSError, subprocess.CalledProcessError):
        return ""


def main():
    parser = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    parser.add_argument("--controlbar", required=True, help="a checkout of TheSuperHackers/GeneralsControlBar")
    parser.add_argument("--patch", required=True, help="the folder of the Community Patch's archives and VERSION.txt")
    parser.add_argument("--out", required=True)
    options = parser.parse_args()

    pro = os.path.join(options.controlbar, "ControlBarProZH")
    items = {item["name"]: item for item in json.load(open(os.path.join(pro, "ModBundleItems.json")))["bundles"]["items"]}
    packs_json = json.load(open(os.path.join(pro, "ModBundlePacks.json")))["bundles"]
    suffix = json.load(open(os.path.join(pro, "ModBundleItems.json")))["bundles"].get("itemsSuffix", "")
    release_version = re.search(r"_v([0-9.]+)_$", packs_json["packsPrefix"]).group(1)
    patch_version = open(os.path.join(options.patch, "VERSION.txt")).readline().strip()

    def patch_files(item):
        path = os.path.join(options.patch, f"600_900_SuperPatch_{item}.big")
        with open(path, "rb") as handle:
            return {key(name): data for name, data in read_big(handle.read(), path)}

    patch = {}
    for item in ("CoreWindow", "CoreINI"):
        patch.update(patch_files(item))

    # The archives of each pack of the release: the core, the fonts of its size, its data and its art.
    releases = {}
    for pack in packs_json["packs"]:
        zip_path = os.path.join(pro, "Release", f"{packs_json['packsPrefix']}{pack['name']}{packs_json.get('packsSuffix', '')}.zip")
        with zipfile.ZipFile(zip_path) as archive:
            names = set(archive.namelist())
            parts = {}
            for item_name in pack["itemNames"]:
                item = items[item_name]
                file_name = item_name + suffix + ".big" + item.get("bigSuffix", "")
                if item.get("bigSuffix"):
                    continue  # HideIp and HideMail: the streamers' windows of the shell, off in the release
                if file_name not in names:
                    raise SystemExit(f"{zip_path} has no {file_name}")
                files = read_big(archive.read(file_name), f"{zip_path}:{file_name}")
                fonts = (item.get("onPreBuild") or {}).get("script", "").endswith("ModifyFontSizes.py")
                kind = "core" if re.fullmatch(r"\d+_ControlBarPro", item_name) else "fonts" if fonts \
                    else "data" if "Data" in item_name else "art" if "Art" in item_name else None
                if kind is None:
                    raise SystemExit(f"{item_name}: an archive of the release this script does not know")
                parts[kind] = {"name": item_name, "files": files, "kwargs": item["onPreBuild"]["kwargs"] if fonts else None}
        releases[pack["name"]] = parts

    os.makedirs(options.out, exist_ok=True)
    written = {}

    def write(name, files):
        path = os.path.join(options.out, name)
        write_big(path, files)
        written[name] = len(files)
        print(f"{name}: {len(files)} files, {os.path.getsize(path)} bytes")

    # The core, with the license.
    license_text = open(os.path.join(options.controlbar, "LICENSE"), "rb").read()
    cores = {tuple(parts["core"]["files"]) for parts in releases.values()}
    if len(cores) != 1:
        raise SystemExit("the packs of the release have different cores")
    core = list(next(iter(cores)))
    if not any(key(name) == "gentool/fullviewport.dat" for name, _ in core):
        raise SystemExit("the core of the release has no GenTool\\fullviewport.dat")
    write(f"{PREFIX}.big", core + [(LICENSE_NAME, crlf(license_text.decode("latin-1")).encode("latin-1"))])

    # The data and the art of each size of textures, the data with the patch's changes.
    original = os.path.join(pro, "GameFilesOriginal")
    merged_log = []
    fonts_log = []
    for kind in ("data", "art"):
        done = {}
        for parts in releases.values():
            part = parts[kind]
            lines = re.search(r"(\d+)$", part["name"]).group(1)
            if lines in done:
                if done[lines] != part["files"]:
                    raise SystemExit(f"{part['name']} differs between the packs of the release")
                continue
            done[lines] = part["files"]
            files = []
            for name, data in part["files"]:
                theirs = patch.get(key(name))
                if kind == "data" and theirs is not None:
                    base_path = os.path.join(original, *name.replace("\\", "/").split("/"))
                    if not os.path.isfile(base_path):
                        raise SystemExit(f"{name}: the patch has it too, and the release has no original to compare")
                    base = open(base_path, "rb").read()
                    if normal(theirs) != normal(base):
                        if not name.lower().endswith(".wnd"):
                            raise SystemExit(f"{name}: the patch changed this file of the bar; merge it by hand")
                        data, taken = merge_wnd(base, theirs, data, name)
                        merged_log += [f"{lines}: {name}: {line}" for line in taken]
                files.append((name, data))
            write(f"{PREFIX}{kind.capitalize()}{lines}.big", files)

    # The fonts of each preset: the patch's language files with the add-on's additions, scaled.
    sources = os.path.join(pro, "GameFilesEditedLanguage", "Data")
    languages = sorted(name for name in os.listdir(sources) if os.path.isdir(os.path.join(sources, name)))
    patch_languages = {language: patch_files("CoreLang" + language) for language in languages}
    presets = {}
    fonts_by_scale = {}
    for pack_name, parts in releases.items():
        size, scale = str(parts["fonts"]["kwargs"]["size"]), float(parts["fonts"]["kwargs"]["scale"])
        if scale not in fonts_by_scale:
            files = []
            for language in languages:
                for file_name in sorted(os.listdir(os.path.join(sources, language))):
                    if not file_name.lower().endswith(".ini"):
                        continue
                    path = f"Data/{language}/{file_name}"
                    theirs = patch_languages[language].get(key(path))
                    if theirs is None:
                        raise SystemExit(f"{path}: the patch's language archive has it not")
                    source = open(os.path.join(sources, language, file_name), "rb").read()
                    base_path = os.path.join(original, "Data", language, file_name)
                    base = open(base_path, "rb").read() if os.path.isfile(base_path) else None
                    data, taken = language_file(file_name, base, theirs, source, scale, path)
                    files.append((path, data))
                    if scale == 1.0:
                        fonts_log += [f"{path}: {line}" for line in taken]
            fonts_by_scale[scale] = f"{PREFIX}Lang{size}.big"
            write(fonts_by_scale[scale], files)
        lines = re.search(r"(\d+)$", parts["data"]["name"]).group(1)
        archives = [f"{PREFIX}.big", f"{PREFIX}Data{lines}.big", f"{PREFIX}Art{lines}.big", fonts_by_scale[scale]]
        if archives not in presets.values():
            presets[size] = archives

    commit = git_commit(options.controlbar)
    built = datetime.date.today().isoformat()
    # The hash of the archives, by their names and bytes: another build of the bar has another first line of VERSION.txt.
    digest = hashlib.sha256()
    for name in sorted(written):
        digest.update(name.encode() + b"\0")
        with open(os.path.join(options.out, name), "rb") as handle:
            digest.update(handle.read())
    archives_hash = digest.hexdigest()[:8]
    manifest = {
        "name": "Control Bar Pro",
        "version": release_version,
        "source": "https://github.com/TheSuperHackers/GeneralsControlBar",
        "commit": commit,
        "archives": archives_hash,
        "license": "MIT",
        "patch": patch_version,
        "presets": presets,
        "built": built,
    }
    with open(os.path.join(options.out, "controlbar.json"), "w") as handle:
        json.dump(manifest, handle, indent=1)
        handle.write("\n")
    with open(os.path.join(options.out, "VERSION.txt"), "w") as handle:
        handle.write(f"Control Bar Pro {release_version} of TheSuperHackers (GeneralsControlBar {commit[:8] or 'unknown'}, archives "
                     f"{archives_hash}), over {patch_version}\n")
        handle.write(f"Built {built} by tools/control-bar/build-control-bar.py from its release archives; the presets: "
                     + ", ".join(f"{size} ({' '.join(archives)})" for size, archives in presets.items()) + ".\n")
        for line in merged_log:
            handle.write(f"Windows, from the patch: {line}\n")
        for line in fonts_log:
            handle.write(f"Fonts: {line}\n")
    with open(os.path.join(options.out, "LICENSE.txt"), "wb") as handle:
        handle.write(license_text)
    for line in merged_log:
        print("windows, from the patch: " + line)
    for line in fonts_log:
        print("fonts: " + line)
    print(f"presets: {json.dumps(presets)}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
