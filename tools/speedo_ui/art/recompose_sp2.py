"""Speedometer round 2 (NUMBER / NUMBER+BAR / DIAL) compositor - reference for the C port. PIL only."""
import json, os, sys
from PIL import Image
HERE = os.path.dirname(os.path.abspath(__file__)) + '/'
M = json.load(open(HERE + 'manifest.json')); L = M['layout']
MAX_U = 14 * 256
_c = {}
def piece(n):
    if n not in _c: _c[n] = Image.open(HERE + M['pieces'][n]['file']).convert('RGBA')
    return _c[n]
def draw(dst, n, x, y, box=None):
    p = piece(n); sp = p.load(); dp = dst.load(); bx, by, bw, bh = box or (0, 0, p.width, p.height)
    for j in range(bh):
        for i in range(bw):
            r, g, b, a = sp[bx + i, by + j]
            if a: dp[x + i, y + j] = (r, g, b)
def value(u, unit):
    return min(999, u * 15 // 256 if unit == 'kmh' else u * 932 // 25600 if unit == 'mph' else u * 60 // 256)
def string(dst, glyphs, x, y):
    for i, g in enumerate(glyphs): draw(dst, 'glyph_' + g, x + 8 * i, y)
def zone(i, n): return 'blue' if 2 * i + 1 < n else 'cyan' if 4 * (2 * i + 1) < 6 * n else 'red'
def speedo(im, kind, side, unit, u):
    U = L['units'][unit]; digs = list('%03d' % value(u, unit))
    if kind in ('num', 'bar'):
        W = 32 + 8 * len(U); h = 17 if kind == 'num' else 22
        x = 424 - W if side == 'R' else 44; y = 236 - h
        draw(im, 'plate_%s_%d' % (kind, W), x, y); string(im, digs, x + 2, y + 2); string(im, U, x + 30, y + 2)
        if kind == 'bar':
            n = (W - 4) // 4; lit = min(n, u * n // MAX_U)
            for i in range(n): draw(im, 'cell_' + (zone(i, n) if i < lit else 'empty'), x + 2 + 4 * i, y + 16)
        return im
    T = L['dial']; tw = 4 + 8 * len(U)
    x, y = (377, 189) if side == 'R' else (44, 189); tx = 374 - tw if side == 'R' else 94
    draw(im, 'dial_face', x, y); px = im.load(); C = L['colours']
    lit = min(15, u * 15 // MAX_U)
    for k in range(lit):
        for (bx, by, row) in T['band']['pixels'][k]: px[x + bx, y + by] = tuple(C[zone(k, 15)][row])
    s = min(27, u * 27 // MAX_U); draw(im, 'dial_needles', x, y, (47 * s, 0, 47, 47))
    hx, hy, hw, hh = T['hub']['rect']
    for j in range(hh):
        for i in range(hw): px[x + hx + i, y + hy + j] = tuple(T['hub']['colour'])
    string(im, digs, x + T['digits_xy'][0], y + T['digits_xy'][1])
    draw(im, 'plate_tab_%d' % tw, tx, 219); string(im, U, tx + 2, 221)
    return im
SPEEDS = {'low': 600, 'mid': 1900, 'high': 3500}
MOCKS = [(k, 'R', 'kmh', s) for k in ('num', 'bar', 'dial') for s in ('low', 'mid', 'high')] + \
        [('num', 'L', 'mph', 'mid'), ('bar', 'L', 'mph', 'mid'), ('dial', 'L', 'pxs', 'mid'), ('dial', 'R', 'kmh', 'dark'),
         ('num', 'R', 'mph', 'mid'), ('num', 'R', 'pxs', 'mid')]
if __name__ == '__main__':
    out = sys.argv[1] if len(sys.argv) > 1 else HERE
    for k, side, unit, s in MOCKS:
        bg = piece('bg_standin_dark' if s == 'dark' else 'bg_standin').convert('RGB')
        u = SPEEDS['high'] if s == 'dark' else SPEEDS[s]
        speedo(bg, k, side, unit, u).save(os.path.join(out, 'rc_s2_%s_%s_%s_%s.png' % (k, side, unit, s)))
