"""Draws the launcher's icon, our own picture: a cairn with a climbing rope before a moon and a ridge. Writes Android vector files; with a second argument also a preview (needs Pillow).
python -I icon.py <android/launcher/res> [preview.png]"""
import math, os, sys
INK, SKY, SKY2, MOON, FAR, NEAR, LEDGE = "#0B1110", "#2F6266", "#1E4349", "#E3B768", "#173338", "#10262A", "#16201F"
SHAPE = [(-1, .1), (-.86, -.62), (-.38, -1), (.3, -.94), (.84, -.68), (1, .02), (.82, .74), (.28, 1), (-.45, .97), (-.88, .72)]     # one stone, around 0
def curve(p, t=.17):        # closed smooth line through the points, as cubic pieces
    n = len(p); r = []
    for i in range(n):
        a, b, c, d = p[i - 1], p[i], p[(i + 1) % n], p[(i + 2) % n]
        r.append((b, (b[0] + (c[0] - a[0]) * t, b[1] + (c[1] - a[1]) * t), (c[0] - (d[0] - b[0]) * t, c[1] - (d[1] - b[1]) * t), c))
    return r
def poly(p): return [(p[i], p[i], p[(i + 1) % len(p)], p[(i + 1) % len(p)]) for i in range(len(p))]
def stone(x, y, w, h, tilt, flip, k=(1, 1, 0, 0)):
    c, s = math.cos(math.radians(tilt)), math.sin(math.radians(tilt)); r = []
    for a, b in SHAPE:
        a, b = (-a if flip else a) * w * k[0] + k[2] * w, b * h * k[1] + k[3] * h; r.append((x + a * c - b * s, y + a * s + b * c))
    return curve(r)
def circle(x, y, r): return curve([(x + r * math.cos(i * math.pi / 6), y + r * math.sin(i * math.pi / 6)) for i in range(12)], 1 / 6)
STONES = [(54, 73.2, 21.5, 8.6, 1, 0, "#D9D3C1", "#8E968C"), (52.3, 58.6, 16.2, 7.2, -3, 1, "#EFE8D6", "#A3A99D"), (56, 46.4, 11.6, 6, 3, 0, "#CFCBBB", "#838C84"), (53, 36.2, 8.2, 5, -4, 1, "#EFE8D6", "#A3A99D"), (54.6, 27.6, 4.9, 4.2, 5, 0, "#D9D3C1", "#8E968C")]
back = [(poly([(0, 0), (108, 0), (108, 108), (0, 108)]), SKY2), (poly([(0, 0), (108, 0), (108, 34), (70, 41), (30, 37), (0, 44)]), SKY), (circle(66, 43, 17), MOON),
    (poly([(0, 74), (14, 60), (21, 64), (35, 45), (43, 55), (50, 51), (64, 68), (76, 57), (84, 62), (95, 50), (108, 63), (108, 108), (0, 108)]), FAR), (poly([(0, 86), (18, 72), (30, 78), (60, 70), (82, 75), (92, 69), (108, 80), (108, 108), (0, 108)]), NEAR)]
front = [(poly([(0, 87), (20, 82), (40, 79.5), (71, 80), (90, 84), (108, 86), (108, 108), (0, 108)]), INK), (poly([(0, 89), (20, 84), (40, 81.4), (71, 81.9), (90, 86), (108, 88), (108, 108), (0, 108)]), "#2D3F3B")]
for x, y, w, h, t, f, lit, dark in STONES: front += [(stone(x, y, w + 1.3, h + 1.3, t, f), INK), (stone(x, y, w, h, t, f), dark), (stone(x, y, w, h, t, f, (.88, .68, -.09, -.27)), lit)]
def band(x, y, half, thick, sag):       # rope lying across a stone
    top = [(x + half * k, y + sag * (1 - k * k)) for k in (-1, -.5, 0, .5, 1)]; return curve(top + [(a, b + thick) for a, b in reversed(top)])
def cord(p, w):          # a rope through the points, w thick, narrowing to nothing sharp at the end
    l, r = [], []
    for i, (x, y) in enumerate(p):
        a, b = p[max(i - 1, 0)], p[min(i + 1, len(p) - 1)]; dx, dy = b[0] - a[0], b[1] - a[1]; n = math.hypot(dx, dy); l.append((x - dy / n * w / 2, y + dx / n * w / 2)); r.append((x + dy / n * w / 2, y - dx / n * w / 2))
    return curve(l + r[::-1])
ROPE = "#D2583C"; TAIL = [(64.5, 58.5), (67.6, 62), (66.6, 67), (68.4, 72), (67, 77)]
front += [(cord(TAIL, 4.2), INK), (cord(TAIL, 2.2), ROPE)]
for y in (54.2, 57, 59.8): front += [(band(52.2, y - .8, 15.7 - abs(y - 57) * .25, 3.6, 2.4), INK), (band(52.2, y, 15.1 - abs(y - 57) * .25, 2, 2.4), ROPE)]
mono = [(stone(x, y, w - .3, h - .5, t, f), "#FFFFFF") for x, y, w, h, t, f, _, _ in STONES]
def vector(shapes):
    o = '<?xml version="1.0" encoding="utf-8"?>\n<!-- made by tools/recomp/icon.py -->\n<vector xmlns:android="http://schemas.android.com/apk/res/android" android:width="108dp" android:height="108dp" android:viewportWidth="108" android:viewportHeight="108">\n'
    for c, colour in shapes: o += f'    <path android:fillColor="{colour}" android:pathData="M{c[0][0][0]:.2f},{c[0][0][1]:.2f}' + "".join("C" + " ".join(f"{a:.2f},{b:.2f}" for a, b in q[1:]) for q in c) + 'Z"/>\n'
    return o + "</vector>\n"
R = sys.argv[1]; os.makedirs(R + "/drawable", exist_ok=True); os.makedirs(R + "/mipmap-anydpi-v26", exist_ok=True)
for n, s in (("icon_back", back), ("icon_front", front), ("icon_mono", mono)): open(f"{R}/drawable/{n}.xml", "w", newline="\n").write(vector(s))
open(R + "/mipmap-anydpi-v26/icon.xml", "w", newline="\n").write('<?xml version="1.0" encoding="utf-8"?>\n<adaptive-icon xmlns:android="http://schemas.android.com/apk/res/android">\n    <background android:drawable="@drawable/icon_back"/>\n    <foreground android:drawable="@drawable/icon_front"/>\n    <monochrome android:drawable="@drawable/icon_mono"/>\n</adaptive-icon>\n')
if len(sys.argv) > 2:
    from PIL import Image, ImageDraw
    K = 16; im = Image.new("RGB", (108 * K, 108 * K)); d = ImageDraw.Draw(im)
    for c, colour in back + front:
        d.polygon([tuple(K * ((1 - t) ** 3 * q[0][i] + 3 * (1 - t) ** 2 * t * q[1][i] + 3 * (1 - t) * t * t * q[2][i] + t ** 3 * q[3][i]) for i in (0, 1)) for q in c for t in [j / 10 for j in range(10)]], fill=colour)
    im = im.crop((18 * K, 18 * K, 90 * K, 90 * K)); sheet = Image.new("RGB", (1180, 540), "#777777"); x = 20
    for size, rad in ((500, .5), (320, .24), (160, .5), (80, .24)):
        m = Image.new("L", im.size); ImageDraw.Draw(m).rounded_rectangle((0, 0, im.width - 1, im.height - 1), rad * im.width, fill=255); sheet.paste(im.resize((size, size), 1), (x, 20), m.resize((size, size), 1)); x += size + 25
    sheet.save(sys.argv[2])
