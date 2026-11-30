# Turns the renders of coe3d.py into the Clash of Empires icon files (same look as Last Stand's,
# whose compose.py does the work: crop, colour punch, outline, downscale):
#   icon.png             256 px mod icon (Mods screen / Mod Hub)
#   icons/{stars,level,army}.png  32 px resource-bar icons with a dark outline
#   icons/ui/star_on.png, star_off.png  44 px stars of the troop bar and the raid result
#
# python3 compose.py <render dir> <ClashOfEmpires dir>
import sys, os
HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.normpath(os.path.join(HERE, '..', '..', 'LastStand', '_src3d')))
from PIL import Image, ImageEnhance
import compose as ls   # examples/LastStand/_src3d/compose.py

ICONS = {
    'icon.png': ('icon', 256),
    'icons/stars.png': ('stars', 32),
    'icons/level.png': ('level', 32),
    'icons/army.png': ('army', 32),
    'icons/ui/star_on.png': ('star', 44),
}


def star_off(on):
    """the star not won yet: grey stone, darker, a little see-through"""
    a = on.getchannel('A')
    g = ImageEnhance.Brightness(ImageEnhance.Color(on.convert('RGB')).enhance(0.0)).enhance(0.45)
    g = g.convert('RGBA')
    g.putalpha(a.point(lambda v: int(v * 0.85)))
    return g


if __name__ == '__main__':
    rdir, mdir = sys.argv[1], sys.argv[2]
    for rel, (rid, size) in ICONS.items():
        pic = ls.punch(ls.crop_square(Image.open(os.path.join(rdir, rid + '.png')).convert('RGBA')))
        out = ls.glyph(pic, size, outline=size <= 64)
        path = os.path.join(mdir, rel)
        os.makedirs(os.path.dirname(path) or '.', exist_ok=True)
        out.save(path)
        print('wrote', rel)
        if rid == 'star':
            star_off(out).save(os.path.join(mdir, 'icons/ui/star_off.png'))
            print('wrote icons/ui/star_off.png')
