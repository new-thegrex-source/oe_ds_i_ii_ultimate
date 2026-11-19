"""Ensure restored server support does not replace the original oegame path."""
from pathlib import Path
import os,subprocess,tempfile
root=Path(__file__).resolve().parents[1];build=root/'build'
for game in ['oe','oe2','oeds']:
    for vm in [0,2]:
        home=Path(tempfile.mkdtemp(prefix=f'original-{game}-{vm}-',dir=build))
        prefix={'oe':'OE','oe2':'OE2','oeds':'OEDS'}[game]
        env=os.environ.copy()
        for name in list(env):
            if any(name.startswith(p+'_') for p in ['OE','OE2','OEDS']):env.pop(name)
        env.update({prefix+'_TICKS':'650',prefix+'_VCLOCK':'1'})
        args=[str(build/'oe.exe'),'+set','fs_basepath',str(build),'+set','fs_homepath',str(home),
              '+set','fs_game',game,'+set','logfile','2','+set','r_fullscreen','0',
              '+set','r_width','640','+set','r_height','360',
              '+set','net_ip','127.0.0.1','+set','net_port','27972',
              '+set','fs_externalLocalization','0','+set','vm_oegame',str(vm)]
        p=subprocess.Popen(args,env=env,creationflags=subprocess.CREATE_NO_WINDOW)
        try:p.wait(timeout=20)
        except subprocess.TimeoutExpired:p.kill();p.wait();raise
        log=(home/game/'qconsole.log').read_text(errors='replace')
        assert p.returncode==0,(game,vm,p.returncode,log[-2500:])
        assert 'closed itself (tick 650)' in log,(game,vm,log[-2500:])
        print(game,'DLL' if vm==0 else 'QVM','original oegame: PASS')
