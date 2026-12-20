"""Multiplayer menus compositor (reference for the C port). PIL only.
python3 recompose_mp.py [outdir]"""
import json, os, sys
from PIL import Image
HERE = os.path.dirname(os.path.abspath(__file__)) + '/'
M = json.load(open(HERE + 'manifest.json')); L = M['layout']
LV = [(v * 255) // 31 for v in range(32)]
_c = {}
def piece(n):
    if n not in _c: _c[n] = Image.open(HERE + M['pieces'][n]['file']).convert('RGBA')
    return _c[n]
def draw(dst, n, x, y):
    p = piece(n); sp = p.load(); dp = dst.load()
    for j in range(p.height):
        for i in range(p.width):
            r, g, b, a = sp[i, j]
            if a and 0 <= x + i < dst.width and 0 <= y + j < dst.height: dp[x + i, y + j] = (r, g, b)
def at(dst, p): draw(dst, p['piece'], p['x'], p['y'])
def rect(dst, x, y, w, h, col):
    dp = dst.load()
    for j in range(y, y + h):
        for i in range(x, x + w): dp[i, j] = tuple(col)
def snap(v):
    best = 0
    for k in range(32):
        if abs(LV[k] - v) < abs(LV[best] - v): best = k
    return LV[best]
def ramp_text(dst, fname, x, y, s):
    f = M['fonts'][fname]; ramp = {tuple(c): q for c, q in f['ramp']}; ink = f['ink']; dp = dst.load()
    for i, ch in enumerate(s):
        if ch == ' ' or ch not in f['glyphs']: continue
        g = f['glyphs'][ch]; gx = round(x + i * f['pitch'] + g['off'])
        p = piece(g['piece']); sp = p.load()
        for j in range(p.height):
            for k in range(p.width):
                r, gg, b, a = sp[k, j]
                if a:
                    q = ramp[(r, gg, b)]; d = dp[gx + k, y + j]
                    dp[gx + k, y + j] = tuple(snap(d[c] * (1 - q) + ink[c] * q) for c in range(3))
def ramp_width(fname, s): return round(len(s) * M['fonts'][fname]['pitch'])
def small_width(s):
    f = M['fonts']['small']; w = 0
    for ch in s: w += f['space'] if ch == ' ' else piece(f['glyphs'][ch]).width - 1
    return w + 1
def small_text(dst, cx, y, s, x=None, font='small'):
    """small-font string (centred on cx, or at x): rims only where nothing is drawn yet, ink always"""
    f = M['fonts']['small']; g2 = M['fonts'][font]['glyphs']
    if x is None: x = cx - (small_width(s) + 2) // 2
    W = small_width(s) + 2; layer = [[None] * W for _ in range(9)]
    xx = 0
    for ch in s:
        if ch == ' ': xx += f['space']; continue
        p = piece(g2[ch]); sp = p.load()
        for j in range(p.height):
            for i in range(p.width):
                r, g, b, a = sp[i, j]
                if not a: continue
                rim = (r, g, b) == (255, 255, 255)
                if (not rim) or layer[j][xx + i] is None: layer[j][xx + i] = (r, g, b)
        xx += p.width - 1
    dp = dst.load()
    for j in range(9):
        for i in range(W):
            if layer[j][i] is not None: dp[x + i, y + j] = layer[j][i]
def bg(n): return piece(n).convert('RGB').copy()
def title_width(s, font='title_orange'):
    f = M['fonts'][font]; w = 0
    for ch in s: w += f['space'] if ch == ' ' else f['glyphs'][ch]['w'] + f['gap']
    return w - f['gap'] + 4
def title_text(dst, cx, y, s, font='title_orange', x0=None):
    """outlined title: all ring pixels first, then all fill pixels"""
    f = M['fonts'][font]; dp = dst.load()
    if x0 is None: x0 = cx - title_width(s, font) // 2
    for pass_ in ('ring', 'fill'):
        x = 0
        for ch in s:
            if ch == ' ': x += f['space']; continue
            g = f['glyphs'][ch]; p = piece(g['piece']); sp = p.load()
            for j in range(p.height):
                for i in range(p.width):
                    r, gg, b, a = sp[i, j]
                    if a and ([r, gg, b] == f['ring']) == (pass_ == 'ring'): dp[x0 + x + i, y + j] = (r, gg, b)
            x += g['w'] + f['gap']

# ------------------------------------------------------------------ screens
def vs(sel):
    im = bg('bg_vs'); V = L['vs']
    at(im, V['items']['host_' + ('sel' if sel == 0 else 'unsel')]); at(im, V['items']['join_' + ('sel' if sel == 1 else 'unsel')])
    at(im, V['caption_box'])
    for p in V['caption']['host' if sel == 0 else 'join']: at(im, p)
    return im
def mode(sel):
    im = bg('bg_chao'); at(im, L['titles']['select_a_mode']); Mo = L['mode']
    at(im, Mo['items']['race_' + ('sel' if sel == 0 else 'unsel')]); at(im, Mo['items']['story_' + ('sel' if sel == 1 else 'unsel')])
    for p in Mo['desc']['race' if sel == 0 else 'story']: at(im, p)
    return im
def slots(im, y, code, cursor=None):
    S = L['slots']
    for i in range(4):
        x = S['x0'] + i * S['step']; draw(im, 'slot_cursor' if i == cursor else 'slot', x, y)
        if i < len(code) and code[i]:
            draw(im, 'sym_' + code[i], x + S['symbol_offset'][0], y + S['symbol_offset'][1])
        else:
            d = S['empty_dash']; rect(im, x + d['x'], y + d['y'], d['w'], d['h'], d['colour'])
def room(code=('star', 'circle', 'square', 'circle'), mode_='story', st=None, secs=45):
    im = bg('bg_chao'); at(im, L['titles']['your_room_code']); R = L['room']
    slots(im, R['y_slots'], code); at(im, R['mode_' + mode_])
    W = R['waiting']; pw = piece(W['piece']).width; n = str(secs)
    w = pw + W['number_gap'] + small_width(n) + 2
    x = W['cx'] - w // 2
    draw(im, W['piece'], x, W['y'])
    small_text(im, None, W['y'], n, x=x + pw + W['number_gap'], font='small_red' if secs <= 10 else 'small')
    at(im, R['hint_back'])
    if st: at(im, L['status'][st])
    return im
def enter(code=(), cursor=0):
    im = bg('bg_chao'); at(im, L['titles']['enter_room_code']); E = L['enter']; S = L['slots']
    y = E['y_slots']; slots(im, y, list(code), cursor)
    sx = S['x0'] + cursor * S['step'] + S['size'] // 2
    up, dn = piece('arrow_up'), piece('arrow_down')
    draw(im, 'arrow_up', sx - up.width // 2, y - up.height - 1); draw(im, 'arrow_down', sx - dn.width // 2, y + S['size'] + 1)
    for p in E['help']: at(im, p)
    at(im, E['hint_okback']); return im
def search(code=('square', 'gem', 'circle', 'star'), dots=3):
    im = bg('bg_chao'); S = L['search']; T = S['title']
    x0 = T['cx'] - title_width(T['text'], 'title_white') // 2
    title_text(im, None, T['y'], T['text'] + '.' * dots, 'title_white', x0)
    slots(im, S['y_slots'], code); at(im, S['hint_back']); return im

def error(title='NO ONLINE SERVICE', body=('CHECK YOUR INTERNET', 'AND YOUR FIREWALL')):
    im = bg('bg_chao'); E = L['error']; P = E['panel']
    rect(im, P['x'], P['y'], P['w'], P['h'], (255, 205, 0))
    for j in range(4, P['h'] - 4):
        if ((j - 4) // 2) % 2 == 0: rect(im, P['x'] + 4, P['y'] + j, P['w'] - 8, 1, (255, 230, 41))
    title_text(im, E['title']['cx'], E['title']['y'], title)
    for s, y in zip(body, E['body']['y']): small_text(im, E['body']['cx'], y, s)
    at(im, E['ok_button']); return im
def congrats(p1='SONIC', p2='TAILS'):
    im = bg('bg_congrats'); C = L['congrats']
    x = C['names']['x0']
    for ch in (p1, p2):
        p = piece('name_' + ch.lower()); draw(im, 'name_' + ch.lower(), x, C['names']['bottom'] - p.height); x += p.width + C['names']['gap']
    a1, a2 = piece('art_' + p1.lower()), piece('art_' + p2.lower())
    total = a1.width + C['arts']['gap'] + a2.width
    x = C['arts']['panel_x'] + (426 - C['arts']['panel_x'] - total) // 2
    base = 60 + (180 + max(a1.height, a2.height)) // 2
    for ch, a in ((p1, a1), (p2, a2)):
        draw(im, 'art_' + ch.lower(), x, base - a.height); x += a.width + C['arts']['gap']
    at(im, C['press_start']['box']); at(im, C['press_start']['text']); return im

SCREENS = {
    'vs_host': lambda: vs(0), 'vs_join': lambda: vs(1), 'mode_race': lambda: mode(0), 'mode_story': lambda: mode(1),
    'room_code': lambda: room(), 'room_code_10s': lambda: room(secs=9), 'room_creating': lambda: room(st='creating'),
    'enter_empty': lambda: enter((), 0), 'enter_two': lambda: enter(('star', 'star'), 1),
    'search': lambda: search(), 'error': lambda: error(), 'congrats': lambda: congrats(),
}
if __name__ == '__main__':
    out = sys.argv[1] if len(sys.argv) > 1 else HERE
    for k, f in SCREENS.items(): f().save(os.path.join(out, 'rc_' + k + '.png'))
