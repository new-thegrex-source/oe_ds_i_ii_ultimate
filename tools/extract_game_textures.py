#!/usr/bin/env python3
"""Extract Orcs & Elves game textures directly from BREW BAR and NDS ROM files."""
from __future__ import annotations

import argparse
import gzip
import hashlib
import io
import json
import re
import struct
from pathlib import Path

from PIL import Image


def u16(b, p=0): return struct.unpack_from('<H', b, p)[0]
def u32(b, p=0): return struct.unpack_from('<I', b, p)[0]


def bar_entries(b):
    table = u32(b, 16)
    count = (u32(b, 24) - table) // 4
    for k in range(u16(b, 6)):
        kind, first, span, index = struct.unpack_from('<4H', b, u32(b, 8) + 8*k)
        if kind not in (1, 6):
            continue
        for j in range(span + 1):
            i = index + j
            if i >= count: raise ValueError('BAR table index out of range')
            start = u32(b, table + 4*i)
            end = u32(b, table + 4*(i+1)) if i+1 < count else len(b)
            if not 0 <= start <= end <= len(b): raise ValueError('invalid BAR offsets')
            header = 1 if kind == 1 else u16(b, start)
            data = b[start + header:end]
            name = ''
            if kind == 6 and data[:2] == b'\x1f\x8b':
                flags = data[3]
                p = 10
                if flags & 4: p += 2 + u16(data, p)
                if flags & 8:
                    z = data.index(0, p); name = data[p:z].decode('ascii', 'replace')
                data = gzip.decompress(data)
            yield kind, first + j, name, data


def save_png(image, path):
    path.parent.mkdir(parents=True, exist_ok=True)
    image.save(path, format='PNG', optimize=True)


def extract_bmps(entries, out):
    found = []
    for kind, rid, name, data in entries:
        if not name.lower().endswith('.bmp') or not data.startswith(b'BM'):
            continue
        try:
            im = Image.open(io.BytesIO(data)).convert('RGBA')
            px = im.load()
            for y in range(im.height):
                for x in range(im.width):
                    r, g, b, a = px[x, y]
                    if r >= 248 and g <= 3 and b >= 248:
                        px[x, y] = (r, g, b, 0)
            safe = re.sub(r'[^A-Za-z0-9_.-]+', '_', Path(name).name)
            dest = out / 'ui' / f'{rid:05d}_{safe[:-4]}.png'
            save_png(im, dest)
            found.append({'id': rid, 'name': name, 'file': str(dest.relative_to(out)), 'width': im.width, 'height': im.height})
        except Exception as e:
            print(f'Warning: failed BMP {rid} {name}: {e}')
    return found


def rgb565(v):
    # Match the BREW extractor's RGB565 -> RGB888 expansion (channel bits shifted,
    # not stretched to 255). The mobile renderer used this exact conversion.
    return ((v >> 11 & 31) << 3, (v >> 5 & 63) << 2, (v & 31) << 3, 255)


def brew_transparency(palette):
    """Return the transparent palette index used by the BREW extractor."""
    trans = -1
    for i, color in enumerate(palette):
        r, g, b, _ = rgb565(color)
        if r == 0 and g == 0 and b == 0 and i == 0:
            trans = i
        elif (r, g, b) == (248, 252, 248):
            trans = i
        elif (r, g, b) in ((248, 0, 248), (0, 252, 248), (0, 248, 248),
                           (0, 240, 248), (0, 244, 248)):
            trans = i
            break
        elif r == 0 and g == 0 and b == 0 and i == 255:
            trans = i
    return trans


def brew_rotate90andflip(pixels, width, height):
    """Port of rotate90andflip() from the BREW reference extractor."""
    length = width * height
    output = bytearray(length)
    width0 = length // height
    bit1 = width0
    bit2 = 1
    bit3 = 0
    offset = length
    for i, pixel in enumerate(pixels[:length]):
        output[length - offset + bit3] = pixel
        offset = length if bit2 == height else length - bit1
        if bit2 == height:
            bit2 = 0
            bit3 += 1
        bit2 += 1
        bit1 = width0 * bit2
    return output


def palette_rgba(palette, index, transparent=-1):
    color = rgb565(palette[index % len(palette)]) if palette else (0, 0, 0, 255)
    if index == transparent:
        return color[:3] + (0,)
    return color


def read_palettes(data):
    n = u16(data); p = 2; pals = []
    for _ in range(n):
        if p + 2 > len(data): raise ValueError('truncated palette table')
        count = u16(data, p); p += 2
        if p + count * 2 > len(data): raise ValueError('truncated palette')
        pals.append([u16(data, p + i*2) for i in range(count)])
        p += count * 2
    return pals


def read_brew_mappings(data):
    if len(data) < 24: raise ValueError('short mappings')
    counts = struct.unpack_from('<6I', data)
    p = 24; maps = []
    for count in counts[:3]:
        arr = []
        for _ in range(count):
            if p + 8 > len(data): raise ValueError('truncated mappings records')
            arr.append(struct.unpack_from('<II', data, p)); p += 8
        maps.append(arr)
    return maps


def decode_brew_texel(t, count):
    if not t: raise ValueError('empty texel block')
    fmt = t[0]
    raw = t[1:]
    if fmt == 4:
        vals = []
        for b in raw:
            vals.extend((b & 15, b >> 4))
        return vals[:count]
    return list(raw[:count]) + [0] * max(0, count - len(raw))


def read_brew_shapes(data):
    if len(data) < 4: return b''
    total = u32(data)
    if total > len(data) - 4: raise ValueError('invalid bitshapes size')
    return data


def brew_shape(data, offset):
    p = 4 + offset
    if p + 12 > len(data): raise ValueError(f'bad bitshape offset {offset}')
    texel = u32(data, p)
    x0, x1, y0, y1 = data[p+8:p+12]
    rows = y1-y0+1; cb = (rows+7)//8
    return texel, x0, x1, y0, y1, data[p+12:p+12+cb*(x1-x0+1)]


def brew_records(entries, game):
    byid = {rid: data for _, rid, _, data in entries}
    if game == 'oe':
        maps = read_brew_mappings(byid[5007]); pals = read_palettes(byid[5005]); shapes = read_brew_shapes(byid[5006])
        def get_tex(kind, number): return byid.get(({1:7512, 2:7000, 3:9000}[kind]) + number)
    else:
        maps = read_brew_mappings(byid[1004]); pals = read_palettes(byid[1003]); shapes = read_brew_shapes(byid[1005])
        def get_tex(kind, number):
            raw = byid[{1:1007, 2:1008, 3:1006}[kind]]
            n = u32(raw)
            if number >= n: return None
            table = 4 + 4 * n
            if table > len(raw): return None
            start = table + u32(raw, 4 + number*4)
            end = table + u32(raw, 4 + (number+1)*4) if number+1 < n else len(raw)
            if start >= len(raw) or end < start or end > len(raw): return None
            return raw[start:end]
    kind_names = {1:('WTEXELS','WALL',117,117), 2:('FTEXELS','FLAT',64,64), 3:('STEXELS','SPRITE',88,88)}
    seen = set(); images = []
    for kind, records in enumerate(maps, 1):
        folder, prefix, w, h = kind_names[kind]
        for record_id, (declared, palid) in enumerate(records):
            number = declared
            shape = None
            if kind == 3:
                shape = brew_shape(shapes, number)
                number = shape[0]
            if not 0 <= palid < len(pals): continue
            key = (kind, number, palid)
            if key in seen: continue
            t = get_tex(kind, number)
            if not t: continue
            seen.add(key)
            if kind == 3:
                _, x0,x1,y0,y1,mask = shape
                rows = y1 - y0 + 1
                cb = (rows + 7) // 8
                width = x1 - x0 + 1
                padded_height = cb * 8
                needed = sum(byte.bit_count() for byte in mask)
                expected = width * padded_height
                if len(mask) * 8 != expected:
                    raise ValueError(f'bad sprite mask size for shape {declared}: {len(mask)} bytes, expected {expected // 8}')
            else:
                needed=w*h
            idx = decode_brew_texel(t, needed)
            pal = pals[palid]
            rgba = bytearray()
            if kind == 1:
                rotated = brew_rotate90andflip(idx, w, h)
                for color_index in rotated:
                    rgba.extend(palette_rgba(pal, color_index))
            elif kind == 2:
                rotated = brew_rotate90andflip(idx, w, h)
                for color_index in rotated:
                    rgba.extend(palette_rgba(pal, color_index))
            else:
                _, x0,x1,y0,y1,mask = shape
                rows = y1 - y0 + 1
                width = x1 - x0 + 1
                padded_height = ((rows + 7) // 8) * 8
                trans = brew_transparency(pal)
                # The extractor's transparency fixes are keyed by sprite map
                # record id, rather than by the STEXELS block number.
                if record_id in (853, 854, 855, 856):
                    trans = -1
                elif record_id in (921, 924):
                    trans = 223
                elif record_id == 922:
                    trans = 254
                elif record_id == 923:
                    trans = 147
                elif record_id in ({3, 4} | set(range(925, 929)) | set(range(953, 957)) |
                                   set(range(985, 989)) | set(range(993, 1001)) | set(range(1005, 1009))):
                    trans = 0
                raster = bytearray(width * padded_height)
                texel_pos = 0
                bit_pos = 0
                for byte in mask:
                    for bit in range(8):
                        if byte & (1 << bit):
                            raster[bit_pos] = idx[texel_pos] if texel_pos < len(idx) else 0
                            texel_pos += 1
                        else:
                            raster[bit_pos] = trans & 0xFF
                        bit_pos += 1
                rotated = brew_rotate90andflip(raster, width, padded_height)
                # Png_Create writes the first width*heightOrg pixels after the
                # transform, and stores these offsets in its grAb chunk.
                rgba = bytearray()
                for color_index in rotated[:width * rows]:
                    rgba.extend(palette_rgba(pal, color_index, trans))
                w, h = width, rows
            # Retain alternate palette variants when the same source texels have multiple palettes.
            file = f'{prefix}{number}_PAL{palid}.png'
            im = Image.frombytes('RGBA',(w,h),bytes(rgba))
            meta = {'type':prefix, 'number':number, 'palette':palid, 'declared':declared}
            if kind == 3:
                meta.update({'sprite_record': record_id, 'offset_x': 44 - x0, 'offset_y': 88 - y0})
            images.append((str(Path(folder)/file), im, meta))
    return images


def extract_brew(game, bar, out):
    previous = out / 'manifest.json'
    if previous.is_file():
        old = json.loads(previous.read_text(encoding='utf-8'))
        for item in old.get('ui_bitmaps', []) + old.get('game_textures', []):
            stale = out / item['file']
            if stale.is_file(): stale.unlink()
    entries = list(bar_entries(bar.read_bytes()))
    ui = extract_bmps(entries, out)
    generated = brew_records(entries, game)
    for rel, im, _meta in generated: save_png(im, out / rel)
    return {'source': str(bar), 'sha256': hashlib.sha256(bar.read_bytes()).hexdigest(), 'ui_bitmaps': ui,
            'game_textures': [{'file': rel, **meta, 'width': im.width, 'height': im.height} for rel, im, meta in generated]}


def nitrofs_files(rom):
    b = rom.read_bytes()
    fnt_ofs, fnt_size, fat_ofs, fat_size = struct.unpack_from('<4I', b, 0x40)
    if not fnt_ofs or fnt_ofs+fnt_size > len(b) or fat_ofs+fat_size > len(b): raise ValueError('invalid NitroFS offsets')
    fnt = b[fnt_ofs:fnt_ofs+fnt_size]; fat = b[fat_ofs:fat_ofs+fat_size]
    root_sub, root_file, root_dirs = struct.unpack_from('<IHH', fnt, 0)
    dir_count = root_dirs
    result = {}
    def walk(dirid, prefix, subofs, firstfile):
        pos = subofs; fileid = firstfile
        while pos < len(fnt):
            typelen = fnt[pos]; pos += 1
            if typelen == 0: break
            isdir = bool(typelen & 0x80); n = typelen & 0x7f
            if pos+n > len(fnt): raise ValueError('bad FNT entry')
            name = fnt[pos:pos+n].decode('shift_jis', 'replace'); pos += n
            if isdir:
                child = u16(fnt, pos) - 0xF000; pos += 2
                if child >= dir_count: raise ValueError('invalid FNT child dir')
                child_sub, child_first, _ = struct.unpack_from('<IHH', fnt, 8*child)
                walk(child, prefix + name + '/', child_sub, child_first)
            else:
                start,end=struct.unpack_from('<II',fat,8*fileid)
                if not (start <= end <= len(b)): raise ValueError('invalid FAT file')
                result[prefix+name]=b[start:end]; fileid += 1
    walk(0, '', root_sub, root_file)
    return result


def lz10(src):
    if src[0] != 0x10: return src
    size = src[1] | src[2]<<8 | src[3]<<16; out=bytearray(); p=4
    while len(out)<size:
        flags=src[p]; p+=1
        for bit in range(7,-1,-1):
            if len(out)>=size: break
            if flags & (1<<bit):
                a,b=src[p],src[p+1];p+=2
                n=(a>>4)+3; disp=((a&15)<<8|b)+1
                for _ in range(n): out.append(out[-disp])
            else: out.append(src[p]);p+=1
    return bytes(out[:size])


def nds_palettes(data, ends):
    pals=[]; prev=0
    for end in ends:
        if end < prev or end > len(data) or (end-prev) & 1: raise ValueError('invalid NDS palette offsets')
        pals.append([u16(data, prev+i*2) for i in range((end-prev)//2)])
        prev=end
    return pals


def nds_key_transparent(pal):
    if not pal: return False
    v=pal[0]
    first=((v&31)<<3,((v>>5)&31)<<3,((v>>10)&31)<<3)
    return first in {(248,248,56),(248,0,248),(240,0,248),(232,0,248),(248,0,0),(0,248,248)}


def extract_nds_texture(tex, pal, w, h, fmt, clear0=False):
    pix=lz10(tex); rgba=bytearray(w*h*4)
    def color(v,a=255):
        # Match the reference extractor's 5-bit channel expansion (value << 3).
        return ((v&31)<<3,((v>>5)&31)<<3,((v>>10)&31)<<3,a)
    def byte(i): return pix[i] if 0 <= i < len(pix) else 0
    def pal_color(i): return color(pal[i] if 0 <= i < len(pal) else 0x7c1f)
    key_transparent=nds_key_transparent(pal)
    pal_count=max(1,len(pal))
    mode1_last=pal_count-1
    mode6_last=7 if pal_count>8 and color(pal[8])[:3]==(248,192,56) else 0
    for y in range(h):
        for x in range(w):
            # Match the reference extractor's ReverseBytes transform (vertical flip).
            i=(h-1-y)*w+x
            if fmt==1:
                v=byte(i); alpha=v if v < 256-pal_count else 255
                c=pal_color(v%pal_count)[:3]+(alpha,)
            elif fmt==2:
                v=byte(i//4)>>(2*(i&3))&3; c=(0,0,0,0) if key_transparent and v==0 else pal_color(v)
            elif fmt==3:
                v=byte(i//2)>>(4*(i&1))&15; c=(0,0,0,0) if key_transparent and v==0 else pal_color(v)
            elif fmt==4:
                v=byte(i); c=(0,0,0,0) if key_transparent and v==0 else pal_color(v)
            elif fmt==6:
                v=byte(i); alpha=v if mode6_last==7 and v < 256-pal_count else 255
                c=pal_color(v%(mode6_last+1))[:3]+(alpha,)
            elif fmt==7:
                v=byte(i*2)|(byte(i*2+1)<<8); c=color(v,255 if v&0x8000 else 0)
            else:
                c=(255,0,255,255)
            rgba[(y*w+x)*4:(y*w+x+1)*4]=bytes(c)
    return Image.frombytes('RGBA',(w,h),bytes(rgba))


def extract_ds(rom, out):
    previous = out / 'manifest.json'
    if previous.is_file():
        old = json.loads(previous.read_text(encoding='utf-8'))
        for item in old.get('exported', []):
            stale = out / item['file']
            if stale.is_file(): stale.unlink()
    for stale_name in ('shaders.bin.lz', 'palettes.bin.lz'):
        stale = out / 'raw' / stale_name
        if stale.is_file(): stale.unlink()
    files=nitrofs_files(rom)
    def find(suffix):
        matches=[(k,v) for k,v in files.items() if k.lower().endswith(suffix.lower())]
        if not matches: raise ValueError(f'not found in NDS filesystem: {suffix}')
        return matches[0]
    shader_name, shader_raw=find('shaders.bin.lz')
    shader_raw=lz10(shader_raw)
    tex_name, texels=find('textures/texels.bin')
    pal_name, paldata=find('textures/palettes.bin.lz')
    paldata=lz10(paldata)
    b=shader_raw; nPal,nTex,nModels,nShaders=struct.unpack_from('<4I',b); p=16; tex_desc=[]; prev=0
    for i in range(nTex):
        flags, slog,tlog,wb,hb=b[p:p+5];end=u32(b,p+5);size=u16(b,p+9);p+=11
        w=wb or 256;h=hb or 256
        tex_desc.append((flags&15,flags&0x80,slog,tlog,w,h,prev,end,size));prev=end
    pal_ends=[u32(b,p+4*i) for i in range(nPal)];p+=nPal*4
    model_ends=[u32(b,p+4*i) for i in range(nModels)];p+=nModels*4
    shaders=[]
    for _ in range(nShaders):
        flag=b[p];key=u16(b,p+1);pi=u16(b,p+3);ti=u16(b,p+5);n=b[p+7];extra=b[p+8:p+8+n];p+=8+n
        shaders.append((flag,key,pi,ti,extra))
    palettes=nds_palettes(paldata,pal_ends); dest=out/'textures'
    done=set(); images=[]
    for idx,(flag,key,palid,texid,extra) in enumerate(shaders):
        if texid>=len(tex_desc) or palid>=len(palettes): continue
        fmt,alpha,slog,tlog,w,h,start,end,size=tex_desc[texid]
        if end>len(texels) or start>=end: continue
        clear0=fmt in (2,3,4) and nds_key_transparent(palettes[palid])
        ident=(texid,palid,clear0)
        if ident in done: continue
        done.add(ident)
        try: im=extract_nds_texture(texels[start:end],palettes[palid],w,h,fmt,clear0)
        except Exception as e:
            print(f'Warning: DS texture {texid}/{palid}: {e}'); continue
        rel=Path('textures')/f'tex{texid:04d}_pal{palid:03d}.png'
        save_png(im,out/rel)
        images.append({'file':str(rel),'texture':texid,'palette':palid,'shader':idx,'key':key,'format':fmt,'alphaFlag':bool(alpha),'clear0':clear0,'width':w,'height':h})
    # Also preserve the native source tables so every shader/palette association is recoverable.
    rawdir=out/'raw';rawdir.mkdir(parents=True,exist_ok=True)
    native = {'shaders.bin': shader_raw, 'textures/texels.bin': texels, 'textures/palettes.bin': paldata}
    supplemental=[]
    for src,dst in (('uifont.bin','uifont.bin'),('images/UI_Shapes.bin','images/UI_Shapes.bin'),
                    ('images/UI_Shape_Offset.bin','images/UI_Shape_Offset.bin'),
                    ('images/UI_Palettes.bin','images/UI_Palettes.bin'),
                    ('images/UI_Palette_Offset.bin','images/UI_Palette_Offset.bin')):
        if src in files:
            native[dst]=files[src]; supplemental.append(str(Path('raw')/dst))
    for name,data in native.items():
        target=rawdir/name;target.parent.mkdir(parents=True,exist_ok=True);target.write_bytes(data)
    return {'source':str(rom),'decoder_reference':'https://github.com/Erick194/ORCS-AND-ELVES-DS-EXTRACTOR/blob/master/main.cpp','decode_notes':'Uses the reference extractor texture/palette mapping, vertical pixel reversal, RGB555 expansion, and format-specific palette transparency/alpha handling.','nitrofs_paths':{'shaders':shader_name,'texels':tex_name,'palettes':pal_name},'sha256':hashlib.sha256(rom.read_bytes()).hexdigest(),'texture_count':nTex,'shader_count':nShaders,'exported':images,'supplemental_visual_resources':supplemental}


def main():
    ap=argparse.ArgumentParser(); ap.add_argument('--release',type=Path,default=Path(r'C:\Experements\OE_Release')); ap.add_argument('--nds',type=Path,default=Path(r'C:\Experements\OE_NDS\Orcs & Elves (USA) (En,Fr,De,Es,It).nds')); ap.add_argument('--output',type=Path,default=Path(r'C:\OrcsSDK\TEXTURES')); ap.add_argument('--only-ds',action='store_true',help='extract only the DS ROM, leaving BREW outputs untouched')
    a=ap.parse_args()
    manifests={}
    if not a.only_ds:
        for game,barname in (('oe','orcsandelves.bar'),('oe2','orcsandelves2.bar')):
            bar=a.release/game/barname
            if not bar.is_file(): raise FileNotFoundError(bar)
            out=a.output/game;out.mkdir(parents=True,exist_ok=True)
            manifests[game]=extract_brew(game,bar,out)
            print(f'{game}: {len(manifests[game]["ui_bitmaps"])} BMPs + {len(manifests[game]["game_textures"])} game textures')
    out=a.output/'oeds';out.mkdir(parents=True,exist_ok=True)
    manifests['oeds']=extract_ds(a.nds,out)
    print(f'oeds: {len(manifests["oeds"]["exported"])} shader texture variants')
    for game,data in manifests.items():
        p=a.output/game/'manifest.json';p.write_text(json.dumps(data,indent=2)+'\n',encoding='utf-8')
        print(f'manifest: {p}')

if __name__=='__main__': main()
