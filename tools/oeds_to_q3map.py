"""Convert the recovered DS OBJ maps to Quake III IBSP v46."""
import argparse, json, re, struct, zipfile
from pathlib import Path
from PIL import Image
from oe_q3map_common import obj_triangles, write_bsp, write_shader_scripts

ap=argparse.ArgumentParser(); ap.add_argument('--export',type=Path,default=Path(r'C:/Experements/OE_NDS_RE/export')); ap.add_argument('--data',type=Path,default=Path(r'C:/Experements/OE_NDS_RE/usa/data')); ap.add_argument('--out',type=Path,default=Path(r'C:/Experements/OE_Release/oeds/oedspak2.pk3')); a=ap.parse_args()
work=a.export.parent/'_oeds_q3tmp'; td=work/'textures'/'oeds'; td.mkdir(parents=True,exist_ok=True)
built=[]; materials={}
for obj in sorted(a.export.glob('map_*/*.obj')):
    name=obj.stem
    tris,mats=obj_triangles(obj,'textures/oeds')
    # These recovered OBJ coordinates use Y for height and Z for map depth.
    # Keep the negative Z direction used by the DS spawn-tile coordinates.
    # This is a handedness-changing axis swap, so reverse triangle winding.
    transformed=[]
    for mat,a0,b0,c0 in tris:
        converted=[]
        for xyz,uv,color in (a0,b0,c0):
            converted.append(((xyz[0],xyz[2],xyz[1]),(uv[0],1.0-uv[1]),color))
        transformed.append((mat,converted[0],converted[2],converted[1]))
    source=a.data/'maps'/f'{name}.bsp'
    raw=source.read_bytes() if source.exists() else b''
    # DS header spawn tile (u16 at 17), facing byte 19, floor height byte 22.
    if len(raw)>=25:
        tile=struct.unpack_from('<H',raw,17)[0]
        # OBJ axis conversion maps game X/Y to Q3 X/-Y and uses Q3 Z up.
        spawn=((tile%32)*64+32,-((tile//32)*64+32),struct.unpack_from('<b',raw,22)[0]+32)
    else: spawn=(0,0,32)
    for key,shader in mats.items(): materials[key]=shader
    for tex in (obj.parent/'tex').glob('*.png'):
        Image.open(tex).convert('RGBA').save(td/(tex.stem+'.tga'))
    # Worldmodel and starts should not be emitted for menu/test-only utility scenes.
    target=work/'maps'/f'oeds_{name}.bsp'
    extra=[]
    if name=='map_m01':
        # Place the inspection spawns on distant walkable floor triangles.
        # OBJ map depth is negative, matching the DS spawn-tile conversion.
        extra=[('team_human_spawn',(85,-533,96),0),
               ('team_alien_spawn',(1963,-1323,96),0)]
    built.append(write_bsp(target,transformed,materials,spawn,f'Orcs & Elves DS {name}',extra))
if not built: raise SystemExit(f'No DS OBJ maps found under {a.export}')
write_shader_scripts(work,'oeds',materials)
out=a.out; out.parent.mkdir(parents=True,exist_ok=True); temp=out.with_suffix('.pk3.tmp')
with zipfile.ZipFile(temp,'w',zipfile.ZIP_DEFLATED) as z:
    for p in sorted(work.rglob('*')):
        if p.is_file(): z.write(p,p.relative_to(work).as_posix())
    z.writestr('maps/conversion.json',json.dumps({'format':'IBSP v46','game':'oeds','renderOnly':True,'maps':built},indent=2))
with zipfile.ZipFile(temp) as z:
    bad=z.testzip()
    if bad: raise SystemExit(f'PK3 CRC check failed: {bad}')
temp.replace(out)
print(f'OEDS: converted {len(built)} BSP maps -> {out}')
