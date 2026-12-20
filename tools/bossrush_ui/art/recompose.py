"""Boss Rush screen compositor (reference for the C port).
Only three operations: draw a piece (copy its opaque pixels), draw a caption-font string,
draw a record-digit string. PIL only.  python3 recompose.py [outdir]"""
import json, os, sys
from PIL import Image

HERE = os.path.dirname(os.path.abspath(__file__)) + '/'
M = json.load(open(HERE + 'manifest.json'))
_cache = {}

def piece(name):
    if name not in _cache:
        _cache[name] = Image.open(HERE + M['pieces'][name]['file']).convert('RGBA')
    return _cache[name]

def draw(dst, name, x, y):
    """copy the opaque pixels of a piece (alpha is 0 or 255)"""
    p = piece(name); sp = p.load(); dp = dst.load()
    for j in range(p.height):
        for i in range(p.width):
            r, g, b, a = sp[i, j]
            X, Y = x + i, y + j
            if a and 0 <= X < dst.width and 0 <= Y < dst.height:
                dp[X, Y] = (r, g, b)

def draw_at(dst, p):
    draw(dst, p['piece'], p['x'], p['y'])

def caption_text(dst, x, y, s):
    """caption font: char i at round(x + i*pitch + off) + lead (round = half to even)"""
    f = M['fonts']['caption']
    for i, ch in enumerate(s):
        if ch == ' ': continue
        g = f['glyphs'][ch]
        draw(dst, g['piece'], round(x + i * f['pitch'] + g['off']) + g['lead'], y + g['dy'])

def digit_string(dst, x, y, s, variant, gap=4, merge=False):
    """record digits: glyphs -> flood the enclosed inside -> (merge) -> copy"""
    v = M['fonts']['record_digits']['variants'][variant]
    xs = []; cx = 0; colons = []
    for ch in s:
        if ch == ':':
            cx += gap; xs.append(cx); colons.append(cx); cx += 8 + gap
        else:
            xs.append(cx); cx += 16
    W, H = cx + 1, 15
    layer = [[None] * W for _ in range(H)]
    # 1. glyphs, left to right, opaque pixels only (later glyph wins)
    for ch, gx in zip(s, xs):
        p = piece(v['glyphs'][ch]); sp = p.load()
        for j in range(p.height):
            for i in range(p.width):
                r, g, b, a = sp[i, j]
                if a and gx + i < W: layer[j][gx + i] = (r, g, b)
    # 2. flood: transparent cells not 4-connected to the layer border get the fill colour
    out = [[False] * W for _ in range(H)]
    stack = [(j, i) for j in range(H) for i in (0, W - 1)] + [(j, i) for i in range(W) for j in (0, H - 1)]
    while stack:
        j, i = stack.pop()
        if 0 <= j < H and 0 <= i < W and not out[j][i] and layer[j][i] is None:
            out[j][i] = True
            stack += [(j + 1, i), (j - 1, i), (j, i + 1), (j, i - 1)]
    fill = tuple(v['fill'])
    for j in range(H):
        for i in range(W):
            if layer[j][i] is None and not out[j][i]: layer[j][i] = fill
    # 3. merge: per row, a 1-3px transparent run between two opaque pixels becomes the outline
    #    colour, unless it lies in a colon's zone (colon x - gap .. colon x + 8 + gap)
    if merge:
        oc = tuple(v['outline'])
        near_colon = [False] * W
        for c in colons:
            for i in range(max(0, c - gap), min(W, c + 8 + gap)): near_colon[i] = True
        adds = []
        for j in range(H):
            filled = [i for i in range(W) if layer[j][i] is not None]
            for a, b in zip(filled, filled[1:]):
                if 1 < b - a <= 4 and not any(near_colon[a + 1:b]):
                    adds += [(j, i) for i in range(a + 1, b)]
        for j, i in adds: layer[j][i] = oc
    # 4. copy onto the screen
    dp = dst.load()
    for j in range(H):
        for i in range(W):
            if layer[j][i] is not None and 0 <= x + i < dst.width:
                dp[x + i, y + j] = layer[j][i]

def fmt(cs):
    """centiseconds -> MM:SS:CC, capped at 99:59:99"""
    cs = min(cs, 99 * 6000 + 59 * 100 + 99)
    return '%02d:%02d:%02d' % (cs // 6000, cs // 100 % 60, cs % 100)

def bg(name):
    return piece(name).convert('RGB').copy()

# ---------------------------------------------------------------- screens
def main_screen(sel='start_run', best=None, debug=False):
    L = M['layout']['main']; im = bg('bg_main')
    items = ['start_run', 'record'] + (['sonic_exe'] if debug else [])
    for k in items:
        draw_at(im, L['items'][k + ('_sel' if k == sel else '_unsel')])
    b = L['best']; sh = b['debug_shift_y'] if debug else 0
    draw(im, b['label']['piece'], b['label']['x'], b['label']['y'] + sh)
    if best:
        draw(im, b['medal']['piece'], b['medal']['x'], b['medal']['y'] + sh)
        digit_string(im, b['time']['x'], b['time']['y'] + sh, best, 'white', 4)
    else:
        digit_string(im, b['empty_time']['x'], b['empty_time']['y'] + sh, '--:--:--', 'white', 4)
    return im

def setup_screen(sel=0, char='SONIC', values=None):
    L = M['layout']['setup']; im = bg('bg_setup')
    values = dict(values or {'MODE': 'NORMAL', 'CHANCES': '3', 'RINGS': 'VANILLA'})
    values['CHARACTER'] = char
    for i, row in enumerate(L['rows']):
        st = 'sel' if i == sel else 'unsel'
        draw_at(im, row['bar_' + st]); draw_at(im, row['label_' + st])
        if row['has_value']:
            draw_at(im, L['values'][row['label']][values[row['label']]][st])
            draw_at(im, row['arrow_l_' + st]); draw_at(im, row['arrow_r_' + st])
    c = L['chars'][char]
    for k in ('name', 'art', 'full'): draw_at(im, c[k])
    lab = L['rows'][sel]['label']
    key = 'MODE_' + values['MODE'] if lab == 'MODE' else lab
    for p in L['captions'][key]['lines']: draw_at(im, p)
    return im

def records_screen(recs):
    """recs: list of (time string, character), best first"""
    L = M['layout']['records']; im = bg('bg_records')
    for i, row in enumerate(L['rows']):
        t = recs[i][0] if i < len(recs) else L['empty']
        digit_string(im, row['time']['x'], row['time']['y'], t, 'white', 2)
    if recs: draw_at(im, L['art_no1'][recs[0][1]])
    return im

def win_screen(char='SONIC', rank=1, time='12:48:36', best=None):
    L = M['layout']['win']; im = bg('bg_win')
    draw_at(im, L['names'][char]); draw_at(im, L['arts'][char])
    t = L['time']
    if str(rank) in L['medal']['by_rank']:
        draw(im, L['medal']['by_rank'][str(rank)], L['medal']['x'], L['medal']['y'])
        digit_string(im, t['x_with_medal'], t['y'], time, 'white', 4, merge=True)
    else:
        digit_string(im, t['x_no_medal'], t['y'], time, 'white', 4, merge=True)
    if best is None:
        draw_at(im, L['new_record'])
    else:
        draw_at(im, L['best']['box'])
        caption_text(im, L['best']['text']['x'], L['best']['text']['y'], 'BEST ' + best)
    draw_at(im, L['press_start']['box']); draw_at(im, L['press_start']['text'])
    return im

def lose_screen(char='SONIC', n=5):
    L = M['layout']['lose']; im = bg('bg_lose')
    draw_at(im, L['full'][char])
    t = L['tally']
    digit_string(im, t['x'], t['y'], '%d/9' % n, 'tally', merge=True)
    draw_at(im, L['press_start']['box']); draw_at(im, L['press_start']['text'])
    return im

APPROVED = {
    'main': lambda: main_screen('start_run', '12:48:36'),
    'setup': lambda: setup_screen(0, 'SONIC'),
    'records': lambda: records_screen([('12:48:36', 'SONIC'), ('13:05:72', 'SONIC'), ('14:21:09', 'SONIC'), ('15:57:40', 'SONIC')]),
    'win': lambda: win_screen('SONIC', 1, '12:48:36'),
    'win_best': lambda: win_screen('SONIC', 2, '13:05:72', '12:48:36'),
    'lose_c': lambda: lose_screen('SONIC', 5),
}
EXTRA = [
    ('setup: MODE, Knuckles HARD 1 VANILLA', lambda: setup_screen(1, 'KNUCKLES', {'MODE': 'HARD', 'CHANCES': '1', 'RINGS': 'VANILLA'})),
    ('setup: START, Shadow CUSTOM INFINITE 50', lambda: setup_screen(5, 'SHADOW', {'MODE': 'CUSTOM', 'CHANCES': 'INFINITE', 'RINGS': '50'})),
    ('setup: RINGS, Amy', lambda: setup_screen(3, 'AMY', {'MODE': 'EASY', 'CHANCES': '5', 'RINGS': '50'})),
    ('setup: BACK, Tails', lambda: setup_screen(4, 'TAILS', {'MODE': 'DEADLY', 'CHANCES': '1', 'RINGS': 'NONE'})),
    ('main: RECORD, no best', lambda: main_screen('record', None)),
    ('main: SONIC.EXE shown', lambda: main_screen('start_run', '12:48:36', debug=True)),
    ('records: 3, Tails #1', lambda: records_screen([('11:59:20', 'TAILS'), ('12:48:36', 'SONIC'), ('13:05:72', 'AMY')])),
    ('records: none', lambda: records_screen([])),
    ('win: Knuckles rank 5', lambda: win_screen('KNUCKLES', 5, '16:20:44', '12:48:36')),
    ('lose: Shadow 0/9', lambda: lose_screen('SHADOW', 0)),
    ('lose: Amy 8/9', lambda: lose_screen('AMY', 8)),
]

if __name__ == '__main__':
    out = sys.argv[1] if len(sys.argv) > 1 else HERE
    for k, f in APPROVED.items(): f().save(os.path.join(out, 'rc_' + k + '.png'))
    ims = [f() for _, f in EXTRA]
    cols = 3; rows = (len(ims) + cols - 1) // cols
    sh = Image.new('RGB', (852 * cols, 480 * rows), (40, 40, 40))
    for i, im in enumerate(ims):
        sh.paste(im.resize((852, 480), Image.NEAREST), ((i % cols) * 852, (i // cols) * 480))
    sh.save(os.path.join(out, 'states_sheet.png'))
