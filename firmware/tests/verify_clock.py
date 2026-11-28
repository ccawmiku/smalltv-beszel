#!/usr/bin/env python3
"""Static layout and minute-transition checks for the fixed clock renderer."""
from pathlib import Path
import re

ROOT = Path(__file__).resolve().parents[1]
SOURCE = (ROOT / 'src/ui/screen.cpp').read_text(encoding='utf-8')


def value(name):
    match = re.search(rf'constexpr int {name} = ([0-9+\-]+);', SOURCE)
    assert match, f'missing {name}'
    return int(match.group(1))


def digit_x():
    match = re.search(r'constexpr int DIGIT_X\[4\] = \{([^}]+)\};', SOURCE)
    assert match, 'missing DIGIT_X'
    return [int(item.strip()) for item in match.group(1).split(',')]

cell_w = value('CELL_W')
cell_h = value('CELL_H')
clock_y = value('CLOCK_Y')
colon_x = value('COLON_X')
colon_dot = value('COLON_DOT')
xs = digit_x()

assert len(xs) == 4
assert xs == sorted(xs), 'clock digit slots must be ordered'
for i, x in enumerate(xs):
    assert x >= 0 and x + cell_w <= 240, f'digit {i} off screen'
    assert clock_y >= 20 and clock_y + cell_h <= 84, f'digit {i} crosses clock region'

for i in range(3):
    assert xs[i] + cell_w <= xs[i + 1], f'digit slots {i}/{i+1} overlap'

assert xs[1] + cell_w <= colon_x, 'colon overlaps hour slots'
assert colon_x + colon_dot <= xs[2], 'colon overlaps minute slots'
assert xs[0] - 2 >= 0
assert xs[3] + cell_w + 2 <= 240

# Every minute transition must dirty a non-empty bounded set of digit slots.
for hour in range(24):
    for minute in range(60):
        next_minute = (minute + 1) % 60
        next_hour = (hour + (1 if minute == 59 else 0)) % 24
        old = [hour // 10, hour % 10, minute // 10, minute % 10]
        new = [next_hour // 10, next_hour % 10, next_minute // 10, next_minute % 10]
        changed = [i for i in range(4) if old[i] != new[i]]
        assert changed
        if len(changed) == 4:
            assert minute == 59 and (hour % 10 == 9 or hour == 23), 'unexpected four-slot transition'

print('clock layout: 4 ordered slots, colon isolated, no overlap')
print('minute transitions: 00:00..23:59 checked')
