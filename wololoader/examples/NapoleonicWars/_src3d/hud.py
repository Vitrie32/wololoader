# Napoleonic Wars HUD banner (top right): the Last Stand parchment scroll (examples/LastStand/_src3d/hud.py)
# made taller for three lines, with a tricolour band under the title. python3 hud.py <out.png>
import sys, random
from PIL import Image, ImageDraw, ImageFilter
W, H, S = 300, 92, 4
w, h = W * S, H * S
random.seed(11)
img = Image.new('RGBA', (w, h), (0, 0, 0, 0))
# body: parchment gradient with a little grain
body = Image.new('RGB', (w, h))
px = body.load()
for y in range(h):
    t = y / (h - 1)
    for x in range(w):
        e = min(x, w - 1 - x) / (w * 0.5)
        base = (238 - 30 * t - 20 * (1 - e) ** 3, 220 - 34 * t - 24 * (1 - e) ** 3, 176 - 40 * t - 26 * (1 - e) ** 3)
        n = random.uniform(-6, 6)
        px[x, y] = tuple(max(0, min(255, int(c + n))) for c in base)
body = body.filter(ImageFilter.GaussianBlur(1.5))
mask = Image.new('L', (w, h), 0)
md = ImageDraw.Draw(mask)
r_end = 9 * S
md.rounded_rectangle([r_end, 6 * S, w - r_end, h - 6 * S], radius=3 * S, fill=255)
img.paste(body, (0, 0), mask)
d = ImageDraw.Draw(img)
d.rounded_rectangle([r_end, 6 * S, w - r_end, h - 6 * S], radius=3 * S, outline=(58, 34, 14, 255), width=int(1.5 * S))
d.rounded_rectangle([r_end + 4 * S, 9 * S, w - r_end - 4 * S, h - 9 * S], radius=2 * S, outline=(176, 128, 52, 200), width=S)
# rolled ends: cylinders with shading
for cx in (r_end, w - r_end):
    for i in range(int(7 * S), 0, -1):
        k = i / (7 * S)
        col = (int(150 + 90 * (1 - k)), int(116 + 80 * (1 - k)), int(70 + 60 * (1 - k)), 255)
        d.rounded_rectangle([cx - i, 2 * S, cx + i, h - 2 * S], radius=i, fill=col)
    d.rounded_rectangle([cx - 7 * S, 2 * S, cx + 7 * S, h - 2 * S], radius=7 * S, outline=(58, 34, 14, 255), width=int(1.5 * S))
    for yy in (2 * S, h - 2 * S):
        d.ellipse([cx - 3 * S, yy - 3 * S, cx + 3 * S, yy + 3 * S], fill=(120, 84, 40, 255), outline=(40, 24, 10, 255), width=S)
# tricolour band under the title line (blue, white, red), thin, centred
bw, by = 84 * S, 33 * S
for i, col in enumerate(((40, 60, 130, 255), (240, 236, 222, 255), (170, 30, 26, 255))):
    x0 = w // 2 - bw // 2 + i * bw // 3
    d.rectangle([x0, by, x0 + bw // 3, by + 2 * S], fill=col)
# soft shadow under it
sh = Image.new('RGBA', (w, h), (0, 0, 0, 0))
sh.putalpha(img.getchannel('A').point(lambda a: int(a * 0.35)))
sh = sh.filter(ImageFilter.GaussianBlur(3 * S))
out = Image.new('RGBA', (w, h), (0, 0, 0, 0))
out.alpha_composite(sh, (0, 2 * S))
out.alpha_composite(img)
out.resize((W, H), Image.LANCZOS).save(sys.argv[1])
