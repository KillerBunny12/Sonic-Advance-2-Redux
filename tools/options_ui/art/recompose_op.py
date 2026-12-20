"""Options screen compositor (reference for the C port). PIL only.
Operations: draw a piece (copy opaque pixels), fill a row of pixels, draw text (glyph pieces,
blended with the stated rule).   python3 recompose_op.py [outdir]"""
import json, os, sys
from PIL import Image

HERE = os.path.dirname(os.path.abspath(__file__)) + '/'
M = json.load(open(HERE + 'manifest.json'))
LV = [(v * 255) // 31 for v in range(32)]
_cache = {}

def piece(name):
    if name not in _cache:
        _cache[name] = Image.open(HERE + M['pieces'][name]['file']).convert('RGBA')
    return _cache[name]

def draw(dst, name, x, y):
    p = piece(name); sp = p.load(); dp = dst.load()
    for j in range(p.height):
        for i in range(p.width):
            r, g, b, a = sp[i, j]
            if a and 0 <= x + i < dst.width and 0 <= y + j < dst.height:
                dp[x + i, y + j] = (r, g, b)

def snap(v):
    """nearest 5-bit level (ties -> the lower level)"""
    best = 0
    for k in range(32):
        if abs(LV[k] - v) < abs(LV[best] - v): best = k
    return LV[best]

def fill_row(dst, x, y, w, col):
    dp = dst.load()
    for i in range(max(0, x), min(dst.width, x + w)): dp[i, y] = tuple(col)

def slant_bar(dst, x, y, w, col):
    """option bar, 12 rows; row j is w - 3 + (11 - j) * 3 // 12 + 1 wide"""
    for j in range(12): fill_row(dst, x, y + j, w - 3 + (11 - j) * 3 // 12 + 1, col)

def tag(dst, x, y, w, col):
    """value tag / tab shape, 12 rows; row j starts (11 - j) * 3 // 12 px right of x"""
    for j in range(12): fill_row(dst, x + (11 - j) * 3 // 12, y + j, w, col)

def rnd(v):
    """round half to even (Python round)"""
    return round(v)

def text(dst, font, gset, x, y, s):
    """glyph i at round(x + i * pitch + off); every glyph pixel is a blend:
    q = ramp[pixel colour]; dst = snap(dst * (1 - q) + ink * q) per channel"""
    f = M['fonts'][font]; st = f['sets'][gset]
    ink = st['ink']; ramp = {tuple(k): q for k, q in st['ramp']}
    dp = dst.load()
    for i, ch in enumerate(s.upper()):
        if ch == ' ' or ch not in f['glyphs']: continue
        g = f['glyphs'][ch]
        gx = rnd(x + i * f['pitch'] + g['off'])
        p = piece(st['prefix'] + g['id']); sp = p.load()
        for j in range(p.height):
            for k in range(p.width):
                r, gg, b, a = sp[k, j]
                X, Y = gx + k, y + j
                if a and 0 <= X < dst.width and 0 <= Y < dst.height:
                    q = ramp[(r, gg, b)]
                    d = dp[X, Y]
                    dp[X, Y] = tuple(snap(d[c] * (1 - q) + ink[c] * q) for c in range(3))

def width(font, s):
    return rnd(len(s) * M['fonts'][font]['pitch'])

def split_help(s, n=37):
    """1 line if it fits; else the most even 2-line split; else the most even 3-line split"""
    if len(s) <= n: return [s]
    w = s.split(); best = None
    for k in range(1, len(w)):
        a, b = ' '.join(w[:k]), ' '.join(w[k:])
        if len(a) <= n and len(b) <= n:
            m = max(len(a), len(b))
            if best is None or m < best[0]: best = (m, [a, b])
    if best: return best[1]
    for k in range(1, len(w)):
        for l in range(k + 1, len(w)):
            ls = [' '.join(w[:k]), ' '.join(w[k:l]), ' '.join(w[l:])]
            if all(len(t) <= n for t in ls):
                m = max(len(t) for t in ls)
                if best is None or m < best[0]: best = (m, ls)
    return best[1]

def page(tabs, cur, rows, sel, help_text, capture=None):
    """rows: [label, value or None, changes_with_left_right]; value '' = unbound -> '--'"""
    L = M['layout']; im = piece('bg_options').convert('RGB').copy()
    # tab column
    T = L['tabs']
    for i, t in enumerate(tabs):
        y = T['y0'] + i * T['pitch']
        if i == cur:
            tag(im, 0, y, T['w'] + T['cur_extra'], T['cur_col']); text(im, 'row', 'tab_sel', T['text_x'], y + 1, t)
        else:
            tag(im, 0, y, T['w'], T['col']); text(im, 'row', 'tab_unsel', T['text_x'], y + 1, t)
    draw(im, 'icon_L', T['icon_x'], T['y0'] - 13)
    draw(im, 'icon_R', T['icon_x'], T['y0'] + len(tabs) * T['pitch'] + 1)
    # rows
    R = L['rows']; n = len(rows)
    P = min(R['max_pitch'], R['band'] // n)
    vals = [(r[1] or '--').upper() for r in rows if r[1] is not None]
    tagw = max([width('row', v) for v in vals] + [R['tag_min_text']]) + R['tag_pad']
    for i, (lab, val, changes) in enumerate(rows):
        y = R['y0'] + i * P; s = i == sel
        bx = R['x0'] - (R['sel_shift'] if s else 0)
        slant_bar(im, bx, y, R['x1'] - bx, R['sel_col'] if s else R['col'])
        text(im, 'row', 'label_sel' if s else 'label_unsel', bx + 8, y + 1, lab)
        if val is not None:
            if capture == i:
                v = M['layout']['capture_text']; w = max(tagw, width('row', v) + R['tag_pad'])
                tx = R['x1'] - w; tag(im, tx, y, w, (255, 255, 255))
                text(im, 'row', 'value_capture', tx + 2 + (w - width('row', v)) // 2, y + 1, v)
                continue
            v = (val or '--').upper(); tx = R['x1'] - tagw
            tag(im, tx, y, tagw, (255, 255, 255) if s else R['tag_col'])
            text(im, 'row', 'value_sel' if s else 'value_unsel', tx + 2 + (tagw - width('row', v)) // 2, y + 1, v)
            if s and changes:
                draw(im, 'arrow_l', tx + 3, y); draw(im, 'arrow_r', tx + tagw - 9, y)
    # help
    H = L['help']; lines = split_help(help_text)
    box = H['box3'] if len(lines) == 3 else H['box12']
    draw(im, box['piece'], box['x'], box['y'])
    for i, s in enumerate(lines):
        ty = box['y'] + (box['h'] - len(lines) * 15) // 2 + i * 15 - 1
        text(im, 'caption', 'caption', box['x'] + (box['w'] - width('caption', s)) // 2, ty, s)
    return im

TABS7 = ['VANILLA', 'DISPLAY', 'SOUND', 'GAMEPLAY', 'HUD', 'CONTROLS', 'DEBUG']
APPROVED = {
 'vanilla': lambda: page(TABS7, 0, [['PLAYER DATA', 'David', False], ['LEVEL', 'NORMAL', True], ['TIME UP', 'ON', True],
                                    ['SOUND TEST', None, False], ['DELETE GAME DATA', None, False], ['END', None, False]],
                         0, 'CHANGE YOUR NAME AND SEE YOUR RECORDS.'),
 'display': lambda: page(TABS7, 1, [['FULLSCREEN', 'OFF', True], ['WINDOW SIZE', '3X', True], ['SCALING', 'PIXEL PERFECT', True],
                                    ['INTEGER SCALE', 'OFF', True], ['VSYNC', 'ON', True], ['SCANLINES', 'OFF', True],
                                    ['LCD GRID', 'OFF', True], ['COLOR', 'ORIGINAL', True], ['RESET DISPLAY', None, False]],
                         0, 'ALT+ENTER ALSO TOGGLES THIS.'),
 'controls': lambda: page(TABS7, 5, [['DEVICE', 'KEYBOARD', True]] + [[l, v, False] for l, v in [
                          ('A (JUMP)', 'C'), ('B (ATTACK)', 'X'), ('START', 'RETURN'), ('SELECT', ''), ('L (BOOST)', 'S'),
                          ('R (PEEL OUT/TRICK)', 'D'), ('UP', 'UP'), ('DOWN', 'DOWN'), ('LEFT', 'LEFT'), ('RIGHT', 'RIGHT')]],
                          1, 'LEFT AND RIGHT SWITCH BETWEEN SETTING THE KEYBOARD AND THE GAMEPAD.'),
 'gameplay': lambda: page(TABS7, 3, [['DROP DASH', 'OFF', True], ['PEEL OUT', 'OFF', True], ['BOOST', 'OFF', True],
                                     ['BOOST SPEED', 'FAST', True], ['SPECIAL RINGS', '7', True], ['RESET GAMEPLAY', None, False]],
                          0, 'SONIC ONLY. JUMP, PRESS JUMP AGAIN AND HOLD IT, THEN LAND.'),
}
EXTRA = [
 lambda: page(TABS7, 2, [['MASTER VOLUME', '200%', True], ['MUSIC VOLUME', '100%', True], ['SFX VOLUME', '100%', True],
                         ['MUTE IN BACKGROUND', 'OFF', True], ['RESET SOUND', None, False]],
              0, 'OVERALL GAME VOLUME. ABOVE 100% BOOSTS A QUIET MIX.'),
 lambda: page(TABS7, 4, [['GAUGE SIDE', 'LEFT', True], ['SPEEDOMETER', 'OFF', True], ['SPEED UNITS', 'KM/H', True],
                         ['SPEEDO POSITION', 'BOTTOM RIGHT', True]], 3, 'WHERE THE SPEEDOMETER SITS ON THE SCREEN.'),
 lambda: page(TABS7, 6, [['POSITION INFO', 'OFF', True], ['INVINCIBILITY', 'OFF', True], ['INSTA KILL BOSS', 'OFF', True],
                         ['UNLOCK EVERYTHING', None, False], ['SELECT STAGE', None, False], ['SCENE VIEWER', None, False],
                         ['LOAD MP', None, False], ['ANIMATION VIEWER', None, False], ['RESET DEBUG', None, False]],
              3, 'ALL CHARACTERS, ZONES AND CHAOS EMERALDS. SAVES RIGHT AWAY.'),
 lambda: page(TABS7, 5, [['DEVICE', 'KEYBOARD', True]] + [[l, v, False] for l, v in [
                  ('A (JUMP)', 'C'), ('B (ATTACK)', 'X'), ('START', 'RETURN'), ('SELECT', ''), ('L (BOOST)', 'S'),
                  ('R (PEEL OUT/TRICK)', 'D'), ('UP', 'UP'), ('DOWN', 'DOWN'), ('LEFT', 'LEFT'), ('RIGHT', 'RIGHT')]]
                  + [['RESET TO DEFAULTS', None, False]],
              2, 'SHOWS THE SONIC.EXE BUTTON IN THE BOSS RUSH MENU (OFF BY DEFAULT). ON SHOWS IT.', capture=2),
 lambda: page(TABS7[:6], 0, [['PLAYER DATA', 'Sonic-2', False], ['LEVEL', 'EASY', True], ['TIME UP', 'OFF', True],
                             ['SOUND TEST', None, False], ['DELETE GAME DATA', None, False], ['END', None, False]],
              2, 'ON: A LIFE IS LOST AT 10 MINUTES IN A STAGE.'),
]

if __name__ == '__main__':
    out = sys.argv[1] if len(sys.argv) > 1 else HERE
    for k, f in APPROVED.items(): f().save(os.path.join(out, 'rc_' + k + '.png'))
    ims = [f() for f in EXTRA]
    sh = Image.new('RGB', (852 * 3, 480 * 2), (40, 40, 40))
    for i, im in enumerate(ims):
        sh.paste(im.resize((852, 480), Image.NEAREST), ((i % 3) * 852, (i // 3) * 480))
    sh.save(os.path.join(out, 'states_sheet.png'))
