from pathlib import Path
import re
import struct

ROOT = Path(__file__).resolve().parents[1]
source = (ROOT / 'src/ui/screen.cpp').read_text(encoding='utf-8')
font = (ROOT / 'data/fonts/VT323-86.vlw').read_bytes()


def position(name):
    return int(re.search(rf'constexpr int {name} = (\d+);', source).group(1))


glyph_count, _, _, _, ascent, _ = struct.unpack_from('>6i', font)
glyphs = {}
for i in range(glyph_count):
    char, height, width, advance, top, left, _ = struct.unpack_from('>7i', font, 24 + i * 28)
    glyphs[chr(char)] = (height, width, advance, top, left)

assert 'Display::useFont("VT323-86")' in source
assert 'tft.fillRect(TIME_X, TIME_Y, TIME_W, TIME_H, Theme::BG);' in source
assert 'paintColon(colonLit)' in source
assert position('TIME_Y') + position('TIME_H') < position('CLOCK_RULE_Y')
assert position('DATE_X') + 33 <= position('TIME_X') + position('TIME_W')

for origin, limit in (('HOURS_X', position('COLON_X')), ('MINUTES_X', position('DATE_X'))):
    for digit in '0123456789-':
        height, width, advance, top, left = glyphs[digit]
        assert position(origin) + advance + left + width <= limit
        start_y = position('CLOCK_TEXT_Y') + ascent - top
        assert position('TIME_Y') <= start_y
        assert start_y + height <= position('TIME_Y') + position('TIME_H')

print('VT323 clock, partial colon redraw and date bounds verified')
