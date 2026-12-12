# Dev side: builds manifest.json + templates from the full (dev) tree. Run from the repo root.
import sys,os,json,re,glob,shutil
sys.path.insert(0,os.path.dirname(os.path.abspath(__file__)))
import ctab,anim,vg
rom=open(sys.argv[1],'rb').read(); OUT=os.path.dirname(os.path.abspath(__file__))
tracked=[l.strip() for l in open(sys.argv[2]) if l.strip()]
deps=json.load(open('/home/claude/ph1/deps_loc.json'))
pal=json.load(open('/home/claude/ph1/pal_loc.json'))
songs=json.load(open('/home/claude/ph1/songs_manifest.json'))
REDUX=[l.strip() for l in open(os.path.join(OUT,'redux_owned.txt')) if l.strip() and not l.startswith('#')]
def owned(p):
    q=p.rsplit('.',1)[0]
    return any(p==r or p.startswith(r.rstrip('/')+'/') or q==r.rsplit('.',1)[0] for r in REDUX)
def strip(p):
    if owned(p): return False
    e=p.rsplit('.',1)[-1]
    if p.startswith('graphics/') and e in ('png','pal'): return True
    if p.startswith('data/sa2/') and e in ('png','pal','tilemap2','tilemap1','coll','bin','csv','txt'): return True
    if p.startswith('sound/') and (e in ('aif','mid','pcm') or p.startswith('sound/sa2/songs/') or p.startswith('sound/sa2/voicegroups/') or p=='sound/sa2/keysplit_tables.inc'): return True
    if p in ('src/data/sa2/sprite_oam_data.c','src/data/sa2/sprite_dimensions.c','src/data/sa2/animations/animations.c'): return True
    if p.startswith('asm/non_matching/') or re.fullmatch(r'asm/[^/]*\.s',p): return True
    if re.match(r'chao_garden/(asm|data|sound)/',p): return True
    if re.match(r'multi_boot/([^/]+/)?(asm|data)/',p) or p.startswith('multi_boot/roms/') or p.startswith('multi_boot/collect_rings_assets/'): return True
    return False
stripped=[p for p in tracked if strip(p)]
man={'raw':[],'stub':[],'pal':[],'songs':songs,'templates':[]}
for p,v in sorted(deps.items()):
    if owned(p): continue
    if v[0]=='rom': man['raw'].append([p,'rom',v[1],v[2]])
    elif v[0]=='nf' and p.endswith('.4bpp'): man['stub'].append([p,v[1]])
for p in stripped:
    if p.endswith('.pal'):
        L=[l for l in open(p).read().split('\n')[3:] if l.strip()]
        if p in pal: man['pal'].append([p,pal[p],len(L)])
        else: man['pal'].append([p,None,len(L)])
# templates
def tpl(src,kind,T):
    dst='templates/'+src+'.tmpl'; os.makedirs(os.path.dirname(os.path.join(OUT,dst)),exist_ok=True)
    open(os.path.join(OUT,dst),'w').write(T); man['templates'].append([dst,src,kind])
G1=r'//\s*\d+\s*-\s*0x([0-9A-Fa-f]{8})'; G2=r'^//\s*\d+\s*-\s*0x([0-9A-Fa-f]{8})'
ctab.GROUP=re.compile(G1); tpl('src/data/sa2/sprite_oam_data.c','oam',ctab.render_struct_file(open('src/data/sa2/sprite_oam_data.c').read(),rom,ctab.OAM,tpl=True))
DIM=(12,[('flip',0,8,0),('oamIndex',8,8,0),('numSubframes',16,16,0),('width',32,16,0),('height',48,16,0),('offsetX',64,16,1),('offsetY',80,16,1)])
ctab.GROUP=re.compile(G2); tpl('src/data/sa2/sprite_dimensions.c','dim',ctab.render_struct_file(open('src/data/sa2/sprite_dimensions.c').read(),rom,DIM,tpl=True))
tpl('src/data/sa2/animations/animations.c','anim',anim.render(open('src/data/sa2/animations/animations.c').read(),rom,tpl=True))
tpl('sound/sa2/keysplit_tables.inc','ks',vg.keysplit(open('sound/sa2/keysplit_tables.inc').read(),rom,True))
for f in sorted(glob.glob('sound/sa2/voicegroups/*.inc')): tpl(f,'vg',vg.render(vg.template(open(f).read()),rom,True))
json.dump(man,open(os.path.join(OUT,'manifest.json'),'w'))
open(os.path.join(OUT,'stripped.txt'),'w').write('\n'.join(stripped)+'\n')
print('stripped',len(stripped),'raw',len(man['raw']),'stub',len(man['stub']),'pal',len(man['pal']),'songs',len(songs),'templates',len(man['templates']))
