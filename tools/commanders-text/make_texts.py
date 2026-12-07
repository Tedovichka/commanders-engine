#!/usr/bin/env python3
"""Writes the texts that Commanders Online shows in a match by itself, in the languages of the game, from texts.json:

  Core/GameEngine/Include/GameClient/CommandersText.h       the ids of the texts and commandersText()
  Core/GameEngine/Source/GameClient/CommandersText.inl      the texts by id and language, as escaped wide strings

  python3 tools/commanders-text/make_texts.py [--check-against <folder with the Community Patch's *CoreLang*.big>]

What it does to the texts:
- Every language keeps the placeholders of the English in their order: the engine fills them in that order.
- French takes a no-break space before : ; ? !, as the game's French does.
- Arabic is given as it is read. The game draws text from left to right, glyph by glyph, with no joining of Arabic
  letters, so its own Arabic texts are stored as the screen shows them: in the joined forms of the letters (the
  presentation forms of Unicode, a letter alone as itself) and in the order of the screen, from left to right, with a
  placeholder, Latin words and digits kept from left to right in it. The script turns each Arabic text into that.
  The engine fills the placeholders in the order of that string, so the order of the screen must keep the English one:
  two placeholders with Arabic words between them come out turned around (a name where a number goes), and the
  script refuses them. They keep their order in one run from left to right: placeholders with only spaces, punctuation,
  digits or Latin words between them ("%ls | %d/%d | %d s").
- With --check-against, every character that is not ASCII must be in the game's own texts of its language (the
  generals.csf of that language's archive): what the game never shows, its font may not have.
"""
import argparse
import json
import os
import re
import struct
import sys
import unicodedata

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.normpath(os.path.join(HERE, '..', '..'))
HEADER = os.path.join(ROOT, 'Core', 'GameEngine', 'Include', 'GameClient', 'CommandersText.h')
TABLE = os.path.join(ROOT, 'Core', 'GameEngine', 'Source', 'GameClient', 'CommandersText.inl')
PLACEHOLDER = re.compile(r'%[a-z]*[a-z]')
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

# ----------------------------------------------------------------------------------------------
# Arabic as the game draws it

# The joined forms of every Arabic letter, from the presentation forms of Unicode: base -> {isolated, final, initial,
# medial}; and the ligatures of lam with an alef: alef -> {isolated, final}.
FORMS = {}
LAM_ALEF = {}
for code in range(0xFE70, 0xFF00):
    decomposition = unicodedata.decomposition(chr(code))
    if not decomposition.startswith('<'):
        continue
    kind, *bases = decomposition.split()
    kind = kind.strip('<>')
    bases = [chr(int(b, 16)) for b in bases]
    if len(bases) == 1 and unicodedata.category(bases[0]) == 'Lo':
        FORMS.setdefault(bases[0], {})[kind] = chr(code)
    elif len(bases) == 2 and bases[0] == 'ل':
        LAM_ALEF.setdefault(bases[1], {})[kind] = chr(code)

MIRRORED = {'(': ')', ')': '(', '[': ']', ']': '[', '«': '»', '»': '«', '<': '>', '>': '<'}


def joining(c):
    """D joins on both sides, R only to the letter before it, U to none; T is a mark the joining looks through."""
    if unicodedata.category(c) == 'Mn':
        return 'T'
    forms = FORMS.get(c)
    if not forms:
        return 'U'
    return 'D' if 'initial' in forms or 'medial' in forms else 'R'


def shape(text):
    """The letters of an Arabic text in their joined forms, still in the order of reading."""
    types = [joining(c) for c in text]

    def joined_before(i):
        j = i - 1
        while j >= 0 and types[j] == 'T':
            j -= 1
        return j >= 0 and types[j] == 'D'

    def joins_after(i):
        j = i + 1
        while j < len(text) and types[j] == 'T':
            j += 1
        return j < len(text) and types[j] in ('D', 'R')

    out = []
    i = 0
    while i < len(text):
        c = text[i]
        if types[i] in ('D', 'R'):
            before = joined_before(i)
            if c == 'ل' and i + 1 < len(text) and text[i + 1] in LAM_ALEF:
                out.append(LAM_ALEF[text[i + 1]]['final' if before else 'isolated'])
                i += 2
                continue
            after = types[i] == 'D' and joins_after(i)
            kind = 'medial' if before and after else 'final' if before else 'initial' if after else 'isolated'
            # A letter alone as itself, as the game's Arabic has it.
            out.append(c if kind == 'isolated' else FORMS[c][kind])
        else:
            out.append(c)
        i += 1
    return ''.join(out)


def is_rtl(c):
    return '֐' <= c <= 'ࣿ' or 'יִ' <= c <= '﷿' or 'ﹰ' <= c <= '﻿'


def screen_order(text):
    """A right-to-left text in the order of the screen, from left to right: the runs of Latin words, digits and
    placeholders keep their own order, all else turns around, and brackets face the other way."""
    tokens = [m.group(0) for m in re.finditer(r'%[a-z]*[a-z]|.', text, re.S)]

    def direction(token):
        if PLACEHOLDER.fullmatch(token) or token.isascii() and token.isalnum():
            return 'L'
        if is_rtl(token):
            return 'R'
        if token.isalnum():
            return 'L'
        return 'N'

    kinds = [direction(t) for t in tokens]
    # A neutral between two runs of the same direction takes it; any other takes the text's, right to left.
    for i, kind in enumerate(kinds):
        if kind != 'N':
            continue
        before = next((k for k in reversed(kinds[:i]) if k != 'N'), 'R')
        after = next((k for k in kinds[i + 1:] if k != 'N'), 'R')
        kinds[i] = before if before == after else 'R'
    runs = []
    for token, kind in zip(tokens, kinds):
        if runs and runs[-1][0] == kind:
            runs[-1][1].append(token)
        else:
            runs.append((kind, [token]))
    out = []
    for kind, run in reversed(runs):
        out.extend(run if kind == 'L' else [MIRRORED.get(t, t) for t in reversed(run)])
    return ''.join(out)


def arabic(text):
    """An Arabic text as the game stores it; the spaces at its ends stay where they are, as they join texts."""
    core = text.strip(' ')
    lead = text[:len(text) - len(text.lstrip(' '))]
    tail = text[len(text.rstrip(' ')):]
    return lead + screen_order(shape(core)) + tail


def french(text):
    return re.sub(r' ([:;?!])', ' \\1', text)


# ----------------------------------------------------------------------------------------------
# The game's own texts, for the check of the characters

def game_texts(path):
    """The texts of the generals.csf in a .big archive."""
    data = open(path, 'rb').read()
    count = struct.unpack('>I', data[8:12])[0]
    position = 16
    entries = []
    for _ in range(count):
        offset, size = struct.unpack('>II', data[position:position + 8])
        position += 8
        end = data.index(b'\0', position)
        entries.append((data[position:end].decode('latin-1'), offset, size))
        position = end + 1
    found = [e for e in entries if e[0].lower().endswith('generals.csf')]
    if not found:
        return ''
    _, offset, size = found[0]
    blob = data[offset:offset + size]
    texts = []
    i = 0
    while True:
        j = blob.find(b' LBL', i)
        if j < 0:
            break
        length = struct.unpack('<I', blob[j + 8:j + 12])[0]
        k = j + 12 + length
        if blob[k:k + 4] in (b' RTS', b'WRTS'):
            n = struct.unpack('<I', blob[k + 4:k + 8])[0]
            texts.append(bytes((~b) & 0xFF for b in blob[k + 8:k + 8 + 2 * n]).decode('utf-16-le', 'replace'))
        i = k
    return ''.join(texts)


# ----------------------------------------------------------------------------------------------

def escaped(text):
    out = []
    for c in text:
        if c == '\\':
            out.append('\\\\')
        elif c == '"':
            out.append('\\"')
        elif 32 <= ord(c) < 127:
            out.append(c)
        else:
            out.append('\\u%04X' % ord(c))
    return 'L"' + ''.join(out) + '"'


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument('--check-against', help="folder with the Community Patch's *CoreLang<Language>.big archives")
    args = parser.parse_args()
    source = json.load(open(os.path.join(HERE, 'texts.json'), encoding='utf-8'))
    languages = source['languages']
    if languages[0] != 'english':
        sys.exit('English comes first: it is the text of a language that has none')
    problems = []
    final = []
    for text in source['texts']:
        row = []
        for language in languages:
            value = text.get(language)
            if value is None:
                problems.append('%s has no %s' % (text['id'], language))
                value = text['english']
            if PLACEHOLDER.findall(value) != PLACEHOLDER.findall(text['english']):
                problems.append('%s in %s has the placeholders %s, the English %s' % (
                    text['id'], language, PLACEHOLDER.findall(value), PLACEHOLDER.findall(text['english'])))
            if language == 'french':
                value = french(value)
            elif language == 'arabic':
                value = arabic(value)
                if PLACEHOLDER.findall(value) != PLACEHOLDER.findall(text['english']):
                    problems.append('%s in arabic has the placeholders %s in the order of the screen, the English %s: keep them '
                                    'in one run from left to right' % (text['id'], PLACEHOLDER.findall(value),
                                                                       PLACEHOLDER.findall(text['english'])))
            row.append(value)
        final.append((text, row))
    if args.check_against:
        for index, language in enumerate(languages):
            archives = [f for f in os.listdir(args.check_against) if f.lower().endswith('corelang%s.big' % language)]
            if not archives:
                problems.append('no archive of %s in %s' % (language, args.check_against))
                continue
            known = set(game_texts(os.path.join(args.check_against, archives[0])))
            for text, row in final:
                missing = sorted({c for c in row[index] if ord(c) > 127 and c not in known})
                if missing:
                    problems.append('%s in %s: the game never shows %s' % (
                        text['id'], language, ' '.join('%s (U+%04X)' % (c, ord(c)) for c in missing)))
    if problems:
        sys.exit('\n'.join(problems))

    ids = [text['id'] for text, _ in final]
    with open(HEADER, 'w', encoding='utf-8', newline='\n') as out:
        out.write(LICENSE + '''// Made by tools/commanders-text/make_texts.py from its texts.json: edit those, not this.
// The texts that Commanders Online shows in a match by itself. The game's own texts come from its compiled string file
// (TheGameText), which has none of these: commandersText() gives each in the language of the game (GetRegistryLanguage),
// as a format where the English has placeholders, and in English for a language that has none.
#pragma once

#include "Lib/BaseType.h"

enum CommandersTextId
{
''')
        for text, _ in final:
            out.write('\t%s, // %s\n' % (text['id'], text['english'].strip()))
        out.write('''\tCT_COUNT
};

/** The text in the language of the game; its placeholders are those of the English, in the same order. */
const WideChar* commandersText(CommandersTextId id);
''')
    with open(TABLE, 'w', encoding='utf-8', newline='\n') as out:
        out.write(LICENSE + '// Made by tools/commanders-text/make_texts.py from its texts.json: edit those, not this.\n')
        out.write('// The languages as the game names them (GetRegistryLanguage), and the texts by CommandersTextId in those languages.\n\n')
        out.write('static const char* const COMMANDERS_TEXT_LANGUAGES[] = { %s };\n\n' % ', '.join('"%s"' % l for l in languages))
        out.write('static const WideChar* const COMMANDERS_TEXTS[CT_COUNT][%d] =\n{\n' % len(languages))
        for text, row in final:
            out.write('\t// %s: %s\n\t{\n' % (text['id'], text['english'].strip()))
            for language, value in zip(languages, row):
                out.write('\t\t%s, // %s\n' % (escaped(value), language))
            out.write('\t},\n')
        out.write('};\n')
    print('%d texts in %d languages: %s, %s' % (len(ids), len(languages), os.path.relpath(HEADER, ROOT), os.path.relpath(TABLE, ROOT)))


if __name__ == '__main__':
    main()
