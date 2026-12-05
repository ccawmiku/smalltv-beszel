from pathlib import Path
import re
import sys

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT.parent / 'tools'))
from make_clock_glyphs import generate

source = (ROOT / 'src/ui/screen.cpp').read_text(encoding='utf-8')
font = ROOT / 'data/fonts/VT323-86.vlw'
header = (ROOT / 'src/ui/clock_glyphs.h').read_text(encoding='utf-8')
assert header == generate(font)


def position(name):
    return int(re.search(rf'constexpr int {name} = (\d+);', source).group(1))


masks = [int(word, 16) for word in re.findall(r'0x[0-9A-F]{8}', header)]
assert len(masks) == 11 * 56
assert position('HOURS_X') + 34 + max(mask.bit_length() for mask in masks) <= position('COLON_X')
assert position('MINUTES_X') + 34 + max(mask.bit_length() for mask in masks) <= position('SECONDS_X')
assert position('SECONDS_X') + 22 <= position('DATE_X')
assert position('DATE_X') + 33 <= 240
assert position('CLOCK_TEXT_Y') + 56 < position('CLOCK_RULE_Y')
assert 'before ^ after' in source
assert 'if (oldDigit != newDigit || colorChanged)' in source
assert 'if (first || colonLit != s_colonLit) paintColon(colonLit);' in source
assert 'TIME_W' not in source and 'TIME_H' not in source

print('VT323 bitmap parity, per-digit redraw and nonoverlapping clock bounds verified')
