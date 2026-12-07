#!/usr/bin/env python3
"""The mod of the tests of the client: a BIG file over the data of the game that lets the player of a
scenario buy a science of a higher rank at the first rank, like the Spectre Gunship of the Air Force
General, which a scenario of ten minutes would never earn.

    make-test-mod.py GAME_DIR OUT_DIR

GAME_DIR is the folder of the game with INIZH.big; OUT_DIR gets TestSciences.big. Give OUT_DIR on the
PC to ab-client-test.sh --mod: the server, the client of the server and the replay load it.
"""

import os
import re
import struct
import sys

# The sciences that need no more than the first rank.
FIRST_RANK_SCIENCES = ["SCIENCE_SpectreGunship1"]


def read_big(path, wanted):
    """The file of that name in a BIG archive (BIGFileSystem.cpp), or None."""
    with open(path, "rb") as handle:
        head = handle.read(16)
        if head[:4] not in (b"BIGF", b"BIG4"):
            return None
        count, _ = struct.unpack(">II", head[8:16])
        for _ in range(count):
            offset, size = struct.unpack(">II", handle.read(8))
            name = bytearray()
            while True:
                char = handle.read(1)
                if char in (b"\0", b""):
                    break
                name += char
            if name.decode("latin-1").lower() == wanted.lower():
                handle.seek(offset)
                return handle.read(size)
    return None


def write_big(path, files):
    """A BIG archive as the game reads it, like build-community-patch.py writes it."""
    entries = [(name.replace("/", "\\").encode("ascii"), data) for name, data in files]
    first = 16 + sum(8 + len(name) + 1 for name, _ in entries) + 8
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


def first_rank(text, science):
    """The block of the science with the rank of its prerequisites made the first."""
    block = re.search(r"^Science %s\s*$(.*?)^End" % re.escape(science), text, re.M | re.S)
    if block is None:
        raise SystemExit("no science %s" % science)
    body = re.sub(r"(PrerequisiteSciences\s*=.*?)SCIENCE_Rank\d+", r"\1SCIENCE_Rank1", block.group(1), count=1)
    return text[:block.start(1)] + body + text[block.end(1):]


def main():
    if len(sys.argv) != 3:
        raise SystemExit(__doc__)
    game, out = sys.argv[1], sys.argv[2]
    data = read_big(os.path.join(game, "INIZH.big"), "Data\\INI\\Science.ini")
    if data is None:
        raise SystemExit("no Data\\INI\\Science.ini in %s" % os.path.join(game, "INIZH.big"))
    text = data.decode("latin-1")
    for science in FIRST_RANK_SCIENCES:
        text = first_rank(text, science)
    os.makedirs(out, exist_ok=True)
    target = os.path.join(out, "TestSciences.big")
    write_big(target, [("Data/INI/Science.ini", text.encode("latin-1"))])
    print(target)


if __name__ == "__main__":
    main()
