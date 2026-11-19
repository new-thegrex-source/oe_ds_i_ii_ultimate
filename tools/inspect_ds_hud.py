"""Decode original DS shaders for reverse-engineering previews, not release assets."""
from pathlib import Path
import struct,json
from PIL import Image,ImageDraw
data=Path('C:/Experements/OE_NDS_RE/usa/data');out=Path('ds-ui-work');out.mkdir(exist_ok=True)
u32=lambda b,p:struct.unpack_from('<I',b,p)[0]
u16=lambda b,p:struct.unpack_from('<H',b,p)[0]
def lz(b):
 if b[0]!=16:return b
 n=int.from_bytes(b[1:4],'little');d=bytearray();p=4
 while len(d)<n:
  flags=b[p];p+=1
  for bit in range(7,-1,-1):
   if len(d)>=n:break
   if flags&(1<<bit):
    a,c=b[p:p+2];p+=2;length=(a>>4)+3;dist=((a&15)<<8|c)+1
    for j in range(length):d.append(d[-dist])
   else:d.append(b[p]);p+=1
 return d[:n]
b=(data/'shaders.bin').read_bytes();np,nt,nm,ns=struct.unpack_from('<4I',b);p=16;tex=[];last=0
for i in range(nt):
 end=u32(b,p+5);tex.append((b[p]&15,b[p+3] or 256,b[p+4] or 256,last,end));last=end;p+=11
pe=[0]+[u32(b,p+4*i) for i in range(np)];p+=4*(np+nm)
pixels=(data/'textures/texels.bin').read_bytes();pal=(data/'textures/palettes.bin').read_bytes();rows=[];meta=[]
for i in range(ns):
 flag=b[p];key,pi,ti=struct.unpack_from('<3H',b,p+1);n=b[p+7];p+=8+n
 if key//16<500:continue
 fmt,w,h,start,end=tex[ti];raw=lz(pixels[start:end]);im=Image.new('RGBA',(w,h));px=[]
 for j in range(w*h):
  alpha=255
  if fmt==7:
   v=u16(raw,j*2);alpha=255 if v&32768 else 0
  else:
   if fmt==1:idx=raw[j]&31;alpha=(raw[j]>>5)*255//7
   elif fmt==2:idx=(raw[j//4]>>((j%4)*2))&3;alpha=255 if idx else 0
   elif fmt==3:idx=(raw[j//2]>>((j%2)*4))&15;alpha=255 if idx else 0
   elif fmt==4:idx=raw[j];alpha=255 if idx else 0
   elif fmt==6:idx=raw[j]&7;alpha=(raw[j]>>3)*255//31
   else:idx=0
   v=u16(pal,pe[pi]+2*idx)
  px.append(((v&31)*255//31,((v>>5)&31)*255//31,((v>>10)&31)*255//31,alpha))
 im.putdata(px);im.save(out/f'{key//16:04x}-{key%16}.png');rows.append((key,im));meta.append({'id':key//16,'frame':key%16,'w':w,'h':h})
sheet=Image.new('RGB',(8*150,((len(rows)+7)//8)*130),(48,48,48));draw=ImageDraw.Draw(sheet)
for i,(key,im) in enumerate(rows):
 x=i%8*150;y=i//8*130;small=im.copy();small.thumbnail((146,108));sheet.paste(small,(x,y),small);draw.text((x,y+110),f'{key//16:03x}:{key%16} {im.width}x{im.height}',fill='white')
sheet.save(out/'contact.png');(out/'textures.json').write_text(json.dumps(meta,indent=2));print('Decoded',len(rows),'shader images')
