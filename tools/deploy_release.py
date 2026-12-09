"""Install runtime artifacts, retaining existing game data and backing up replacements."""
from pathlib import Path
import argparse, datetime, hashlib, json, os, shutil, tempfile, zipfile

root=Path(__file__).resolve().parents[1]
parser=argparse.ArgumentParser()
parser.add_argument('--target',type=Path,default=Path('C:/Experements/OE_Release'))
parser.add_argument('--client-only',action='store_true',help='Keep a running dedicated server untouched')
args=parser.parse_args()
target=args.target.resolve();build=root/'build'
if not target.is_dir():raise SystemExit(f'Missing release directory: {target}')
stamp=datetime.datetime.now().strftime('%Y%m%d-%H%M%S')
backup=target.parent/(target.name+'.backup-'+stamp)
backup.mkdir()
changes=[];saved=set()
def digest(path):return hashlib.sha256(path.read_bytes()).hexdigest()
def destination(relative):
    p=(target/relative).resolve()
    if not p.is_relative_to(target):raise ValueError(p)
    p.parent.mkdir(parents=True,exist_ok=True)
    return p
def preserve(p):
    rel=p.relative_to(target)
    if p.exists() and rel not in saved:
        q=backup/rel;q.parent.mkdir(parents=True,exist_ok=True);shutil.copy2(p,q);saved.add(rel)
def install(source,relative):
    p=destination(relative)
    if p.exists() and digest(source)==digest(p):return
    preserve(p);shutil.copy2(source,p)
    assert digest(source)==digest(p)
    changes.append({'path':str(p.relative_to(target)),'sha256':digest(p)})
def write_bytes(data,relative):
    p=destination(relative)
    if p.exists() and p.read_bytes()==data:return
    preserve(p);p.write_bytes(data)
    changes.append({'path':str(p.relative_to(target)),'sha256':digest(p)})
def update_archive(relative,entries):
    p=destination(relative)
    if p.exists():
        with zipfile.ZipFile(p) as original:
            if all(name in original.namelist() and original.read(name)==source.read_bytes()
                   for name,source in entries.items()):return
    preserve(p)
    handle,tmp=tempfile.mkstemp(prefix=p.stem+'-',suffix='.pk3',dir=p.parent);os.close(handle)
    tmp=Path(tmp)
    try:
        with zipfile.ZipFile(tmp,'w',zipfile.ZIP_DEFLATED) as out:
            if p.exists():
                with zipfile.ZipFile(p) as original:
                    out.comment=original.comment
                    for info in original.infolist():
                        if info.filename not in entries:out.writestr(info,original.read(info))
            for name,source in entries.items():out.writestr(name,source.read_bytes())
        with zipfile.ZipFile(tmp) as z:
            assert z.testzip() is None
            for name,source in entries.items():assert z.read(name)==source.read_bytes()
        os.replace(tmp,p)
    finally:
        if tmp.exists():tmp.unlink()
    changes.append({'path':str(p.relative_to(target)),'sha256':digest(p)})

for f in ['oe.exe','oe-server.exe','SDL2.dll','oe.pdb','oe-server.pdb']:
    if args.client_only and f.startswith('oe-server'):continue
    install(build/f,f)
# Keep the existing launcher filename working with the new engine.
install(build/'oe.exe','oex86_64.exe')
for game in ['oe','oe2','oeds']:
    for f in ['oegamex86_64.dll','oegamex86_64.pdb','vm/oegame.qvm']:
        install(build/game/f,Path(game)/f)
    # User-owned source data is only filled in where the release has none.
    for f in (build/game).iterdir():
        if f.suffix.lower() in ['.bar','.mod','.nds'] and not (target/game/f.name).exists():
            install(f,Path(game)/f.name)
    archive={'oe':'vms-oebrew.pk3','oe2':'vms-oe2brew.pk3','oeds':'vms-oeds.pk3'}[game]
    update_archive(Path(game)/archive,{'vm/oegame.qvm':build/game/'vm/oegame.qvm'})
    if game!='oeds':
        install(build/game/'localization/en-US.lang',Path(game)/'localization/en-US.lang')
        pack=build/game/'ru-RU.localization.pk3'
        with zipfile.ZipFile(pack) as z:
            assert z.testzip() is None
            data=z.read('localization/ru-RU.lang');assert json.loads(data)['language']=='ru-RU'
        install(pack,Path(game)/pack.name)
        maps=build/game/('oepak1.pk3' if game=='oe' else 'oe2pak1.pk3')
        with zipfile.ZipFile(maps) as z:assert z.testzip() is None
        install(maps,Path(game)/maps.name)
        write_bytes(data,Path(game)/'localization/ru-RU.lang')

for f in ['uix86_64.dll','uix86_64.pdb','vm/ui.qvm','default.cfg']:
    install(build/'base'/f,Path('base')/f)
# Preserve the release's menu artwork and scripts while refreshing its bytecode.
update_archive('base/pak0.pk3',{'vm/ui.qvm':build/'base/vm/ui.qvm'})
install(root/'base/ui/assets/3_cursor3.tga','base/ui/assets/3_cursor3.tga')
for game in ['oe','oe2','oeds']:
    for pattern in [f'*_coop_{game}x86_64.dll',f'vm/*_coop_{game}.qvm','dx12_RTX_*_pak.pk3']:
        for source in (build/game).glob(pattern):
            install(source,Path(game)/source.relative_to(build/game))
for mod in ['oemp']:
    for source in (build/mod).rglob('*'):
        if source.is_file() and (source.suffix.lower() in ['.dll','.qvm','.pdb'] or source.name in ['mod.cfg','description.txt']):
            install(source,Path(mod)/source.relative_to(build/mod))
for f in ['README-MULTIPLAYER.md','README-OE-RENDERER.md','README-OE-DS-MAPS.md','COPYING','LICENSE-GPL3.txt']:
    install(root/f,f)
install(root/'tools/README-localization.md','README-LOCALIZATION.md')
manifest={'created':datetime.datetime.now().isoformat(),'source':str(build),
          'target':str(target),'backup':str(backup),'changes':changes}
preserve(target/'DEPLOYMENT.json')
(target/'DEPLOYMENT.json').write_text(json.dumps(manifest,ensure_ascii=False,indent=2),encoding='utf8')
(backup/'deployment.json').write_text(json.dumps(manifest,ensure_ascii=False,indent=2),encoding='utf8')
print('Installed/updated:',len(changes))
print('Release:',target)
print('Backup:',backup)
