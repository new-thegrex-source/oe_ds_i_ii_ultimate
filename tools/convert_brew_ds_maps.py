"""Convert BREW static map geometry to DS BSP + GX/LZ10, retaining BREW gameplay.
Reads the user's BAR and installed wall textures. No original assets are embedded here.
Actors, doors, floor tiles and scripts remain owned by the original game module.
"""
from pathlib import Path
import argparse,struct,json,zipfile,math
from PIL import Image
from extract_localization import bar_entries
root=Path(__file__).resolve().parents[1]
parser=argparse.ArgumentParser();parser.add_argument('--release',type=Path,default=Path('C:/Experements/OE_Release'))
args=parser.parse_args()
p=lambda fmt,*v:struct.pack('<'+fmt,*v)
u16=lambda b,o:struct.unpack_from('<H',b,o)[0]
def lz_literal(data):
    assert len(data)<1<<24
    return p('I',(len(data)<<8)|16)+b''.join(b'\0'+data[i:i+8] for i in range(0,len(data),8))
class GX:
    def __init__(self):self.data=bytearray();self.patches=[]
    def command(self,op,*values):
        self.data+=bytes([op,0,0,0]);at=len(self.data)
        self.data+=p('I'*len(values),*(v&0xffffffff for v in values));return at
    def texture(self,shader):
        at=self.command(0x2a,(7<<26)|(1<<29)|(3<<16)|(4<<20)|(4<<23))
        self.patches.append((at,0,shader))
    def quad(self,vertices,uv):
        self.command(0x40,1)
        for (x,y,z),(u,v) in zip(vertices,uv):
            self.command(0x22,((round(v*16)&65535)<<16)|(round(u*16)&65535))
            a,b,c=[round(q*8) for q in (x,y,z)] # model matrix scales by 512
            self.command(0x23,((b&65535)<<16)|(a&65535),c&65535)
        self.command(0x41)
    def packed(self):
        head=p('III',12+len(self.patches)*12,len(self.data),len(self.patches))
        return lz_literal(head+b''.join(p('III',*x) for x in self.patches)+self.data)
for game,archive,maprid in [('oe','oepak1.pk3',5007),('oe2','oe2pak1.pk3',1004)]:
    folder=args.release/game
    records=list(bar_entries(next(folder.glob('*.bar')).read_bytes()))
    mappings=next(b for k,r,n,b in records if r==maprid)
    counts=struct.unpack_from('<6I',mappings);nw,nf,ns,nbase=counts[:4]
    wall=[struct.unpack_from('<II',mappings,24+i*8) for i in range(nw)]
    bases=struct.unpack_from('<'+'H'*nbase,mappings,24+(nw+nf+ns)*8)
    overrides={}
    for line in (folder/'WTEXELS.txt').read_text().splitlines():
        if '=' in line and not line.lstrip().startswith(('#',';','//')):
            key,value=line.split('=',1)
            if key.strip().upper().startswith('WALL'):overrides[int(key.strip()[4:])]=value.strip()
    shader_ids={};sources=[];texels=bytearray();descriptors=[];shaders=[];report=[]
    def material(tile):
        source=wall[bases[tile]][0]
        if source in shader_ids:return shader_ids[source]
        if source not in overrides:raise RuntimeError(f'{game}: missing WALL{source} override')
        im=Image.open(folder/overrides[source]).convert('RGBA').resize((128,128),Image.Resampling.LANCZOS)
        raw=bytearray()
        for r,g,b,a in im.getdata():
            c=(r>>3)|((g>>3)<<5)|((b>>3)<<10)|(0x8000 if a>=128 and (r,g,b)!=(255,0,255) else 0)
            raw+=p('H',c)
        texels.extend(lz_literal(raw));index=len(descriptors)
        descriptors.append(p('BBBBBIH',7,4,4,128,128,len(texels),0))
        shader=index+1;shaders.append(p('BHHHB',0,shader*16,0,index,0));shader_ids[source]=shader
        sources.append((shader,source));return shader
    output=root/'build'/game/archive;output.parent.mkdir(parents=True,exist_ok=True)
    temporary=output.with_suffix('.pk3.tmp')
    with zipfile.ZipFile(temporary,'w',zipfile.ZIP_DEFLATED) as z:
        for kind,rid,name,b in records:
            if not name.lower().endswith('.bsp'):continue
            if game=='oe':header=bytes([7])+b[1:5]+b'\0\0'+b[21:39];at=39;stride=9
            else:header=bytes([7])+b[1:25];at=25;stride=10
            nn=u16(b,at);at+=2;nodes=b[at:at+nn*10];at+=nn*10
            nl=u16(b,at);at+=2;lines=[];gx=GX()
            gx.command(0x1b,512*4096,512*4096,512*4096)
            gx.command(0x29,(31<<16)|(3<<6));gx.command(0x20,0x7fff)
            for i in range(nl):
                row=b[at:at+stride];at+=stride
                x1,y1,x2,y2=[q*8 for q in row[:4]];tile=row[4]
                flags=struct.unpack_from('<I',row,stride-4)[0]
                # Bitshape walls need the original sprite-mask renderer. Hidden
                # and occluder-only passes must not become visible BSP faces.
                # Doors and moving lines are exported at their closed/start pose
                # so the standalone BSP has a continuous static room shell.
                if flags&(2|0x40000|0x20000000) or tile>=len(bases):continue
                if bases[tile]>=len(wall):continue
                # Match the original loader's 3-unit door inset.
                if flags&0x200:
                    if flags&0x8:x1+=3;x2+=3
                    elif flags&0x10:x1-=3;x2-=3
                elif flags&0x100:
                    if flags&0x8:y1+=3;y2+=3
                    elif flags&0x10:y1-=3;y2-=3
                base=bases[tile]
                shader=material(tile)
                # The render-only BSP stores its material id in the spare 3D texture byte.
                lines.append(row[:5]+bytes([shader])+row[stride-4:])
                length=max(abs(x2-x1),abs(y2-y1));parts=max(1,math.ceil(length/64))
                multi=bool(flags&0xc0010000)
                lo=header[22] if not multi or flags&0x10000 else 64
                hi=header[23] if multi else 64
                # BREW emits slices from the ceiling down, using texture2 for the top
                # slice in OE2 (those dual-material walls remain dynamic).
                # Preserve the partial bottom slice and continuous U.
                top=hi;piece=0
                while top>lo:
                    bottom=max(top-64,lo)
                    current=shader
                    gx.texture(current)
                    for j in range(parts):
                        a=j/parts;c=(j+1)/parts
                        ax=x1+(x2-x1)*a;ay=y1+(y2-y1)*a;cx=x1+(x2-x1)*c;cy=y1+(y2-y1)*c
                        u0=length*a/64*128;u1=length*c/64*128;v=(top-bottom)/64*128
                        if flags&0x8000:u0,u1=(length/64*128-u0,length/64*128-u1)
                        delta=u1-u0;u0%=128;u1=u0+delta # keep 12.4 UVs in range
                        uv=[(u0,0),(u0,v),(u1,v),(u1,0)]
                        gx.quad([(ax,ay,top),(ax,ay,bottom),(cx,cy,bottom),(cx,cy,top)],uv)
                    piece+=1;top-=64
            stem=f'map_brew{rid}'
            # Native DS render-loader prefix; gameplay is intentionally still read from BAR.
            bsp=header+p('H',nn)+nodes+p('H',len(lines))+b''.join(lines)+p('HH',0,0)
            z.writestr(f'maps/{stem}.bsp',bsp);z.writestr(f'maps/{stem}.lz',gx.packed())
            report.append({'resource':rid,'original':name,'map':stem,'staticLines':len(lines)})
        shaders_bin=p('4I',1,len(descriptors),0,len(shaders))+b''.join(descriptors)+p('I',2)+b''.join(shaders)
        z.writestr('dsbrew/shaders.bin',shaders_bin)
        z.writestr('dsbrew/textures/texels.bin',texels)
        z.writestr('dsbrew/textures/palettes.bin',b'\0\0')
        z.writestr('dsbrew/textures/models.bin',b'\0')
        z.writestr('dsbrew/sources.bin',p('I',len(sources))+b''.join(p('II',*s) for s in sources))
        z.writestr('dsbrew/conversion.json',json.dumps({'game':game,'maps':report,'lighting':False},indent=2))
    with zipfile.ZipFile(temporary) as z:assert z.testzip() is None
    temporary.replace(output)
    print(game,len(report),'maps,',len(shaders),'materials ->',output)
