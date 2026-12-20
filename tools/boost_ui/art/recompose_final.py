"""Boost gauge (final, shoe icon) compositor - reference for the C port. PIL only."""
import json, os, sys
from PIL import Image
HERE = os.path.dirname(os.path.abspath(__file__)) + '/'
M = json.load(open(HERE + 'manifest.json')); L = M['layout']
def piece(n): return Image.open(HERE + M['pieces'][n]['file']).convert('RGBA')
def draw(dst, n, x, y):
    p = piece(n); sp = p.load(); dp = dst.load()
    for j in range(p.height):
        for i in range(p.width):
            r, g, b, a = sp[i, j]
            if a: dp[x + i, y + j] = (r, g, b)
def gauge(im, fill, t=0):
    P, I, S = L['plate'], L['icon'], L['segments']
    draw(im, 'plate', P['x'], P['y']); draw(im, 'icon_shoe', I['x'], I['y'])
    n = min(S['count'], fill * S['count'] // 100); flash = fill >= 100 and (t & 0x10) != 0
    for i in range(S['count']):
        draw(im, ('seg_lit_flash' if flash else 'seg_lit') if i < n else 'seg_empty', S['x0'] + i * S['step'], S['y'])
    return im
STATES = [('empty', 0, 0), ('half', 45, 0), ('almost', 99, 0), ('full', 100, 0), ('full_flash', 100, 0x10), ('dark', 45, 0)]
if __name__ == '__main__':
    out = sys.argv[1] if len(sys.argv) > 1 else HERE
    for name, f, t in STATES:
        bg = piece('bg_standin_dark' if name == 'dark' else 'bg_standin').convert('RGB')
        gauge(bg, f, t).save(os.path.join(out, 'rc_fin_%s.png' % name))
