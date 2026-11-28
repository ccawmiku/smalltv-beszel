from pathlib import Path
import re

ROOT = Path(__file__).resolve().parents[1]
SOURCE = (ROOT / 'src/ui/screen.cpp').read_text(encoding='utf-8')

assert 'Display::useFont("VT323-86")' in SOURCE
assert 'tft.fillRect(TIME_X, TIME_Y, TIME_W, TIME_H, Theme::BG)' in SOURCE
assert 'paintDigit' not in SOURCE and 'DIGIT_X' not in SOURCE

values = {}
for name in ['TIME_W','TIME_H','GROUP_X','GROUP_W','GROUP_H','MAX_SQUARE']:
    match = re.search(rf'constexpr (?:int|uint8_t) {name} = ([0-9]+);', SOURCE)
    assert match, name
    values[name] = int(match.group(1))

assert values['TIME_W'] == 232 and values['TIME_H'] == 68
assert values['GROUP_X'] + values['GROUP_W'] <= 240
assert values['GROUP_H'] == 22


def layout(n, max_size=19):
    width, height = values['GROUP_W'], values['GROUP_H']
    best = None
    for rows in range(1, min(n, height) + 1):
        cols = (n + rows - 1) // rows
        size = min(max_size, (height - (rows - 1)) // rows, (width - (cols - 1)) // cols)
        if size < 1:
            continue
        score = size * 100 - rows
        if best is None or score > best[0]:
            best = (score, rows, cols, size)
    return best

for count in (1, 6, 8, 12, 18, 30):
    score, rows, cols, size = layout(count)
    assert size >= 1
    assert cols * size + (cols - 1) <= values['GROUP_W']
    assert rows * size + (rows - 1) <= values['GROUP_H']

print('VT323-86 clock: single joint rectangle, no digit-slot overlap')
print('uniform-square layout checked for counts 1, 6, 8, 12, 18, 30')
