"""Load every converted map with the engine, then compare in-game rendering paths."""
from pathlib import Path
import os,subprocess,shutil,tempfile
r=Path(__file__).resolve().parents[1];rel=Path(os.environ.get('OE_TEST_RELEASE','C:/Experements/OE_Release'))
for game,pref in [('oe','OE'),('oe2','OE2')]:
 h=Path(tempfile.mkdtemp(prefix='converted-map-test-'+game+'-',dir=r/'build'));(h/game).mkdir()
 shutil.copy2(r/'build'/game/'oegamex86_64.dll',h/game/'oegamex86_64.dll')
 pack='oepak1.pk3' if game=='oe' else 'oe2pak1.pk3'
 shutil.copy2(r/'build'/game/pack,h/game/pack)
 env=os.environ.copy()
 for k in list(env):
  if k.startswith(('OE_','OE2_','OEDS_')):env.pop(k)
 env.update({pref+'_TICKS':'2600',pref+'_VCLOCK':'1',pref+'_KEYS':','.join(str(t)+':select' for t in range(750,1800,100)),pref+'_CMDS':'500:oe_brewdscheck;650:oe_test_start;2000:screenshot original;2100:set oe_useDSmapsOverBREW 1;2400:screenshot converted'})
 args=[str(r/'build/oe.exe'),'+set','fs_basepath',str(rel),'+set','fs_homepath',str(h),'+set','fs_game',game,'+set','vm_oegame','0','+set','developer','1','+set','fs_externalLocalization','0','+set','oe_useDSmapsOverBREW','0','+set','r_fullscreen','0','+set','r_width','960','+set','r_height','540']
 with open(h/'out.txt','w') as out,open(h/'err.txt','w') as err:
  p=subprocess.Popen(args,env=env,stdout=out,stderr=err);p.wait(timeout=55)
 print(game,p.returncode,h,flush=True)
 log=(h/'err.txt').read_text(errors='replace');print('\n'.join(x for x in log.splitlines() if any(s in x.lower() for s in ['brew','triangles','unexpected','error','max_poly'])),flush=True)
 assert ('BREW DS map check: '+('11' if game=='oe' else '14')+' maps, 0 failures') in log
 assert 'Converted DS geometry active for BREW resource' in log
 assert 'map_dsbrew/' not in log
 assert p.returncode==0
