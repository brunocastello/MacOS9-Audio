"""Draw the icons of the "iBook Sound" extension (custom Finder icon, ID -16455) and of its output device
(ID 128), and write them as Rez source.
Usage: make-icon.py icons.r [preview.png] """
import struct, sys, zlib

# Mac OS 8-bit system palette: 6x6x6 cube (0 = white) then a gray ramp at 245..254.
GRAYS = {0xEE: 245, 0xDD: 246, 0xBB: 247, 0xAA: 248, 0x88: 249, 0x77: 250, 0x55: 251, 0x44: 252}
def index(rgb):
    r, g, b = rgb
    if r == g == b:
        if r == 255: return 0
        if r == 0: return 255
        if r in GRAYS: return GRAYS[r]
    return (5 - r // 51) * 36 + (5 - g // 51) * 6 + (5 - b // 51)

K, W = (0,) * 3, (255,) * 3
G4, G5, G7, G8, GA, GB, GD, GE = [(v,) * 3 for v in (0x44, 0x55, 0x77, 0x88, 0xAA, 0xBB, 0xDD, 0xEE)]
class Icon:
    def __init__(self, n):
        self.n, self.p = n, [[None] * n for _ in range(n)]
    def put(self, pts, colour):
        for x, y in pts:
            if 0 <= x < self.n and 0 <= y < self.n: self.p[y][x] = colour
    def shape(self, pts, fill, line, light=None, dark=None):
        """A filled outline with a lit upper left and a shaded lower right."""
        pts = set(pts)
        edge = {(x, y) for x, y in pts if any(q not in pts for q in ((x+1, y), (x-1, y), (x, y+1), (x, y-1)))}
        self.put(pts, fill)
        for x, y in pts - edge:
            if light and ((x-1, y) in edge or (x, y-1) in edge): self.put([(x, y)], light)
            if dark and ((x+1, y) in edge or (x, y+1) in edge): self.put([(x, y)], dark)
        self.put(edge, line)

def rect(x0, y0, x1, y1):
    return {(x, y) for x in range(x0, x1 + 1) for y in range(y0, y1 + 1)}
def disc(cx, cy, r):
    return {(x, y) for x, y in rect(int(cx - r) - 1, int(cy - r) - 1, int(cx + r) + 1, int(cy + r) + 1)
            if (x - cx) ** 2 + (y - cy) ** 2 <= r * r}
def chamfer(x0, y0, x1, y1):
    return rect(x0, y0, x1, y1) - {(x0, y0), (x1, y0), (x0, y1), (x1, y1)}
def capsule(ax, ay, bx, by, r):
    out = set()
    for i in range(41):
        out |= disc(ax + (bx - ax) * i / 40.0, ay + (by - ay) * i / 40.0, r)
    return out
def shift(pts, dx, dy):
    return {(x + dx, y + dy) for x, y in pts}

def grey(v):
    return (v,) * 3

def speaker(g, x0, y0, big):
    """A loudspeaker seen from the side, the magnet on the left, the cone opening to the right, two waves."""
    if big:
        cone = set()
        for i in range(6):                      # x0+3 .. x0+8, one row more above and below each step
            cone |= rect(x0 + 3 + i, y0 + 5 - i, x0 + 3 + i, y0 + 10 + i)
        pts = rect(x0, y0 + 5, x0 + 2, y0 + 10) | cone
        g.put({q for q in shift(pts, 1, 1) if q not in pts}, G8)
        g.shape(pts, GB, K, W, G8)
        g.put(rect(x0 + 3, y0 + 6, x0 + 3, y0 + 9), K)
        g.put([(x0 + 11, y0 + 5), (x0 + 12, y0 + 6), (x0 + 12, y0 + 7), (x0 + 12, y0 + 8), (x0 + 12, y0 + 9),
               (x0 + 11, y0 + 10)], K)
        g.put([(x0 + 13, y0 + 2), (x0 + 14, y0 + 3), (x0 + 15, y0 + 4), (x0 + 15, y0 + 5)]
              + [(x0 + 16, y) for y in range(y0 + 6, y0 + 10)]
              + [(x0 + 15, y0 + 10), (x0 + 15, y0 + 11), (x0 + 14, y0 + 12), (x0 + 13, y0 + 13)], K)
    else:
        cone = set()
        for i in range(3):
            cone |= rect(x0 + 2 + i, y0 + 2 - i, x0 + 2 + i, y0 + 5 + i)
        pts = rect(x0, y0 + 2, x0 + 1, y0 + 5) | cone
        g.shape(pts, GB, K)
        g.put([(x0 + 6, y0 + 2), (x0 + 7, y0 + 3), (x0 + 7, y0 + 4), (x0 + 6, y0 + 5)], K)

def extension(n):
    """The system's extension icon (a square, a dovetail cut out on the left, its tab on the right) with a
    speaker on it."""
    g = Icon(n)
    if n == 32:
        body = rect(0, 0, 28, 31)
        socket = rect(0, 12, 2, 21) | {(2, 11), (2, 22), (3, 11), (3, 22)} | rect(3, 12, 3, 21)
        tab = rect(29, 12, 31, 21) | {(30, 11), (31, 11), (30, 22), (31, 22)}
        g.shape((body - socket) | tab, GD, K, W, GA)
        speaker(g, 7, 8, True)
    else:
        body = rect(0, 0, 13, 15)
        socket = rect(0, 6, 1, 9) | {(1, 5), (1, 10)}
        tab = rect(14, 6, 15, 9) | {(15, 5), (15, 10)}
        g.shape((body - socket) | tab, GD, K, W)
        speaker(g, 4, 4, False)
    return g.p

def device(n):
    """The speaker alone, for the list in the Sound control panel."""
    g = Icon(n)
    if n == 32:
        speaker(g, 7, 8, True)
    else:
        speaker(g, 4, 4, False)
    return g.p

def bits(img, test):
    out = bytearray()
    for row in img:
        v = 0
        for px in row: v = v << 1 | (1 if test(px) else 0)
        out += v.to_bytes(len(row) // 8, "big")
    return bytes(out)

def resources(draw):
    for size, mono, colour in ((32, "ICN#", "icl8"), (16, "ics#", "ics8")):
        img = draw(size)
        dark = lambda p: p is not None and sum(p) < 420
        yield mono, bits(img, dark) + bits(img, lambda p: p is not None)
        yield colour, bytes(index(p) if p else 0 for row in img for p in row)

def rez(draw, number):
    out = []
    for kind, data in resources(draw):
        out.append("data '%s' (%d) {" % (kind, number))
        for i in range(0, len(data), 16): out.append('    $"%s"' % data[i:i + 16].hex().upper())
        out.append("};")
    if number == 128:                           # the component's plain 'ICON' as well
        data = bits(draw(32), lambda p: p is not None and sum(p) < 420)
        out.append("data 'ICON' (128) {")
        for i in range(0, len(data), 16): out.append('    $"%s"' % data[i:i + 16].hex().upper())
        out.append("};")
    return "\n".join(out) + "\n"

def png(path, pixels, w, h):
    raw = b"".join(b"\0" + bytes(c for x in range(w) for c in pixels[y][x]) for y in range(h))
    chunk = lambda t, d: struct.pack(">I", len(d)) + t + d + struct.pack(">I", zlib.crc32(t + d))
    open(path, "wb").write(b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 2, 0, 0, 0))
                           + chunk(b"IDAT", zlib.compress(raw)) + chunk(b"IEND", b""))

if __name__ == "__main__":
    open(sys.argv[1], "w").write("/* Generated by tools/make-icon.py. */\n" + rez(extension, -16455) + rez(device, 128))
    if len(sys.argv) > 2:                        # a preview: eight times the size
        Wd, Ht = 112, 36
        canvas = [[(0xDD,) * 3] * Wd for _ in range(Ht)]
        for img, ox in ((extension(32), 2), (device(32), 40), (extension(16), 78), (device(16), 96)):
            for y, row in enumerate(img):
                for x, p in enumerate(row):
                    if p: canvas[2 + y][ox + x] = p
        k = 9
        png(sys.argv[2], [[canvas[y // k][x // k] for x in range(Wd * k)] for y in range(Ht * k)], Wd * k, Ht * k)
