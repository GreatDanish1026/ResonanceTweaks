"""Side-by-side crops of two screenshots: ab.py A B out.png x0 y0 x1 y1 [scale]"""
import sys
from PIL import Image
a, b, out = sys.argv[1:4]
x0, y0, x1, y1 = map(int, sys.argv[4:8])
s = float(sys.argv[8]) if len(sys.argv) > 8 else 2.0
ia, ib = Image.open(a).crop((x0, y0, x1, y1)), Image.open(b).crop((x0, y0, x1, y1))
w, h = int((x1 - x0) * s), int((y1 - y0) * s)
ia, ib = ia.resize((w, h), Image.LANCZOS), ib.resize((w, h), Image.LANCZOS)
o = Image.new('RGB', (w * 2 + 8, h), 'white')
o.paste(ia, (0, 0)); o.paste(ib, (w + 8, 0))
o.save(out)
print(out, o.size)
