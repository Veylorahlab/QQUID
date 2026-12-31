# Makes web/app sizes of the coin artwork: the dark backdrop fades to
# transparent around the coin so it sits on any background.
import sys
from PIL import Image, ImageDraw, ImageFilter
src, out = sys.argv[1], sys.argv[2]
sizes = [int(x) for x in sys.argv[3:]]
im = Image.open(src).convert("RGB")
w, h = im.size
mask = Image.new("L", (w, h), 0)
# The coin fills (86,64)-(1143,1233) of the 1254 px original, with its edge and glow.
box = [int(v * w / 1254) for v in (62, 40, 1168, 1244)]
ImageDraw.Draw(mask).ellipse(box, fill=255)
mask = mask.filter(ImageFilter.GaussianBlur(w / 110))
rgba = im.copy(); rgba.putalpha(mask)
for s in sizes:
    rgba.resize((s, s), Image.LANCZOS).save("%s-%d.png" % (out, s), optimize=True)
