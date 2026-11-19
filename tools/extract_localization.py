"""Extract original localization without modifying proprietary inputs.
Usage: python tools/extract_localization.py RELEASE_ROOT [--output OUTPUT_ROOT]
.lang is UTF-8 JSON, keyed by original resource/group/index or MOD byte offset.
Byte strings use a reversible Latin-1 mapping (not an assertion of font encoding).
"""
import argparse, gzip, hashlib, json, re, struct
from pathlib import Path

def u16(b,p): return struct.unpack_from('<H',b,p)[0]
def u32(b,p): return struct.unpack_from('<I',b,p)[0]
def bar_entries(b):
    table=u32(b,16); count=(u32(b,24)-table)//4
    for k in range(u16(b,6)):
        kind,first,span,index=struct.unpack_from('<4H',b,u32(b,8)+8*k)
        if kind not in (1,6): continue
        for j in range(span+1):
            i=index+j
            assert i<count
            start=u32(b,table+4*i); end=u32(b,table+4*(i+1)) if i+1<count else len(b)
            assert 0<=start<=end<=len(b)
            header=1 if kind==1 else u16(b,start)
            assert header<=end-start
            data=b[start+header:end]; name=''
            if kind==6 and data[:2]==b'\x1f\x8b':
                p=10
                if data[3]&4: p+=2+u16(data,p)
                if data[3]&8: name=data[p:data.index(0,p)].decode('ascii')
                data=gzip.decompress(data)
            yield kind,first+j,name,data

def extract(root,out,game):
    folder=root/game; entries={}; inventory=[]
    def add(key,b):
        assert key not in entries,key
        entries[key]=b.decode('latin1')
        assert entries[key].encode('latin1')==b
    bar=next(folder.glob('*.bar')); mod=next(folder.glob('*.mod'))
    for kind,rid,name,b in bar_entries(bar.read_bytes()):
        inventory.append({'type':kind,'id':rid,'name':name,'bytes':len(b)})
        if kind==1: add(f'bar.string.{rid}',b)
        elif name.lower().endswith('.txt'): add(f'bar.text.{rid}',b)
        elif game=='oe2' and rid==1002:
            n=u32(b,0); offsets=[u32(b,4+4*i) for i in range(n)]
            assert all(n*4<=a<=c<=len(b)-4 for a,c in zip(offsets,offsets[1:]))
            for g in range(n-1):
                data=b[4+offsets[g]:4+offsets[g+1]]
                # Preserve trailing empty entries; joining restores the exact group.
                parts=data.split(b'\0')
                assert b'\0'.join(parts)==data
                for i,s in enumerate(parts): add(f'strings.{g}.{i}',s)
        elif game=='oe' and name.lower().endswith('.bsp'):
            add(f'map.{rid}.name',b[5:21].split(b'\0')[0])
            p=39
            def short():
                nonlocal p
                v=u16(b,p);p+=2;return v
            n=short();p+=n*10
            n=short();p+=n*9
            a=short();c=short();p+=a*5+c*7
            n=short();p+=n*4
            n=short();p+=n*9
            n=short()
            for i in range(n):
                size=short();assert p+size<=len(b)
                add(f'map.{rid}.{i}',b[p:p+size]);p+=size
            assert p+256+2048<=len(b),(name,p,len(b))
    data=mod.read_bytes()
    source=Path(__file__).resolve().parents[1]/'src'/('cgame_'+game)
    explicit={}
    for f in source.glob('*.c'):
        text=f.read_text(encoding='utf-8')
        for name,addr in re.findall(r'#define\s+(MOD_\w+)\s+(0x[0-9a-fA-F]+)',text):
            if any(x in name for x in ('STR','FMT','GLYPH')):
                explicit[int(addr,16)]=name
    for off,name in sorted(explicit.items()):
        if 'WSTR' in name:
            end=off
            while data[end:end+2]!=b'\0\0':end+=2
            entries[f'mod.utf16.{off:08x}']=data[off:end].decode('utf-16-le')
        else: add(f'mod.{off:08x}',data[off:data.index(0,off)])
    # Include indirect string-table targets and otherwise unnamed literals in
    # the executable data region. Candidates are kept separately for review.
    start=min(explicit)
    candidates={}
    for m in re.finditer(rb'[\x09\x0a\x0d\x20-\x7e\x80-\xff]+\x00',data[start:]):
        off=start+m.start();s=m.group()[:-1]
        if off not in explicit and len(s)>=2 and any(65<=c<=90 or 97<=c<=122 for c in s):
            candidates[f'mod.{off:08x}']=s.decode('latin1')
    result={'format':'oe-localization-1','language':'en-US','byteMapping':'latin-1','sources':{p.name:hashlib.sha256(p.read_bytes()).hexdigest() for p in (bar,mod)},'strings':entries,'modCandidates':candidates}
    dest=out/game/'localization';dest.mkdir(parents=True,exist_ok=True)
    target=dest/'en-US.lang';target.write_text(json.dumps(result,ensure_ascii=False,indent=2)+'\n',encoding='utf-8')
    assert json.loads(target.read_text(encoding='utf-8'))==result
    (dest/'resources.json').write_text(json.dumps(inventory,indent=2)+'\n',encoding='utf-8')
    print(f'{game}: {len(entries)} entries, {len(candidates)} additional MOD candidates -> {target}')

if __name__=='__main__':
    ap=argparse.ArgumentParser(description=__doc__);ap.add_argument('release',type=Path);ap.add_argument('--output',type=Path)
    args=ap.parse_args()
    for game in ('oe','oe2'):extract(args.release,args.output or args.release,game)
