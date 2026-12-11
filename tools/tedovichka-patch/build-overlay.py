#!/usr/bin/env python3
"""Builds the archive of the Tedovichka Patch: the Community Patch with two more command buttons.

The Tedovichka Patch is the Community Patch and one archive over it, 550_TedovichkaPatch.big, which this script
writes from the archives of a build of the Community Patch (tools/community-patch/build-community-patch.py):

    build-overlay.py --patch <folder of the patch's archives> --out <dir>

It writes to <dir> the archive 550_TedovichkaPatch.big, which holds:
  - Data/TedovichkaPatch.txt: the mark of the game, by which the engine knows the Tedovichka Patch
    (Common/TedovichkaPatch.h);
  - Data/INI/CommandButton/TedovichkaPatch.ini: the buttons Command_BoardEvenly (BOARD_EVENLY, which the engine
    adds to a selection of infantry and vehicles that the infantry can board), Command_GarrisonEvenly
    (GARRISON_EVENLY, for two soldiers or more: the buildings around a point) and Command_LockQueue (LOCK_QUEUE);
  - Data/INI/CommandSet.ini: that of the patch, with Command_LockQueue in slot 15 of every command set that builds
    units;
  - Window/ControlBar.wnd: that of the patch with its command buttons in 8 columns, the upper of the eighth the button
    of slot 15, ButtonCommand15;
  - Art/Textures/TPButtons.tga and Data/INI/MappedImages/HandCreated/TedovichkaPatch.ini: the pictures of the two
    buttons, icons/*.png beside this script (240 x 192, four times a cameo of 60 x 48), as the images TPBoardEvenly
    and TPLockQueue of one texture of 512 x 512;

and for every language archive of the patch, 600_900_SuperPatch_CoreLang<language>.big, the archive
550_TedovichkaPatch_Lang<language>.big: its generals.csf with the texts of the two buttons. As the patch's, a game
loads the language archive of its own language alone (LANGUAGE_ARCHIVES of web/page/main.js and of the native shell).

In the folder of -mod the archive whose name comes first has a file (as Control Bar Pro's 340_ archives), so these
archives, 550_, take the place of the files of the patch's, 600_900_, that they hold.
"""

import argparse
import json
import os
import re
import struct
import sys

LOCK_SLOT = 15

BUTTONS = """\
CommandButton Command_BoardEvenly
  Command = BOARD_EVENLY
  Options = OK_FOR_MULTI_SELECT
  TextLabel = CONTROLBAR:TPBoardEvenly
  ButtonImage = TPBoardEvenly
  ButtonBorderType = SYSTEM
  DescriptLabel = CONTROLBAR:ToolTipTPBoardEvenly
End

CommandButton Command_GarrisonEvenly
  Command = GARRISON_EVENLY
  Options = OK_FOR_MULTI_SELECT NEED_TARGET_POS
  TextLabel = CONTROLBAR:TPGarrisonEvenly
  ButtonImage = SUEnterbldg
  ButtonBorderType = SYSTEM
  DescriptLabel = CONTROLBAR:ToolTipTPGarrisonEvenly
End

CommandButton Command_LockQueue
  Command = LOCK_QUEUE
  Options = OK_FOR_MULTI_SELECT CHECK_LIKE
  TextLabel = CONTROLBAR:TPLockQueue
  ButtonImage = TPLockQueue
  ButtonBorderType = SYSTEM
  DescriptLabel = CONTROLBAR:ToolTipTPLockQueue
End
"""

# The pictures of the buttons: the image of the mapped images, its file in icons/, and its place in the texture.
ICONS = [("TPBoardEvenly", "board-evenly.png", 0, 0), ("TPLockQueue", "lock-queue.png", 256, 0)]
TEXTURE = "TPButtons.tga"
TEXTURE_SIZE = 512


def icon_texture():
    """The texture of the pictures of the buttons, a TGA as the game's own pages of cameos (uncompressed, 32 bits, rows
    from the bottom), and the mapped images that name the place of each picture in it."""
    from PIL import Image

    page = Image.new("RGBA", (TEXTURE_SIZE, TEXTURE_SIZE), (0, 0, 0, 0))
    mapped = []
    here = os.path.join(os.path.dirname(os.path.abspath(__file__)), "icons")
    for name, file, left, top in ICONS:
        icon = Image.open(os.path.join(here, file)).convert("RGBA")
        page.paste(icon, (left, top))
        mapped.append(f"MappedImage {name}\r\n  Texture = {TEXTURE}\r\n  TextureWidth = {TEXTURE_SIZE}\r\n"
                      f"  TextureHeight = {TEXTURE_SIZE}\r\n  Coords = Left:{left} Top:{top} Right:{left + icon.width} "
                      f"Bottom:{top + icon.height}\r\n  Status = NONE\r\nEnd\r\n")
    r, g, b, a = page.transpose(Image.FLIP_TOP_BOTTOM).split()
    header = struct.pack("<BBBHHBHHHHBB", 0, 0, 2, 0, 0, 0, 0, 0, TEXTURE_SIZE, TEXTURE_SIZE, 32, 8)
    return header + Image.merge("RGBA", (b, g, r, a)).tobytes(), "\r\n".join(mapped).encode("latin-1")


# The texts of the buttons by language, from texts.json beside this script; a language without its own takes English.
TEXTS = json.load(open(os.path.join(os.path.dirname(os.path.abspath(__file__)), "texts.json"), encoding="utf-8"))


def read_big(path):
    data = open(path, "rb").read()
    if data[:4] not in (b"BIGF", b"BIG4"):
        sys.exit(f"{path}: not a BIG archive")
    count, = struct.unpack(">I", data[8:12])
    pos = 16
    files = []
    for _ in range(count):
        offset, size = struct.unpack(">II", data[pos:pos + 8])
        pos += 8
        end = data.index(b"\0", pos)
        files.append((data[pos:end].decode("latin-1"), data[offset:offset + size]))
        pos = end + 1
    return files


def write_big(path, files):
    header = 16 + sum(8 + len(name.encode("latin-1")) + 1 for name, _ in files)
    table = bytearray()
    offset = header
    for name, content in files:
        table += struct.pack(">II", offset, len(content)) + name.encode("latin-1") + b"\0"
        offset += len(content)
    with open(path, "wb") as out:
        out.write(b"BIGF" + struct.pack("<I", offset) + struct.pack(">II", len(files), header))
        out.write(table)
        for _, content in files:
            out.write(content)


def csf_with(data, texts):
    """The CSF texts of data with the labels of texts added, or replaced where they are already."""
    if data[:4] != b" FSC":
        sys.exit("not a CSF file")
    version, labels, strings, unused, language = struct.unpack("<5i", data[4:24])
    pos = 24
    entries = []
    for _ in range(labels):
        start = pos
        assert data[pos:pos + 4] == b" LBL"
        pairs, length = struct.unpack("<ii", data[pos + 4:pos + 12])
        name = data[pos + 12:pos + 12 + length].decode("latin-1")
        pos += 12 + length
        for _ in range(pairs):
            kind = data[pos:pos + 4]
            chars, = struct.unpack("<i", data[pos + 4:pos + 8])
            pos += 8 + chars * 2
            if kind == b"WRTS":
                extra, = struct.unpack("<i", data[pos:pos + 4])
                pos += 4 + extra
        entries.append((name, data[start:pos]))
    tail = data[pos:]
    wanted = dict(texts)
    out = []
    for name, raw in entries:
        if name in wanted:
            continue
        out.append(raw)
    for name, text in wanted.items():
        encoded = bytes(~b & 0xFF for b in text.encode("utf-16-le"))
        out.append(b" LBL" + struct.pack("<ii", 1, len(name)) + name.encode("latin-1")
                   + b" RTS" + struct.pack("<i", len(text)) + encoded)
    count = len(out)
    pairs = strings - sum(1 for name, _ in entries if name in wanted) + len(wanted)
    return b" FSC" + struct.pack("<5i", version, count, pairs, unused, language) + b"".join(out) + tail


def command_set_with_lock(text, buttons_text):
    """CommandSet.ini with Command_LockQueue in slot 15 of every set that has a UNIT_BUILD button."""
    build = set()
    for match in re.finditer(r"^CommandButton\s+(\S+)(.*?)^End", buttons_text, re.M | re.S):
        if re.search(r"^\s*Command\s*=\s*UNIT_BUILD\b", match.group(2), re.M):
            build.add(match.group(1))
    changed = 0

    def add(match):
        nonlocal changed
        body = match.group(2)
        slots = dict(re.findall(r"^\s*(\d+)\s*=\s*(\S+)", body, re.M))
        if str(LOCK_SLOT) in slots or not any(button in build for button in slots.values()):
            return match.group(0)
        changed += 1
        return match.group(1) + body + f"  {LOCK_SLOT} = Command_LockQueue\r\n" + match.group(3)

    out = re.sub(r"^(CommandSet\s+\S+[^\n]*\n)(.*?)(^End)", add, text, flags=re.M | re.S)
    return out, changed


def control_bar_with_slot(text):
    """ControlBar.wnd with ButtonCommand15, a copy of ButtonCommand14, and the command buttons in 8 columns instead of 7.

    The 14 buttons of the bar (2 rows of 7, 50 wide, from x 223 in the 800 x 600 of the file) keep their row and column
    at 44 wide and 47 apart, which leaves an eighth column in the same width; slot 15 is its upper button. Left of the
    buttons there is no room: the round buttons of the options, the idle worker and the beacon are there."""
    def place(match, column, row):
        top = 494 if row == 0 else 545
        left = 223 + column * 47
        return f"UPPERLEFT: {left} {top},{match.group(1)}BOTTOMRIGHT: {left + 44} {top + 44},"

    def relayout(block):
        rect = re.search(r"UPPERLEFT: (\d+) (\d+),(\s*)BOTTOMRIGHT: (\d+) (\d+),", block)
        column = round((int(rect.group(1)) - 223) / 55)
        row = 0 if int(rect.group(2)) < 540 else 1
        return block[:rect.start()] + place(re.match(r"UPPERLEFT: \d+ \d+,(\s*)", rect.group(0)), column, row) + block[rect.end():]

    def block_of(name):
        at = text.index(f'"ControlBar.wnd:{name}"')
        start = text.rindex("CHILD", 0, at)
        return start, text.index("END", at) + len("END")

    for number in range(1, 15):
        start, end = block_of(f"ButtonCommand{number:02d}")
        text = text[:start] + relayout(text[start:end]) + text[end:]
    start, end = block_of("ButtonCommand14")
    copy = text[start:end].replace('"ControlBar.wnd:ButtonCommand14"', '"ControlBar.wnd:ButtonCommand15"')
    rect = re.search(r"UPPERLEFT: \d+ \d+,(\s*)BOTTOMRIGHT: \d+ \d+,", copy)
    copy = copy[:rect.start()] + place(rect, 7, 0) + copy[rect.end():]
    newline = "\r\n" if "\r\n" in copy else "\n"
    return text[:start] + copy + newline + text[start:]


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--patch", required=True, help="the folder of the archives of the Community Patch")
    parser.add_argument("--out", required=True, help="the folder to write the archives to")
    args = parser.parse_args()

    files = {}
    languages = {}
    for archive in sorted(os.listdir(args.patch)):
        if not archive.lower().endswith(".big"):
            continue
        content = read_big(os.path.join(args.patch, archive))
        match = re.fullmatch(r"600_900_SuperPatch_CoreLang(\w+)\.big", archive, re.I)
        if match:
            languages[match.group(1)] = content
        else:
            for name, data in content:
                files[name.lower()] = (name, data)

    def get(name):
        found = files.get(name.lower())
        if found is None:
            sys.exit(f"the patch has no {name}")
        return found[1]

    buttons_text = get("Data\\INI\\CommandButton.ini").decode("latin-1")
    sets, changed = command_set_with_lock(get("Data\\INI\\CommandSet.ini").decode("latin-1"), buttons_text)
    wnd = control_bar_with_slot(get("Window\\ControlBar.wnd").decode("latin-1"))

    texture, mapped = icon_texture()
    os.makedirs(args.out, exist_ok=True)
    write_big(os.path.join(args.out, "550_TedovichkaPatch.big"), [
        ("Data\\TedovichkaPatch.txt", b"The Tedovichka Patch: the Community Patch with more commands.\r\n"),
        ("Data\\INI\\CommandButton\\TedovichkaPatch.ini", BUTTONS.replace("\n", "\r\n").encode("latin-1")),
        ("Data\\INI\\CommandSet.ini", sets.encode("latin-1")),
        ("Window\\ControlBar.wnd", wnd.encode("latin-1")),
        ("Art\\Textures\\" + TEXTURE, texture),
        ("Data\\INI\\MappedImages\\HandCreated\\TedovichkaPatch.ini", mapped),
    ])
    for language, content in sorted(languages.items()):
        csf = [(name, data) for name, data in content if name.lower().endswith("\\generals.csf")]
        if len(csf) != 1:
            sys.exit(f"the language archive of {language} has no single generals.csf")
        name, data = csf[0]
        write_big(os.path.join(args.out, f"550_TedovichkaPatch_Lang{language}.big"),
                  [(name, csf_with(data, TEXTS.get(language, TEXTS["English"])))])
    print(f"{args.out}: the lock in {changed} command sets; texts in {', '.join(sorted(languages))}")


if __name__ == "__main__":
    main()
