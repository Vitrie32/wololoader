# Turns the transparent 3D renders of laststand3d.py into the Last Stand icon files, at the exact
# sizes the mod already uses:
#   icons/commands/*.png  AoE2 command-button tiles (coloured background, dark bevelled frame,
#                         thin gold inner line), 36 or 64 px like the files they replace
#   icons/{glory,next,wave}.png  32 px transparent resource-bar icons with a dark outline
#   icon.png             256 px transparent mod icon (Mods screen / Mod Hub)
# Everything is drawn 8x larger and downscaled (Lanczos + light sharpening), so it reads at 36 px.
#
# python3 compose.py <render dir> <LastStand dir> [--sheet out.png <old icons dir>]
import sys, os
from PIL import Image, ImageDraw, ImageFilter, ImageEnhance

# background (top colour, bottom colour) per tile
BG = {
    'red':    ((150, 48, 34), (52, 14, 10)),
    'green':  ((70, 118, 52), (22, 42, 16)),
    'sky':    ((112, 150, 190), (40, 62, 88)),
    'ochre':  ((156, 112, 52), (58, 38, 14)),
    'purple': ((104, 60, 128), (34, 16, 48)),
    'steel':  ((86, 102, 128), (26, 32, 46)),
    'teal':   ((54, 116, 104), (14, 40, 36)),
    'forge':  ((138, 66, 26), (40, 16, 6)),
    'food':   ((150, 56, 40), (52, 16, 10)),
    'wood':   ((76, 110, 48), (24, 40, 14)),
    'stone':  ((96, 112, 138), (30, 36, 50)),
    'gold':   ((164, 122, 40), (60, 40, 8)),
    'map':    ((124, 92, 56), (42, 28, 14)),
}

# output path -> (render id, size, background or None for transparent)
ICONS = {
    'icons/commands/hire_mercenaries.png': ('hire_mercenaries', 36, 'red'),
    'icons/commands/archer_company.png':   ('archer_company', 36, 'green'),
    'icons/commands/watch_tower.png':      ('watch_tower', 36, 'sky'),
    'icons/commands/supply_drop.png':      ('supply_drop', 36, 'steel'),
    'icons/commands/mystery_box.png':      ('mystery_box', 64, 'purple'),
    'icons/commands/juggernaut.png':       ('juggernaut', 64, 'steel'),
    'icons/commands/speed_cola.png':       ('speed_cola', 64, 'teal'),
    'icons/commands/pack_a_punch.png':     ('pack_a_punch', 64, 'forge'),
    'icons/commands/trade_food.png':       ('trade:pile_food', 64, 'food'),
    'icons/commands/trade_wood.png':       ('trade:pile_wood', 64, 'wood'),
    'icons/commands/trade_stone.png':      ('trade:pile_stone', 64, 'stone'),
    'icons/commands/trade_gold.png':       ('trade:pile_gold', 64, 'gold'),
    # new: Scout Network / Royal Cartographers still use watch_tower in main.lua
    'icons/commands/scout_network.png':    ('scout_network', 64, 'sky'),
    'icons/commands/royal_cartographers.png': ('royal_cartographers', 64, 'map'),
    'icons/glory.png': ('glory', 32, None),
    'icons/next.png':  ('next', 32, None),
    'icons/wave.png':  ('wave', 32, None),
    'icon.png':        ('icon', 256, None),
}


def crop_square(im, margin=0.02):
    """crop to the visible pixels and pad to a centred square"""
    bb = im.getchannel('A').point(lambda a: 255 if a > 8 else 0).getbbox()
    im = im.crop(bb)
    side = int(max(im.size) * (1 + margin * 2))
    sq = Image.new('RGBA', (side, side), (0, 0, 0, 0))
    sq.alpha_composite(im, ((side - im.width) // 2, (side - im.height) // 2))
    return sq


def punch(im, color=1.18, contrast=1.08):
    """painted icons are a little more saturated than a physical render"""
    a = im.getchannel('A')
    rgb = ImageEnhance.Contrast(ImageEnhance.Color(im.convert('RGB')).enhance(color)).enhance(contrast)
    rgb.putalpha(a)
    return rgb


def trade_picture(rdir, pile):
    """resource pile bottom left, the Points medal top right, a gold arrow from one to the other"""
    S = 512
    out = Image.new('RGBA', (S, S), (0, 0, 0, 0))
    p = crop_square(Image.open(os.path.join(rdir, pile + '.png')).convert('RGBA')).resize((370, 370), Image.LANCZOS)
    out.alpha_composite(p, (0, S - 370 - 8))
    t = crop_square(Image.open(os.path.join(rdir, 'points_token.png')).convert('RGBA')).resize((205, 205), Image.LANCZOS)
    d = ImageDraw.Draw(out)
    # arrow (dark outline, gold body) pointing up-right
    shaft = [(250, 250), (300, 200)]
    d.line(shaft, fill=(30, 16, 4, 255), width=44)
    d.polygon([(268, 152), (352, 140), (340, 224)], fill=(30, 16, 4, 255))
    d.line(shaft, fill=(255, 214, 90, 255), width=24)
    d.polygon([(286, 166), (336, 158), (328, 208)], fill=(255, 214, 90, 255))
    out.alpha_composite(t, (S - 205 - 4, 4))
    return out


def tile(pic, bg, size):
    k = 8
    S = size * k
    top, bot = BG[bg]
    img = Image.new('RGB', (S, S))
    d = ImageDraw.Draw(img)
    for y in range(S):
        t = y / (S - 1)
        d.line([(0, y), (S, y)], fill=tuple(int(top[i] * (1 - t) + bot[i] * t) for i in range(3)))
    spot = Image.new('L', (S, S), 0)
    ImageDraw.Draw(spot).ellipse([-S * 0.3, -S * 0.35, S * 0.75, S * 0.65], fill=60)
    spot = spot.filter(ImageFilter.GaussianBlur(S * 0.12))
    img = Image.composite(Image.new('RGB', (S, S), (255, 236, 200)), img, spot).convert('RGBA')
    bw = max(2, round(size / 20)) * k          # frame width in final pixels * k
    inner = S - 2 * bw
    fit = int(inner * 0.94)
    r = pic.resize((fit, fit), Image.LANCZOS)
    off = ((S - fit) // 2, (S - fit) // 2 + int(S * 0.01))
    sh = Image.new('RGBA', r.size, (0, 0, 0, 0))
    sh.putalpha(r.getchannel('A').point(lambda a: int(a * 0.6)))
    sh = sh.filter(ImageFilter.GaussianBlur(S * 0.018))
    img.alpha_composite(sh, (off[0] + int(S * 0.025), off[1] + int(S * 0.03)))
    img.alpha_composite(r, off)
    vig = Image.new('L', (S, S), 0)
    ImageDraw.Draw(vig).rectangle([0, 0, S, S], fill=110)
    ImageDraw.Draw(vig).ellipse([S * 0.04, S * 0.04, S * 0.96, S * 0.96], fill=0)
    vig = vig.filter(ImageFilter.GaussianBlur(S * 0.07))
    img = Image.composite(Image.new('RGBA', (S, S), (8, 4, 0, 255)), img, vig)
    # bevelled frame: dark border, lighter top-left edge, gold inner line
    d = ImageDraw.Draw(img)
    d.rectangle([0, 0, S - 1, S - 1], outline=(20, 12, 5, 255), width=bw)
    d.line([(k // 2, k // 2), (S - k, k // 2)], fill=(92, 70, 40, 255), width=k)
    d.line([(k // 2, k // 2), (k // 2, S - k)], fill=(92, 70, 40, 255), width=k)
    d.rectangle([bw, bw, S - 1 - bw, S - 1 - bw], outline=(214, 168, 76, 255), width=k)
    out = img.resize((size, size), Image.LANCZOS)
    return out.filter(ImageFilter.UnsharpMask(radius=0.7, percent=70, threshold=1))


def glyph(pic, size, outline=True):
    """transparent icon with a thin dark outline, like the game's resource-bar icons"""
    k = 4
    S = size * k
    r = pic.resize((S, S), Image.LANCZOS)
    out = Image.new('RGBA', (S, S), (0, 0, 0, 0))
    if outline:
        a = r.getchannel('A').point(lambda v: 255 if v > 60 else 0).filter(ImageFilter.MaxFilter(5))
        ol = Image.new('RGBA', (S, S), (26, 14, 4, 0))
        ol.putalpha(a.filter(ImageFilter.GaussianBlur(0.8)))
        out.alpha_composite(ol)
    out.alpha_composite(r)
    out = out.resize((size, size), Image.LANCZOS)
    return out.filter(ImageFilter.UnsharpMask(radius=0.6, percent=60, threshold=1))


def build(rdir, mdir):
    made = []
    for rel, (rid, size, bg) in ICONS.items():
        if rid.startswith('trade:'):
            pic = trade_picture(rdir, rid[6:])
        else:
            pic = crop_square(Image.open(os.path.join(rdir, rid + '.png')).convert('RGBA'))
        pic = punch(pic)
        if bg:
            out = tile(pic, bg, size)
        else:
            # the outline is for the 32 px bar icons; the big mod icon keeps its own edges
            out = glyph(pic, size, outline=size <= 64)
        path = os.path.join(mdir, rel)
        os.makedirs(os.path.dirname(path), exist_ok=True)
        out.save(path)
        made.append(rel)
    return made


def sheet(mdir, olddir, out):
    """old (top) vs new (bottom), each at the real size and at 3x (nearest) for inspection"""
    rels = list(ICONS)
    cell = 3 * 64 + 16
    W = len(rels) * cell
    img = Image.new('RGBA', (W, 2 * (cell + 80) + 30), (58, 52, 46, 255))
    d = ImageDraw.Draw(img)
    for row, base in enumerate((olddir, mdir)):
        y0 = 30 + row * (cell + 80)
        d.text((4, y0 - 22), 'OLD' if row == 0 else 'NEW', fill=(255, 230, 160, 255))
        for i, rel in enumerate(rels):
            p = os.path.join(base, rel)
            if not os.path.exists(p):
                continue
            im = Image.open(p).convert('RGBA')
            if im.width > 64:
                im = im.resize((64, 64), Image.LANCZOS)
            x = i * cell + 8
            img.alpha_composite(im, (x, y0))                                     # real size
            big = im.resize((min(192, im.width * 3),) * 2, Image.NEAREST)  # zoomed copy below
            img.alpha_composite(big, (x, y0 + 70))
            if row == 1:
                d.text((x, y0 + cell + 64), os.path.basename(rel)[:-4][:24], fill=(230, 220, 200, 255))
    img.save(out)


if __name__ == '__main__':
    rdir, mdir = sys.argv[1], sys.argv[2]
    for rel in build(rdir, mdir):
        print('wrote', rel)
    if '--sheet' in sys.argv:
        i = sys.argv.index('--sheet')
        sheet(mdir, sys.argv[i + 2], sys.argv[i + 1])
        print('sheet', sys.argv[i + 1])
