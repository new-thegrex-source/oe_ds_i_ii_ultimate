"""Compare actual engine frames and CPU timings for both HD weapon paths.
Uses owned assets from OE_Release and an isolated configuration per run.
"""
from pathlib import Path
import argparse,json,os,re,subprocess,tempfile,time,ctypes
root=Path(__file__).resolve().parents[1]
p=argparse.ArgumentParser();p.add_argument('--width',type=int,default=960);p.add_argument('--height',type=int,default=540);p.add_argument('--games',nargs='+',default=['oe','oe2']);p.add_argument('--maps',type=int,default=0);p.add_argument('--real-time',action='store_true');p.add_argument('--effects',action='store_true');p.add_argument('--modes',nargs='+',type=int,default=[0,1]);a=p.parse_args()
release=Path('C:/Experements/OE_Release');results=[]
for game in a.games:
 for mode in a.modes:
  home=Path(tempfile.mkdtemp(prefix=f'gpu-weapons-{game}-{mode}-',dir=root/'build'));(home/game).mkdir()
  import shutil
  shutil.copy2(root/'build'/game/'oegamex86_64.dll',home/game/'oegamex86_64.dll')
  prefix={'oe':'OE','oe2':'OE2'}[game];env=os.environ.copy()
  for key in list(env):
   if key.startswith(('OE_','OE2_','OEDS_')):env.pop(key)
  env.update({prefix+'_TICKS':'1400',prefix+'_VCLOCK':'0' if a.real_time else '1',prefix+'_KEYS':','.join(f'{t}:select' for t in range(100,901,100)),prefix+'_CMDS':'50:oe_test_start;1000:oe_renderStats reset;1001:oe_gpuWeaponStats reset;1350:oe_renderStats;1351:oe_gpuWeaponStats;1370:screenshot comparison'})
  if a.real_time:
   env.pop(prefix+'_VCLOCK',None)
   env[prefix+'_TICKS']='800'
   env[prefix+'_KEYS']=','.join(f'{t}:select' for t in range(100,551,50))
   env[prefix+'_CMDS']='50:oe_test_start;600:oe_renderStats reset;601:oe_gpuWeaponStats reset;760:oe_renderStats;761:oe_gpuWeaponStats;780:screenshot comparison' 
  if a.effects:env[prefix+'_CMDS']+=';1100:oe_test_fade;1105:screenshot fade'
  args=[str(root/'build/oe.exe'),'+set','fs_basepath',str(release),'+set','fs_homepath',str(home),'+set','fs_game',game,'+set','in_xinput','0','+set','in_joystick','0','+set','vm_oegame','0','+set','developer','1','+set','fs_externalLocalization','0','+set','oe_gpuWeapons',str(mode),'+set','oe_useDSmapsOverBREW',str(a.maps),'+set','oe_moveMode','0','+set','r_fullscreen','0','+set','r_width',str(a.width),'+set','r_height',str(a.height),'+set','r_swapInterval','0','+set','com_maxfps','250']
  start=time.perf_counter()
  with (home/'stdout.log').open('w') as out,(home/'stderr.log').open('w') as err:
   process=subprocess.Popen(args,env=env,stdout=out,stderr=err)
   # Keep benchmark windows out of focus so physical input cannot alter the scene.
   user32=ctypes.windll.user32
   hidden=[False]
   callback_type=ctypes.WINFUNCTYPE(ctypes.c_bool,ctypes.c_void_p,ctypes.c_void_p)
   def hide_window(hwnd,param):
    pid=ctypes.c_ulong();user32.GetWindowThreadProcessId(ctypes.c_void_p(hwnd),ctypes.byref(pid))
    if pid.value==process.pid:
     user32.ShowWindow(ctypes.c_void_p(hwnd),0);hidden[0]=True
    return True
   callback=callback_type(hide_window)
   for attempt in range(100):
    user32.EnumWindows(callback,0)
    if hidden[0] or process.poll() is not None:break
    time.sleep(0.05)
   try:code=process.wait(timeout=240)
   except subprocess.TimeoutExpired:process.kill();process.wait();raise
  log=(home/'stdout.log').read_text(errors='replace')+(home/'stderr.log').read_text(errors='replace')
  assert code==0,(code,log[-2000:]);assert f'closed itself (tick {env[prefix+"_TICKS"]})' in log
  stats=re.search(r'GPU weapon stats: queued (\d+), presented (\d+), CPU fallback (\d+)',log)
  assert stats,log[-2000:]
  if mode:
   assert int(stats[1])>0 and int(stats[2])>0,stats[0]
   if a.effects:assert int(stats[3])>0,stats[0]
  if a.maps:assert 'Converted DS geometry active for BREW resource' in log,log[-2000:]
  else:assert 'Converted DS geometry active for BREW resource' not in log,log[-2000:]
  if a.effects:assert (home/game/'screenshots/fade.tga').exists()
  lines=[s for s in log.splitlines() if any(x in s for x in ['samples,','Profile elapsed','GPU weapon stats','HD first-person','geometry active'])]
  result={'game':game,'gpu':mode,'maps':a.maps,'width':a.width,'height':a.height,'seconds':time.perf_counter()-start,'home':str(home),'stats':lines};results.append(result);print(json.dumps(result,ensure_ascii=False),flush=True)
if a.effects and a.modes==[0,1] and not a.real_time:
 from PIL import Image,ImageChops
 for game in a.games:
  paths=[Path(t['home'])/game/'screenshots' for t in results if t['game']==game]
  fades=[Image.open(t/'fade.tga').convert('RGB') for t in paths]
  assert fades[0].tobytes()==fades[1].tobytes(),(game,'fade changed')
  frames=[Image.open(t/'comparison.tga').convert('RGB') for t in paths]
  box=ImageChops.difference(*frames).getbbox()
  if box:
   w,h=frames[0].size
   assert box[0]>=w*0.5 and box[2]<=w*0.85 and box[1]>=h*0.15 and box[3]<=h*0.9,(game,'non-weapon pixels changed',box)
  print(game,'fade matches exactly; differences confined to GPU-filtered weapon: PASS',flush=True)
(root/'build'/f'gpu-weapon-results-{a.width}-{a.height}-maps{a.maps}.json').write_text(json.dumps(results,indent=2))
