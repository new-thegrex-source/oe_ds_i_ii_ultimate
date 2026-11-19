"""Build separate id Tech 3 DLL/QVM modules for oecoop, oe2coop and oemp."""
from pathlib import Path
import argparse, shutil, subprocess
root=Path(__file__).resolve().parents[1]
parser=argparse.ArgumentParser()
parser.add_argument('--qvm-only',action='store_true')
parser.add_argument('--configuration',choices=['Release','Debug'],default='Release')
args=parser.parse_args()
msbuild=Path('C:/Program Files/Microsoft Visual Studio/2022/Community/MSBuild/Current/Bin/MSBuild.exe')
def run(argv,cwd=root):
    result=subprocess.run(list(map(str,argv)),cwd=cwd,stdout=subprocess.PIPE,stderr=subprocess.STDOUT)
    if result.returncode:
        print(result.stdout.decode(errors='replace'));raise SystemExit(result.returncode)
for mod in ['oecoop','oe2coop','oemp']:
    out=root/'build'/mod;out.mkdir(parents=True,exist_ok=True)
    for f in (root/mod).iterdir():
        if f.is_file():shutil.copy2(f,out/f.name)
    for module in ['game','cgame','ui']:
        if not args.qvm_only:
            run([msbuild,root/'vs2022/mod-module.vcxproj',f'/p:Configuration={args.configuration}',
                 '/p:Platform=x64',f'/p:ModName={mod}',f'/p:ModModule={module}','/v:quiet','/nologo'])
        obj=root/'build/obj/qvm-mods'/mod/module;obj.mkdir(parents=True,exist_ok=True)
        vm=out/'vm';vm.mkdir(exist_ok=True)
        module_defines=['-DQ3_VM','-Dinline=']
        if module=='game':module_defines.append('-DMOD_GAME')
        elif module=='cgame':module_defines.append('-DMOD_CGAME')
        run([root/'build/tools/q3lcc.exe','-Wf-unsigned_char=1',*module_defines,
             '-I../../../cgame_common/vmlibc','-I../../../qcommon','-I../../../game',
             '-o',obj/'main.asm','main.c'],root/'src/mods'/mod/module)
        run([root/'build/tools/q3asm.exe','-o',vm/(module+'.qvm'),obj/'main.asm',
             root/'src/mods/common/syscalls.asm'])
        print(mod,module,'built')
