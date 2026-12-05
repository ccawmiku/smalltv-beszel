from PIL import Image

SOURCE = 'firmware/assets/character-source.png'
WEB_OUTPUT = 'firmware/data/web/character.png'
HEADER_OUTPUT = 'firmware/src/ui/character_asset.h'
SIZE = 152

src = Image.open(SOURCE).convert('RGB')
scale = min(SIZE / src.width, SIZE / src.height)
small = src.resize((max(1, round(src.width * scale)), max(1, round(src.height * scale))), Image.Resampling.LANCZOS)
canvas = Image.new('RGB', (SIZE, SIZE), (0, 0, 0))
canvas.paste(small, ((SIZE - small.width) // 2, (SIZE - small.height) // 2))
canvas.save(WEB_OUTPUT)

with open(HEADER_OUTPUT, 'w', encoding='utf-8') as f:
    f.write('#pragma once\n#include <stdint.h>\n')
    f.write(f'static constexpr uint16_t CHARACTER_W={SIZE}, CHARACTER_H={SIZE};\n')
    f.write('static const uint16_t CHARACTER_RGB565[] PROGMEM = {\n')
    for y in range(SIZE):
        row = []
        for x in range(SIZE):
            r, g, b = canvas.getpixel((x, y))
            row.append(f'0x{((r >> 3) << 11) | ((g >> 2) << 5) | (b >> 3):04X}')
        f.write(','.join(row) + ',\n')
    f.write('};\n')

print('source', src.size, 'scaled', small.size, 'output', canvas.size)
