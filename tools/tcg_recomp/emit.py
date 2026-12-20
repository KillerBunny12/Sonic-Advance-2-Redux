import os
"""Write every discovered Tiny Chao Garden function as C.

The generated code works on the program's own registers (R[0..15]) and its own GBA address space
(tcg_rd8/16/32, tcg_wr8/16/32 in tcg_rt.c), so the program's data tables, which hold GBA addresses,
stay valid as they are.
"""
import sys
from decode import Image
import discover as D

COND_C = {
    'eq': 'fz', 'ne': '!fz', 'cs': 'fc', 'cc': '!fc', 'mi': 'fn', 'pl': '!fn', 'vs': 'fv', 'vc': '!fv',
    'hi': '(fc && !fz)', 'ls': '(!fc || fz)', 'ge': '(fn == fv)', 'lt': '(fn != fv)', 'gt': '(!fz && fn == fv)',
    'le': '(fz || fn != fv)', 'al': '1',
}


def fname(addr, thumb):
    return 'F_%s_%08X' % ('T' if thumb else 'A', addr)


class Emitter:
    def __init__(self, img, funcs):
        self.img = img
        self.funcs = funcs
        self.entries = set(funcs.keys())

    def reg(self, r, i):
        if r == 15:
            return '0x%08Xu' % ((i['addr'] + (4 if i['thumb'] else 8)) & 0xFFFFFFFF)
        return 'R[%d]' % r

    # --- flags helpers (results go to t) ---
    def nz(self, e):
        return 'fn = (%s) >> 31; fz = (%s) == 0;' % (e, e)

    def add_flags(self, a, b, carry='0'):
        return ('{ u32 a_ = %s, b_ = %s; u64 w_ = (u64)a_ + b_ + %s; t = (u32)w_; fc = (u32)(w_ >> 32); '
                'fv = ((~(a_ ^ b_)) & (a_ ^ t)) >> 31; fn = t >> 31; fz = t == 0; }' % (a, b, carry))

    def sub_flags(self, a, b, carry='1'):
        # a - b - !carry
        return ('{ u32 a_ = %s, b_ = %s; u64 w_ = (u64)a_ + (u32)~b_ + %s; t = (u32)w_; fc = (u32)(w_ >> 32); '
                'fv = ((a_ ^ b_) & (a_ ^ t)) >> 31; fn = t >> 31; fz = t == 0; }' % (a, b, carry))

    def goto_or_call(self, f, i, target, thumb):
        """Unconditional transfer to a constant address."""
        if target in f.labels or target == f.entry and (target, thumb) == (f.entry, f.thumb):
            back = target <= i['addr']
            return ('POLL(); ' if back else '') + 'goto L_%08X;' % target
        if (target, thumb) in self.entries:
            return '%s(); return;' % fname(target, thumb)
        return 'tcg_jump(0x%08Xu); return;' % (target | (1 if thumb else 0))

    def indirect(self, f, i, expr):
        """Jump to a computed address: return, local jump table entry, or tail call."""
        out = ['{ u32 d_ = %s;' % expr]
        out.append(' if (((d_ ^ ret_) & ~1u) == 0) return;')
        jt = f.jumptables.get(i['addr'])
        if jt:
            out.append(' switch (d_ & ~1u) {')
            for t in sorted(set(jt)):
                out.append('  case 0x%08Xu: goto L_%08X;' % (t & ~1, t & ~1))
            out.append(' }')
        out.append(' tcg_jump(d_); return; }')
        return ''.join(out)

    def shifter(self, i, op2, setc):
        """ARM operand 2 -> (C expression for value, C statements computing shifter carry into sc_)."""
        if 'imm' in op2:
            v = op2['imm']
            if setc and op2['rot']:
                return '0x%08Xu' % v, 'sc_ = %d;' % (v >> 31)
            return '0x%08Xu' % v, 'sc_ = fc;'
        rm = self.reg(op2['rm'], i) if op2['rm'] != 15 else '0x%08Xu' % ((i['addr'] + (12 if 'rs' in op2 else 8)) & 0xFFFFFFFF)
        st = op2['stype']
        if 'rs' in op2:
            return 'arm_shift_reg_%s(%s, R[%d] & 0xFF, &sc_, fc)' % (st, rm, op2['rs']), ''
        amt = op2['amt']
        if st == 'lsl':
            if amt == 0:
                return rm, 'sc_ = fc;'
            return '(%s << %d)' % (rm, amt), 'sc_ = (%s >> %d) & 1;' % (rm, 32 - amt)
        if st == 'lsr':
            if amt == 0:
                return '0u', 'sc_ = %s >> 31;' % rm
            return '(%s >> %d)' % (rm, amt), 'sc_ = (%s >> %d) & 1;' % (rm, amt - 1)
        if st == 'asr':
            if amt == 0:
                return '(u32)((s32)%s >> 31)' % rm, 'sc_ = %s >> 31;' % rm
            return '(u32)((s32)%s >> %d)' % (rm, amt), 'sc_ = (%s >> %d) & 1;' % (rm, amt - 1)
        if st == 'ror':
            if amt == 0:  # rrx
                return '((%s >> 1) | (fc << 31))' % rm, 'sc_ = %s & 1;' % rm
            return '((%s >> %d) | (%s << %d))' % (rm, amt, rm, 32 - amt), 'sc_ = (%s >> %d) & 1;' % (rm, amt - 1)
        raise ValueError(st)

    def mem_load(self, sz, signed, addr):
        if sz == 4:
            return 'tcg_rd32r(%s)' % addr
        if sz == 2:
            return '(u32)(s32)(s16)tcg_rd16(%s)' % addr if signed else 'tcg_rd16(%s)' % addr
        return '(u32)(s32)(s8)tcg_rd8(%s)' % addr if signed else 'tcg_rd8(%s)' % addr

    def mem_store(self, sz, addr, val):
        return 'tcg_wr%d(%s, %s);' % (sz * 8, addr, val)

    def thumb_insn(self, f, i):
        k = i['kind']
        a = i['addr']
        R = lambda r: self.reg(r, i)
        nxt = a + i['size']
        if k == 'shift_imm':
            rd, rs, amt, op = i['rd'], i['rs'], i['amt'], i['op']
            if op == 'lsl':
                if amt == 0:
                    return 'R[%d] = %s; %s' % (rd, R(rs), self.nz('R[%d]' % rd))
                return 'fc = (%s >> %d) & 1; R[%d] = %s << %d; %s' % (R(rs), 32 - amt, rd, R(rs), amt, self.nz('R[%d]' % rd))
            if op == 'lsr':
                if amt == 0:
                    return 'fc = %s >> 31; R[%d] = 0; fn = 0; fz = 1;' % (R(rs), rd)
                return 'fc = (%s >> %d) & 1; R[%d] = %s >> %d; %s' % (R(rs), amt - 1, rd, R(rs), amt, self.nz('R[%d]' % rd))
            if amt == 0:
                return 'fc = %s >> 31; R[%d] = (u32)((s32)%s >> 31); %s' % (R(rs), rd, R(rs), self.nz('R[%d]' % rd))
            return 'fc = (%s >> %d) & 1; R[%d] = (u32)((s32)%s >> %d); %s' % (R(rs), amt - 1, rd, R(rs), amt, self.nz('R[%d]' % rd))
        if k == 'addsub':
            b = '%du' % i['rn'] if i['imm'] else R(i['rn'])
            fl = self.sub_flags(R(i['rs']), b) if i['sub'] else self.add_flags(R(i['rs']), b)
            return '%s R[%d] = t;' % (fl, i['rd'])
        if k == 'imm8':
            rd, imm, op = i['rd'], i['imm'], i['op']
            if op == 'mov':
                return 'R[%d] = %du; fn = 0; fz = %d;' % (rd, imm, 1 if imm == 0 else 0)
            if op == 'cmp':
                return self.sub_flags(R(rd), '%du' % imm)
            if op == 'add':
                return '%s R[%d] = t;' % (self.add_flags(R(rd), '%du' % imm), rd)
            return '%s R[%d] = t;' % (self.sub_flags(R(rd), '%du' % imm), rd)
        if k == 'alu':
            rd, rs, op = i['rd'], i['rs'], i['op']
            d, s = 'R[%d]' % rd, 'R[%d]' % rs
            if op in ('and', 'eor', 'orr', 'bic'):
                e = {'and': '%s & %s', 'eor': '%s ^ %s', 'orr': '%s | %s', 'bic': '%s & ~%s'}[op] % (d, s)
                return '%s = %s; %s' % (d, e, self.nz(d))
            if op == 'mvn':
                return '%s = ~%s; %s' % (d, s, self.nz(d))
            if op == 'tst':
                return 't = %s & %s; %s' % (d, s, self.nz('t'))
            if op in ('lsl', 'lsr', 'asr', 'ror'):
                return '%s = thumb_shift_%s(%s, %s & 0xFF, &fc); %s' % (d, op, d, s, self.nz(d))
            if op == 'adc':
                return '%s %s = t;' % (self.add_flags(d, s, 'fc'), d)
            if op == 'sbc':
                return '%s %s = t;' % (self.sub_flags(d, s, 'fc'), d)
            if op == 'neg':
                return '%s %s = t;' % (self.sub_flags('0u', s), d)
            if op == 'cmp':
                return self.sub_flags(d, s)
            if op == 'cmn':
                return self.add_flags(d, s)
            if op == 'mul':
                return '%s = %s * %s; %s' % (d, d, s, self.nz(d))
        if k == 'hireg':
            rd, rs, op = i['rd'], i['rs'], i['op']
            if op == 'cmp':
                return self.sub_flags(R(rd), R(rs))
            if op == 'add':
                if rd == 15:
                    return self.indirect(f, i, '%s + %s' % (R(15), R(rs)))
                return 'R[%d] = %s + %s;' % (rd, R(rd), R(rs))
            if op == 'mov':
                if rd == 15:
                    return self.indirect(f, i, R(rs))
                return 'R[%d] = %s;' % (rd, R(rs))
        if k == 'bx':
            if 'bxconst' in i:
                t = i['bxconst']
                return self.goto_or_call(f, i, t & ~1, bool(t & 1))
            return self.indirect(f, i, R(i['rm']))
        if k == 'ldr_lit':
            return 'R[%d] = 0x%08Xu;' % (i['rd'], self.LIT_OVERRIDE.get(i['lit'], self.img.u32(i['lit'])))
        if k == 'mem_reg':
            addr = '%s + %s' % (R(i['rb']), R(i['ro']))
            if i['load']:
                return 'R[%d] = %s;' % (i['rd'], self.mem_load(i['sz'], i['signed'], addr))
            return self.mem_store(i['sz'], addr, R(i['rd']))
        if k == 'mem_imm':
            addr = '%s + %du' % (R(i['rb']), i['off'])
            if i['load']:
                return 'R[%d] = %s;' % (i['rd'], self.mem_load(i['sz'], False, addr))
            return self.mem_store(i['sz'], addr, R(i['rd']))
        if k == 'add_sp':
            return 'R[%d] = R[13] + %du;' % (i['rd'], i['imm'])
        if k == 'adr':
            return 'R[%d] = 0x%08Xu;' % (i['rd'], i['val'])
        if k == 'sp_adj':
            return 'R[13] += (u32)%d;' % i['imm']
        if k == 'push':
            regs = i['regs']
            out = ['R[13] -= %du;' % (4 * len(regs))]
            for n, r in enumerate(regs):
                out.append('tcg_wr32(R[13] + %du, R[%d]);' % (4 * n, r))
            return ' '.join(out)
        if k == 'pop':
            regs = i['regs']
            out = []
            for n, r in enumerate(regs):
                if r == 15:
                    out.append('t = tcg_rd32(R[13] + %du);' % (4 * n))
                else:
                    out.append('R[%d] = tcg_rd32(R[13] + %du);' % (r, 4 * n))
            out.append('R[13] += %du;' % (4 * len(regs)))
            if 15 in regs:
                out.append(self.indirect(f, i, 't'))
            return ' '.join(out)
        if k in ('ldm', 'stm'):
            rb, regs = i['rb'], i['regs']
            out = ['{ u32 p_ = R[%d];' % rb]
            for r in regs:
                if k == 'ldm':
                    out.append(' R[%d] = tcg_rd32(p_); p_ += 4;' % r)
                else:
                    out.append(' tcg_wr32(p_, R[%d]); p_ += 4;' % r)
            if not (k == 'ldm' and rb in regs):
                out.append(' R[%d] = p_;' % rb)
            out.append(' }')
            return ''.join(out)
        if k == 'b':
            t = i['target']
            if i.get('tail'):
                body = self.goto_or_call(f, i, t, True)
            else:
                body = ('POLL(); ' if t <= a else '') + 'goto L_%08X;' % t
            if i['cond'] == 'al':
                return body
            return 'if (%s) { %s }' % (COND_C[i['cond']], body)
        if k == 'bl':
            t = i['target']
            if i.get('farjump'):
                return 'R[14] = 0x%08Xu; %sgoto L_%08X;' % (nxt | 1, 'POLL(); ' if t <= a else '', t)
            if (t, True) in self.entries:
                return 'R[14] = 0x%08Xu; %s(); TCG_RETURNED(0x%08Xu);' % (nxt | 1, fname(t, True), nxt)
            return 'R[14] = 0x%08Xu; tcg_call(0x%08Xu); TCG_RETURNED(0x%08Xu);' % (nxt | 1, t | 1, nxt)
        if k == 'swi':
            return 'tcg_swi(%d);' % i['num']
        raise ValueError('thumb kind %s at %x' % (k, a))

    def arm_insn(self, f, i):
        k = i['kind']
        a = i['addr']
        R = lambda r: self.reg(r, i)
        nxt = a + 4
        if k == 'dp':
            op, rd, rn, setf = i['op'], i['rd'], i['rn'], i['setf']
            val, carry = self.shifter(i, i['op2'], setf and op in ('and', 'eor', 'tst', 'teq', 'orr', 'mov', 'bic', 'mvn'))
            pre = 'u32 sc_ = fc; ' + (carry + ' ' if carry and setf else '')
            if 'arm_shift_reg' in val and not setf:
                pre = 'u32 sc_ = fc; '
            n = R(rn)
            logic = {'and': '%s & o_', 'eor': '%s ^ o_', 'orr': '%s | o_', 'bic': '%s & ~o_', 'mov': 'o_', 'mvn': '~o_'}
            body = ['{ %s u32 o_ = %s;' % (pre, val)]
            if op in logic:
                body.append(' t = %s;' % (logic[op] % n if '%s' in logic[op] else logic[op]))
                if setf:
                    body.append(' fc = sc_; %s' % self.nz('t'))
            elif op in ('tst', 'teq'):
                body.append(' t = %s %s o_; fc = sc_; %s' % (n, '&' if op == 'tst' else '^', self.nz('t')))
            elif op in ('add', 'adc', 'cmn'):
                c = 'fc' if op == 'adc' else '0'
                if setf or op == 'cmn':
                    body.append(' ' + self.add_flags(n, 'o_', c))
                else:
                    body.append(' t = %s + o_ + %s;' % (n, c))
            elif op in ('sub', 'sbc', 'cmp'):
                c = 'fc' if op == 'sbc' else '1'
                if setf or op == 'cmp':
                    body.append(' ' + self.sub_flags(n, 'o_', c))
                else:
                    body.append(' t = %s - o_ - (1 - %s);' % (n, c))
            elif op in ('rsb', 'rsc'):
                c = 'fc' if op == 'rsc' else '1'
                if setf:
                    body.append(' ' + self.sub_flags('o_', n, c))
                else:
                    body.append(' t = o_ - %s - (1 - %s);' % (n, c))
            if op not in ('tst', 'teq', 'cmp', 'cmn'):
                if rd == 15:
                    body.append(' ' + self.indirect(f, i, 't'))
                else:
                    body.append(' R[%d] = t;' % rd)
            body.append(' }')
            return ''.join(body)
        if k == 'arm_mem':
            rn, rd = i['rn'], i['rd']
            base = R(rn)
            if i['imm'] is not None:
                off = '%du' % i['imm']
            else:
                sh = i['shift']
                if sh:
                    off, _ = self.shifter(i, {'rm': sh['rm'], 'stype': sh['stype'], 'amt': sh['amt']}, False)
                else:
                    off = R(i['rm'])
            sign = '+' if i['up'] else '-'
            eff = '(%s %s %s)' % (base, sign, off)
            addr = eff if i['pre'] else base
            out = ['{ u32 ea_ = %s;' % addr]
            if i['load']:
                out.append(' u32 v_ = %s;' % self.mem_load(i['sz'], i['signed'], 'ea_'))
            else:
                out.append(' ' + self.mem_store(i['sz'], 'ea_', R(rd) if rd != 15 else '0x%08Xu' % (a + 12)))
            if i['wb'] and rn != 15:
                out.append(' R[%d] = %s;' % (rn, eff))
            if i['load']:
                if rd == 15:
                    out.append(' ' + self.indirect(f, i, 'v_'))
                else:
                    out.append(' R[%d] = v_;' % rd)
            out.append(' }')
            return ''.join(out)
        if k in ('ldm', 'stm'):
            rb, regs, mode = i['rb'], i['regs'], i['mode']
            n = len(regs)
            start = {'ia': 'R[%d]' % rb, 'ib': 'R[%d] + 4' % rb, 'da': 'R[%d] - %d + 4' % (rb, 4 * n), 'db': 'R[%d] - %d' % (rb, 4 * n)}[mode]
            newb = 'R[%d] %s %d' % (rb, '+' if mode in ('ia', 'ib') else '-', 4 * n)
            out = ['{ u32 p_ = %s; u32 nb_ = %s;' % (start, newb)]
            for r in regs:
                if k == 'ldm':
                    if r == 15:
                        out.append(' t = tcg_rd32(p_); p_ += 4;')
                    else:
                        out.append(' R[%d] = tcg_rd32(p_); p_ += 4;' % r)
                else:
                    v = 'R[%d]' % r if r != 15 else '0x%08Xu' % (a + 12)
                    out.append(' tcg_wr32(p_, %s); p_ += 4;' % v)
            if i['wb'] and not (k == 'ldm' and rb in regs):
                out.append(' R[%d] = nb_;' % rb)
            if k == 'ldm' and 15 in regs:
                out.append(' ' + self.indirect(f, i, 't'))
            out.append(' }')
            return ''.join(out)
        if k == 'mul':
            e = 'R[%d] * R[%d]' % (i['rm'], i['rs'])
            if i['acc']:
                e += ' + R[%d]' % i['rn']
            s = 'R[%d] = %s;' % (i['rd'], e)
            if i['setf']:
                s += ' ' + self.nz('R[%d]' % i['rd'])
            return s
        if k == 'mull':
            if i['signed']:
                e = '(u64)((s64)(s32)R[%d] * (s64)(s32)R[%d])' % (i['rm'], i['rs'])
            else:
                e = '((u64)R[%d] * (u64)R[%d])' % (i['rm'], i['rs'])
            if i['acc']:
                e = '(%s + (((u64)R[%d] << 32) | R[%d]))' % (e, i['rdhi'], i['rdlo'])
            s = '{ u64 m_ = %s; R[%d] = (u32)m_; R[%d] = (u32)(m_ >> 32);' % (e, i['rdlo'], i['rdhi'])
            if i['setf']:
                s += ' fn = R[%d] >> 31; fz = m_ == 0;' % i['rdhi']
            return s + ' }'
        if k == 'swp':
            sz = 1 if i['byte'] else 4
            return '{ u32 a_ = R[%d]; u32 o_ = %s; %s R[%d] = o_; }' % (
                i['rn'], self.mem_load(sz, False, 'a_'), self.mem_store(sz, 'a_', 'R[%d]' % i['rm']), i['rd'])
        if k == 'mrs':
            return 'R[%d] = tcg_cpsr(fn, fz, fc, fv);' % i['rd']
        if k == 'msr':
            return '/* msr: mode changes are not modelled */'
        if k == 'b':
            t = i['target']
            if i.get('tail'):
                return self.goto_or_call(f, i, t, False)
            return ('POLL(); ' if t <= a else '') + 'goto L_%08X;' % t
        if k == 'bl':
            t = i['target']
            if (t, False) in self.entries:
                return 'R[14] = 0x%08Xu; %s(); TCG_RETURNED(0x%08Xu);' % (nxt, fname(t, False), nxt)
            return 'R[14] = 0x%08Xu; tcg_call(0x%08Xu); TCG_RETURNED(0x%08Xu);' % (nxt, t, nxt)
        if k == 'bx':
            if 'bxconst' in i:
                t = i['bxconst']
                return self.goto_or_call(f, i, t & ~1, bool(t & 1))
            return self.indirect(f, i, R(i['rm']))
        if k == 'swi':
            return 'tcg_swi(%d);' % i['num']
        raise ValueError('arm kind %s at %x' % (k, a))

    # Constants changed in the translated code (address -> new immediate) for the wide screen garden: the
    # field grows from 174x160 to 360x240 (the status panel moves 186 pixels right and 40 down, to x 360..425),
    # and the cursor and the chao use all of it.
    WIDE_IMM = {
        # the cursor over the status panel's name (the panel moved)
        0x02002A7E: 0xB5 + 186, 0x02002A84: 0xBA + 186, 0x02002A8C: 7 + 40,
        # cursor limits with empty hands: across the field and onto the panel
        0x02003892: 0xDF + 186, 0x02003896: 0xDF + 186,
        0x020038B8: 0x8F + 80, 0x020038BC: 0x8F + 80,
        # while carrying an item: across the field, x up to 352 (see ITEM_X), y up to 220 (and where an item
        # may be dropped and reloaded: y up to 230 instead of 159)
        0x020038A4: 352, 0x020038A8: 352, 0x020038CC: 220, 0x020038D2: 220,
        0x02007FA0: 230, 0x02007FAE: 230, 0x02008346: 230, 0x0200834A: 230,
        # the same for toys (the duck floats on any water)
        0x020082A8: 230, 0x020082B6: 230, 0x02008410: 230, 0x02008414: 230,
        # where the chao turns round: x 20..342, y 32..236 instead of 20..156, 32..152 (down to 236 so it can
        # swim in the small pond at the bottom)
        0x02005E7A: 0x88 + 186, 0x02005EBE: 0x78 + 84,
    }
    # A placed item's x is kept in a byte in the save (the egg at 0x03003B9F, fruit and other items from
    # 0x03003BA1 and toys from 0x03003BB1, x and y in turn; the duck moves its own). Past 240 it is stored as
    # 241 + (x - 241) / 8, so the whole field fits and older saves keep their meaning: these stores write it
    # that way and these loads read it back.
    ITEM_X_STORE = (0x02008034, 0x02007DDE, 0x02007F2C, 0x02008124, 0x0200823C, 0x02008564)
    ITEM_X_LOAD = (0x02003E0A, 0x02006060, 0x02006174, 0x02008334, 0x020083FE)
    # The duck slowly drifts to the middle of the big pond (64, 159). In the small pond, which only the wide
    # screen has, it drifts to that pond's middle instead.
    DUCK_HOME = {0x02008542: ('64u', 'tcg_duck_home_x(R[4])'), 0x02008552: ('64u', 'tcg_duck_home_x(R[4])'),
                 0x0200856A: ('159u', 'tcg_duck_home_y(R[4])'), 0x0200857A: ('159u', 'tcg_duck_home_y(R[4])')}
    # The garden's terrain map (gUnknown_02021F34: a byte per 8x8 cell, 0 land, 1 water, 22 cells by 20) is
    # replaced by one for the whole grown field, 45 by 30, which the runtime builds at TERRAIN_MAP. Every
    # read takes its address from these literals and moves by rows of 22 at these instructions.
    TERRAIN_MAP = 0x03006C00
    TERRAIN_W = 45
    for _a in (0x02003E44, 0x02003E64, 0x02004330, 0x02004348, 0x02004CB6, 0x0200538A, 0x020054B0, 0x02005792,
               0x02005828, 0x020058B8, 0x02005CD8, 0x02005D00, 0x02005D28, 0x02007FBC, 0x02008082, 0x020082C4,
               0x0200837E, 0x020083A0, 0x0200844C, 0x020084B2):
        WIDE_IMM[_a] = TERRAIN_W
    LIT_OVERRIDE = {}
    for _p in (0x02003EA8, 0x020043F8, 0x02004D44, 0x020053B8, 0x020054D8, 0x020057E0, 0x0200585C, 0x020058D8,
               0x02005CCC, 0x02005D20, 0x02007FEC, 0x020080C8, 0x02008304, 0x020083DC, 0x0200849C, 0x020084E4):
        LIT_OVERRIDE[_p] = TERRAIN_MAP

    # The GameCube link (a GBA cable to the GameCube, to move the chao to Sonic Adventure 2 Battle or Sonic
    # Adventure DX) cannot happen on PC: its interrupt handler and the routines only it reaches are left out.
    # They return 0 if anything ever calls them.
    REMOVED = {
        0x020006B8: 'JoyBusIntr: the link cable interrupt',
        0x02000988: 'link: sends a byte', 0x02000A40: 'link: receives a byte',
        0x02000AF0: 'link', 0x02000B0C: 'link', 0x02000B64: 'link', 0x02000BB0: 'link',
        0x02002200: 'link: transfer screen', 0x02002364: 'link: transfer screen',
        0x02002510: 'link: transfer messages', 0x0200338C: 'link: transfer screen',
    }

    def removed(self, f):
        return 'void %s(void) { R[0] = 0; } // removed: %s\n' % (fname(f.entry, f.thumb), self.REMOVED[f.entry])

    def function(self, f):
        if f.entry in self.REMOVED and not os.environ.get('TCG_KEEP_LINK'):
            return self.removed(f)
        out = ['void %s(void)' % fname(f.entry, f.thumb), '{',
               '    u32 fn = 0, fz = 0, fc = 0, fv = 0, t = 0;', '    const u32 ret_ = R[14];', '    (void)t; (void)fv;']
        if f.insns and min(f.insns) != f.entry:
            out.append('    goto L_%08X; // the entry is not the lowest address of the body' % f.entry)
        for a in sorted(f.insns):
            i = f.insns[a]
            if a in self.WIDE_IMM:
                assert 'imm' in i, hex(a)
                i = dict(i, imm=self.WIDE_IMM[a])
            out.append('L_%08X:' % a)
            body = self.thumb_insn(f, i) if i['thumb'] else self.arm_insn(f, i)
            if a in self.ITEM_X_STORE:
                assert body.count('tcg_wr8(') == 1, hex(a)
                body = body.replace('tcg_wr8(', 'tcg_wr8_itemx(')
            if a in self.DUCK_HOME:
                old, new = self.DUCK_HOME[a]
                assert body.count('b_ = ' + old) == 1, hex(a)
                body = body.replace('b_ = ' + old, 'b_ = ' + new)
            if a in self.ITEM_X_LOAD:
                assert body.count('tcg_rd8(') == 1, hex(a)
                body = body.replace('tcg_rd8(', 'tcg_rd8_itemx(')
            if not i['thumb'] and i['cond'] != 'al' and i['kind'] not in ('b',):
                body = 'if (%s) { %s }' % (COND_C[i['cond']], body)
            elif not i['thumb'] and i['kind'] == 'b' and i['cond'] != 'al':
                body = 'if (%s) { %s }' % (COND_C[i['cond']], body)
            out.append('    ' + body)
            # straight-line fall-through out of the decoded region means the function ends there
            nxt = a + i['size']
            if nxt not in f.insns and not self.ends(i):
                out.append('    tcg_jump(0x%08Xu); return;' % (nxt | (1 if f.thumb else 0)))
        out.append('    return;')
        out.append('}')
        return '\n'.join(out)

    @staticmethod
    def ends(i):
        k = i['kind']
        if i['cond'] != 'al' and not i['thumb']:
            return False
        if k == 'b' and i['cond'] == 'al':
            return True
        if k == 'bl' and i.get('farjump'):
            return True
        if k == 'bx' or (k == 'pop' and 15 in i['regs']) or (k == 'ldm' and 15 in i['regs']):
            return True
        if k == 'hireg' and i['op'] in ('mov', 'add') and i['rd'] == 15:
            return True
        if k == 'dp' and i['rd'] == 15 and i['op'] not in ('tst', 'teq', 'cmp', 'cmn'):
            return True
        if k == 'arm_mem' and i['load'] and i['rd'] == 15:
            return True
        return False


def main():
    img = Image(open(sys.argv[1], 'rb').read())
    D.load_local_labels(sys.argv[2])
    funcs = D.discover(img)
    em = Emitter(img, funcs)
    keys = sorted(funcs)
    # functions that exist as decompiled C (their entry points are made with TCG_EXPORT_* there)
    done = set()
    import re as _re
    for path in sys.argv[4:]:
        done |= set(_re.findall(r'TCG_EXPORT_\w+\((F_[AT]_[0-9A-F]{8})', open(path).read()))
    with open(sys.argv[3], 'w') as o:
        o.write('// Generated from the Tiny Chao Garden program by tools/tcg_recomp. Do not edit: regenerate.\n')
        o.write('#include "platform/tcg_rt.h"\n\n')
        for k in keys:
            o.write('void %s(void);\n' % fname(*k))
        o.write('\n')
        for k in keys:
            if fname(*k) in done:
                continue
            o.write(em.function(funcs[k]))
            o.write('\n\n')
        o.write('const TcgFunc gTcgFuncs[] = {\n')
        for k in keys:
            o.write('    { 0x%08Xu, %s },\n' % (k[0] | (1 if k[1] else 0), fname(*k)))
        o.write('};\nconst int gTcgFuncCount = %d;\n' % len(keys))
    print('wrote', len(keys) - len(done), 'translated functions,', len(done), 'decompiled')


if __name__ == '__main__':
    main()
