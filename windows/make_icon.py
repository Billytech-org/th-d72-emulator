#!/usr/bin/env python3
"""Draw our own program icon (a plain handheld radio, no logo) and save it as a multi-size .ico:  make_icon.py OUT.ico"""
import sys
from PIL import Image, ImageDraw
def draw(n):
    s = n / 256; im = Image.new('RGBA', (n, n), (0, 0, 0, 0)); d = ImageDraw.Draw(im); R = lambda *a: [round(v * s) for v in a]
    d.rounded_rectangle(R(92, 4, 122, 70), radius=round(6 * s), fill=(24, 26, 28, 255))                  # antenna
    d.rounded_rectangle(R(148, 16, 176, 64), radius=round(5 * s), fill=(60, 66, 70, 255))                # knob
    d.rounded_rectangle(R(56, 56, 200, 252), radius=round(26 * s), fill=(52, 58, 62, 255), outline=(14, 15, 16, 255), width=max(1, round(5 * s)))
    d.rounded_rectangle(R(72, 76, 184, 140), radius=round(8 * s), fill=(230, 106, 60, 255))              # lit display
    for i in range(3): d.rectangle(R(84, 88 + i * 16, 84 + (80 - i * 22), 96 + i * 16), fill=(40, 20, 10, 255))
    for r in range(3):
        for c in range(3): d.rounded_rectangle(R(80 + c * 34, 156 + r * 28, 104 + c * 34, 174 + r * 28), radius=round(5 * s), fill=(20, 22, 24, 255))
    d.ellipse(R(184, 160, 196, 172), fill=(47, 181, 165, 255))
    return im
sizes = [16, 24, 32, 48, 64, 128, 256]; big = draw(256)
big.save(sys.argv[1], format='ICO', sizes=[(n, n) for n in sizes])
print('icon', sys.argv[1])
