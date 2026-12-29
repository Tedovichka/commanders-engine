#!/usr/bin/env python3
"""The help of the keys of the fingers for the app (TouchHelp.java): android/app/touch-help.html with the engine page's own
style (the <style> of web/page/index.html) and code (the blocks of web/page/main.js between the markers of the places of the
help and of the help itself), so that the app's help is the page's, its places, its words and its smaller words on a low
screen. package-apk.sh writes it into the APK's assets at each build:
    android/tools/touch-help.py <out.html>
"""
import pathlib
import re
import sys

ROOT = pathlib.Path(__file__).resolve().parents[2]
BLOCKS = [
    ('// ---- The places of the help of the keys ----', '// ---- end of the places of the help of the keys ----'),
    ('// ---- The help of the keys ----', '// ---- end of the help of the keys ----'),
]


def fail(text):
    sys.exit('touch-help.py: ' + text)


def block(text, start, end):
    begin = text.find(start)
    finish = text.find(end, begin + 1) if begin >= 0 else -1
    if begin < 0 or finish < 0:
        fail(f'web/page/main.js has no block from "{start}" to "{end}"')
    return text[begin:finish + len(end)]


def main():
    if len(sys.argv) != 2:
        fail('usage: touch-help.py <out.html>')
    page = (ROOT / 'web/page/index.html').read_text(encoding='utf-8')
    code = (ROOT / 'web/page/main.js').read_text(encoding='utf-8')
    frame = (ROOT / 'android/app/touch-help.html').read_text(encoding='utf-8')
    style = re.search(r'<style>(.*?)</style>', page, re.S)
    if not style:
        fail('web/page/index.html has no <style>')
    for marker in ('/* PAGE STYLE */', '// PAGE HELP'):
        if frame.count(marker) != 1:
            fail(f'android/app/touch-help.html must have {marker} once')
    help_code = '\n\n'.join(block(code, start, end) for start, end in BLOCKS)
    out = frame.replace('/* PAGE STYLE */', style.group(1).strip()).replace('// PAGE HELP', help_code)
    target = pathlib.Path(sys.argv[1])
    target.parent.mkdir(parents=True, exist_ok=True)
    target.write_text(out, encoding='utf-8')


if __name__ == '__main__':
    main()
