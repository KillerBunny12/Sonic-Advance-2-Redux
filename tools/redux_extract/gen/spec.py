# Templates with '@' markers + a field list (one per marker) read from the ROM by the C extractor.
# field = (rom_offset, bit_offset, bit_count, flags, fmt)  flags: 1=signed, 2=pan (0x80 flag -> value&0x7f else 0)
# fmt: 0=dec 1=hex '0x%X' (negative '-0x%X') 2=hex2 '0x%02X'
import re,struct
MK='~@~'
R=lambda a:a-0x08000000
def getv(rom,f):
    off,bo,bc,fl,fm=f
    nb=(bo+bc+7)//8; v=int.from_bytes(rom[off:off+nb],'little')>>bo; v&=(1<<bc)-1
    if fl&2: v=(v&0x7f) if v&0x80 else 0
    if fl&1 and v>=1<<(bc-1): v-=1<<bc
    return v
def fmtv(v,fm):
    if fm==1: return ('-0x%X'%-v) if v<0 else '0x%X'%v
    if fm==2: return '0x%02X'%v
    return str(v)
def fill(tpl,fields,rom):
    parts=tpl.split(MK); out=[parts[0]]
    assert len(parts)-1==len(fields)
    for p,f in zip(parts[1:],fields): out.append(fmtv(getv(rom,f),f[4])); out.append(p)
    return ''.join(out)
def numstyle(tok,hex2=False):
    t=tok.strip()
    if re.fullmatch(r'-?0x[0-9A-Fa-f]+',t): return 2 if hex2 else 1
    return 0
def skipper():
    st=[]
    def f(line):
        s=line.strip()
        if s.startswith('#if'): st.append(s.startswith('#ifdef JAPAN') or s.startswith('#if ENABLE_DECOMP_CREDITS')); return True
        if s.startswith('#else') and st: st[-1]=not st[-1]; return True
        if s.startswith('#endif') and st: st.pop(); return True
        return any(st)
    return f
FIELD=re.compile(r'^(\s*\.(\w+)\s*=\s*)(-?(?:0x[0-9A-Fa-f]+|\d+))(,?\s*)$')
def struct_tpl(text,size,fields,group,hex2=False):
    """fields: name->(bitoff,bits,signed)"""
    out=[];spec=[];addr=None;inent=False;sk=skipper();G=re.compile(group)
    for l in text.split('\n'):
        if sk(l): out.append(l.replace('@','@@') if False else l); continue
        m=G.search(l)
        if m: addr=R(int(m.group(1),16))
        s=l.strip()
        if s=='{' and addr is not None: inent=True; out.append(l); continue
        if s in ('},','}') and inent: inent=False; addr+=size; out.append(l); continue
        mf=FIELD.match(l)
        if mf and inent and mf.group(2) in fields:
            bo,bc,sg=fields[mf.group(2)]
            spec.append((addr+bo//8,bo%8,bc,1 if sg else 0,numstyle(mf.group(3),hex2)))
            out.append(mf.group(1)+MK+mf.group(4)); continue
        out.append(l)
    return '\n'.join(out),spec
OAMF={'y':(0,8,0),'affineMode':(8,2,0),'objMode':(10,2,0),'mosaic':(12,1,0),'bpp':(13,1,0),'shape':(14,2,0),'x':(16,9,0),'matrixNum':(25,5,0),'size':(30,2,0),'tileNum':(32,10,0),'priority':(42,2,0),'paletteNum':(44,4,0)}
DIMF={'flip':(0,8,0),'oamIndex':(8,8,0),'numSubframes':(16,16,0),'width':(32,16,0),'height':(48,16,0),'offsetX':(64,16,1),'offsetY':(80,16,1)}
# animations
ARR=re.compile(r'^const s32 \w+\[\] = \{ // 0x([0-9A-Fa-f]{8})')
CALL=re.compile(r'^(\s*)([A-Z_0-9]+)\((.*)\)(\s*)$')
NW={'TILES':3,'PALETTE':3,'JUMP_BACK':2,'END':1,'PLAY_SOUND':2,'HITBOX':3,'TRANSLATE':2,'CMD_8':3,'CHANGE_ANIM':2,'CMD_10':4,'SET_PRIORITY':2,'CMD_12':2,'SHOW_FRAME':2}
def W(a,i,bo=0,bc=32,sg=1): return (a+4*i+bo//8,bo%8,bc,sg)
ARGS={'TILES':lambda a:[W(a,1),W(a,2)],'PALETTE':lambda a:[W(a,1),W(a,2,0,16,0),W(a,2,16,16,0)],'JUMP_BACK':lambda a:[W(a,1)],
 'END':lambda a:[],'PLAY_SOUND':lambda a:[W(a,1)],'HITBOX':lambda a:[W(a,1),W(a,2,0,8),W(a,2,8,8),W(a,2,16,8),W(a,2,24,8)],
 'TRANSLATE':lambda a:[W(a,1,0,16),W(a,1,16,16)],'CMD_8':lambda a:[W(a,1),W(a,2)],'CHANGE_ANIM':lambda a:[W(a,1,0,16,0),W(a,1,16,16,0)],
 'CMD_10':lambda a:[W(a,1),W(a,2),W(a,3)],'SET_PRIORITY':lambda a:[W(a,1)],'CMD_12':lambda a:[W(a,1)],'SHOW_FRAME':lambda a:[W(a,0),W(a,1)]}
def anim_tpl(text):
    out=[];spec=[];addr=None;sk=skipper()
    for l in text.split('\n'):
        if sk(l): out.append(l); continue
        m=ARR.match(l)
        if m: addr=R(int(m.group(1),16)); out.append(l); continue
        if l.strip().startswith('};'): addr=None
        c=CALL.match(l)
        if c and addr is not None and c.group(2) in NW:
            fs=ARGS[c.group(2)](addr); args=[x for x in c.group(3).split(',')] if c.group(3).strip() else []
            na=[]
            for f,a in zip(fs,args):
                st=numstyle(a)
                if re.fullmatch(r'\s*-?(0x[0-9A-Fa-f]+|\d+)\s*',a): spec.append(f+(st,)); na.append(MK)
                else: na.append(a.strip())
            addr+=4*NW[c.group(2)]
            out.append('%s%s(%s)%s'%(c.group(1),c.group(2),', '.join(na),c.group(4))); continue
        out.append(l)
    return '\n'.join(out),spec
# voicegroups
VGL=re.compile(r'^(\s*)(voice_\w+)\s+(.*?)(\s*@\s*([0-9A-Fa-f]{8}))\s*$')
def B(a,i,bo=0,bc=8,fl=0): return (a+i,bo,bc,fl,0)
VGF={'voice_directsound':lambda a:[B(a,1),B(a,3,0,8,2),None,B(a,8),B(a,9),B(a,10),B(a,11)],
 'voice_square_1':lambda a:[B(a,3),B(a,4,0,2),B(a,8,0,3),B(a,9,0,3),B(a,10,0,4),B(a,11,0,3)],
 'voice_square_2':lambda a:[B(a,4,0,2),B(a,8,0,3),B(a,9,0,3),B(a,10,0,4),B(a,11,0,3)],
 'voice_programmable_wave':lambda a:[None,B(a,8,0,3),B(a,9,0,3),B(a,10,0,4),B(a,11,0,3)],
 'voice_noise':lambda a:[B(a,1),B(a,2),B(a,3),B(a,4,0,1),B(a,8,0,3),B(a,9,0,3),B(a,10,0,4),B(a,11,0,3)],
 'voice_keysplit':lambda a:[None,None],'voice_keysplit_all':lambda a:[None]}
for k in list(VGF):
    for suf in ('_alt','_no_resample'):
        if k+suf not in VGF: VGF[k+suf]=VGF[k]
def vg_tpl(text):
    out=[];spec=[]
    for l in text.split('\n'):
        m=VGL.match(l)
        if not m: out.append(l); continue
        ind,mac,args,com,addr=m.groups(); a=[x.strip() for x in args.split(',')]; fs=VGF[mac](R(int(addr,16)))
        na=[]
        for f,x in zip(fs,a):
            if f is not None and re.fullmatch(r'-?\d+',x): spec.append(f); na.append(MK)
            else: na.append(x)
        out.append('%s%s %s%s'%(ind,mac,', '.join(na),com))
    return '\n'.join(out),spec
KS=re.compile(r'^(\s*\.byte\s+)(\d+)\s*$')
def ks_tpl(text):
    out=[];spec=[];addr=None
    for l in text.split('\n'):
        m=re.search(r'@ 0x([0-9A-Fa-f]{8})',l)
        if m: addr=R(int(m.group(1),16))
        mb=KS.match(l)
        if mb and addr is not None: spec.append((addr,0,8,0,0)); addr+=1; out.append(mb.group(1)+MK)
        else: out.append(l)
    return '\n'.join(out),spec
