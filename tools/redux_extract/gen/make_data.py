# Dev side: writes tools/redux_extract/data/ (manifest.txt, fields.bin, templates/) from the full dev tree.
# usage (from the repo root): python3 make_data.py <baserom.gba> <manifest.json> <outdir>
import sys,os,json,glob,struct
sys.path.insert(0,os.path.dirname(os.path.abspath(__file__))); from spec import *
rom=open(sys.argv[1],'rb').read(); man=json.load(open(sys.argv[2])); OUT=sys.argv[3]
os.makedirs(OUT,exist_ok=True)
L=[]
for p,sp,off,n in man['raw']: L.append('R %s %d %d %d'%(p,0 if sp=='rom' else sp,off,n))
for p,n in man['stub']: L.append('Z %s %d'%(p,n))
for p,off,n in man['pal']: L.append('P %s %d %d'%(p,-1 if off is None else off,n))
for name,s in sorted(man['songs'].items()):
    src=s['src']; sp=0 if src['space']=='rom' else src['blob']
    L.append('S %s %s %d %d %d %s %d %s %d %s'%(name,s['dir'] or '.',sp,src['off'],s['len'],s['grp'],len(s['tracks']),' '.join(map(str,s['tracks'])),len(s['ptrs']),' '.join('%d %d'%(a,b) for a,b in s['ptrs'])))
jobs=[('src/data/sa2/sprite_oam_data.c',lambda t:struct_tpl(t,6,OAMF,r'//\s*\d+\s*-\s*0x([0-9A-Fa-f]{8})')),
 ('src/data/sa2/sprite_dimensions.c',lambda t:struct_tpl(t,12,DIMF,r'^//\s*\d+\s*-\s*0x([0-9A-Fa-f]{8})',True)),
 ('src/data/sa2/animations/animations.c',anim_tpl),('sound/sa2/keysplit_tables.inc',ks_tpl)]+[(f,vg_tpl) for f in sorted(glob.glob('sound/sa2/voicegroups/*.inc'))]
fb=bytearray()
for p,fn in jobs:
    t=open(p,newline='').read(); T,S=fn(t)
    assert fill(T,S,rom)==t, p
    tp='templates/'+p+'.tmpl'; os.makedirs(os.path.dirname(os.path.join(OUT,tp)),exist_ok=True)
    open(os.path.join(OUT,tp),'w',newline='').write(T)
    L.append('T %s %s %d'%(tp,p,len(S)))
    for off,bo,bc,fl,fm in S: fb+=struct.pack('<IBBBB',off,bo,bc,fl,fm)
open(os.path.join(OUT,'manifest.txt'),'w',newline='\n').write('# Sonic Advance 2 Redux: assets read from the player\'s USA ROM (sha1 7bcd6a07af7c894746fa28073fe0c0e34408022d)\n'+'\n'.join(L)+'\n')
open(os.path.join(OUT,'fields.bin'),'wb').write(fb)
print(len(L),'lines',len(fb),'field bytes')
