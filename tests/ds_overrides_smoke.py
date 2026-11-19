"""Integration smoke test for DS overrides, PK3 toggling and both renderers.
Requires an installed oeds game and its HD PK3 (OE_TEST_RELEASE overrides path).
"""
from pathlib import Path
import os
import subprocess
import tempfile

root = Path(__file__).resolve().parents[1]
release = Path(os.environ.get('OE_TEST_RELEASE', r'C:\OE_ClientTest'))
for renderer in ('opengl', 'renderer_dx12_RTX'):
    home = Path(tempfile.mkdtemp(prefix='ds-overrides-' + renderer + '-', dir=root / 'build'))
    env = {k: v for k, v in os.environ.items() if not k.startswith(('OE_', 'OE2_', 'OEDS_'))}
    env.update(OEDS_TICKS='1300', OEDS_VCLOCK='1', OEDS_CMDS=(
        '300:oe_dsmap map_m01;500:echo HD_ON;550:screenshot hd_on;'
        '600:set fs_usepk3 0;650:echo HD_OFF;750:screenshot hd_off;'
        '800:echo HD_RELOAD;810:set fs_usepk3 1;1100:screenshot hd_restored'))
    args = [str(root / 'build/oe.exe'), '+set', 'fs_basepath', str(release),
            '+set', 'fs_homepath', str(home), '+set', 'fs_game', 'oeds',
            '+set', 'vm_oegame', '0', '+set', 'developer', '1',
            '+set', 'r_renderer', renderer, '+set', 'r_fullscreen', '0',
            '+set', 'r_width', '800', '+set', 'r_height', '600']
    with (home / 'out.txt').open('w') as out, (home / 'err.txt').open('w') as err:
        proc = subprocess.Popen(args, cwd=root / 'build', env=env, stdout=out, stderr=err)
        try:
            proc.wait(timeout=100)
        except subprocess.TimeoutExpired:
            proc.kill()
            proc.wait()
            raise
    log = (home / 'err.txt').read_text(errors='replace') + (home / 'out.txt').read_text(errors='replace')
    assert proc.returncode == 0, (proc.returncode, home)
    assert log.count('DSTEXELS.txt: 40 replacements') >= 2, home
    assert 'DS texture override:' in log.split('HD_ON')[0], home
    assert 'DS texture override:' not in log.split('HD_OFF')[1].split('HD_RELOAD')[0], home
    assert 'DS texture override:' in log.split('HD_RELOAD')[1], home
    assert 'cannot load' not in log, home
    if renderer != 'opengl':
        assert 'Loaded renderer module: renderer_dx12_RTXx86_64.dll' in log, home
    print(renderer, 'PASS', home, flush=True)
