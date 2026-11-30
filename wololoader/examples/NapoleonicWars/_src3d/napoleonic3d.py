# 3D models for the Napoleonic Wars example mod's icons (examples/NapoleonicWars/icon.png and icons/**).
# Each entry renders one transparent 3D picture; compose.py then puts it on an AoE2-style command
# tile (or keeps it transparent for the resource-bar icon and the mod icon) at the real size.
#
# Rebuild everything:  sh examples/NapoleonicWars/_src3d/build.sh [blender]
# Only render:         blender -b --factory-startup -P napoleonic3d.py -- <outdir> [id ...]
# Uses kit.py / parts.py from wololoader/scriptorium/icon_library/_src3d/ (the shared icon kit).
#
# What each icon has to say (scripts/main.lua, DRILL and REGIMENTS):
#   drill_line     "Form Line"      -> three shako soldiers shoulder to shoulder, muskets up
#   drill_square   "Form Square"    -> a hollow square of soldiers seen from above, bayonets out
#   volley         "Volley Fire"    -> a musket firing: muzzle flash and smoke
#   charge         "Charge!"        -> a sabre raised over a horse's head
#   reg_line       Line Infantry    -> shako bust with a musket
#   reg_grenadier  Grenadiers       -> bearskin bust with a grenade
#   reg_hussar     Hussars          -> fur busby, pelisse, sabre
#   reg_cuirassier Cuirassiers      -> steel cuirass, crested helmet
#   reg_artillery  Artillery        -> field gun on its carriage
#   reg_dragoon    Dragoons         -> horse head with a carbine
#   vp             Victory (bar)    -> laurel wreath around a gold eagle star
#   icon           mod icon         -> bicorne over crossed muskets and a tricolour cockade
import sys, os, math
HERE = os.path.dirname(os.path.abspath(__file__))
KIT = os.path.normpath(os.path.join(HERE, '..', '..', '..', 'scriptorium', 'icon_library', '_src3d'))
sys.path.insert(0, KIT)
import bpy
import kit
from kit import *
from parts import *

NAVY = lambda: mat('navy', (0.06, 0.10, 0.36), 0, 0.6, noise=0.15)
SCARLET = lambda: mat('scarlet', (0.75, 0.06, 0.05), 0, 0.55, noise=0.12)
FELT = lambda: mat('felt', (0.04, 0.04, 0.05), 0, 0.75, noise=0.15)
BEAR = lambda: mat('bear', (0.06, 0.05, 0.05), 0, 0.95, noise=0.45)
BRASS = lambda: mat('brass', (0.85, 0.62, 0.28), 1.0, 0.3)
SMOKE = lambda: mat('smoke', (0.85, 0.85, 0.82), 0, 0.9, alpha=0.55)
FLASH = lambda: mat('flash', (1.0, 0.7, 0.2), 0, 0.4, emit=(1.0, 0.65, 0.15), emit_strength=9)
LEAF = lambda: mat('leaf', (0.95, 0.70, 0.22), 1.0, 0.3)
OLIVE = lambda: mat('olive', (0.30, 0.34, 0.16), 0, 0.6, noise=0.2)


def musket(base, ang=0, length=2.0, y=0.0, bayonet=True):
    """musket in the XZ plane: butt at base, barrel pointing ang degrees from +z towards +x"""
    a = math.radians(ang)
    def at(t):
        return (base[0] + math.sin(a) * t, base[1] + y, base[2] + math.cos(a) * t)
    r = (0, ang, 0)
    box(at(0.25), (0.13, 0.07, 0.5), WOOD(), rot=r, bevel=0.02)            # butt
    cyl(at(0.5 + length * 0.35), 0.045, length * 0.7, WOOD(), rot=r)       # stock
    cyl(at(0.55 + length * 0.42), 0.03, length * 0.84, DSTEEL(), rot=r)    # barrel
    box(at(0.62), (0.08, 0.09, 0.12), DSTEEL(), rot=r)                     # lock
    if bayonet:
        cone(at(0.55 + length * 0.84 + 0.25), 0.03, 0.5, STEEL(), rot=r, verts=4)
    return at


def shako(head, s=1.0, plume=True):
    x, y, z = head
    cyl((x, y, z + 0.38 * s), 0.30 * s, 0.5 * s, FELT(), r2=0.34 * s, verts=24)
    cyl((x, y, z + 0.64 * s), 0.345 * s, 0.03 * s, BRASS(), verts=24)
    box((x, y - 0.27 * s, z + 0.12 * s), (0.5 * s, 0.22 * s, 0.03 * s), FELT(), rot=(20, 0, 0))   # peak
    poly_extrude((x, y - 0.33 * s, z + 0.38 * s), [(-0.1, 0.12), (0.1, 0.12), (0.12, -0.05), (0, -0.14), (-0.12, -0.05)],
                 0.03 * s, BRASS(), scale=(s, 1, s))                          # plate
    if plume:
        cyl((x, y, z + 0.82 * s), 0.07 * s, 0.32 * s, RED(), r2=0.03 * s)
        sphere((x, y - 0.3 * s, z + 0.58 * s), 0.08 * s, WHITE(), scale=(1, 0.5, 1))   # cockade


def bicorne(loc, s=1.0, m=None):
    """Napoleon's hat: a flat crescent across the shoulders (seen from the front)"""
    x, y, z = loc
    pts = [(-1.0, -0.05), (-0.7, 0.18), (-0.3, 0.42), (0.0, 0.48), (0.3, 0.42), (0.7, 0.18), (1.0, -0.05),
           (0.6, 0.0), (0.0, 0.02), (-0.6, 0.0)]
    poly_extrude(loc, [(px * s, pz * s) for px, pz in pts], 0.32 * s, m or FELT())
    line_tube([(-0.95 * s + x, y - 0.17 * s, z - 0.02 * s), (0.0 + x, y - 0.17 * s, z + 0.03 * s),
               (0.95 * s + x, y - 0.17 * s, z - 0.02 * s)], 0.02 * s, GOLD())


def cockade(loc, r=0.2, rot=(90, 0, 0)):
    """French tricolour cockade: blue centre, white ring, red rim"""
    x, y, z = loc
    cyl((x, y, z), r, 0.05, RED(), rot=rot, verts=32)
    cyl((x, y - 0.02, z), r * 0.68, 0.05, WHITE(), rot=rot, verts=32)
    cyl((x, y - 0.04, z), r * 0.36, 0.05, NAVY(), rot=rot, verts=32)


def coat(loc, s=1.0, m=None, facing=None):
    """uniform bust: navy coat, white crossbelts, red facings"""
    h = bust(body=m or NAVY(), loc=loc, scale=s)
    x, y, z = loc
    for sgn in (-1, 1):
        box((x, y - 0.4 * s, z - 0.45 * s), (0.09 * s, 0.03 * s, 0.95 * s), WHITE(), rot=(0, sgn * 32, 0))
    box((x, y - 0.41 * s, z - 0.25 * s), (0.3 * s, 0.03 * s, 0.5 * s), facing or RED())
    for i in range(3):
        sphere((x, y - 0.44 * s, z - 0.1 * s - i * 0.14 * s), 0.03 * s, BRASS())
    return h


def sabre(base, ang=0, length=1.3):
    a = math.radians(ang)
    pts = []
    for i in range(9):
        t = i / 8 * length
        bend = 0.12 * (i / 8) ** 2
        pts.append((base[0] + math.sin(a) * t + math.cos(a) * bend, base[1], base[2] + math.cos(a) * t - math.sin(a) * bend))
    line_tube(pts, 0.035, STEEL())
    arc_tube((base[0] - 0.05, base[1], base[2]), 0.14, 180, 330, 0.02, BRASS(), rot=(0, ang, 0))
    cyl((base[0] - math.sin(a) * 0.15, base[1], base[2] - math.cos(a) * 0.15), 0.04, 0.26, LEATHER(), rot=(0, ang, 0))


def cannon(loc=(0, 0, 0), s=1.0):
    x, y, z = loc
    for sx in (-1, 1):
        wheel((x - 0.1 * s, y + sx * 0.45 * s, z + 0.42 * s), 0.42 * s, rot=(90, 0, 0))
    box((x - 0.55 * s, y, z + 0.32 * s), (1.2 * s, 0.3 * s, 0.14 * s), OLIVE(), rot=(0, -14, 0), bevel=0.02)   # trail
    cyl((x + 0.25 * s, y, z + 0.66 * s), 0.13 * s, 1.3 * s, BRONZE(), rot=(0, 82, 0), r2=0.10 * s)            # barrel
    torus((x + 0.88 * s, y, z + 0.75 * s), 0.11 * s, 0.03 * s, BRONZE(), rot=(0, 82, 0))
    sphere((x - 0.42 * s, y, z + 0.56 * s), 0.1 * s, BRONZE())
    cyl((x - 0.1 * s, y, z + 0.42 * s), 0.04 * s, 1.0 * s, DSTEEL(), rot=(90, 0, 0))                           # axle


ICONS = []
def icon(cid, **cam):
    def deco(fn):
        ICONS.append({'id': cid, 'build': fn, 'cam': cam})
        return fn
    return deco


@icon('drill_line', az=-18, el=8, pad=1.04)
def _():
    for i, dx in enumerate((-0.9, 0.0, 0.9)):
        h = coat((dx, 0.25 * i, 0), s=0.72)
        shako(h, s=0.72)
        musket((dx + 0.32, -0.36 + 0.25 * i, -0.75), ang=4, length=1.9)


@icon('drill_square', az=-30, el=55, pad=1.03)
def _():
    ground(1.5, m=GRASS())
    pos = []
    for k in range(-2, 3):
        pos += [(k * 0.42, -0.95, 180), (k * 0.42, 0.95, 0), (-0.95, k * 0.42, 90), (0.95, k * 0.42, 270)]
    for (px, py, face) in pos:
        cyl((px, py, 0.22), 0.11, 0.42, NAVY(), verts=12)
        cyl((px, py, 0.5), 0.09, 0.16, FELT(), verts=12)
        a = math.radians(face)
        cone((px + math.sin(a) * 0.25, py - math.cos(a) * 0.25, 0.32), 0.025, 0.45, STEEL(),
             rot=(80, 0, -face), verts=4)
    flag = [(-0.25, 0.18), (0.25, 0.18), (0.25, -0.18), (-0.25, -0.18)]
    cyl((0, 0, 0.8), 0.025, 1.6, DWOOD())
    for i, m in enumerate((NAVY(), WHITE(), RED())):
        box((0.1 + i * 0.16, 0, 1.38), (0.16, 0.02, 0.36), m)


@icon('volley', az=-10, el=6, pad=1.02)
def _():
    at = musket((-0.9, 0, -0.1), ang=78, length=2.0, bayonet=False)
    tip = at(2.25)
    for i, (dx, dz, r) in enumerate(((0.15, 0.0, 0.22), (0.45, 0.08, 0.3), (0.82, 0.18, 0.38), (0.5, -0.22, 0.25),
                                     (1.05, -0.05, 0.3))):
        sphere((tip[0] + dx, 0.05, tip[2] + dz), r, SMOKE())
    cone((tip[0] + 0.22, -0.05, tip[2]), 0.18, 0.55, FLASH(), rot=(0, 90, 0), verts=10)
    for k in range(5):
        a = math.radians(-50 + k * 25)
        cone((tip[0] + 0.15 + math.cos(a) * 0.3, -0.06, tip[2] + math.sin(a) * 0.3), 0.04, 0.25, FLASH(),
             rot=(0, 90 - math.degrees(a), 0), verts=6)


@icon('charge', az=-25, el=8, pad=1.03)
def _():
    horse_head(loc=(-0.25, 0.1, -0.3), s=1.15)
    sabre((0.35, -0.35, 0.1), ang=25, length=1.6)
    poly_extrude((0.7, 0.2, 0.9), [(-0.25, 0.18), (0.3, 0.12), (0.25, -0.15), (-0.25, -0.18)], 0.02, RED())


@icon('reg_line', az=-22, el=8, pad=1.03)
def _():
    h = coat((0, 0, 0))
    shako(h)
    musket((0.55, -0.45, -0.95), ang=6, length=2.1)


@icon('reg_grenadier', az=-22, el=8, pad=1.03)
def _():
    h = coat((0, 0, 0), facing=SCARLET())
    x, y, z = h
    cyl((x, y, z + 0.45), 0.33, 0.75, BEAR(), r2=0.27, verts=24)
    sphere((x, y, z + 0.84), 0.27, BEAR(), scale=(1, 1, 0.5))
    box((x, y - 0.3, z + 0.35), (0.3, 0.03, 0.25), BRASS())
    cyl((x + 0.2, y + 0.05, z + 0.6), 0.05, 0.5, RED())                        # plume
    sphere((0.7, -0.5, -0.55), 0.24, BLACK())                                  # grenade
    cyl((0.7, -0.5, -0.27), 0.05, 0.12, BRASS())
    cone((0.7, -0.5, -0.12), 0.07, 0.22, FLASH(), verts=8)


@icon('reg_hussar', az=-22, el=8, pad=1.03)
def _():
    h = coat((0, 0, 0), m=SCARLET(), facing=NAVY())
    for i in range(5):                                                         # braid on the dolman
        box((0, -0.43, -0.15 - i * 0.12), (0.5, 0.03, 0.03), GOLD())
    x, y, z = h
    cyl((x, y, z + 0.38), 0.31, 0.5, BEAR(), r2=0.33, verts=24)                # fur busby
    poly_extrude((x - 0.2, y + 0.05, z + 0.55), [(0, 0), (0.25, 0.1), (0.3, -0.25), (0, -0.3)], 0.08, RED())  # bag
    cyl((x - 0.12, y - 0.05, z + 0.78), 0.05, 0.3, WHITE())
    sabre((0.6, -0.45, -0.6), ang=12, length=1.5)


@icon('reg_cuirassier', az=-22, el=8, pad=1.03)
def _():
    h = bust(body=NAVY(), chest=STEEL(), wide=1.05)
    x, y, z = h
    sphere((x, y, z + 0.1), 0.33, STEEL(), scale=(1, 1, 0.85))                # helmet
    box((x, y, z + 0.42), (0.08, 0.6, 0.16), BRASS(), bevel=0.02)              # crest
    line_tube([(x, y + 0.25, z + 0.45), (x, y + 0.45, z + 0.2), (x, y + 0.5, z - 0.3)], 0.05, BEAR())  # horsehair
    box((x, y - 0.3, z + 0.08), (0.62, 0.12, 0.05), DSTEEL())                  # peak
    sabre((0.65, -0.45, -0.7), ang=8, length=1.6)


@icon('reg_artillery', az=-38, el=16, pad=1.03)
def _():
    cannon()
    for i, (cx, cy) in enumerate(((-0.9, -0.55), (-0.7, -0.75), (-1.05, -0.8))):
        sphere((cx, cy, 0.1), 0.1, DSTEEL())


@icon('reg_dragoon', az=-22, el=8, pad=1.03)
def _():
    h = coat((0, 0, 0), m=mat('dgreen', (0.08, 0.28, 0.12), 0, 0.6, noise=0.15))
    x, y, z = h
    sphere((x, y, z + 0.1), 0.33, BRASS(), scale=(1, 1, 0.85))                # brass helmet
    box((x, y, z + 0.42), (0.08, 0.6, 0.16), BRASS(), bevel=0.02)
    line_tube([(x, y + 0.25, z + 0.45), (x, y + 0.45, z + 0.2), (x, y + 0.5, z - 0.3)], 0.06, BEAR())
    sphere((x, y - 0.25, z + 0.12), 0.06, BEAR())                              # leopard-skin band (dark)
    musket((0.6, -0.45, -0.9), ang=10, length=1.6, bayonet=False)


@icon('vp', az=-8, el=8, pad=1.0)
def _():
    cyl((0, 0, 0), 0.62, 0.12, GOLD(), rot=(90, 0, 0), verts=48)
    poly_extrude((0, -0.1, 0), star_pts(5, 0.5, 0.22), 0.1,
                 mat('gstar', (1.0, 0.86, 0.45), 1.0, 0.35, emit=(1.0, 0.75, 0.3), emit_strength=0.35))
    for sgn in (-1, 1):
        for i in range(7):
            a = math.radians(-80 + i * 25)
            x, z = sgn * math.cos(a) * 0.85, math.sin(a) * 0.85
            sphere((x, 0.04, z), 0.16, LEAF(), scale=(0.5, 0.3, 1.0), rot=(0, -sgn * math.degrees(a), 0))


def letter(ch, loc, size, m, depth=0.12):
    bpy.ops.object.text_add(location=loc)
    o = bpy.context.active_object
    o.data.body = ch
    o.data.size = size
    o.data.extrude = depth
    o.data.bevel_depth = depth * 0.3
    o.data.align_x = 'CENTER'
    o.data.align_y = 'CENTER'
    o.rotation_euler = (math.radians(90), 0, 0)
    o.data.materials.append(m)
    bpy.ops.object.convert(target='MESH')
    return bpy.context.active_object


@icon('icon', az=-8, el=8, pad=1.0)
def _():
    for sgn in (-1, 1):
        musket((sgn * 1.0, 0.35, -1.15), ang=-sgn * 32, length=2.1)
    bicorne((0, 0, 0.55), s=1.05)
    cockade((0.55, -0.2, 0.78), r=0.2)
    cyl((0, 0.1, -0.45), 0.62, 0.1, NAVY(), rot=(90, 0, 0), verts=48)       # medallion under the hat
    torus((0, 0.04, -0.45), 0.62, 0.06, GOLD(), rot=(90, 0, 0))
    letter('N', (0, -0.02, -0.45), 0.85, GOLD())


if __name__ == '__main__':
    argv = sys.argv[sys.argv.index('--') + 1:] if '--' in sys.argv else []
    outdir = argv[0] if argv else '/tmp/napoleonic3d'
    want = set(argv[1:])
    os.makedirs(outdir, exist_ok=True)
    for ic in ICONS:
        if want and ic['id'] not in want:
            continue
        kit.reset()
        kit.lights()
        ic['build']()
        cam = dict(ic['cam']); cam.setdefault('size', 384)
        kit.frame_camera(**cam)
        bpy.context.scene.cycles.samples = 64
        kit.render(os.path.join(outdir, ic['id'] + '.png'))
        print('RENDERED', ic['id'], flush=True)
