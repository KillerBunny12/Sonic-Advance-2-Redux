"""Find every function of the Tiny Chao Garden image and the instructions that belong to it."""
import sys
from decode import Image, decode, BASE

CODE_END = 0x02012510  # first data label (gUnknown_02012510)

# agbcc turns branches longer than +-2KB inside big functions into "bl": their targets are the
# local labels (_0200XXXX) of the disassembly, not functions
import re as _re
LOCAL_LABELS = set()


def load_local_labels(path):
    for m in _re.finditer(r'^_(0200[0-9A-Fa-f]{4}):', open(path).read(), _re.M):
        LOCAL_LABELS.add(int(m.group(1), 16))


class Func:
    def __init__(self, entry, thumb):
        self.entry = entry
        self.thumb = thumb
        self.insns = {}      # addr -> insn
        self.labels = set()  # branch targets inside the function
        self.jumptables = {}  # addr of indirect jump -> list of targets


def in_code(a):
    return BASE <= a < CODE_END


def find_jumptable(img, f, i, order):
    """agbcc switch: ... cmp rX,#N ; bhi default ... lsls ; ldr rT,=table ; adds ; ldr rX,[rX] ; mov pc,rX"""
    # walk back over the previous instructions of this straight-line run
    idx = order.index(i['addr'])
    table = None
    count = None
    for back in range(1, 12):
        if idx - back < 0:
            break
        p = f.insns[order[idx - back]]
        if p['kind'] == 'ldr_lit' and table is None:
            table = img.u32(p['lit'])
        if p['kind'] == 'imm8' and p['op'] == 'cmp' and count is None:
            count = p['imm'] + 1
    if table is None or count is None or not img.has(table, count * 4):
        return None
    return [img.u32(table + k * 4) for k in range(count)]


def walk(img, f, entries_out, known_entries):
    todo = [f.entry]
    seen = set()
    while todo:
        a = todo.pop()
        pcconst = {}  # register -> value set from the pc (adr / add rX, pc, #imm) in this straight run
        while True:
            if a in seen:
                break
            if not in_code(a):
                raise ValueError('function %x runs out of code at %x' % (f.entry, a))
            seen.add(a)
            i = decode(img, a, f.thumb)
            f.insns[a] = i
            k = i['kind']
            nxt = a + i['size']
            uncond = i['cond'] == 'al'
            if k == 'bl':
                tgt = i['target']
                if tgt in LOCAL_LABELS:
                    i['farjump'] = True
                    f.labels.add(tgt)
                    todo.append(tgt)
                    break
                entries_out.add((tgt, f.thumb))
                a = nxt
                continue
            if k == 'b':
                t = i['target']
                if (t, f.thumb) in known_entries and t != f.entry:
                    # tail jump into another function
                    i['tail'] = True
                    if uncond:
                        break
                    a = nxt
                    continue
                f.labels.add(t)
                todo.append(t)
                if uncond:
                    break
                a = nxt
                continue
            if k == 'adr':
                pcconst[i['rd']] = i['val']
            elif k == 'dp' and i['op'] == 'add' and i['rn'] == 15 and 'imm' in i['op2']:
                pcconst[i['rd']] = (a + 8 + i['op2']['imm']) & 0xFFFFFFFF
            elif 'rd' in i and i['kind'] not in ('bx',):
                pcconst.pop(i['rd'], None)
            if k == 'bx':
                if i['rm'] in pcconst:
                    t = pcconst[i['rm']]
                    i['bxconst'] = t
                    entries_out.add((t & ~1, bool(t & 1)))
                if uncond:
                    break
                a = nxt
                continue
            if k == 'pop' and 15 in i['regs']:
                break
            if k == 'ldm' and 15 in i['regs'] and uncond:
                break
            if k == 'hireg' and i['op'] == 'mov' and i['rd'] == 15:
                # mov pc, rX: return (mov pc, lr) or jump table
                if i['rs'] != 14:
                    order = sorted(f.insns)
                    t = find_jumptable(img, f, i, order)
                    if t is not None:
                        f.jumptables[a] = t
                        for x in t:
                            f.labels.add(x)
                            todo.append(x)
                break
            if k == 'dp' and i['rd'] == 15:
                if uncond:
                    break
                a = nxt
                continue
            if k == 'arm_mem' and i['load'] and i['rd'] == 15:
                if uncond:
                    break
                a = nxt
                continue
            if k == 'swi' and i['num'] in (0x00,):
                break
            a = nxt
    return f


def code_pointers(img, funcs):
    """Odd words in literal pools / data that point into the code: THUMB function pointers."""
    out = set()
    lits = set()
    for f in funcs.values():
        for i in f.insns.values():
            if i['kind'] == 'ldr_lit':
                lits.add(i['lit'])
            elif i['kind'] == 'arm_mem' and i['load'] and i['rn'] == 15 and i['imm'] is not None and i['sz'] == 4:
                lits.add(i['addr'] + 8 + (i['imm'] if i['up'] else -i['imm']))
    for la in lits:
        v = img.u32(la)
        if v & 1 and in_code(v & ~1):
            out.add((v & ~1, True))
    # data region words
    for a in range(CODE_END, BASE + len(img.d) - 3, 4):
        v = img.u32(a)
        if v & 1 and in_code(v & ~1) and (v & ~1) >= 0x02000100:
            out.add((v & ~1, True))
    return out


def discover(img, extra=()):
    known = {(0x02000000, False), (0x0200005C, False)} | set(extra)
    funcs = {}
    changed = True
    while changed:
        changed = False
        for e in sorted(known):
            if e in funcs:
                continue
            f = Func(e[0], e[1])
            new = set()
            try:
                walk(img, f, new, known)
            except ValueError as ex:
                print('skip entry %x (%s): %s' % (e[0], 'T' if e[1] else 'A', ex), file=sys.stderr)
                funcs[e] = None
                continue
            funcs[e] = f
            for n in new:
                if n not in known:
                    known.add(n)
                    changed = True
        ptrs = code_pointers(img, {k: v for k, v in funcs.items() if v})
        for p in ptrs:
            if p not in known:
                known.add(p)
                changed = True
    return {k: v for k, v in funcs.items() if v}


if __name__ == '__main__':
    img = Image(open(sys.argv[1], 'rb').read())
    load_local_labels(sys.argv[2])
    fs = discover(img)
    n = sum(len(f.insns) for f in fs.values())
    print('functions', len(fs), 'instructions', n, 'thumb', sum(1 for k in fs if k[1]), 'arm', sum(1 for k in fs if not k[1]))
    kinds = {}
    for f in fs.values():
        for i in f.insns.values():
            kinds[i['kind']] = kinds.get(i['kind'], 0) + 1
    print(sorted(kinds.items(), key=lambda x: -x[1]))
    print('jumptables', sum(len(f.jumptables) for f in fs.values()))
    swis = sorted({i['num'] for f in fs.values() for i in f.insns.values() if i['kind'] == 'swi'})
    print('swi', [hex(s) for s in swis])
