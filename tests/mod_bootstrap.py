"""Load each mod's ui/cgame/game through its standard entry points, DLL and QVM."""
from pathlib import Path
import subprocess,sys,tempfile
root=Path(__file__).resolve().parents[1];build=root/'build'
(build/'base/mod-bootstrap-test.cfg').write_text('wait 3\nmod_cgame_test\nwait 3\nsv_map renderer_fixture_46\nwait 3\nquit\n')
mods=['oe','oe2','oeds']
if '--coop-only' not in sys.argv:
    mods.append('oemp')
for mod in mods:
    for vm in [0,2]:
        home=Path(tempfile.mkdtemp(prefix=f'{mod}-{vm}-',dir=build))
        args=[str(build/'oex86_64.exe'),'+set','fs_basepath',str(build),'+set','fs_homepath',str(home),
              '+set','fs_game',mod,'+set','logfile','2','+set','r_fullscreen','0',
              '+set','oe_coop','1','+set','s_initsound','0',
              '+set','r_width','640','+set','r_height','360',
              '+set','net_ip','127.0.0.1','+set','net_port','27971',
              '+set','vm_ui',str(vm),'+set','vm_cgame',str(vm),'+set','vm_game',str(vm),
              '+exec','mod-bootstrap-test.cfg']
        p=subprocess.Popen(args,creationflags=subprocess.CREATE_NO_WINDOW)
        try:p.wait(timeout=15)
        except subprocess.TimeoutExpired:p.kill();p.wait();raise
        log=(home/mod/'qconsole.log').read_text(errors='replace')
        assert p.returncode==0,(mod,vm,p.returncode,log[-4000:])
        for module in ['ui','cgame','game']:
            name='oemp' if mod=='oemp' else 'oecoop'
            if mod!='oemp':
                binary=f'{module}_coop_{mod}'
                expected=f'vm/{binary}.qvm' if vm else f'{binary}x86_64.dll'
                assert expected in log,(mod,vm,expected,log[-4000:])
            marker=f'{name}: {module} initialized'
            if mod=='oemp' and module=='game':
                marker='oemp: game shutdown'
            assert marker in log,(mod,vm,module,log[-4000:])
        print(mod,'DLL' if vm==0 else 'QVM','ui/cgame/game: PASS')
