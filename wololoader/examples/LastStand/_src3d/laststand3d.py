# 3D models for the Last Stand example mod's icons (examples/LastStand/icon.png and icons/**).
# Each entry renders one transparent 3D picture; laststand_compose.py then puts it on an
# AoE2-style command tile (or keeps it transparent for the resource-bar icons) at the real size.
#
# Rebuild everything:  sh examples/LastStand/_src3d/build.sh
# Only render:         blender -b --factory-startup -P laststand3d.py -- <outdir> [id ...]
# Uses kit.py / parts.py from wololoader/scriptorium/icon_library/_src3d/.
#
# What each icon has to say (from examples/LastStand/scripts/main.lua, SHOP_ITEMS / MARKET_TRADES):
#   hire_mercenaries  "Hire Mercenaries": 5 swordsmen  -> two helmeted swordsmen + gold coins
#   archer_company    "Archer Company": 6 archers      -> two hooded archers with drawn bows
#   watch_tower       "Build a Tower"                  -> stone watch tower with a flag
#   supply_drop       "Supply Wagon": food, wood, gold -> loaded cart (sacks, logs, gold)
#   mystery_box       "Merchant's Chest": random prize -> open glowing chest with a "?"
#   juggernaut        "Iron Armour": armour upgrades   -> knight bust in full plate + shield
#   speed_cola        "Guild Charter": economy techs   -> sealed charter scroll + hammer
#   pack_a_punch      "Royal Armoury": attack techs    -> anvil, red-hot sword, hammer, sparks
#   trade_*           Market: resource -> Points       -> resource pile (+ Points medal in compose)
#   scout_network / royal_cartographers (new, not yet referenced by main.lua): spyglass, map
#   glory (Points), next (timer), wave (round)        -> medal, hourglass, crossed swords
#   icon (mod icon)                                    -> heraldic shield with the Castle
import sys, os, math
HERE = os.path.dirname(os.path.abspath(__file__))
# the shared Blender kit (materials, primitives, camera) of the Scriptorium icon library
KIT = os.path.normpath(os.path.join(HERE, '..', '..', '..', 'scriptorium', 'icon_library', '_src3d'))
sys.path.insert(0, KIT)
import bpy
import kit
from kit import *
from parts import *

# ---------------------------------------------------------------------------- extra materials
WAX = lambda: mat('wax', (0.62, 0.03, 0.03), 0, 0.3)
BRASS = lambda: mat('brass', (0.85, 0.62, 0.28), 1.0, 0.3)
SACK = lambda: mat('sack', (0.80, 0.68, 0.46), 0, 0.9, noise=0.25)
BREAD = lambda: mat('bread', (0.78, 0.45, 0.15), 0, 0.6, noise=0.25)
CRUST = lambda: mat('crust', (0.55, 0.26, 0.07), 0, 0.6, noise=0.2)
WHEAT = lambda: mat('wheat', (0.95, 0.76, 0.30), 0, 0.7, noise=0.2)
RING = lambda: mat('ring', (0.86, 0.66, 0.40), 0, 0.8, noise=0.3)  # log ends
BARK = lambda: mat('bark', (0.36, 0.22, 0.11), 0, 0.85, noise=0.4)
GLASS = lambda: mat('glass', (0.80, 0.92, 1.0), 0.0, 0.05, alpha=0.28)
SAND = lambda: mat('sand', (0.95, 0.72, 0.32), 0, 0.8, noise=0.2)
HOT = lambda: mat('hot', (1.0, 0.35, 0.05), 0, 0.4, emit=(1.0, 0.38, 0.05), emit_strength=7)
SPARK = lambda: mat('spark', (1.0, 0.6, 0.1), 0, 0.4, emit=(1.0, 0.55, 0.1), emit_strength=6)
LIGHT = lambda: mat('chestlight', (1.0, 0.85, 0.4), 0, 0.5, emit=(1.0, 0.82, 0.35), emit_strength=10)
QGLOW = lambda: mat('qglow', (1.0, 0.72, 0.15), 0.6, 0.3, emit=(1.0, 0.6, 0.1), emit_strength=0.8)
BLOOD = lambda: mat('blood', (0.62, 0.05, 0.04), 0, 0.45, noise=0.12)
BLUE = lambda: mat('blue', (0.08, 0.20, 0.62), 0, 0.5, noise=0.12)
MAP = lambda: mat('mapp', (0.92, 0.82, 0.58), 0, 0.85, noise=0.25)
INK = lambda: mat('ink', (0.30, 0.18, 0.08), 0, 0.8)
LEAF = lambda: mat('leaf', (0.95, 0.70, 0.22), 1.0, 0.3)
STONEL = lambda: mat('stonel', (0.70, 0.68, 0.63), 0, 0.85, noise=0.3)


def text3d(s, loc, size, m, depth=0.08, rot=(90, 0, 0)):
    """extruded text (default Blender font), centred, turned into a mesh so frame_camera sees it"""
    bpy.ops.object.text_add(location=loc)
    o = bpy.context.active_object
    o.data.body = s
    o.data.size = size
    o.data.extrude = depth
    o.data.bevel_depth = depth * 0.3
    o.data.align_x = 'CENTER'
    o.data.align_y = 'CENTER'
    o.rotation_euler = [math.radians(a) for a in rot]
    o.data.materials.append(m)
    bpy.ops.object.convert(target='MESH')
    return bpy.context.active_object


def _along(base, ang, t):
    a = math.radians(ang)
    return (base[0] + math.sin(a) * t, base[1], base[2] + math.cos(a) * t)


def sword_at(base, ang=0, length=1.3, blade=None, w=0.11):
    """sword with the guard at base, blade pointing ang degrees from +z towards +x (XZ plane)"""
    r = (0, ang, 0)
    box(_along(base, ang, length / 2 + 0.03), (w, 0.025, length), blade or STEEL(), rot=r, bevel=0.012)
    cone(_along(base, ang, length + 0.1), w * 0.71, 0.16, blade or STEEL(), rot=r, verts=4)
    box(base, (0.42, 0.08, 0.07), GOLD(), rot=r, bevel=0.015)
    cyl(_along(base, ang, -0.15), 0.04, 0.26, LEATHER(), rot=r)
    sphere(_along(base, ang, -0.3), 0.065, GOLD())


def spear_at(base, ang=0, length=2.4):
    r = (0, ang, 0)
    cyl(_along(base, ang, length / 2), 0.035, length, WOOD(), rot=r)
    cone(_along(base, ang, length + 0.14), 0.09, 0.32, STEEL(), rot=r, verts=4)


def coin(loc, r=0.16, rot=(0, 0, 0)):
    cyl(loc, r, r * 0.25, GOLD(), rot=rot, verts=28)


def coin_pile(loc, s=1.0):
    x, y, z = loc
    for i in range(5):
        coin((x, y, z + i * 0.045 * s), 0.17 * s, rot=(0, 0, i * 20))
    for (dx, dy, k) in ((0.3, -0.05, 3), (-0.28, 0.1, 2), (0.05, -0.3, 1)):
        for i in range(k):
            coin((x + dx * s, y + dy * s, z + i * 0.045 * s), 0.16 * s)
    coin((x + 0.22 * s, y - 0.32 * s, z + 0.1 * s), 0.16 * s, rot=(70, 0, 20))


def star_medal(loc=(0, 0, 0), r=0.8, rot=(90, 0, 0), ribbon=True):
    """the Points token: gold medal with a raised star (same look as glory.png)"""
    x, y, z = loc
    cyl(loc, r, 0.14 * r, mat('medalface', (0.62, 0.36, 0.10), 1.0, 0.55), rot=rot, verts=48)
    torus(loc, r * 0.98, 0.1 * r, GOLD(), rot=rot)
    poly_extrude((x, y - 0.12 * r, z), star_pts(5, r * 0.74, r * 0.32), 0.14 * r,
                 mat('gstar', (1.0, 0.86, 0.45), 1.0, 0.35, emit=(1.0, 0.75, 0.3), emit_strength=0.35))
    if ribbon:
        for sgn in (-1, 1):
            poly_extrude((x + sgn * 0.32 * r, y + 0.12 * r, z - 0.95 * r),
                         [(-0.2 * r, 0.45 * r), (0.2 * r, 0.45 * r), (0.2 * r, -0.45 * r), (0, -0.28 * r), (-0.2 * r, -0.45 * r)],
                         0.05 * r, RED(), rot=(0, sgn * -18, 0))


# ---------------------------------------------------------------------------- icons
ICONS = []
def icon(cid, **cam):
    def deco(fn):
        ICONS.append({'id': cid, 'build': fn, 'cam': cam})
        return fn
    return deco


@icon('hire_mercenaries', az=-24, el=10, pad=1.04)
def _():
    # a second swordsman behind gives "a company", the coins in front say "hired"
    h2 = bust(body=GREY(), loc=(0.55, 0.7, 0.18), scale=0.8)
    helmet(h2, 'kettle', s=0.8)
    h = bust(body=GREY(), loc=(-0.1, 0, 0))
    box((-0.1, -0.38, -0.45), (0.46, 0.04, 0.75), RED(), bevel=0.01)
    helmet(h, 'nasal')
    beard(h)
    sword_at((0.5, -0.45, -0.35), ang=12, length=1.45)


@icon('archer_company', az=-24, el=10, pad=1.04)
def _():
    h2 = bust(body=LEATHER(), loc=(0.6, 0.75, 0.2), scale=0.8)
    helmet(h2, 'hood', s=0.8, m=GREEN())
    h = bust(body=LEATHER(), loc=(-0.15, 0, 0))
    helmet(h, 'hood', m=mat('hoodg', (0.10, 0.36, 0.12), 0, 0.85, noise=0.2))
    # a big bow in front of the chest, string pulled back, arrow nocked
    arc_tube((0.55, -0.45, 0.15), 0.95, -68, 68, 0.05, WOOD(), rot=(0, 0, 0))
    top = (0.55 + math.cos(math.radians(68)) * 0.95, -0.45, 0.15 + math.sin(math.radians(68)) * 0.95)
    bot = (top[0], -0.45, 0.15 - math.sin(math.radians(68)) * 0.95)
    line_tube([top, (0.05, -0.45, 0.15), bot], 0.012, WHITE())
    cyl((0.55, -0.47, 0.15), 0.025, 1.4, WOOD(), rot=(0, 90, 0))
    cone((1.28, -0.47, 0.15), 0.07, 0.2, STEEL(), rot=(0, 90, 0), verts=4)
    for dz in (-0.05, 0.05):
        box((-0.08, -0.47, 0.15 + dz), (0.18, 0.01, 0.06), WHITE())
    # quiver over the shoulder
    cyl((-0.6, 0.25, 0.05), 0.12, 0.8, LEATHER(), rot=(0, -25, 0))
    for i in range(3):
        cyl((-0.78 + i * 0.05, 0.25, 0.5 + i * 0.02), 0.02, 0.3, WHITE(), rot=(0, -25, 0))


@icon('watch_tower', az=-30, el=14, pad=1.02)
def _():
    ground(1.0, z=-0.05)
    cyl((0, 0, 0.9), 0.42, 1.8, STONE(), verts=8, r2=0.36, smooth=False)
    # timber platform, crenellations, red roof, flag
    cyl((0, 0, 1.85), 0.55, 0.12, WOOD(), verts=8, smooth=False)
    for i in range(8):
        a = i * math.pi / 4 + math.pi / 8
        box((math.cos(a) * 0.5, math.sin(a) * 0.5, 2.02), (0.16, 0.16, 0.22), STONE())
    cone((0, 0, 2.5), 0.62, 0.8, ROOF(), verts=8, smooth=False)
    cyl((0, 0, 3.1), 0.025, 0.6, DWOOD())
    poly_extrude((0.22, 0, 3.22), [(-0.2, 0.12), (0.25, 0.08), (0.2, -0.12), (-0.2, -0.12)], 0.02, BLUE())
    box((0, -0.4, 0.3), (0.2, 0.06, 0.4), DWOOD())          # door
    box((0, -0.38, 1.25), (0.1, 0.06, 0.22), BLACK())       # arrow slit
    box((-0.25, -0.3, 1.25), (0.08, 0.06, 0.2), BLACK(), rot=(0, 0, -40))


@icon('supply_drop', az=-38, el=28, pad=1.03)
def _():
    box((0, 0, 0.45), (1.5, 0.85, 0.12), WOOD(), bevel=0.02)
    for sx in (-1, 1):
        box((0, sx * 0.43, 0.62), (1.5, 0.05, 0.3), DWOOD(), bevel=0.01)
    box((-0.74, 0, 0.62), (0.05, 0.85, 0.3), DWOOD(), bevel=0.01)
    box((0.74, 0, 0.62), (0.05, 0.85, 0.3), DWOOD(), bevel=0.01)
    wheel((-0.35, -0.5, 0.35), 0.38, rot=(90, 0, 0))
    wheel((0.45, -0.5, 0.35), 0.38, rot=(90, 0, 0))
    cyl((-1.1, 0, 0.5), 0.04, 0.9, WOOD(), rot=(0, 80, 0))  # shaft
    # cargo: grain sacks, logs, a gold box
    for (sx, sy) in ((-0.42, 0.1), (-0.15, -0.15)):
        sphere((sx, sy, 0.85), 0.28, SACK(), scale=(1, 0.9, 1.15))
        torus((sx, sy, 1.12), 0.07, 0.03, BROWNCLOTH())
    for i, (ly, lz) in enumerate(((0.18, 0.72), (-0.08, 0.72), (0.05, 0.92))):
        cyl((0.35, ly, lz), 0.13, 0.75, BARK(), rot=(0, 90, 0))
        cyl((0.725, ly, lz), 0.11, 0.01, RING(), rot=(0, 90, 0))
    box((0.0, 0.2, 1.02), (0.36, 0.3, 0.22), DWOOD(), bevel=0.02)
    for i in range(3):
        coin((-0.05 + i * 0.08, 0.17, 1.16 + i * 0.02), 0.09, rot=(10, 0, i * 30))


@icon('mystery_box', az=-28, el=18, pad=1.02)
def _():
    # chest body with iron bands; lid open backwards; light pouring out; a big glowing "?"
    box((0, 0, 0.32), (1.2, 0.75, 0.62), WOOD(), bevel=0.03)
    for bx in (-0.42, 0.42):
        box((bx, 0, 0.32), (0.08, 0.77, 0.64), DSTEEL())
    box((0, -0.39, 0.45), (0.18, 0.04, 0.24), GOLD(), bevel=0.01)
    box((0, 0.44, 0.92), (1.2, 0.12, 0.62), WOOD(), rot=(-12, 0, 0), bevel=0.03)   # lid, thrown open
    for bx in (-0.42, 0.42):
        box((bx, 0.42, 0.92), (0.08, 0.14, 0.64), DSTEEL(), rot=(-12, 0, 0))
    box((0, 0, 0.64), (1.1, 0.66, 0.02), LIGHT())
    for i, (cx, cy) in enumerate(((-0.25, -0.05), (0.1, 0.12), (0.3, -0.1), (-0.05, -0.2))):
        coin((cx, cy, 0.68 + 0.04 * (i % 2)), 0.12, rot=(15 * i, 10, 0))
    sphere((-0.25, 0.1, 0.72), 0.08, GEMRED())
    qz = 1.75
    arc_tube((0, -0.15, qz), 0.34, 200, -70, 0.12, QGLOW())
    ex, ez = math.cos(math.radians(-70)) * 0.34, qz + math.sin(math.radians(-70)) * 0.34
    line_tube([(ex, -0.15, ez), (0.0, -0.15, ez - 0.12), (0.0, -0.15, ez - 0.32)], 0.12, QGLOW())
    sphere((0.0, -0.15, ez - 0.62), 0.14, QGLOW())


@icon('juggernaut', az=-22, el=8, pad=1.02)
def _():
    h = bust(body=STEEL(), wide=1.12)
    for sgn in (-1, 1):  # big pauldrons
        sphere((sgn * 0.6, 0, -0.08), 0.3, STEEL(), scale=(1.1, 1.0, 0.75))
    box((0, -0.43, -0.45), (0.06, 0.06, 0.7), DSTEEL())          # breastplate ridge
    torus((0, 0, 0.08), 0.2, 0.06, DSTEEL())                      # gorget
    helmet(h, 'great')
    kite_shield(loc=(-0.55, -0.55, -0.55), face=RED(), s=0.95)


@icon('speed_cola', az=-15, el=12, pad=1.03)
def _():
    # the Guild Charter: an open parchment between two rollers, ink lines, a red wax seal
    box((0, 0, 0), (1.3, 0.04, 1.4), PARCH())
    for sz in (-0.72, 0.72):
        cyl((0, 0, sz), 0.09, 1.5, WOOD(), rot=(0, 90, 0))
        for sx in (-0.78, 0.78):
            sphere((sx, 0, sz), 0.1, GOLD())
    for i in range(5):
        w = 0.95 if i else 0.6
        box((0, -0.03, 0.45 - i * 0.18), (w, 0.01, 0.05), INK())
    cyl((0.28, -0.06, -0.42), 0.26, 0.08, WAX(), rot=(90, 0, 0), verts=24)
    torus((0.28, -0.1, -0.42), 0.17, 0.025, WAX(), rot=(90, 0, 0))
    for sgn in (-1, 1):
        poly_extrude((0.28 + sgn * 0.12, -0.02, -0.78), [(-0.07, 0.3), (0.07, 0.3), (0.07, -0.3), (0, -0.2), (-0.07, -0.3)],
                     0.02, RED(), rot=(0, sgn * -15, 0))
    hammer(loc=(-0.45, -0.35, -0.95), rot=(0, 35, 0))


@icon('pack_a_punch', az=-30, el=16, pad=1.03)
def _():
    # anvil profile (x, z) extruded along y
    pts = [(-0.95, 0.62), (0.55, 0.62), (0.6, 0.5), (0.35, 0.38), (0.25, 0.15), (0.45, -0.05), (0.45, -0.2),
           (-0.45, -0.2), (-0.45, -0.05), (-0.25, 0.15), (-0.32, 0.38), (-0.6, 0.45)]
    poly_extrude((0, 0, 0), pts, 0.55, DSTEEL())
    box((0, 0, -0.4), (1.0, 0.7, 0.4), DWOOD(), bevel=0.03)       # block
    # red-hot blade lying on the anvil
    box((-0.1, -0.05, 0.68), (1.25, 0.14, 0.05), HOT(), rot=(0, 0, -12))
    box((0.6, -0.2, 0.68), (0.08, 0.4, 0.06), GOLD(), rot=(0, 0, -12))
    cyl((0.78, -0.25, 0.68), 0.04, 0.3, LEATHER(), rot=(0, 90, -12))
    hammer(loc=(0.55, -0.05, 0.6), rot=(0, -40, 0))
    import random
    rnd = random.Random(3)
    for i in range(14):
        a = rnd.uniform(0, math.pi * 2); r = rnd.uniform(0.15, 0.7)
        sphere((-0.1 + math.cos(a) * r, -0.3, 0.85 + abs(math.sin(a)) * r * 0.9), rnd.uniform(0.025, 0.05), SPARK(), segs=8)


@icon('scout_network', az=-30, el=30, pad=1.03)
def _():
    box((0, 0, 0), (1.6, 1.2, 0.03), MAP())
    line_tube([(-0.6, -0.4, 0.03), (-0.2, -0.1, 0.03), (0.1, -0.3, 0.03), (0.55, 0.3, 0.03)], 0.02, INK())
    for (mx, my) in ((-0.6, -0.4), (0.55, 0.3)):
        cone((mx, my, 0.12), 0.06, 0.2, RED(), rot=(180, 0, 0), verts=8)
    # spyglass lying diagonally across the map, big
    def at(t):
        return (-0.75 + t * 1.5, -0.55 + t * 0.6, 0.25 + t * 0.45)
    d = math.degrees(math.atan2(0.45, math.hypot(1.5, 0.6)))
    rz = math.degrees(math.atan2(0.6, 1.5))
    rot = (0, 90 - d, rz)
    cyl(at(0.12), 0.11, 0.5, BRASS(), rot=rot)
    cyl(at(0.45), 0.15, 0.6, BRASS(), rot=rot)
    cyl(at(0.82), 0.2, 0.6, LEATHER(), rot=rot)
    for t in (0.28, 0.62, 1.0):
        torus(at(t), {0.28: 0.13, 0.62: 0.17, 1.0: 0.21}[t], 0.03, GOLD(), rot=rot)
    cyl(at(1.01), 0.17, 0.02, mat('lens', (0.6, 0.85, 1.0), 0.2, 0.05, emit=(0.5, 0.8, 1.0), emit_strength=1.5), rot=rot)


@icon('royal_cartographers', az=-25, el=50, pad=1.03)
def _():
    box((0, 0, 0), (1.6, 1.2, 0.03), MAP())
    for sx in (-0.82, 0.82):
        cyl((sx, 0, 0.06), 0.08, 1.25, WOOD(), rot=(90, 0, 0))
    line_tube([(-0.6, 0.4, 0.03), (-0.3, 0.1, 0.03), (-0.5, -0.3, 0.03)], 0.025, BLUE())
    for (mx, my) in ((0.2, 0.35), (0.45, 0.2), (0.3, 0.05)):
        cone((mx, my, 0.1), 0.1, 0.18, GREEN(), verts=8)
    # compass rose / dividers
    cyl((0.25, -0.3, 0.06), 0.3, 0.04, BRASS(), verts=32)
    poly_extrude((0.25, -0.3, 0.1), star_pts(4, 0.28, 0.07), 0.04, RED(), rot=(90, 0, 0))
    helmet((-0.35, -0.25, -0.1), 'crown', s=0.9)


# --- Market trades: the resource pile (the Points medal is added in compose)
@icon('pile_food', az=-30, el=22, pad=1.02)
def _():
    for (x, y, z, rz) in ((-0.25, 0.15, 0.2, 20), (0.35, 0.2, 0.2, -10), (0.05, -0.25, 0.45, 5)):
        sphere((x, y, z), 0.42, BREAD(), scale=(1.25, 0.8, 0.55), rot=(0, 0, rz))
        for k in (-1, 0, 1):
            box((x + k * 0.2, y - 0.02, z + 0.2), (0.05, 0.5, 0.06), CRUST(), rot=(0, 0, rz + 70))
    torus((-0.1, 0.55, 0.55), 0.13, 0.04, BROWNCLOTH())
    for i in range(7):  # wheat sheaf behind
        a = (i - 3) * 4
        cyl((-0.1 + (i - 3) * 0.05, 0.55, 0.65), 0.02, 1.2, WHEAT(), rot=(0, a, 0))
        sphere((-0.1 + (i - 3) * 0.05 + math.sin(math.radians(a)) * 0.62, 0.55, 1.28), 0.07, WHEAT(), scale=(0.7, 0.7, 1.8), rot=(0, a, 0))


@icon('pile_wood', az=-38, el=22, pad=1.02)
def _():
    rows = [(-0.45, 0.2), (0.0, 0.2), (0.45, 0.2), (-0.22, 0.6), (0.22, 0.6), (0.0, 1.0)]
    for (x, z) in rows:
        cyl((x, 0, z), 0.22, 1.5, BARK(), rot=(90, 0, 0))
        cyl((x, -0.755, z), 0.19, 0.02, RING(), rot=(90, 0, 0))
        torus((x, -0.765, z), 0.1, 0.012, mat('ringd', (0.55, 0.38, 0.2), 0, 0.8), rot=(90, 0, 0))


@icon('pile_stone', az=-35, el=24, pad=1.02)
def _():
    for (x, y, z) in ((-0.42, 0, 0.2), (0.42, 0, 0.2), (0, -0.05, 0.62), (0.0, 0.55, 0.2)):
        box((x, y, z), (0.78, 0.55, 0.4), STONEL(), bevel=0.06)
    ico((0.75, -0.55, 0.12), 0.18, DSTONE(), sub=1)
    ico((-0.8, -0.5, 0.1), 0.14, STONEL(), sub=1)


@icon('pile_gold', az=-30, el=26, pad=1.02)
def _():
    nug = mat('nugget', (1.0, 0.70, 0.18), 1.0, 0.25)
    import random
    rnd = random.Random(7)
    for i in range(11):
        a = rnd.uniform(0, math.pi * 2); r = rnd.uniform(0, 0.55)
        q = rnd.uniform(0.22, 0.32)
        ico((math.cos(a) * r, math.sin(a) * r, 0.18 + (0.55 - r) * 0.6), q, nug,
            rot=(rnd.uniform(0, 90), rnd.uniform(0, 90), 0), scale=(1.0, rnd.uniform(0.7, 1.0), rnd.uniform(0.6, 0.9)), sub=2)
    for i, (cx, cy) in enumerate(((0.55, -0.35), (-0.5, -0.4), (0.1, -0.6))):
        coin((cx, cy, 0.08), 0.2, rot=(12, -8, i * 30))


@icon('points_token', az=-12, el=12, pad=1.02)
def _():
    star_medal(r=0.8, ribbon=False)


# --- resource bar (transparent, 32 px)
@icon('glory', az=-10, el=10, pad=1.0)
def _():
    star_medal(r=0.8, ribbon=True)
    for sgn in (-1, 1):  # laurel branches around the medal
        for i in range(6):
            a = math.radians(-75 + i * 27)
            x, z = sgn * math.cos(a) * 0.98, math.sin(a) * 0.98
            sphere((x, 0.06, z), 0.17, LEAF(), scale=(0.5, 0.3, 1.0), rot=(0, -sgn * math.degrees(a), 0))


@icon('next', az=-20, el=6, pad=1.0)
def _():
    for z in (-0.95, 0.95):
        cyl((0, 0, z), 0.62, 0.16, DWOOD(), verts=32)
        cyl((0, 0, z + (0.1 if z > 0 else -0.1)), 0.66, 0.06, GOLD(), verts=32)
    for i in range(3):
        a = i * 2 * math.pi / 3 + 0.5
        cyl((math.cos(a) * 0.52, math.sin(a) * 0.52, 0), 0.05, 1.8, WOOD())
    cone((0, 0, 0.45), 0.46, 0.85, GLASS(), rot=(180, 0, 0), r2=0.05, verts=32)
    cone((0, 0, -0.45), 0.46, 0.85, GLASS(), r2=0.05, verts=32)
    cone((0, 0, 0.3), 0.3, 0.45, SAND(), rot=(180, 0, 0), r2=0.04, verts=32)  # sand still on top
    cone((0, 0, -0.7), 0.42, 0.33, SAND(), r2=0.08, verts=32)                  # pile below
    cyl((0, 0, -0.2), 0.02, 0.6, SAND())                                       # falling stream


@icon('wave', az=0, el=8, pad=1.0)
def _():
    round_shield(loc=(0, 0.25, 0.05), r=0.55, face=BLOOD(), rot=(90, 0, 0))
    for sgn in (-1, 1):
        sword_at((sgn * 0.6, -0.2 - (sgn + 1) * 0.05, -0.6), ang=-sgn * 42, length=1.6, w=0.2)


# --- mod icon (256 px, transparent)
@icon('icon', az=-12, el=8, pad=1.0)
def _():
    shp = [(-0.95, 1.0), (0.95, 1.0), (0.95, 0.05), (0.6, -0.6), (0, -1.05), (-0.6, -0.6), (-0.95, 0.05)]
    big = [(x * 1.1, z * 1.1 + 0.0) for x, z in shp]
    poly_extrude((0, 0.08, 0), big, 0.14, GOLD())
    poly_extrude((0, 0, 0), shp, 0.16, BLOOD())
    # spears of the Horde behind the shield
    for sgn in (-1, 1):
        spear_at((sgn * 0.55, 0.3, -1.2), ang=-sgn * 22, length=2.6)
    # the Castle in relief: keep, two towers, crenellations, gate, banner
    S = STONEL()
    box((0, -0.18, -0.05), (0.95, 0.3, 0.6), S, bevel=0.02)
    for sx in (-0.42, 0.42):
        box((sx, -0.2, 0.05), (0.28, 0.34, 0.85), S, bevel=0.02)
        for k in (-1, 1):
            box((sx + k * 0.09, -0.2, 0.53), (0.09, 0.34, 0.12), S)
        box((sx, -0.38, 0.12), (0.05, 0.02, 0.14), BLACK())
    box((0, -0.18, 0.4), (0.4, 0.3, 0.4), S, bevel=0.02)
    for k in (-1, 0, 1):
        box((k * 0.14, -0.18, 0.64), (0.08, 0.3, 0.1), S)
        box((k * 0.3, -0.18, 0.28), (0.08, 0.3, 0.1), S)
    cyl((0, -0.34, -0.2), 0.12, 0.04, DWOOD(), rot=(90, 0, 0))
    box((0, -0.34, -0.27), (0.24, 0.04, 0.16), DWOOD())
    cyl((0, -0.18, 0.95), 0.02, 0.6, DWOOD())
    poly_extrude((0.2, -0.18, 1.1), [(-0.2, 0.1), (0.22, 0.06), (0.16, -0.1), (-0.2, -0.1)], 0.02, GOLD())


# ---------------------------------------------------------------------------- driver
if __name__ == '__main__':
    argv = sys.argv[sys.argv.index('--') + 1:] if '--' in sys.argv else []
    outdir = argv[0] if argv else '/tmp/laststand3d'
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
