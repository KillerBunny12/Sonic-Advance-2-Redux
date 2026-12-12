import struct
def read_coff(path):
    d=open(path,'rb').read()
    mach,nsec,ts,symoff,nsym,opth,ch=struct.unpack_from('<HHIIIHH',d,0)
    secs=[]
    for i in range(nsec):
        o=20+opth+i*40
        name=d[o:o+8].rstrip(b'\0').decode()
        vs,va,sz,raw,rel,ln,nrel,nln,ch2=struct.unpack_from('<IIIIIIHHI',d,o+8)
        secs.append(dict(name=name,size=sz,raw=raw,rel=rel,nrel=nrel))
    stro=symoff+nsym*18
    def sname(b):
        if b[:4]==b'\0\0\0\0':
            off=struct.unpack('<I',b[4:8])[0]; e=d.index(b'\0',stro+off); return d[stro+off:e].decode()
        return b.rstrip(b'\0').decode()
    syms=[]; i=0
    while i<nsym:
        o=symoff+i*18
        nm=sname(d[o:o+8]); val,sec,typ,cls,naux=struct.unpack_from('<IhHBB',d,o+8)
        syms.append(dict(name=nm,value=val,sec=sec,cls=cls,idx=i)); i+=1+naux
    byidx={s['idx']:s for s in syms}
    for s in secs:
        s['data']=d[s['raw']:s['raw']+s['size']] if s['raw'] else b''
        rl=[]
        for k in range(s['nrel']):
            va,si,ty=struct.unpack_from('<IIH',d,s['rel']+k*10); rl.append((va,byidx[si]['name'],ty))
        s['relocs']=rl
    return secs,syms
