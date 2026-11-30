# 3D models for the Clash of Empires icons (examples/ClashOfEmpires/icon.png, icons/*.png,
# icons/ui/star_*.png). Each entry renders one transparent picture; compose.py puts it at its size.
#
# Rebuild everything:  sh examples/ClashOfEmpires/_src3d/build.sh
# Only render:         blender -b --factory-startup -P coe3d.py -- <outdir> [id ...]
# Uses kit.py / parts.py from wololoader/scriptorium/icon_library/_src3d/ (same kit as Last Stand).
#
# What each icon has to say:
#   icon   mod icon: a raid on a walled village -> heraldic shield with a stone gatehouse, a battering
#          ram at its gate, crossed swords behind and three gold stars above (Clash of Clans stars)
#   stars  "Stars" resource: three gold stars in an arc
#   star   the star of the troop bar and the raid result (star_off is a dark copy made in compose.py)
#   level  "Level" resource: a war banner on a pole with a tower on it
#   army   "Army Camp" resource: a striped army tent with a pennant and a spear rack
import sys, os, math
HERE = os.path.dirname(os.path.abspath(__file__))
KIT = os.path.normpath(os.path.join(HERE, '..', '..', '..', 'scriptorium', 'icon_library', '_src3d'))
sys.path.insert(0, KIT)
import bpy
import kit
from kit import *
from parts import *

STONEL = lambda: mat('stonel', (0.72, 0.70, 0.65), 0, 0.85, noise=0.3)
BLUE = lambda: mat('blue', (0.10, 0.22, 0.62), 0, 0.5, noise=0.12)
CANVAS = lambda: mat('canvas', (0.90, 0.84, 0.68), 0, 0.85, noise=0.2)
STAR = lambda: mat('gstar', (1.0, 0.80, 0.25), 1.0, 0.3, emit=(1.0, 0.72, 0.2), emit_strength=0.45)
STARRIM = lambda: mat('gstarrim', (0.75, 0.45, 0.08), 1.0, 0.35)


def star3d(loc, r, rot=(90, 0, 0), depth=0.22):
    """a fat gold star: a dark gold base and a raised bright star on it (reads at 20 px)"""
    x, y, z = loc
    poly_extrude((x, y + depth * 0.4, z), star_pts(5, r * 1.06, r * 0.5), depth * 0.6, STARRIM(), rot=(0, 0, 0))
    poly_extrude((x, y, z), star_pts(5, r, r * 0.46), depth, STAR(), rot=(0, 0, 0))


ICONS = []
def icon(cid, **cam):
    def deco(fn):
        ICONS.append({'id': cid, 'build': fn, 'cam': cam})
        return fn
    return deco


def _along(base, ang, t):
    a = math.radians(ang)
    return (base[0] + math.sin(a) * t, base[1], base[2] + math.cos(a) * t)


def sword_at(base, ang=0, length=1.3, w=0.11):
    r = (0, ang, 0)
    box(_along(base, ang, length / 2 + 0.03), (w, 0.025, length), STEEL(), rot=r, bevel=0.012)
    cone(_along(base, ang, length + 0.1), w * 0.71, 0.16, STEEL(), rot=r, verts=4)
    box(base, (w * 3.4, 0.05, 0.06), GOLD(), rot=r, bevel=0.01)
    cyl(_along(base, ang, -0.14), 0.035, 0.26, LEATHER(), rot=r)
    sphere(_along(base, ang, -0.3), 0.055, GOLD())


@icon('icon', az=-10, el=8, pad=1.0)
def _():
    shp = [(-0.95, 0.95), (0.95, 0.95), (0.95, 0.05), (0.6, -0.6), (0, -1.05), (-0.6, -0.6), (-0.95, 0.05)]
    poly_extrude((0, 0.08, 0), [(x * 1.1, z * 1.1) for x, z in shp], 0.14, GOLD())
    poly_extrude((0, 0, 0), shp, 0.16, BLUE())
    for sgn in (-1, 1):                                   # crossed swords behind the shield
        sword_at((sgn * 0.75, 0.25, -0.95), ang=-sgn * 35, length=2.0, w=0.16)
    S = STONEL()
    # the gatehouse: wall, two round towers with crenellations, the gate with a portcullis
    box((0, -0.16, -0.25), (1.3, 0.26, 0.55), S, bevel=0.02)
    for k in range(-3, 4):
        box((k * 0.19, -0.16, 0.07), (0.1, 0.26, 0.1), S)
    for sx in (-0.5, 0.5):
        cyl((sx, -0.2, -0.05), 0.2, 0.95, S, rot=(0, 0, 0), verts=24)
        cyl((sx, -0.2, 0.47), 0.24, 0.1, S, verts=24)
        cone((sx, -0.2, 0.72), 0.26, 0.42, mat('roofb', (0.55, 0.14, 0.08), 0, 0.6, noise=0.2), verts=24)
        box((sx, -0.42, 0.05), (0.05, 0.02, 0.16), BLACK())
    box((0, -0.3, -0.36), (0.4, 0.04, 0.42), BLACK())
    cyl((0, -0.3, -0.15), 0.2, 0.04, BLACK(), rot=(90, 0, 0))
    for k in (-0.12, 0, 0.12):
        box((k, -0.33, -0.3), (0.025, 0.02, 0.5), DSTEEL())
    # the battering ram at the gate (a log with an iron head under a little roof)
    cyl((0.05, -0.62, -0.62), 0.07, 0.9, WOOD(), rot=(0, 90, 0))
    cone((-0.44, -0.62, -0.62), 0.09, 0.14, DSTEEL(), rot=(0, -90, 0))
    poly_extrude((0.12, -0.62, -0.46), [(-0.45, 0.0), (0.45, 0.0), (0.32, 0.2), (-0.32, 0.2)], 0.24, DWOOD())
    for wx in (-0.2, 0.35):
        wheel((wx, -0.76, -0.78), 0.11, DWOOD(), rot=(90, 0, 0))
    # three stars over the shield, the middle one higher and bigger
    star3d((-0.62, -0.2, 1.22), 0.25)
    star3d((0.0, -0.25, 1.38), 0.32)
    star3d((0.62, -0.2, 1.22), 0.25)


@icon('stars', az=0, el=4, pad=1.0)
def _():
    star3d((-0.78, 0, -0.1), 0.42)
    star3d((0.78, 0, -0.1), 0.42)
    star3d((0, -0.1, 0.25), 0.55)


@icon('star', az=0, el=4, pad=1.0)
def _():
    star3d((0, 0, 0), 0.8, depth=0.3)


@icon('level', az=-18, el=8, pad=1.0)
def _():
    cyl((-0.55, 0, 0.0), 0.05, 2.2, DWOOD())
    sphere((-0.55, 0, 1.12), 0.09, GOLD())
    # swallow-tailed banner
    poly_extrude((0.12, 0, 0.45), [(-0.62, 0.55), (0.65, 0.55), (0.65, -0.55), (0.0, -0.25), (-0.62, -0.55)], 0.05, RED())
    poly_extrude((0.12, 0.03, 0.45), [(-0.66, 0.6), (0.69, 0.6), (0.69, 0.5), (-0.66, 0.5)], 0.05, GOLD())
    # a little gold tower on the banner
    G = GOLD()
    box((0.12, -0.05, 0.4), (0.38, 0.06, 0.42), G)
    for k in (-1, 0, 1):
        box((0.12 + k * 0.13, -0.05, 0.66), (0.08, 0.06, 0.1), G)
    box((0.12, -0.09, 0.28), (0.12, 0.02, 0.18), mat('dark', (0.25, 0.03, 0.02), 0, 0.6))


@icon('army', az=-28, el=16, pad=1.0)
def _():
    # bell tent: canvas cone, red top, red stripes down the sides
    cone((0, 0, 0.05), 0.85, 1.1, CANVAS(), verts=24)
    cone((0, 0, 0.42), 0.44, 0.58, RED(), verts=24)
    slope = math.degrees(math.atan2(0.85, 1.1))
    for i in range(8):
        a = i * math.pi / 4
        box((math.cos(a) * 0.43, math.sin(a) * 0.43, 0.04), (0.1, 0.03, 1.12), RED(),
            rot=(0, -slope, math.degrees(a)))
    cyl((0, 0, -0.52), 0.86, 0.1, RED(), verts=24)
    box((0.0, -0.6, -0.3), (0.3, 0.05, 0.5), mat("door", (0.18, 0.08, 0.03), 0, 0.7), rot=(-38, 0, 0))
    cyl((0, 0, 0.75), 0.03, 0.5, DWOOD())
    poly_extrude((0.18, 0, 0.88), [(-0.18, 0.1), (0.25, 0.0), (-0.18, -0.1)], 0.02, GOLD())
    # spears leaning on a rack beside the tent
    for k in range(3):
        cyl((0.95 + k * 0.12, -0.2, -0.05), 0.025, 1.2, WOOD(), rot=(0, -12, 0))
        cone((0.95 + k * 0.12 - 0.13, -0.2, 0.6), 0.05, 0.18, STEEL(), rot=(0, -12, 0), verts=4)
    box((1.07, -0.2, -0.3), (0.5, 0.05, 0.05), DWOOD())


if __name__ == '__main__':
    argv = sys.argv[sys.argv.index('--') + 1:] if '--' in sys.argv else []
    outdir = argv[0] if argv else '/tmp/coe3d'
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
