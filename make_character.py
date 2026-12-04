from PIL import Image
from collections import deque
src=Image.open('firmware/assets/character-source.png').convert('RGBA')
w,h=src.size; pix=src.load(); q=deque(); seen=set()
for x in range(w): q.extend(((x,0),(x,h-1)))
for y in range(h): q.extend(((0,y),(w-1,y)))
while q:
 x,y=q.popleft()
 if (x,y) in seen or not (0<=x<w and 0<=y<h): continue
 seen.add((x,y)); r,g,b,a=pix[x,y]
 if r>242 and g>242 and b>242 and max(r,g,b)-min(r,g,b)<8:
  pix[x,y]=(0,0,0,255); q.extend(((x+1,y),(x-1,y),(x,y+1),(x,y-1)))
bbox=src.getbbox(); crop=src.crop(bbox); scale=min(128/crop.width,128/crop.height); size=(max(1,round(crop.width*scale)),max(1,round(crop.height*scale)))
small=crop.resize(size,Image.Resampling.LANCZOS); canvas=Image.new('RGBA',(128,128),(0,0,0,255)); canvas.alpha_composite(small,((128-size[0])//2,(128-size[1])//2)); canvas.save('firmware/data/web/character.png')
rgb=canvas.convert('RGB')
with open('firmware/src/ui/character_asset.h','w',encoding='utf-8') as f:
 f.write('#pragma once\n#include <stdint.h>\nstatic constexpr uint16_t CHARACTER_W=128, CHARACTER_H=128;\nstatic const uint16_t CHARACTER_RGB565[] PROGMEM = {\n')
 for y in range(128):
  row=[]
  for x in range(128):
   r,g,b=rgb.getpixel((x,y)); row.append(f'0x{((r>>3)<<11)|((g>>2)<<5)|(b>>3):04X}')
  f.write(','.join(row)+',\n')
 f.write('};\n')
print(src.size,crop.size,size)
