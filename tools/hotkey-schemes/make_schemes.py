#!/usr/bin/env python3
"""Writes the hotkey schemes of the control bar from the JSON files beside this script:

  Core/GameEngine/Source/GameClient/HotkeySchemes.inl    the key of each label of the control bar, by scheme and language

  python3 tools/hotkey-schemes/make_schemes.py [--stock <stock-ea.json>]

The schemes are Leikeze Grid, by Leikeze, with a table for English, German and Russian texts, and Legionnaire, by
Legionnaire, with one for all. Their letters are those of the generals.csf files of GenPatcher, read once into these
JSON files: for each label of the control bar whose text marks a key with '&', that key. The files hold the letters
only, never a text of the game: the engine marks them in the player's own texts (HotkeySchemes.cpp).

Each file:
  hotkeys  the label (lower case) and its key, a letter or a digit;
  none     the labels that have a key in the game's own texts and none in the scheme: the engine takes theirs away.

--stock takes the keys of the game's own English texts ({"hotkeys": {label: key}}, as read from its generals.csf; not
kept here) and writes none of every file again from them.
"""
import argparse
import json
import os
import re
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.normpath(os.path.join(HERE, '..', '..'))
TABLE = os.path.join(ROOT, 'Core', 'GameEngine', 'Source', 'GameClient', 'HotkeySchemes.inl')
LICENSE = """/*
**	Command & Conquer Generals Zero Hour(tm)
**	Copyright 2026 TheSuperHackers
**
**	This program is free software: you can redistribute it and/or modify
**	it under the terms of the GNU General Public License as published by
**	the Free Software Foundation, either version 3 of the License, or
**	(at your option) any later version.
**
**	This program is distributed in the hope that it will be useful,
**	but WITHOUT ANY WARRANTY; without even the implied warranty of
**	MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
**	GNU General Public License for more details.
**
**	You should have received a copy of the GNU General Public License
**	along with this program.  If not, see <http://www.gnu.org/licenses/>.
*/

"""

# The tables in the order of the engine: (file, the scheme's id in HotkeySchemes.h, the language as the game names it
# (GetRegistryLanguage), the name of the array). A scheme's first table is the one of a language it has none for.
TABLES = [
    ('leikeze-en.json', 'HOTKEY_SCHEME_LEIKEZE_GRID', 'english', 'HOTKEYS_LEIKEZE_ENGLISH'),
    ('leikeze-de.json', 'HOTKEY_SCHEME_LEIKEZE_GRID', 'german', 'HOTKEYS_LEIKEZE_GERMAN'),
    ('leikeze-ru.json', 'HOTKEY_SCHEME_LEIKEZE_GRID', 'russian', 'HOTKEYS_LEIKEZE_RUSSIAN'),
    ('legionnaire.json', 'HOTKEY_SCHEME_LEGIONNAIRE', 'english', 'HOTKEYS_LEGIONNAIRE'),
]
LABEL = re.compile(r'^controlbar:[a-z0-9_]+$')
KEY = re.compile(r'^[A-Z0-9]$')


def load(name):
    with open(os.path.join(HERE, name), encoding='utf-8') as f:
        return json.load(f)


def save(name, data):
    with open(os.path.join(HERE, name), 'w', encoding='utf-8') as f:
        json.dump(data, f, indent=1, ensure_ascii=False)
        f.write('\n')


def keys_of(name, data):
    """The labels and keys of a file, checked: every label of the control bar, every key a letter or a digit."""
    keys = {}
    for label, key in data['hotkeys'].items():
        if not LABEL.match(label) or not KEY.match(key):
            sys.exit(f'{name}: {label!r} {key!r} is not a label of the control bar with a letter or a digit')
        keys[label] = key
    for label in data.get('none', []):
        if not LABEL.match(label) or label in keys:
            sys.exit(f'{name}: {label!r} in none is not a label of the control bar without a key')
        keys[label] = ''
    return keys


def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument('--stock', help="the keys of the game's own English texts, to write none of every file again")
    args = p.parse_args()

    if args.stock:
        with open(args.stock, encoding='utf-8') as f:
            stock = set(json.load(f)['hotkeys'])
        for name, _, _, _ in TABLES:
            data = load(name)
            data['none'] = sorted(stock - set(data['hotkeys']))
            save(name, data)

    out = [LICENSE,
           '// Made by tools/hotkey-schemes/make_schemes.py from its JSON files: edit those, not this.\n',
           '// The key of each label of the control bar in a scheme, by label in the order of strcmp; 0 for none.\n\n']
    for name, scheme, language, array in TABLES:
        data = load(name)
        keys = keys_of(name, data)
        out.append(f'// {data["name"]}, {language}: {data["credit"]}\n')
        out.append(f'static const HotkeySchemeKey {array}[] =\n{{\n')
        for label in sorted(keys):
            key = keys[label]
            out.append(f'\t{{ "{label}", {repr(key) if key else "0"} }},\n')
        out.append('};\n\n')
    out.append('static const HotkeySchemeTable HOTKEY_SCHEME_TABLES[] =\n{\n')
    for name, scheme, language, array in TABLES:
        out.append(f'\t{{ {scheme}, "{language}", {array}, ARRAY_SIZE({array}) }},\n')
    out.append('};\n')
    text = ''.join(out)
    with open(TABLE, 'w', encoding='utf-8', newline='\n') as f:
        f.write(text)
    print(f'{os.path.relpath(TABLE, ROOT)}: {len(TABLES)} tables')


if __name__ == '__main__':
    main()
