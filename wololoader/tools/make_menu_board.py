#!/usr/bin/env python3
"""Draw the main menu Wololoader sign (menu.c): a purple Wololoader banner hanging from an
iron arm on the left, a dark wooden board with the title on the right. Only Wololoader's own
art is used (art/logo_256.png, art/fonts/Cinzel-Bold.ttf), so the output may be committed.

The picture is drawn at 2x the design size (design: 250x138 reference units, see menu.c
BOARD_W/BOARD_H); menu.c scales it to the screen size (WIC).
The dynamic texts (version, mod count, "What's new?") and the mod icons are drawn by menu.c
on top, in the empty dark panel of the board.

usage: make_menu_board.py <out dir>     writes menu_board.png and menu_board_hover.png
"""
import math
import os
import random
import sys

from PIL import Image, ImageChops, ImageDraw, ImageFilter, ImageFont

HERE = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
K = 2                      # pixels per design unit
W, H = 250, 138            # design size (menu.c BOARD_W, BOARD_H)
# Layout in design units (menu.c uses the same numbers for its texts and icons).
BOARD = (62, 32, 248, 136)       # x0, y0, x1, y1 of the wooden board
INNER = (70, 58, 240, 128)       # dark panel the dynamic texts go on
POLE_X = 62                      # banner arm starts at the board's left edge
BANNER = (6, 12, 56, 120)        # cloth x0, y0, x1, y1 (bottom is the swallowtail tip)
GOLD, GOLD_HI, GOLD_D = (226, 182, 84), (255, 226, 140), (122, 84, 28)


def u(v):
    return int(round(v * K))


def wood(w, h, seed, base=(88, 54, 30)):
    rnd = random.Random(seed)
    im = Image.new("RGBA", (w, h))
    px = im.load()
    plank = u(17)
    for y in range(h):
        p = y // plank
        b = [c + (p % 2) * 8 for c in base]
        for x in range(w):
            g = 9 * math.sin(x / (7.0 * K) + p * 2.3 + math.sin(x / (29.0 * K) + p) * 2.5)
            n = rnd.randint(-7, 7)
            e = -34 if y % plank < K else (-12 if y % plank < 2 * K else 0)
            px[x, y] = tuple(max(0, min(255, int(c + g + n + e))) for c in b) + (255,)
    return im


def bevel(im, box, light=60, dark=70, width=None):
    """Lighter top/left and darker bottom/right edge inside box."""
    d = ImageDraw.Draw(im)
    x0, y0, x1, y1 = box
    wdt = width or K * 2
    for i in range(wdt):
        d.line((x0 + i, y0 + i, x1 - i, y0 + i), fill=(255, 230, 190, light - i * 8))
        d.line((x0 + i, y0 + i, x0 + i, y1 - i), fill=(255, 230, 190, light - i * 8))
        d.line((x0 + i, y1 - i, x1 - i, y1 - i), fill=(0, 0, 0, dark - i * 8))
        d.line((x1 - i, y0 + i, x1 - i, y1 - i), fill=(0, 0, 0, dark - i * 8))


def nail(d, cx, cy):
    r = u(2.6)
    d.ellipse((cx - r, cy - r, cx + r, cy + r), fill=(38, 34, 32, 255), outline=(16, 12, 10, 255))
    d.ellipse((cx - r // 2 - 1, cy - r // 2 - 1, cx, cy), fill=(150, 140, 128, 255))


def banner_cloth(size, glow):
    w, h = size
    x0, y0, x1, y1 = [u(v) for v in BANNER]
    cw, ch = x1 - x0, y1 - y0
    tail = u(16)
    poly = [(x0, y0), (x1, y0), (x1, y1), (x0 + cw // 2, y1 - tail), (x0, y1)]
    mask = Image.new("L", size, 0)
    ImageDraw.Draw(mask).polygon(poly, fill=255)
    rnd = random.Random(11)
    cloth = Image.new("RGBA", size)
    px = cloth.load()
    base = (84, 36, 112) if not glow else (100, 46, 132)
    for y in range(y0, min(h, y1 + 1)):
        for x in range(x0, x1 + 1):
            f = 0.80 + 0.20 * math.sin((x - x0) / cw * math.pi * 2.6 + 0.9)   # folds
            f *= 1.0 - 0.22 * (y - y0) / ch
            n = rnd.randint(-5, 5)
            px[x, y] = tuple(max(0, min(255, int(c * f) + n)) for c in base) + (255,)
    cloth.putalpha(mask)
    trim = Image.new("L", size, 0)
    td = ImageDraw.Draw(trim)
    td.line(poly + [poly[0]], fill=255, width=u(2.2))
    i = u(5)
    inner = [(x0 + i, y0 + i), (x1 - i, y0 + i), (x1 - i, y1 - i - u(3)),
             (x0 + cw // 2, y1 - tail - u(6)), (x0 + i, y1 - i - u(3))]
    td.line(inner + [inner[0]], fill=200, width=K)
    trim = ImageChops.multiply(trim, mask)
    gold = Image.new("RGBA", size, (GOLD_HI if glow else GOLD) + (255,))
    cloth = Image.composite(gold, cloth, trim)
    logo = Image.open(os.path.join(HERE, "art", "logo_256.png")).convert("RGBA")
    ls = u(36)
    logo = logo.resize((ls, ls), Image.LANCZOS)
    cloth.alpha_composite(logo, (x0 + (cw - ls) // 2, y0 + u(22)))
    return cloth


def shadow_of(im, off, blur, alpha):
    a = im.getchannel("A")
    sh = Image.new("RGBA", im.size, (8, 4, 2, 0))
    sa = Image.new("L", im.size, 0)
    sa.paste(a, off)
    sh.putalpha(sa.filter(ImageFilter.GaussianBlur(blur)).point(lambda v: v * alpha // 255))
    return sh


def draw(glow):
    size = (u(W), u(H))
    out = Image.new("RGBA", size)
    layer = Image.new("RGBA", size)
    d = ImageDraw.Draw(layer)

    # iron arm from the board's left edge, with a curl, carrying the banner
    ax = u(POLE_X)
    ay = u(BANNER[1]) - u(5)
    iron, iron_d = (52, 46, 42, 255), (18, 14, 12, 255)
    d.rounded_rectangle((u(2), ay - u(2.2), ax + u(4), ay + u(2.2)), K, fill=iron, outline=iron_d, width=K)
    d.arc((ax - u(22), ay, ax + u(2), ay + u(24)), 270, 360, fill=iron_d, width=u(3))
    d.arc((ax - u(22), ay, ax + u(2), ay + u(24)), 270, 360, fill=iron, width=u(1.6))
    for k in range(3):   # rings
        cx = u(BANNER[0] + 7 + k * 18)
        d.ellipse((cx - u(3), ay - u(4), cx + u(3), ay + u(5)), outline=iron_d, width=u(1.4))
    layer.alpha_composite(banner_cloth(size, glow))

    # board
    bx0, by0, bx1, by1 = [u(v) for v in BOARD]
    board = wood(bx1 - bx0, by1 - by0, 5)
    bmask = Image.new("L", board.size, 0)
    ImageDraw.Draw(bmask).rounded_rectangle((0, 0, board.width - 1, board.height - 1), u(4), fill=255)
    board.putalpha(bmask)
    bevel(board, (0, 0, board.width - 1, board.height - 1), 70, 90, u(1.5))
    layer.alpha_composite(board, (bx0, by0))
    d = ImageDraw.Draw(layer)
    edge = GOLD_HI if glow else (36, 22, 12)
    d.rounded_rectangle((bx0, by0, bx1 - 1, by1 - 1), u(4), outline=edge + (255,), width=K)

    # recessed dark panel for menu.c's texts
    ix0, iy0, ix1, iy1 = [u(v) for v in INNER]
    d.rounded_rectangle((ix0, iy0, ix1, iy1), u(3), fill=(34, 20, 12, 235), outline=(18, 10, 6, 255), width=K)
    d.line((ix0 + u(3), iy1, ix1 - u(3), iy1), fill=(160, 110, 70, 120), width=K)   # lit lower lip

    # title
    font = ImageFont.truetype(os.path.join(HERE, "art", "fonts", "Cinzel-Bold.ttf"), u(17))
    t = "WOLOLOADER"
    tw = d.textlength(t, font=font)
    tx = (bx0 + bx1) / 2 - tw / 2
    ty = by0 + u(4)
    d.text((tx + K, ty + K), t, font=font, fill=(10, 4, 0, 200))
    d.text((tx, ty), t, font=font, fill=(GOLD_HI if glow else GOLD) + (255,),
           stroke_width=1, stroke_fill=GOLD_D + (255,))
    for cx, cy in ((bx0 + u(6), by0 + u(6)), (bx1 - u(6), by0 + u(6)),
                   (bx0 + u(6), by1 - u(6)), (bx1 - u(6), by1 - u(6))):
        nail(d, cx, cy)

    out.alpha_composite(shadow_of(layer, (u(3), u(4)), u(3), 150))
    if glow:   # warm light around the sign while the mouse is over it
        g = shadow_of(layer, (0, 0), u(5), 160)
        gp = g.load()
        for y in range(g.height):
            for x in range(g.width):
                a = gp[x, y][3]
                if a:
                    gp[x, y] = (255, 200, 90, a)
        out.alpha_composite(g)
    out.alpha_composite(layer)
    return out


def main():
    out = sys.argv[1] if len(sys.argv) > 1 else os.path.join(HERE, "art", "ui_static")
    os.makedirs(out, exist_ok=True)
    draw(False).save(os.path.join(out, "menu_board.png"), optimize=True)
    draw(True).save(os.path.join(out, "menu_board_hover.png"), optimize=True)
    print("menu board: wrote", out)


if __name__ == "__main__":
    main()
