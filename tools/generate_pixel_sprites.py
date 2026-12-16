"""
Pixel-War 2.5D Isometric (3/4 View) Tactical Miniature & Architecture Sprite Generator.
Generates crisp 32x32 transparent 2.5D tactical miniatures for all 17 unit types
(volume shading, ground shadow, 3/4 turret/tracks/squad/rotors, 1px dark outline),
plus airbase wing badge and megacity/capital architectural sprites.
"""
import math
import pathlib
from PIL import Image, ImageDraw

ROOT = pathlib.Path(__file__).resolve().parents[1]
OUT = ROOT / "assets" / "sprites"
OUT.mkdir(parents=True, exist_ok=True)

# 2.5D Palette (Top = sunlit, Left = mid-lit, Right = shaded)
OUTLINE = (12, 16, 24, 245)
SHADOW = (8, 12, 20, 120)
AIR_SHADOW = (8, 12, 20, 88)

OLIVE_TOP = (122, 148, 96, 255)
OLIVE_L = (88, 112, 68, 255)
OLIVE_R = (58, 76, 46, 255)
OLIVE_HI = (154, 178, 122, 255)

ARMOR_TOP = (108, 134, 86, 255)
ARMOR_L = (76, 98, 60, 255)
ARMOR_R = (48, 64, 38, 255)

TRACK_DARK = (32, 36, 42, 255)
TRACK_MID = (56, 62, 72, 255)
GUN_METAL = (162, 174, 190, 255)
GUN_DARK = (74, 82, 94, 255)

JET_TOP = (176, 192, 212, 255)
JET_L = (126, 144, 168, 255)
JET_R = (78, 94, 116, 255)
GLASS = (118, 224, 255, 255)
GLASS_HI = (210, 246, 255, 255)
AFTERBURN = (255, 168, 56, 255)

NAVY_TOP = (152, 168, 188, 255)
NAVY_L = (104, 122, 144, 255)
NAVY_R = (64, 78, 98, 255)
DECK_DARK = (54, 62, 74, 255)
WAKE = (170, 224, 250, 180)
RED_ACC = (224, 68, 58, 255)
GOLD_ACC = (244, 204, 74, 255)
SKIN = (224, 182, 146, 255)
VEST_DARK = (44, 56, 42, 255)


def new_img(w=32, h=32):
    return Image.new("RGBA", (w, h), (0, 0, 0, 0))


def add_outline(im: Image.Image, ignore_alpha_below: int = 160) -> Image.Image:
    """Adds crisp 1px dark silhouette outline strictly around solid model pixels (not shadows)."""
    w, h = im.size
    px = im.load()
    out = im.copy()
    opx = out.load()
    for y in range(h):
        for x in range(w):
            if px[x, y][3] >= ignore_alpha_below:
                continue
            touch = False
            for dx, dy in ((-1, 0), (1, 0), (0, -1), (0, 1)):
                nx, ny = x + dx, y + dy
                if 0 <= nx < w and 0 <= ny < h and px[nx, ny][3] >= ignore_alpha_below:
                    touch = True
                    break
            if touch:
                opx[x, y] = OUTLINE
    return out


def iso_pt(cx: float, cy: float, u: float, v: float, z: float = 0.0):
    """Project local 3D (u=forward-right, v=forward-left, z=up) to 2.5D screen coordinates."""
    sx = cx + (u - v) * 0.86
    sy = cy + (u + v) * 0.44 - z
    return (round(sx), round(sy))


def draw_iso_box(d: ImageDraw.ImageDraw, cx: float, cy: float,
                 u0: float, u1: float, v0: float, v1: float, z0: float, z1: float,
                 c_top, c_left, c_right):
    """Draw a 3/4 isometric rectangular prism (front-right = u1 face, front-left = v1 face, top = z1)."""
    # Front-left face (v = v1)
    fl = [
        iso_pt(cx, cy, u0, v1, z1),
        iso_pt(cx, cy, u1, v1, z1),
        iso_pt(cx, cy, u1, v1, z0),
        iso_pt(cx, cy, u0, v1, z0),
    ]
    d.polygon(fl, fill=c_left)
    # Front-right face (u = u1)
    fr = [
        iso_pt(cx, cy, u1, v0, z1),
        iso_pt(cx, cy, u1, v1, z1),
        iso_pt(cx, cy, u1, v1, z0),
        iso_pt(cx, cy, u1, v0, z0),
    ]
    d.polygon(fr, fill=c_right)
    # Top face (z = z1)
    tp = [
        iso_pt(cx, cy, u0, v0, z1),
        iso_pt(cx, cy, u1, v0, z1),
        iso_pt(cx, cy, u1, v1, z1),
        iso_pt(cx, cy, u0, v1, z1),
    ]
    d.polygon(tp, fill=c_top)


def compose_with_shadow(shadow_im: Image.Image, body_im: Image.Image) -> Image.Image:
    outlined = add_outline(body_im)
    res = shadow_im.copy()
    res.alpha_composite(outlined)
    return res


# ==================== 1. INFANTRY (2.5D 3-Soldier Wedge Formation) ====================
def gen_infantry():
    sh = new_img(32, 32)
    sd = ImageDraw.Draw(sh)
    im = new_img(32, 32)
    d = ImageDraw.Draw(im)

    def soldier(x, y, scale=1.0):
        # Ground shadow
        sd.ellipse([x - 3, y + 3, x + 4, y + 6], fill=SHADOW)
        # Boots & legs
        d.rectangle([x - 2, y + 1, x - 1, y + 4], fill=TRACK_DARK)
        d.rectangle([x + 1, y + 1, x + 2, y + 4], fill=TRACK_DARK)
        # Torso & tactical vest (3/4 shading)
        d.rectangle([x - 2, y - 4, x + 2, y + 1], fill=OLIVE_L)
        d.rectangle([x, y - 4, x + 2, y + 1], fill=OLIVE_R)
        d.rectangle([x - 1, y - 3, x + 1, y - 1], fill=VEST_DARK)
        # Face + 3/4 Helmet
        d.rectangle([x - 1, y - 6, x + 1, y - 4], fill=SKIN)
        d.rectangle([x - 2, y - 8, x + 2, y - 6], fill=OLIVE_TOP)
        d.line([x - 2, y - 8, x + 1, y - 8], fill=OLIVE_HI)
        # Angled assault rifle pointing forward-right (3/4 perspective)
        d.line([x, y - 2, x + 5, y - 3], fill=TRACK_DARK, width=2)
        d.line([x + 1, y - 2, x + 5, y - 3], fill=GUN_METAL, width=1)

    # 3-man wedge (back-left, back-right, point-man front)
    soldier(9, 14)
    soldier(18, 12)
    soldier(14, 21)
    return compose_with_shadow(sh, im)


# ==================== 2. MOTORIZED (2.5D Armored Tigr / MRAP) ====================
def gen_motorized():
    sh = new_img(32, 32)
    sd = ImageDraw.Draw(sh)
    sd.ellipse([5, 19, 27, 28], fill=SHADOW)

    im = new_img(32, 32)
    d = ImageDraw.Draw(im)
    cx, cy = 15.5, 20.0
    # Wheels underneath
    for u, v in ((-6, 4.2), (5, 4.2), (5, -4.2)):
        wx, wy = iso_pt(cx, cy, u, v, 0.5)
        d.ellipse([wx - 2, wy - 2, wx + 2, wy + 2], fill=TRACK_DARK)
        d.point((wx, wy), fill=TRACK_MID)
    # Lower chassis
    draw_iso_box(d, cx, cy, -8.5, 8.5, -4.2, 4.2, 1.5, 5.2, OLIVE_TOP, OLIVE_L, OLIVE_R)
    # Armored cabin (rear/mid)
    draw_iso_box(d, cx, cy, -7.5, 3.2, -3.8, 3.8, 5.0, 9.2, OLIVE_HI, OLIVE_L, OLIVE_R)
    # Sloped windshield (front-right of cabin)
    ws = [iso_pt(cx, cy, 3.3, -3.0, 8.6), iso_pt(cx, cy, 3.3, 3.0, 8.6),
          iso_pt(cx, cy, 4.4, 3.0, 5.4), iso_pt(cx, cy, 4.4, -3.0, 5.4)]
    d.polygon(ws, fill=GLASS)
    # Roof MG turret
    draw_iso_box(d, cx, cy, -2.5, 1.0, -1.6, 1.6, 9.2, 11.2, TRACK_MID, TRACK_DARK, TRACK_DARK)
    p0 = iso_pt(cx, cy, 0.8, 0.0, 10.6)
    p1 = iso_pt(cx, cy, 6.2, -0.5, 11.4)
    d.line([p0, p1], fill=GUN_METAL, width=1)
    return compose_with_shadow(sh, im)


# ==================== 3. IFV / APC (2.5D BMP-3 / Bradley) ====================
def gen_ifv():
    sh = new_img(32, 32)
    sd = ImageDraw.Draw(sh)
    sd.ellipse([4, 19, 28, 28], fill=SHADOW)

    im = new_img(32, 32)
    d = ImageDraw.Draw(im)
    cx, cy = 15.5, 20.5
    # Tracks
    draw_iso_box(d, cx, cy, -9.0, 9.0, -4.8, 4.8, 0.5, 3.2, TRACK_MID, TRACK_DARK, TRACK_DARK)
    # Low sloped hull
    draw_iso_box(d, cx, cy, -8.8, 9.2, -4.4, 4.4, 2.8, 6.4, ARMOR_TOP, ARMOR_L, ARMOR_R)
    # Track rollers highlights on front-left
    for u in (-6, -2, 2, 6):
        rx, ry = iso_pt(cx, cy, u, 4.8, 1.6)
        d.point((rx, ry), fill=GUN_METAL)
    # Compact autocannon turret
    draw_iso_box(d, cx, cy, -2.5, 3.5, -2.8, 2.8, 6.4, 9.4, OLIVE_HI, ARMOR_L, ARMOR_R)
    # 30mm autocannon + ATGM pod
    p0 = iso_pt(cx, cy, 3.2, 0.0, 8.2)
    p1 = iso_pt(cx, cy, 10.8, 0.0, 9.0)
    d.line([p0, p1], fill=GUN_DARK, width=2)
    d.line([p0, p1], fill=GUN_METAL, width=1)
    # Side ATGM tube
    a0 = iso_pt(cx, cy, -1.5, -3.2, 8.8)
    a1 = iso_pt(cx, cy, 2.5, -3.2, 9.4)
    d.line([a0, a1], fill=GOLD_ACC, width=2)
    return compose_with_shadow(sh, im)


# ==================== 4. ARTILLERY SPG (2.5D Koalitsiya / Paladin) ====================
def gen_artillery():
    sh = new_img(32, 32)
    sd = ImageDraw.Draw(sh)
    sd.ellipse([4, 20, 28, 29], fill=SHADOW)

    im = new_img(32, 32)
    d = ImageDraw.Draw(im)
    cx, cy = 14.5, 21.5
    # Heavy tracked chassis
    draw_iso_box(d, cx, cy, -8.5, 8.5, -4.6, 4.6, 0.5, 3.2, TRACK_MID, TRACK_DARK, TRACK_DARK)
    draw_iso_box(d, cx, cy, -8.2, 8.8, -4.2, 4.2, 2.8, 6.0, ARMOR_TOP, ARMOR_L, ARMOR_R)
    # Large rear SPG turret
    draw_iso_box(d, cx, cy, -7.8, 1.2, -3.6, 3.6, 5.8, 10.6, OLIVE_HI, ARMOR_L, ARMOR_R)
    # Long elevated 155mm howitzer barrel!
    b0 = iso_pt(cx, cy, 1.0, 0.0, 9.0)
    b1 = iso_pt(cx, cy, 13.5, 0.0, 15.8)
    d.line([b0, b1], fill=GUN_DARK, width=3)
    d.line([b0, b1], fill=GUN_METAL, width=1)
    d.ellipse([b1[0] - 1, b1[1] - 1, b1[0] + 1, b1[1] + 1], fill=GUN_METAL)
    return compose_with_shadow(sh, im)


# ==================== 5. MLRS (2.5D Tornado-S / HIMARS) ====================
def gen_mlrs():
    sh = new_img(32, 32)
    sd = ImageDraw.Draw(sh)
    sd.ellipse([4, 20, 28, 29], fill=SHADOW)

    im = new_img(32, 32)
    d = ImageDraw.Draw(im)
    cx, cy = 15.0, 21.0
    # 8x8 wheels
    for u in (-6.5, -2.5, 2.5, 6.5):
        wx, wy = iso_pt(cx, cy, u, 4.2, 0.8)
        d.ellipse([wx - 2, wy - 2, wx + 2, wy + 2], fill=TRACK_DARK)
    # Truck bed + forward cab
    draw_iso_box(d, cx, cy, -8.5, 8.5, -4.0, 4.0, 1.8, 4.6, ARMOR_TOP, ARMOR_L, ARMOR_R)
    draw_iso_box(d, cx, cy, 3.0, 8.2, -3.8, 3.8, 4.4, 8.2, OLIVE_HI, OLIVE_L, OLIVE_R)
    ws = [iso_pt(cx, cy, 8.3, -2.8, 7.6), iso_pt(cx, cy, 8.3, 2.8, 7.6),
          iso_pt(cx, cy, 8.4, 2.8, 5.4), iso_pt(cx, cy, 8.4, -2.8, 5.4)]
    d.polygon(ws, fill=GLASS)
    # Angled rocket launcher pod tilted up at 35 deg!
    pod_l = [
        iso_pt(cx, cy, -8.2, 3.2, 5.2),
        iso_pt(cx, cy, 1.5, 3.2, 12.2),
        iso_pt(cx, cy, 1.5, 3.2, 15.8),
        iso_pt(cx, cy, -8.2, 3.2, 8.8),
    ]
    pod_top = [
        iso_pt(cx, cy, -8.2, -3.2, 8.8),
        iso_pt(cx, cy, 1.5, -3.2, 15.8),
        iso_pt(cx, cy, 1.5, 3.2, 15.8),
        iso_pt(cx, cy, -8.2, 3.2, 8.8),
    ]
    pod_front = [
        iso_pt(cx, cy, 1.5, -3.2, 15.8),
        iso_pt(cx, cy, 1.5, 3.2, 15.8),
        iso_pt(cx, cy, 1.5, 3.2, 12.2),
        iso_pt(cx, cy, 1.5, -3.2, 12.2),
    ]
    d.polygon(pod_l, fill=ARMOR_L)
    d.polygon(pod_top, fill=OLIVE_HI)
    d.polygon(pod_front, fill=TRACK_DARK)
    # Red warhead tips inside tubes
    for v in (-1.8, 0.0, 1.8):
        tx, ty = iso_pt(cx, cy, 1.6, v, 14.0)
        d.point((tx, ty), fill=RED_ACC)
    return compose_with_shadow(sh, im)


# ==================== 6-8. TANKS (Light, Medium, MBT in 2.5D Isometric) ====================
def gen_tank(tier: str):
    sh = new_img(32, 32)
    sd = ImageDraw.Draw(sh)
    sd.ellipse([4, 19, 28, 28], fill=SHADOW)

    im = new_img(32, 32)
    d = ImageDraw.Draw(im)
    cx, cy = 15.0, 20.5

    if tier == "light":
        hl, hw, th, bl = 7.6, 3.8, 8.6, 12.0
        c_top, c_l, c_r = (134, 156, 102, 255), (94, 114, 70, 255), (62, 78, 46, 255)
    elif tier == "medium":
        hl, hw, th, bl = 8.6, 4.4, 9.4, 13.5
        c_top, c_l, c_r = OLIVE_TOP, OLIVE_L, OLIVE_R
    else:  # mbt
        hl, hw, th, bl = 9.5, 4.9, 10.0, 15.2
        c_top, c_l, c_r = (114, 140, 92, 255), (78, 100, 62, 255), (46, 62, 36, 255)

    # Armored tracks
    draw_iso_box(d, cx, cy, -hl, hl, -hw - 0.5, hw + 0.5, 0.4, 3.2, TRACK_MID, TRACK_DARK, TRACK_DARK)
    # Sloped main hull + ERA side skirts
    draw_iso_box(d, cx, cy, -hl + 0.4, hl + 0.4, -hw, hw, 2.8, 6.2, c_top, c_l, c_r)
    for u in (-6, -2, 2, 6):
        rx, ry = iso_pt(cx, cy, u, hw + 0.5, 1.5)
        d.point((rx, ry), fill=GUN_METAL)
    # Isometric Turret (larger/angular for MBT)
    tu0, tu1 = (-4.2, 3.8) if tier == "mbt" else (-3.5, 3.2)
    tv = 3.2 if tier == "mbt" else 2.6
    draw_iso_box(d, cx, cy, tu0, tu1, -tv, tv, 6.2, th, OLIVE_HI if tier == "mbt" else c_top, c_l, c_r)
    # Commander cupola + reactive armor glint
    draw_iso_box(d, cx, cy, -2.5, -0.5, -1.2, 1.2, th, th + 1.5, c_top, c_l, c_r)
    if tier == "mbt":
        # Distinctive ERA stripe & radio antenna
        ant0 = iso_pt(cx, cy, -3.5, -2.2, th)
        ant1 = iso_pt(cx, cy, -4.5, -2.2, th + 6.5)
        d.line([ant0, ant1], fill=GUN_METAL, width=1)
    # Long 125mm smoothbore cannon pointing forward-right in 3/4 view!
    g0 = iso_pt(cx, cy, tu1 - 0.2, 0.0, th - 1.4)
    g1 = iso_pt(cx, cy, bl, 0.0, th - 0.6)
    d.line([g0, g1], fill=GUN_DARK, width=3 if tier == "mbt" else 2)
    d.line([g0, g1], fill=GUN_METAL, width=1)
    return compose_with_shadow(sh, im)


# ==================== 9-10. HELICOPTERS (2.5D Hovering + Ground Shadow) ====================
def gen_attack_heli():
    sh = new_img(32, 32)
    sd = ImageDraw.Draw(sh)
    sd.ellipse([7, 23, 25, 29], fill=AIR_SHADOW)

    im = new_img(32, 32)
    d = ImageDraw.Draw(im)
    cx, cy = 15.5, 15.5
    # Tail boom extending back-left
    t0 = iso_pt(cx, cy, -10.5, 0.0, 4.5)
    t1 = iso_pt(cx, cy, -2.5, 0.0, 3.5)
    d.line([t0, t1], fill=ARMOR_L, width=3)
    # Tail fin
    fin = [iso_pt(cx, cy, -11.0, 0.0, 4.5), iso_pt(cx, cy, -9.2, 0.0, 9.2), iso_pt(cx, cy, -7.8, 0.0, 4.5)]
    d.polygon(fin, fill=OLIVE_R)
    # Sleek gunship fuselage
    draw_iso_box(d, cx, cy, -4.5, 5.2, -2.2, 2.2, 1.8, 5.8, ARMOR_TOP, ARMOR_L, ARMOR_R)
    # Tandem armored glass nose
    nose = [
        iso_pt(cx, cy, 4.5, -1.8, 5.4),
        iso_pt(cx, cy, 9.2, 0.0, 3.2),
        iso_pt(cx, cy, 4.5, 1.8, 5.4),
        iso_pt(cx, cy, 4.5, 1.8, 2.5),
        iso_pt(cx, cy, 9.2, 0.0, 2.0),
    ]
    d.polygon(nose, fill=GLASS)
    # Stub weapon wings + rocket pods
    draw_iso_box(d, cx, cy, -1.8, 1.8, -6.5, 6.5, 2.5, 3.6, OLIVE_HI, ARMOR_L, ARMOR_R)
    # Spinning main rotor cross (3/4 isometric ellipse!)
    hub = iso_pt(cx, cy, 0.0, 0.0, 7.6)
    d.line([iso_pt(cx, cy, 0.0, 0.0, 5.8), hub], fill=TRACK_DARK, width=2)
    d.line([iso_pt(cx, cy, -9.5, -5.5, 7.6), iso_pt(cx, cy, 9.5, 5.5, 7.6)], fill=GUN_METAL, width=2)
    d.line([iso_pt(cx, cy, -5.5, 9.5, 7.6), iso_pt(cx, cy, 5.5, -9.5, 7.6)], fill=TRACK_MID, width=1)
    return compose_with_shadow(sh, im)


def gen_transport_heli():
    sh = new_img(32, 32)
    sd = ImageDraw.Draw(sh)
    sd.ellipse([6, 23, 26, 29], fill=AIR_SHADOW)

    im = new_img(32, 32)
    d = ImageDraw.Draw(im)
    cx, cy = 15.5, 16.0
    # Tail boom
    d.line([iso_pt(cx, cy, -11.0, 0.0, 5.0), iso_pt(cx, cy, -3.5, 0.0, 4.0)], fill=OLIVE_L, width=3)
    fin = [iso_pt(cx, cy, -11.5, 0.0, 5.0), iso_pt(cx, cy, -9.8, 0.0, 9.5), iso_pt(cx, cy, -8.5, 0.0, 5.0)]
    d.polygon(fin, fill=OLIVE_R)
    # Bulky transport cabin (Mi-8 / Black Hawk)
    draw_iso_box(d, cx, cy, -5.5, 6.2, -3.2, 3.2, 1.5, 6.8, OLIVE_TOP, OLIVE_L, OLIVE_R)
    # Cockpit glass front
    ws = [iso_pt(cx, cy, 6.2, -2.5, 6.2), iso_pt(cx, cy, 6.2, 2.5, 6.2),
          iso_pt(cx, cy, 8.2, 1.8, 3.2), iso_pt(cx, cy, 8.2, -1.8, 3.2)]
    d.polygon(ws, fill=GLASS)
    # Main 5-blade rotor
    hub = iso_pt(cx, cy, 0.5, 0.0, 8.5)
    d.line([iso_pt(cx, cy, 0.5, 0.0, 6.8), hub], fill=TRACK_DARK, width=2)
    d.line([iso_pt(cx, cy, -10.5, -4.5, 8.5), iso_pt(cx, cy, 11.0, 4.5, 8.5)], fill=GUN_METAL, width=2)
    d.line([iso_pt(cx, cy, -4.5, 10.5, 8.5), iso_pt(cx, cy, 5.5, -10.5, 8.5)], fill=TRACK_MID, width=1)
    return compose_with_shadow(sh, im)


# ==================== 11-13. FIXED-WING AIRCRAFT & UAV (2.5D Banking + Shadow) ====================
def gen_fighter():
    sh = new_img(32, 32)
    sd = ImageDraw.Draw(sh)
    sd.polygon([(7, 25), (23, 23), (17, 29)], fill=AIR_SHADOW)

    im = new_img(32, 32)
    d = ImageDraw.Draw(im)
    # Swept stealth fighter facing RIGHT in crisp 3/4 banking view
    # Far wing (upper)
    d.polygon([(12, 11), (18, 12), (9, 4), (7, 5)], fill=JET_R)
    # Fuselage
    d.polygon([(5, 14), (20, 12), (29, 15), (20, 18), (5, 17)], fill=JET_TOP)
    d.polygon([(5, 16), (20, 16), (29, 15), (20, 18), (5, 17)], fill=JET_L)
    # Twin vertical stabilizers
    d.polygon([(5, 13), (10, 13), (7, 8), (4, 9)], fill=JET_L)
    # Near swept delta wing (lit)
    d.polygon([(10, 16), (20, 16), (12, 25), (8, 24)], fill=JET_TOP)
    d.line([(20, 16), (12, 25)], fill=GLASS_HI, width=1)
    # Canopy + afterburner glow
    d.polygon([(18, 13), (24, 14), (21, 16), (17, 15)], fill=GLASS)
    d.point((20, 14), fill=GLASS_HI)
    d.rectangle([3, 14, 5, 16], fill=AFTERBURN)
    return compose_with_shadow(sh, im)


def gen_bomber():
    sh = new_img(32, 32)
    sd = ImageDraw.Draw(sh)
    sd.polygon([(6, 25), (25, 24), (16, 30)], fill=AIR_SHADOW)

    im = new_img(32, 32)
    d = ImageDraw.Draw(im)
    # Heavy strategic swept-wing bomber (Tu-160 / B-21 style)
    # Far long swept wing
    d.polygon([(12, 12), (20, 13), (10, 2), (7, 3)], fill=JET_R)
    # Long white/silver heavy fuselage
    d.polygon([(3, 14), (22, 13), (30, 15), (22, 18), (3, 17)], fill=(214, 222, 234, 255))
    d.polygon([(3, 16), (22, 16), (30, 15), (22, 18), (3, 17)], fill=JET_L)
    # Tailplane
    d.polygon([(3, 13), (8, 13), (5, 8), (3, 9)], fill=JET_L)
    # Near heavy wing + engine nacelles
    d.polygon([(11, 16), (21, 16), (11, 27), (7, 26)], fill=(200, 210, 224, 255))
    d.rectangle([12, 19, 16, 21], fill=GUN_DARK)
    # Cockpit
    d.polygon([(22, 14), (26, 15), (23, 16)], fill=GLASS)
    d.rectangle([2, 14, 3, 16], fill=AFTERBURN)
    return compose_with_shadow(sh, im)


def gen_uav():
    sh = new_img(32, 32)
    sd = ImageDraw.Draw(sh)
    sd.ellipse([10, 24, 22, 28], fill=AIR_SHADOW)

    im = new_img(32, 32)
    d = ImageDraw.Draw(im)
    # Sleek Predator / Okhotnik strike UAV with high-aspect straight wings & sensor ball
    d.line([(16, 14), (12, 4)], fill=JET_R, width=2)
    d.polygon([(6, 14), (21, 13), (27, 15), (21, 17), (6, 16)], fill=JET_TOP)
    d.line([(16, 16), (11, 26)], fill=JET_TOP, width=3)
    d.line([(16, 16), (11, 26)], fill=GLASS_HI, width=1)
    # V-tail
    d.line([(7, 14), (4, 10)], fill=JET_L, width=2)
    d.line([(7, 16), (4, 19)], fill=JET_L, width=2)
    # Electro-optical sensor turret under nose (glowing cyan)
    d.ellipse([21, 15, 25, 18], fill=TRACK_DARK)
    d.point((23, 16), fill=GLASS)
    return compose_with_shadow(sh, im)


# ==================== 14-17. NAVAL WARSHIPS (2.5D Isometric + Water Wake) ====================
def gen_submarine():
    sh = new_img(32, 32)
    sd = ImageDraw.Draw(sh)
    sd.ellipse([4, 18, 28, 25], fill=(42, 110, 158, 125))
    sd.line([(4, 21), (10, 23)], fill=WAKE, width=1)

    im = new_img(32, 32)
    d = ImageDraw.Draw(im)
    cx, cy = 15.5, 20.0
    # Dark stealth hull
    d.polygon([
        iso_pt(cx, cy, -10.5, 0.0, 2.0),
        iso_pt(cx, cy, -6.0, -3.0, 3.0),
        iso_pt(cx, cy, 8.0, -2.5, 3.0),
        iso_pt(cx, cy, 11.2, 0.0, 2.2),
        iso_pt(cx, cy, 8.0, 2.5, 1.2),
        iso_pt(cx, cy, -6.0, 3.0, 1.2),
    ], fill=(46, 56, 68, 255))
    d.line([iso_pt(cx, cy, -6.0, -2.0, 3.0), iso_pt(cx, cy, 8.5, -1.6, 3.0)], fill=(86, 102, 120, 255), width=1)
    # Conning tower / sail
    draw_iso_box(d, cx, cy, 0.0, 4.2, -1.3, 1.3, 2.6, 6.8, (76, 90, 106, 255), (52, 62, 76, 255), (34, 42, 52, 255))
    # Periscope
    d.line([iso_pt(cx, cy, 2.0, 0.0, 6.8), iso_pt(cx, cy, 2.0, 0.0, 9.2)], fill=GUN_METAL, width=1)
    return compose_with_shadow(sh, im)


def gen_warship(kind: str):
    sh = new_img(32, 32)
    sd = ImageDraw.Draw(sh)
    sd.ellipse([3, 18, 29, 27], fill=(42, 110, 158, 120))
    sd.line([(3, 21), (11, 25)], fill=WAKE, width=1)

    im = new_img(32, 32)
    d = ImageDraw.Draw(im)
    cx, cy = 15.0, 20.5

    if kind == "carrier":
        # Massive angled 2.5D flight deck!
        draw_iso_box(d, cx, cy, -10.5, 10.5, -5.0, 5.0, 1.0, 4.2, NAVY_L, NAVY_R, (44, 54, 70, 255))
        draw_iso_box(d, cx, cy, -11.0, 11.2, -5.8, 5.8, 4.0, 5.4, DECK_DARK, NAVY_L, NAVY_R)
        # Yellow runway stripes
        d.line([iso_pt(cx, cy, -9.5, -1.5, 5.5), iso_pt(cx, cy, 9.5, -1.5, 5.5)], fill=GOLD_ACC, width=1)
        d.line([iso_pt(cx, cy, -9.0, 2.5, 5.5), iso_pt(cx, cy, 7.0, -0.5, 5.5)], fill=(235, 240, 248, 255), width=1)
        # Island superstructure on far side
        draw_iso_box(d, cx, cy, -3.0, 2.5, -5.6, -2.8, 5.4, 10.8, NAVY_TOP, NAVY_L, NAVY_R)
        d.line([iso_pt(cx, cy, 0.0, -4.2, 10.8), iso_pt(cx, cy, 0.0, -4.2, 14.0)], fill=GUN_METAL, width=1)
    else:
        hl = 10.5 if kind == "cruiser" else 9.0
        hw = 3.6 if kind == "cruiser" else 3.0
        # Ship hull with pointed bow
        draw_iso_box(d, cx, cy, -hl, hl - 2.0, -hw, hw, 1.0, 4.2, NAVY_TOP, NAVY_L, NAVY_R)
        bow = [
            iso_pt(cx, cy, hl - 2.0, -hw, 4.2),
            iso_pt(cx, cy, hl + 2.8, 0.0, 4.5),
            iso_pt(cx, cy, hl - 2.0, hw, 4.2),
            iso_pt(cx, cy, hl - 2.0, hw, 1.0),
            iso_pt(cx, cy, hl + 2.0, 0.0, 1.2),
        ]
        d.polygon(bow, fill=NAVY_L)
        # Bridge superstructure & radar mast
        draw_iso_box(d, cx, cy, -3.5, 3.2, -2.2, 2.2, 4.2, 8.6 if kind == "cruiser" else 7.6, NAVY_TOP, NAVY_L, NAVY_R)
        d.line([iso_pt(cx, cy, 0.0, 0.0, 8.6), iso_pt(cx, cy, 0.0, 0.0, 13.5)], fill=GUN_METAL, width=1)
        # Forward deck gun + missile cells
        g0 = iso_pt(cx, cy, hl - 3.0, 0.0, 4.8)
        g1 = iso_pt(cx, cy, hl + 1.5, 0.0, 6.2)
        d.line([g0, g1], fill=GUN_METAL, width=1)
        if kind == "cruiser":
            draw_iso_box(d, cx, cy, -7.5, -4.2, -1.8, 1.8, 4.2, 6.6, NAVY_TOP, NAVY_L, NAVY_R)
    return compose_with_shadow(sh, im)


# ==================== AIRBASE WING BADGE (Compact 20x16) ====================
def gen_airbase_wing():
    im = new_img(20, 16)
    d = ImageDraw.Draw(im)
    # Clean crisp miniature fighter silhouette pointing upper-right
    d.polygon([(3, 11), (11, 7), (16, 4), (12, 10), (7, 13)], fill=GLASS_HI)
    d.polygon([(6, 8), (11, 7), (7, 3), (5, 4)], fill=JET_TOP)
    d.polygon([(8, 10), (13, 8), (11, 14), (9, 14)], fill=JET_TOP)
    return add_outline(im, ignore_alpha_below=120)


# ==================== CLEAN CAPITAL & MEGACITY ARCHITECTURAL SPRITES ====================
def gen_capital_palace():
    sh = new_img(40, 30)
    sd = ImageDraw.Draw(sh)
    sd.ellipse([4, 19, 36, 28], fill=SHADOW)

    im = new_img(40, 30)
    d = ImageDraw.Draw(im)
    cx, cy = 20.0, 21.0
    # Refined 2.5D Kremlin / Government Palace complex (NO dome spam on small cities!)
    draw_iso_box(d, cx, cy, -10, 10, -5, 5, 0, 7, (226, 214, 188, 255), (192, 178, 150, 255), (150, 136, 112, 255))
    draw_iso_box(d, cx, cy, -4, 4, -3.5, 3.5, 7, 13, (242, 232, 206, 255), (206, 194, 166, 255), (162, 150, 126, 255))
    # Golden spire / dome
    d.ellipse([16, 5, 24, 11], fill=GOLD_ACC)
    d.line([(20, 2), (20, 6)], fill=GOLD_ACC, width=1)
    # Flanking towers
    draw_iso_box(d, cx, cy, -10.5, -7, -4.5, -1.5, 7, 12, RED_ACC, (176, 54, 46, 255), (134, 38, 34, 255))
    draw_iso_box(d, cx, cy, 7, 10.5, 1.5, 4.5, 7, 12, RED_ACC, (176, 54, 46, 255), (134, 38, 34, 255))
    return compose_with_shadow(sh, im)


def gen_megacity_cluster():
    sh = new_img(32, 26)
    sd = ImageDraw.Draw(sh)
    sd.ellipse([4, 17, 28, 24], fill=SHADOW)

    im = new_img(32, 26)
    d = ImageDraw.Draw(im)
    cx, cy = 16.0, 19.0
    # 3 crisp 2.5D glass skyscrapers (megacities only!)
    draw_iso_box(d, cx, cy, -7.5, -2.5, -3.5, 1.5, 0, 9, (172, 194, 218, 255), (118, 140, 166, 255), (78, 96, 118, 255))
    draw_iso_box(d, cx, cy, -2.5, 3.5, -2.5, 3.5, 0, 14, (206, 224, 244, 255), (144, 172, 204, 255), (96, 122, 152, 255))
    draw_iso_box(d, cx, cy, 3.5, 8.0, -3.0, 2.0, 0, 8, (162, 184, 208, 255), (110, 132, 156, 255), (72, 88, 110, 255))
    # Lit office window glints
    for wx, wy in ((15, 9), (17, 11), (15, 13), (11, 13), (21, 14)):
        d.point((wx, wy), fill=GLASS_HI)
    return compose_with_shadow(sh, im)


def gen_military_base():
    """Crisp 2.5D isometric fortified military base (concrete command bunker, radar dome, vehicle depot & helipad)."""
    sh = new_img(42, 34)
    sd = ImageDraw.Draw(sh)
    sd.ellipse([4, 21, 38, 32], fill=SHADOW)

    im = new_img(42, 34)
    d = ImageDraw.Draw(im)
    cx, cy = 21.0, 23.0
    # Reinforced perimeter compound concrete pad & sandbag earthwork wall
    draw_iso_box(d, cx, cy, -12.5, 12.5, -7.5, 7.5, 0, 2.6, (108, 118, 126, 255), (78, 86, 94, 255), (56, 62, 68, 255))
    # Armored vehicle depot hangar (left-back wing)
    draw_iso_box(d, cx, cy, -10.5, -1.5, -6.0, 1.5, 2.6, 8.2, OLIVE_TOP, OLIVE_L, OLIVE_R)
    # Dark hangar gate opening
    gate = [iso_pt(cx, cy, -8.8, 1.5, 2.8), iso_pt(cx, cy, -3.2, 1.5, 2.8),
            iso_pt(cx, cy, -3.2, 1.5, 6.2), iso_pt(cx, cy, -8.8, 1.5, 6.2)]
    d.polygon(gate, fill=TRACK_DARK)
    # Reinforced command bunker + radar tower (right-back)
    draw_iso_box(d, cx, cy, 0.5, 9.5, -5.5, 2.0, 2.6, 9.5, (148, 158, 168, 255), (108, 118, 128, 255), (76, 84, 94, 255))
    # Watch/radar antenna mast + white radome dish
    m0 = iso_pt(cx, cy, 6.0, -2.5, 9.5)
    m1 = iso_pt(cx, cy, 6.0, -2.5, 15.2)
    d.line([m0, m1], fill=GUN_METAL, width=2)
    d.ellipse([int(m1[0]) - 2, int(m1[1]) - 2, int(m1[0]) + 2, int(m1[1]) + 2], fill=(220, 235, 248, 255))
    # Helipad 'H' deck on front-right apron
    hp_poly = [iso_pt(cx, cy, 1.0, 2.6, 2.7), iso_pt(cx, cy, 10.0, 2.6, 2.7),
               iso_pt(cx, cy, 10.0, 6.8, 2.7), iso_pt(cx, cy, 1.0, 6.8, 2.7)]
    d.polygon(hp_poly, fill=(68, 76, 86, 255))
    hc = iso_pt(cx, cy, 5.5, 4.7, 2.8)
    d.line([(hc[0] - 2, hc[1] - 1), (hc[0] - 2, hc[1] + 2)], fill=GOLD_ACC, width=1)
    d.line([(hc[0] + 2, hc[1] - 1), (hc[0] + 2, hc[1] + 2)], fill=GOLD_ACC, width=1)
    d.line([(hc[0] - 2, hc[1]), (hc[0] + 2, hc[1])], fill=GOLD_ACC, width=1)
    # Corner fortification watch pillbox (front-left)
    draw_iso_box(d, cx, cy, -11.0, -7.2, 2.8, 6.2, 2.6, 6.0, ARMOR_TOP, ARMOR_L, ARMOR_R)
    return compose_with_shadow(sh, im)


def gen_sam():
    """2.5D Mobile SAM Air-Defense Complex (4-tube vertical/angled canisters + radar dish on heavy 8x8 chassis)."""
    sh = new_img()
    sd = ImageDraw.Draw(sh)
    sd.ellipse([4, 19, 28, 28], fill=SHADOW)

    im = new_img()
    d = ImageDraw.Draw(im)
    cx, cy = 16.0, 21.0
    # Heavy 8x8 truck chassis
    draw_iso_box(d, cx, cy, -9.0, 9.0, -4.0, 4.0, 1.5, 5.2, OLIVE_TOP, OLIVE_L, OLIVE_R)
    # Armored cab in front
    draw_iso_box(d, cx, cy, 3.5, 8.8, -3.6, 3.6, 5.2, 8.8, ARMOR_TOP, ARMOR_L, ARMOR_R)
    # Elevated 4-tube SAM missile canister pack
    draw_iso_box(d, cx, cy, -8.2, 1.2, -3.2, 3.2, 5.4, 12.2, (132, 152, 114, 255), OLIVE_L, OLIVE_R)
    # Red warhead cap bands & small search radar dish
    c0 = iso_pt(cx, cy, -6.0, -1.5, 12.6)
    c1 = iso_pt(cx, cy, -1.5, 1.5, 12.6)
    d.line([c0, c1], fill=RED_ACC, width=2)
    r0 = iso_pt(cx, cy, 5.8, 0.0, 8.8)
    r1 = iso_pt(cx, cy, 5.8, 0.0, 13.5)
    d.line([r0, r1], fill=GUN_METAL, width=2)
    d.rectangle([r1[0] - 2, r1[1] - 2, r1[0] + 2, r1[1] + 1], fill=GLASS)
    return compose_with_shadow(sh, im)


def gen_ground_attack():
    """2.5D Armored Ground-Attack Aircraft (straight thick wings, twin engines, underwing ordnance)."""
    sh = new_img()
    sd = ImageDraw.Draw(sh)
    sd.ellipse([7, 23, 25, 29], fill=AIR_SHADOW)

    im = new_img()
    d = ImageDraw.Draw(im)
    # Fuselage pointing right
    d.polygon([(5, 14), (24, 13), (29, 15), (24, 17), (5, 16)], fill=ARMOR_TOP)
    d.polygon([(5, 16), (24, 17), (29, 15), (23, 18), (6, 17)], fill=ARMOR_R)
    # Thick straight armored attack wings
    d.polygon([(11, 13), (18, 13), (16, 4), (11, 5)], fill=OLIVE_TOP)
    d.polygon([(11, 17), (18, 17), (16, 25), (11, 24)], fill=OLIVE_L)
    # Underwing rocket pods & cockpit
    d.rectangle([13, 8, 17, 9], fill=RED_ACC)
    d.rectangle([13, 21, 17, 22], fill=RED_ACC)
    d.polygon([(20, 14), (25, 14), (24, 16), (20, 16)], fill=GLASS)
    # Twin tailfins & engines
    d.polygon([(4, 11), (9, 13), (8, 15), (4, 14)], fill=GUN_METAL)
    d.polygon([(4, 19), (9, 17), (8, 15), (4, 16)], fill=GUN_DARK)
    return compose_with_shadow(sh, im)


def gen_frigate():
    """2.5D Sleek Stealth Guided-Missile Frigate with vertical launch deck & radar mast."""
    sh = new_img()
    sd = ImageDraw.Draw(sh)
    sd.ellipse([4, 21, 28, 28], fill=WAKE)

    im = new_img()
    d = ImageDraw.Draw(im)
    cx, cy = 16.0, 21.0
    # Sleek stealth hull
    draw_iso_box(d, cx, cy, -10.0, 10.5, -3.0, 3.0, 0.5, 4.2, NAVY_TOP, NAVY_L, NAVY_R)
    # Stealth pyramid superstructure
    draw_iso_box(d, cx, cy, -4.0, 4.5, -2.2, 2.2, 4.2, 8.8, (176, 192, 210, 255), NAVY_L, NAVY_R)
    # Integrated mast + bow VLS gun turret
    m0 = iso_pt(cx, cy, 0.5, 0.0, 8.8)
    m1 = iso_pt(cx, cy, 0.5, 0.0, 14.2)
    d.line([m0, m1], fill=GUN_METAL, width=2)
    d.point((m1[0], m1[1]), fill=GLASS_HI)
    g0 = iso_pt(cx, cy, 6.8, 0.0, 4.5)
    g1 = iso_pt(cx, cy, 10.0, 0.0, 5.2)
    d.line([g0, g1], fill=GUN_METAL, width=2)
    return compose_with_shadow(sh, im)


def main():
    sprites = {
        "unit_infantry": gen_infantry(),
        "unit_motorized": gen_motorized(),
        "unit_ifv": gen_ifv(),
        "unit_artillery": gen_artillery(),
        "unit_mlrs": gen_mlrs(),
        "unit_sam": gen_sam(),
        "unit_light_tank": gen_tank("light"),
        "unit_medium_tank": gen_tank("medium"),
        "unit_mbt": gen_tank("mbt"),
        "unit_attack_heli": gen_attack_heli(),
        "unit_transport_heli": gen_transport_heli(),
        "unit_uav": gen_uav(),
        "unit_fighter": gen_fighter(),
        "unit_ground_attack": gen_ground_attack(),
        "unit_bomber": gen_bomber(),
        "unit_submarine": gen_submarine(),
        "unit_frigate": gen_frigate(),
        "unit_destroyer": gen_warship("destroyer"),
        "unit_cruiser": gen_warship("cruiser"),
        "unit_carrier": gen_warship("carrier"),
        "airbase_wing": gen_airbase_wing(),
        "city_capital_palace": gen_capital_palace(),
        "city_metro_cluster": gen_megacity_cluster(),
        "military_base": gen_military_base(),
    }
    for name, im in sprites.items():
        im.save(OUT / f"{name}.png")
    print(f"Generated {len(sprites)} crisp 2.5D isometric sprites in {OUT}")


if __name__ == "__main__":
    main()
