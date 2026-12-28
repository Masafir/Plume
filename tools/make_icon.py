"""Génère assets/plume.png et assets/plume.ico (Pillow requis)."""
import io
import math
import struct
from pathlib import Path
from PIL import Image, ImageDraw

K = 16  # dessin sur une grille de 64, comme les icônes de Kif-Kif, P'tit Bac et Vélin
S = 64 * K
root = Path(__file__).resolve().parent.parent / "assets"
root.mkdir(exist_ok=True)

CREAM, INK, WHITE, WOOD = (255, 244, 224), (42, 24, 64), (255, 255, 255), (222, 146, 84)
RED, YELLOW, GREEN, BLUE, VIOLET = (239, 91, 76), (255, 192, 70), (28, 168, 143), (74, 120, 238), (106, 61, 232)
LINE = 0.58  # finesse du contour


def turn(points, angle, cx=32, cy=32):
    a = math.radians(angle)
    return [(cx + (x - cx) * math.cos(a) - (y - cy) * math.sin(a), cy + (x - cx) * math.sin(a) + (y - cy) * math.cos(a)) for x, y in points]


def arc(cx, cy, r, a, b, n=40):
    return [(cx + r * math.cos(math.radians(a + (b - a) * i / n)), cy + r * math.sin(math.radians(a + (b - a) * i / n))) for i in range(n + 1)]


def rect(x, y, w, h, r):
    return (arc(x + w - r, y + r, r, -90, 0, 10) + arc(x + w - r, y + h - r, r, 0, 90, 10) + arc(x + r, y + h - r, r, 90, 180, 10)
            + arc(x + r, y + r, r, 180, 270, 10))


def curve(*p, n=30):
    """Courbe de Bézier cubique."""
    return [tuple(sum(c * q[k] for c, q in zip(((1 - t) ** 3, 3 * t * (1 - t) ** 2, 3 * t * t * (1 - t), t ** 3), p)) for k in (0, 1))
            for t in (i / n for i in range(n + 1))]


def stroke(d, points, width, color=INK):
    if color == INK:
        width *= LINE
    p = [(x * K, y * K) for x, y in points]
    r = width * K / 2
    d.line(p, fill=color, width=round(width * K))
    for x, y in p:
        d.ellipse((x - r, y - r, x + r, y + r), fill=color)


def shape(d, points, fill, width=4):
    d.polygon([(x * K, y * K) for x, y in points], fill=fill)
    if width:
        stroke(d, points + points[:1], width)


def draw(small):
    """Une plume, avec le triangle de lecture d'une vidéo."""
    icon = Image.new("RGBA", (S, S))
    d = ImageDraw.Draw(icon)
    d.rounded_rectangle((0, 0, S - 1, S - 1), radius=14 * K, fill=CREAM)
    w = 5 if small else 4
    stroke(d, [(11, 54), (24, 40)], w + 1)
    # Des entailles dans les barbes, sinon on voit une feuille d'arbre.
    vane = (curve((17, 47), (12, 41), (12, 36), (14, 31)) + [(20, 34)] + curve((16, 27), (19, 21), (24, 16), (29, 13.5)) + [(32, 18.5)]
            + curve((34, 11.5), (40, 9), (48, 8), (55, 9)) + curve((55, 9), (56, 17), (55, 23), (52, 29)) + [(46, 28.5)]
            + curve((49.5, 33), (46, 38), (43, 41), (38, 44)) + [(33.5, 40.5)] + curve((34, 46), (28, 49), (22, 49), (17, 47)))
    shape(d, vane, BLUE, w)
    if small:
        shape(d, [(27, 21), (27, 38), (41.5, 29.5)], WHITE, 0)
        return icon
    stroke(d, curve((11, 54), (18, 45), (23, 41), (27, 38)), 3)
    shape(d, [(28.5, 22), (28.5, 36), (40.5, 29)], YELLOW, 3.4)
    return icon


icon, small = draw(False), draw(True)
icon.resize((256, 256), Image.LANCZOS).save(root / "plume.png")


def dib(img):
    """Entrée ICO au format bitmap (BGRA + masque) : celui qu'attendent la barre des tâches
    et l'Explorateur pour les petites tailles. Pillow n'écrit que du PNG."""
    w, h = img.size
    header = struct.pack("<IiiHHIIiiII", 40, w, h * 2, 1, 32, 0, 0, 0, 0, 0, 0)
    px = img.load()
    rows = []
    for y in range(h - 1, -1, -1):  # de bas en haut
        rows.append(b"".join(struct.pack("BBBB", px[x, y][2], px[x, y][1], px[x, y][0], px[x, y][3]) for x in range(w)))
    stride = ((w + 31) // 32) * 4
    mask = bytearray()
    for y in range(h - 1, -1, -1):
        bits = bytearray(stride)
        for x in range(w):
            if px[x, y][3] == 0:
                bits[x // 8] |= 0x80 >> (x % 8)
        mask += bits
    return header + b"".join(rows) + bytes(mask)


sizes = [16, 20, 24, 32, 40, 48, 64, 96, 256]
entries = []
for s in sizes:
    img = (small if s <= 24 else icon).resize((s, s), Image.LANCZOS)
    if s == 256:
        buf = io.BytesIO()
        img.save(buf, "PNG")
        entries.append((s, buf.getvalue()))
    else:
        entries.append((s, dib(img)))
out = struct.pack("<HHH", 0, 1, len(entries))
offset = 6 + 16 * len(entries)
for s, data in entries:
    out += struct.pack("<BBBBHHII", s % 256, s % 256, 0, 0, 1, 32, len(data), offset)
    offset += len(data)
(root / "plume.ico").write_bytes(out + b"".join(d for _, d in entries))
print("ok")
