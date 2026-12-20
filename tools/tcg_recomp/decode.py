"""THUMB and ARM (ARMv4T) instruction decoder for the Tiny Chao Garden image.

Each decoded instruction is a dict with at least: addr, size, thumb, kind, and fields used by the emitter.
Only what ARMv4T code can contain is handled; anything unknown raises so it can be added on purpose.
"""
import struct

BASE = 0x02000000


class Image:
    def __init__(self, data):
        self.d = data

    def has(self, a, n=1):
        return BASE <= a and a + n <= BASE + len(self.d)

    def u16(self, a):
        return struct.unpack_from('<H', self.d, a - BASE)[0]

    def u32(self, a):
        return struct.unpack_from('<I', self.d, a - BASE)[0]


COND = ['eq', 'ne', 'cs', 'cc', 'mi', 'pl', 'vs', 'vc', 'hi', 'ls', 'ge', 'lt', 'gt', 'le', 'al', 'nv']


def sx(v, bits):
    m = 1 << (bits - 1)
    return (v & (m - 1)) - (v & m)


def thumb(img, a):
    h = img.u16(a)
    i = {'addr': a, 'size': 2, 'thumb': True, 'raw': h, 'cond': 'al'}
    top3 = h >> 13
    if h >> 11 == 3:  # add/sub
        imm = (h >> 10) & 1
        sub = (h >> 9) & 1
        rn = (h >> 6) & 7
        i.update(kind='addsub', sub=sub, rd=h & 7, rs=(h >> 3) & 7, imm=imm, rn=rn, setf=True)
    elif top3 == 0:  # shift imm
        op = (h >> 11) & 3
        i.update(kind='shift_imm', op=['lsl', 'lsr', 'asr'][op], rd=h & 7, rs=(h >> 3) & 7, amt=(h >> 6) & 31, setf=True)
    elif top3 == 1:  # mov/cmp/add/sub imm8
        op = (h >> 11) & 3
        i.update(kind='imm8', op=['mov', 'cmp', 'add', 'sub'][op], rd=(h >> 8) & 7, imm=h & 0xFF, setf=True)
    elif h >> 10 == 0x10:  # ALU
        op = (h >> 6) & 15
        names = ['and', 'eor', 'lsl', 'lsr', 'asr', 'adc', 'sbc', 'ror', 'tst', 'neg', 'cmp', 'cmn', 'orr', 'mul', 'bic', 'mvn']
        i.update(kind='alu', op=names[op], rd=h & 7, rs=(h >> 3) & 7, setf=True)
    elif h >> 10 == 0x11:  # hi reg / bx
        op = (h >> 8) & 3
        rd = (h & 7) | ((h >> 4) & 8)
        rs = (h >> 3) & 15
        if op == 3:
            i.update(kind='bx', rm=rs)
        else:
            i.update(kind='hireg', op=['add', 'cmp', 'mov'][op], rd=rd, rs=rs)
    elif h >> 11 == 9:  # ldr pc-rel
        i.update(kind='ldr_lit', rd=(h >> 8) & 7, lit=((a + 4) & ~3) + (h & 0xFF) * 4)
    elif h >> 12 == 5:  # reg offset
        rd, rb, ro = h & 7, (h >> 3) & 7, (h >> 6) & 7
        if not (h >> 9) & 1:
            L, B = (h >> 11) & 1, (h >> 10) & 1
            i.update(kind='mem_reg', load=L, sz=1 if B else 4, signed=False, rd=rd, rb=rb, ro=ro)
        else:
            H, S = (h >> 11) & 1, (h >> 10) & 1
            # 00 strh, 01 ldrh(H=1 S=0)? encoding: S H : 0 0 strh, 0 1 ldrh, 1 0 ldsb, 1 1 ldsh
            if not S and not H:
                i.update(kind='mem_reg', load=0, sz=2, signed=False, rd=rd, rb=rb, ro=ro)
            elif not S and H:
                i.update(kind='mem_reg', load=1, sz=2, signed=False, rd=rd, rb=rb, ro=ro)
            elif S and not H:
                i.update(kind='mem_reg', load=1, sz=1, signed=True, rd=rd, rb=rb, ro=ro)
            else:
                i.update(kind='mem_reg', load=1, sz=2, signed=True, rd=rd, rb=rb, ro=ro)
    elif top3 == 3:  # ldr/str imm
        B, L = (h >> 12) & 1, (h >> 11) & 1
        off = ((h >> 6) & 31) * (1 if B else 4)
        i.update(kind='mem_imm', load=L, sz=1 if B else 4, signed=False, rd=h & 7, rb=(h >> 3) & 7, off=off)
    elif h >> 12 == 8:  # ldrh/strh imm
        i.update(kind='mem_imm', load=(h >> 11) & 1, sz=2, signed=False, rd=h & 7, rb=(h >> 3) & 7, off=((h >> 6) & 31) * 2)
    elif h >> 12 == 9:  # sp-rel
        i.update(kind='mem_imm', load=(h >> 11) & 1, sz=4, signed=False, rd=(h >> 8) & 7, rb=13, off=(h & 0xFF) * 4)
    elif h >> 12 == 10:  # add rd, pc/sp
        sp = (h >> 11) & 1
        if sp:
            i.update(kind='add_sp', rd=(h >> 8) & 7, imm=(h & 0xFF) * 4)
        else:
            i.update(kind='adr', rd=(h >> 8) & 7, val=((a + 4) & ~3) + (h & 0xFF) * 4)
    elif h >> 8 == 0xB0:
        v = (h & 0x7F) * 4
        i.update(kind='sp_adj', imm=-v if h & 0x80 else v)
    elif h >> 12 == 11 and (h >> 9) & 3 == 2:  # push/pop
        L, R = (h >> 11) & 1, (h >> 8) & 1
        regs = [r for r in range(8) if h & (1 << r)]
        if R:
            regs.append(15 if L else 14)
        i.update(kind='pop' if L else 'push', regs=regs)
    elif h >> 12 == 12:  # ldmia/stmia
        regs = [r for r in range(8) if h & (1 << r)]
        i.update(kind='ldm' if (h >> 11) & 1 else 'stm', rb=(h >> 8) & 7, regs=regs, wb=True, mode='ia')
    elif h >> 12 == 13:
        c = (h >> 8) & 15
        if c == 15:
            i.update(kind='swi', num=h & 0xFF)
        elif c == 14:
            raise ValueError('undefined thumb cond 14 at %x' % a)
        else:
            i.update(kind='b', cond=COND[c], target=a + 4 + sx(h & 0xFF, 8) * 2)
    elif h >> 11 == 0x1C:
        i.update(kind='b', target=a + 4 + sx(h & 0x7FF, 11) * 2)
    elif h >> 11 == 0x1E:  # bl prefix
        lo = img.u16(a + 2)
        if lo >> 11 != 0x1F:
            raise ValueError('bad bl pair at %x' % a)
        off = (sx(h & 0x7FF, 11) << 12) | ((lo & 0x7FF) << 1)
        i.update(kind='bl', size=4, target=(a + 4 + off) & 0xFFFFFFFF)
    else:
        raise ValueError('unknown thumb %04x at %x' % (h, a))
    return i


def arm(img, a):
    w = img.u32(a)
    i = {'addr': a, 'size': 4, 'thumb': False, 'raw': w, 'cond': COND[w >> 28]}
    if (w & 0x0FFFFFF0) == 0x012FFF10:
        i.update(kind='bx', rm=w & 15)
    elif (w >> 25) & 7 == 5:  # b/bl
        off = sx(w & 0xFFFFFF, 24) * 4
        i.update(kind='bl' if (w >> 24) & 1 else 'b', target=(a + 8 + off) & 0xFFFFFFFF)
    elif (w >> 24) & 15 == 15:
        i.update(kind='swi', num=(w >> 16) & 0xFF)
    elif (w & 0x0FC000F0) == 0x00000090:  # mul/mla
        i.update(kind='mul', acc=(w >> 21) & 1, setf=(w >> 20) & 1, rd=(w >> 16) & 15, rn=(w >> 12) & 15, rs=(w >> 8) & 15, rm=w & 15)
    elif (w & 0x0F8000F0) == 0x00800090:  # long multiply
        i.update(kind='mull', signed=(w >> 22) & 1, acc=(w >> 21) & 1, setf=(w >> 20) & 1, rdhi=(w >> 16) & 15, rdlo=(w >> 12) & 15, rs=(w >> 8) & 15, rm=w & 15)
    elif (w & 0x0FB00FF0) == 0x01000090:
        i.update(kind='swp', byte=(w >> 22) & 1, rn=(w >> 16) & 15, rd=(w >> 12) & 15, rm=w & 15)
    elif (w & 0x0E000090) == 0x00000090:  # halfword / signed transfers
        P, U, I, W, L = (w >> 24) & 1, (w >> 23) & 1, (w >> 22) & 1, (w >> 21) & 1, (w >> 20) & 1
        S, H = (w >> 6) & 1, (w >> 5) & 1
        off = ((w >> 4) & 0xF0) | (w & 15) if I else None
        sz = 2 if H else 1
        i.update(kind='arm_mem', load=L, sz=sz, signed=bool(S), rn=(w >> 16) & 15, rd=(w >> 12) & 15, pre=P, up=U, wb=W or not P,
                 imm=off, rm=None if I else (w & 15), shift=None)
    elif (w & 0x0FBF0FFF) == 0x010F0000:
        i.update(kind='mrs', spsr=(w >> 22) & 1, rd=(w >> 12) & 15)
    elif (w & 0x0DB0F000) == 0x0120F000:
        imm = (w >> 25) & 1
        if imm:
            v = w & 0xFF
            r = ((w >> 8) & 15) * 2
            v = ((v >> r) | (v << (32 - r))) & 0xFFFFFFFF
            i.update(kind='msr', spsr=(w >> 22) & 1, mask=(w >> 16) & 15, imm=v, rm=None)
        else:
            i.update(kind='msr', spsr=(w >> 22) & 1, mask=(w >> 16) & 15, imm=None, rm=w & 15)
    elif (w >> 26) & 3 == 0:  # data processing
        I = (w >> 25) & 1
        op = ['and', 'eor', 'sub', 'rsb', 'add', 'adc', 'sbc', 'rsc', 'tst', 'teq', 'cmp', 'cmn', 'orr', 'mov', 'bic', 'mvn'][(w >> 21) & 15]
        if I:
            v = w & 0xFF
            r = ((w >> 8) & 15) * 2
            val = ((v >> r) | (v << (32 - r))) & 0xFFFFFFFF if r else v
            op2 = {'imm': val, 'rot': r}
        else:
            op2 = {'rm': w & 15, 'stype': ['lsl', 'lsr', 'asr', 'ror'][(w >> 5) & 3]}
            if (w >> 4) & 1:
                op2['rs'] = (w >> 8) & 15
            else:
                op2['amt'] = (w >> 7) & 31
        i.update(kind='dp', op=op, setf=(w >> 20) & 1, rn=(w >> 16) & 15, rd=(w >> 12) & 15, op2=op2)
    elif (w >> 26) & 3 == 1:  # ldr/str
        I, P, U, B, W, L = (w >> 25) & 1, (w >> 24) & 1, (w >> 23) & 1, (w >> 22) & 1, (w >> 21) & 1, (w >> 20) & 1
        if I:
            shift = {'rm': w & 15, 'stype': ['lsl', 'lsr', 'asr', 'ror'][(w >> 5) & 3], 'amt': (w >> 7) & 31}
            i.update(kind='arm_mem', load=L, sz=1 if B else 4, signed=False, rn=(w >> 16) & 15, rd=(w >> 12) & 15, pre=P, up=U,
                     wb=W or not P, imm=None, rm=w & 15, shift=shift)
        else:
            i.update(kind='arm_mem', load=L, sz=1 if B else 4, signed=False, rn=(w >> 16) & 15, rd=(w >> 12) & 15, pre=P, up=U,
                     wb=W or not P, imm=w & 0xFFF, rm=None, shift=None)
    elif (w >> 25) & 7 == 4:  # ldm/stm
        P, U, S, W, L = (w >> 24) & 1, (w >> 23) & 1, (w >> 22) & 1, (w >> 21) & 1, (w >> 20) & 1
        regs = [r for r in range(16) if w & (1 << r)]
        mode = ('ib' if P else 'ia') if U else ('db' if P else 'da')
        i.update(kind='ldm' if L else 'stm', rb=(w >> 16) & 15, regs=regs, wb=W, mode=mode, user=S)
    else:
        raise ValueError('unknown arm %08x at %x' % (w, a))
    return i


def decode(img, a, is_thumb):
    return thumb(img, a) if is_thumb else arm(img, a)
