"""Small original IBSP fixtures for renderer smoke testing (no game assets)."""
import struct
from pathlib import Path
p=lambda fmt,*v:struct.pack('<'+fmt,*v)
root=Path(__file__).resolve().parents[1]/'build/base/maps';root.mkdir(parents=True,exist_ok=True)
lumps=[b'']*17
lumps[0]=b'{\n"classname" "worldspawn"\n}\n{\n"classname" "info_player_deathmatch"\n"origin" "0 0 48"\n}\n\0'
lumps[1]=p('64sii',b'textures/renderer_fixture/white',0,1)
lumps[2]=p('4f',0,0,1,0)
lumps[3]=p('9i',0,-1,-1,-64,-64,0,64,64,64)
lumps[4]=p('12i',0,0,-64,-64,0,64,64,64,0,1,0,0)
lumps[5]=p('i',0)
lumps[7]=p('6f4i',-64,-64,0,64,64,64,0,1,0,0)
for x,y,u,v in [(-64,-64,0,0),(64,-64,1,0),(64,64,1,1),(-64,64,0,1)]:
 lumps[10]+=p('10f4B',x,y,0,u,v,0,0,0,0,1,255,255,255,255)
lumps[11]=p('6i',0,1,2,0,2,3)
lumps[13]=p('12i12f2i',0,-1,1,0,4,0,6,-1,0,0,0,0,*([0.0]*11+[1.0]),0,0)
lumps[15]=bytes([128,128,128,128,128,128,0,0])*9
lumps[16]=p('2iB',1,1,255)
for version in [46,47]:
 offset=144;header=b'IBSP'+p('i',version);data=b''
 for lump in lumps:
  header+=p('2i',offset,len(lump));data+=lump;offset+=len(lump)
 (root/f'renderer_fixture_{version}.bsp').write_bytes(header+data)
(root.parent/'renderer-bsp-test.cfg').write_text('map renderer_fixture_46\nwait 3\nmap renderer_fixture_47\nwait 3\nquit\n')
print('Generated BSP46/47 fixtures')
