import sys,glob,json,pickle
sys.path.insert(0,'/home/claude/ph1'); from coff import read_coff; from lz import lz77_decompress
def song_layout(o,strip=None):
    secs,syms=read_coff(o); ro=[s for s in secs if s['name']=='.rodata'][0]
    data=ro['data']; relocs=sorted(ro['relocs'])
    name=o.split('/')[-1][:-2]
    H=[s for s in syms if s['name']==name and s['sec']>0][0]['value']
    lab={s['name']:s['value'] for s in syms if s['sec']==4}
    rb=bytearray(); pos=0; ptrs=[]; pcmap={}
    trackrel=[r for r in relocs if r[0]<H]
    for r in trackrel:
        for k in range(pos,r[0]): pcmap[k]=len(rb)+k-pos
        rb+=data[pos:r[0]]; ptrs.append((len(rb),r[1])); rb+=b'\xff\xff\xff\xff'; pos=r[0]+8
    end=H
    if strip is None:
        while end>pos and data[end-1]==0 and H-end<8: end-=1
    else: end=H-strip
    for k in range(pos,end+1): pcmap[k]=len(rb)+k-pos
    rb+=data[pos:end]
    return dict(name=name,data=data,H=H,rb=bytes(rb),ptrs=ptrs,relocs=relocs,lab=lab,pcmap=pcmap,end=end)
def match(space,i,L):
    rb=L['rb']; pp=set()
    for p,_ in L['ptrs']: pp.update(range(p,p+4))
    if i+len(rb)>len(space): return False
    return all(space[i+k]==rb[k] for k in range(len(rb)) if k not in pp)
def locate(space,L):
    rb=L['rb']; segs=[]; s=0
    for p,_ in L['ptrs']: segs.append((s,rb[s:p])); s=p+4
    segs.append((s,rb[s:])); st,seg=max(segs,key=lambda x:len(x[1]))
    seg=seg[:64]
    if len(seg)<4: return None
    i=space.find(seg)
    while i>=0:
        if i-st>=0 and match(space,i-st,L): return i-st
        i=space.find(seg,i+1)
    return None
