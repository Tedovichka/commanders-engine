# The string files of the test of a mod's Data\Generals.str (check.mjs): the same table of twelve labels with a blank
# line between its entries, with CRLF and with LF, and with CRLF and a last label that has no END; each the only file
# of a .big, as a mod's archive.
#   python3 web/tests/string-file/make.py <out dir>
import os
import struct
import sys

out = sys.argv[1]
os.makedirs(out, exist_ok=True)


def big(path, name, data):
    # BIGF, the size of the archive (little-endian), the count and the size of the header (big-endian), then for
    # each file its offset and size (big-endian) and its name, zero-terminated.
    entry = name.encode('latin-1') + b'\0'
    header = 16 + 8 + len(entry)
    with open(path, 'wb') as f:
        f.write(b'BIGF' + struct.pack('<I', header + len(data)) + struct.pack('>II', 1, header)
                + struct.pack('>II', header, len(data)) + entry + data)


lf = '\n'.join(f'// entry {i}\nGUI:Test{i}\n"The text {i}, with \\n a new line"\nEND\n' for i in range(12))
tables = {
    'crlf': lf.replace('\n', '\r\n'),
    'lf': lf,
    'broken': (lf + '\nGUI:NoEnd\n"no end"\n').replace('\n', '\r\n'),
}
for kind, text in tables.items():
    big(os.path.join(out, f'str-{kind}.big'), 'Data\\Generals.str', text.encode('utf-8'))
    print(f'{out}/str-{kind}.big')
