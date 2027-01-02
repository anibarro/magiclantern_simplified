#!/usr/bin/env python3
"""XPan checks that only need the sources (run by xpan_host_tests.sh, from the
repository root):
 - every help and warning text of the XPan menu fits one line of ML's classic
   menu, which squeezes and then cuts longer ones (menu.c, print_help_line);
 - the hash the camera uses to recognise Canon's second Live View table is the
   hash of the captured table."""
import re
import struct
import sys

LINE = 700  # 720 - 2 * 10 pixels
failed = 0

font = open('data/fonts/argnor23.rbf', 'rb').read()  # FONT_MED
first, last, _, wmap = struct.unpack('<4i', font[88:104])


def width(text):
    return sum(font[wmap + ord(c) - first] for c in text)


TEXT = re.compile(r'(?:\.help2? *=|MENU_SET_HELP\(|MENU_SET_WARNING\([A-Z_]+, *)\s*'
                  r'("(?:[^"\\]|\\.)*"(?:\s*"(?:[^"\\]|\\.)*")*)')
count = 0
for path in ('src/xpan-film-grain.c', 'src/xpan-workflow.inc', 'src/cropmarks.c'):
    source = open(path, encoding='utf-8').read()
    if path.endswith('cropmarks.c'):  # XPan's part only
        source = source[source.index('static MENU_SELECT_FUNC(xpan_mode_toggle)'):]
        source = source[:source.index('\n};\n', source.index('struct menu_entry xpan_photo_menu[]'))]
    for match in TEXT.finditer(source):
        text = ''.join(re.findall(r'"((?:[^"\\]|\\.)*)"', match[1])).replace('%%', '%')
        for line in text.split('\\n'):
            count += 1
            if width(line) > LINE:
                print('FAILED: %d pixels wide, %s: "%s"' % (width(line), path, line))
                failed = 1
if count < 40:
    print('FAILED: only %d menu texts found' % count)
    failed = 1

words = re.findall(r'0x([0-9a-f]{8})u', open('src/xpan-live-neutral-enabled.inc').read())
value = 2166136261
for word in words:
    value = ((value ^ int(word, 16)) * 16777619) & 0xffffffff
source = open('src/xpan-live-native.c').read()
if len(words) != 1024 or '#define NEUTRAL_ENABLED_HASH 0x%08xu' % value not in source:
    print('FAILED: NEUTRAL_ENABLED_HASH is not the hash of the table (%08x)' % value)
    failed = 1
if not failed:
    print('Menu texts (%d) and Live View table hash OK' % count)
sys.exit(failed)
