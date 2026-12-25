"""Rebuild the small ASCII coverage atlas. Supply the two OFL faces locally."""
from hashlib import sha256
from pathlib import Path
from struct import pack
import sys
from PIL import ImageFont

sans, mono = map(Path, sys.argv[1:])
for path, digest in [(sans, 'fb53504de62e767a54695416123d68d67f71c9b69722175184ad56e7dd13547b'),
                     (mono, '3c874b97ce11dc54de004c81df02c8f0974033ed1b113377130cbdd71d478f11')]:
    if sha256(path.read_bytes()).hexdigest() != digest:
        raise ValueError(path)
offsets, data = bytearray(), bytearray()
for source, size, weight in [(sans,12,400),(sans,12,700),(sans,10,700),(mono,12,400),
                              (sans,16,400),(sans,16,700),(sans,21,400)]:
    font = ImageFont.truetype(source, size)
    font.set_variation_by_axes([weight])
    for ch in map(chr, range(32,127)):
        mask, (left,top) = font.getmask2(ch, mode="L", anchor="ls")
        w,h = mask.size
        offsets.extend(pack('<H',len(data)))
        data.extend(pack('5B',round(font.getlength(ch)),left+8,top+32,w,h))
        for i in range(0,len(mask),2):
            data.append((mask[i]//17) | ((mask[i+1]//17)<<4 if i+1<len(mask) else 0))
Path(__file__).with_name('ui.rba').write_bytes(offsets + data)
