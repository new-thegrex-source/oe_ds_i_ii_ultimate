"""Convert the installed OE1 render-map exports to Quake III IBSP v46."""
import argparse, json, struct, zipfile
from pathlib import Path
from PIL import Image
from extract_localization import bar_entries
from oe_q3map_common import write_bsp, brew_lz_triangles, write_shader_scripts, add_floor_ceiling

ap=argparse.ArgumentParser(); ap.add_argument('--release',type=Path,default=Path(r'C:/Experements/OE_Release')); ap.add_argument('--out',type=Path); ap.add_argument('--source-pk3',type=Path); a=ap.parse_args()
base=a.release/'oe'; out=a.out or (base/'oepak2.pk3'); archive=a.source_pk3 or base/'oepak1.pk3'; scripts=base/'_q3map_work'
records=list(bar_entries(next(base.glob('*.bar')).read_bytes()))
mapdata={rid:(name,data) for _,rid,name,data in records if name.lower().endswith('.bsp')}
with zipfile.ZipFile(archive) as z:
    src=z.read('dsbrew/sources.bin'); source_to_shader={}
    n=struct.unpack_from('<I',src)[0]
    for i in range(n): shader,wall=struct.unpack_from('<II',src,4+i*8); source_to_shader[wall]=shader
    maps=[x for x in z.namelist() if x.startswith('maps/map_brew') and x.endswith('.bsp')]
    if not maps: raise SystemExit('No existing OE1 map geometry exports in oepak1.pk3')
    built=[]; materials={}; tgadir=scripts/'textures'/'oe1'; tgadir.mkdir(parents=True,exist_ok=True)
    overrides={}
    for line in (base/'WTEXELS.txt').read_text(encoding='utf-8',errors='replace').splitlines():
        if '=' in line and not line.lstrip().startswith(('#',';','//')):
            k,v=line.split('=',1)
            if k.strip().upper().startswith('WALL'):
                try: overrides[int(k.strip()[4:])]=v.strip()
                except ValueError: pass
    for bspname in maps:
        stem=bspname.rsplit('/',1)[-1][:-4]; rid=int(stem.replace('map_brew','')); lzname=bspname[:-4]+'.lz'
        if rid not in mapdata or lzname not in z.namelist(): continue
        raw=mapdata[rid][1]; tile=struct.unpack_from('<H',raw,31)[0]; yaw=raw[33]*360.0/256.0
        spawn=((tile%32)*64+32,-((tile//32)*64+32),raw[36]+32)
        tris=brew_lz_triangles(z.read(lzname),src)
        to_q3=lambda v: ((v[0][0],-v[0][1],v[0][2]),v[1],v[2])
        # Flipping BREW Y to Quake Y changes handedness; reverse each source
        # triangle so its front face and normal still point into the map.
        tris=[(t[0],to_q3(t[1]),to_q3(t[3]),to_q3(t[2])) for t in tris]
        used=sorted({t[0] for t in tris})
        for wall in used:
            mat=f'wall_{wall}'; materials[wall]=f'textures/oe1/{mat}'
            if mat not in [p.stem for p in tgadir.glob('*.tga')]:
                repl=overrides.get(wall)
                if not repl: continue
                im=Image.open(base/repl).convert('RGBA'); im.save(tgadir/(mat+'.tga'))
        flat_key='__brew_flat'; materials[flat_key]='textures/oe1/flat_floor'
        flat_file=base/'Textures'/'FTEXELS'/'FLAT1.png'
        if flat_file.exists(): Image.open(flat_file).convert('RGBA').save(tgadir/'flat_floor.tga')
        add_floor_ceiling(tris,materials,flat_key,raw[36],raw[37])
        # Keep the thin inspection floor/ceiling visible from either side even
        # when a host BSP renderer uses the opposite one-sided culling convention.
        tris.extend((key,a,c,b) for key,a,b,c in list(tris) if key==flat_key)
        # discard faces with no corresponding distributable texture
        tris=[t for t in tris if t[0]==flat_key or (t[0] in materials and (tgadir/(f'wall_{t[0]}.tga')).exists())]
        target=scripts/'maps'/f'oe1_{rid}.bsp'
        # Keep the two Tremulous inspection spawns on separate floor slabs.
        # The original player start remains at the Orcs & Elves spawn.
        extra=[('team_human_spawn',(693,-800,32),yaw),
               ('team_alien_spawn',(1355,-1376,32),yaw)] if rid==6000 else []
        built.append(write_bsp(target,tris,materials,spawn,f'Orcs & Elves I map {rid}',extra))
    if not built: raise SystemExit('No OE1 maps converted')
    temp=out.with_suffix('.pk3.tmp')
    write_shader_scripts(scripts,'oe1',materials)
    with zipfile.ZipFile(temp,'w',zipfile.ZIP_DEFLATED) as dst:
        for p in sorted(scripts.rglob('*')):
            if p.is_file(): dst.write(p,p.relative_to(scripts).as_posix())
        dst.writestr('maps/conversion.json',json.dumps({'format':'IBSP v46','game':'oe1','renderOnly':True,'maps':built},indent=2))
    with zipfile.ZipFile(temp) as check:
        bad=check.testzip()
        if bad: raise SystemExit(f'PK3 CRC check failed: {bad}')
    out.parent.mkdir(parents=True,exist_ok=True); temp.replace(out)
    print(f'OE1: converted {len(built)} BSP maps -> {out}')
