"""Build the pierced standing lamp and its RTX-only sprite bindings."""
from pathlib import Path
from tempfile import TemporaryDirectory
from zipfile import ZipFile
import argparse
import sys
import numpy as np
from PIL import Image
from mesh import Model

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'oe2_rtx'))
from import_karith_sky import install


def lamp(image):
    m = Model('brazier', image, [(492, 554, 523, 783), (474, 898, 536, 932),
                                 (484, 439, 532, 477), (466, 963, 554, 976)])
    m.atlas.paste((0, 0, 0), (0, 0, 512, 1024))
    m.metal_boxes = [(.5, 0, 1, .125)]
    def point(a, y, r):
        return (512 + r*np.sin(a), y, r*np.cos(a))

    def turn(profile, metal, lobes=0, amplitude=0, count=48):
        a = np.linspace(0, 2*np.pi, count+1)
        rows = [[point(t, y, r*(1+amplitude*np.cos(lobes*t))) for t in a] for y, r in profile]
        m.sheet('base', rows, metal, normal=np.stack([np.cos(a), np.sin(a), 0*a], -1))

    turn([(1002,116),(1007,135),(1016,136),(1024,126)], 2, 8, .082)
    turn([(948,59),(961,88),(978,128),(987,140),(994,139),(1004,115)], 1, 8, .085)
    turn([(984,139),(988,142),(992,140)], 3, 8, .085)
    turn([(864,23),(876,32),(893,54),(926,68),(942,81),(952,78),(968,54)], 1, 6, .11)
    for t in np.arange(6)*np.pi/3:
        m.oval('base', *point(t,924,59), 25, 28, 25, 1, 1)
    turn([(485,18),(887,18)], 0, count=24)
    for t in np.arange(3)*2*np.pi/3:
        path = [point(t-y*.047,y,18) for y in np.linspace(502,866,68)]
        m.tube('base',path,[3.2]*len(path),0,0,sides=3)
    for y,r in [(505,25),(524,20),(850,21),(865,26),(879,31),(947,80)]:
        turn([(y-6,r-4),(y-3,r),(y,r+1),(y+3,r),(y+6,r-4)],3,count=24)
    turn([(458,1),(457,46),(451,66),(445,72),(450,79),(467,77),(481,66),(498,36),(510,17)],2)
    turn([(449,76),(452,81),(458,80),(461,77)],1)
    for t in np.arange(6)*np.pi/3:
        for side in (-1,1):
            path=[point(t+side*a,y,r) for a,y,r in [(0,469,69),(0,440,74),(.035,417,77),(.17,406,78),(.34,398,80),(.47,389,82),(.52,378,84)]]
            m.tube('base',path,[17,14,9,7,6,6,3],2,2,sides=5)
        path=[point(t+.52*u,412+14*np.cos(u*np.pi),77) for u in np.linspace(-1,1,13)]
        m.tube('base',path,[4]*len(path),3,3,sides=4)
        m.oval('base',*point(t,443,80),5,7,5,1,1)
        m.oval('base',*point(t+np.pi/6,379,84),4,5,4,3,3)
    return m


def build(image, pack):
    m = lamp(image)
    with TemporaryDirectory() as tmp:
        dest = Path(tmp)
        m.save(dest)
        files = {f.relative_to(dest).as_posix():f.read_bytes() for f in (dest/m.prefix).iterdir()
                 if f.name=='model.md3' or f.suffix=='.png'}
    maps = [('diffuse','skin'), ('roughness','roughness'), ('metallic','metallic'), ('specular','specular'), ('occlusion','ao')]
    material = m.prefix+'skin\n{\n'+''.join(f'    {k}map {m.prefix}{v}.png\n' for k,v in maps)+'}\n'
    files['materials/oe2_brazier.mtr'] = material.encode('ascii')
    with ZipFile(pack) as z:
        old = z.read('sprite2model.txt').decode('utf-8-sig').splitlines() if 'sprite2model.txt' in z.namelist() else []
    bindings = {f'SPRITE{i}':m.prefix+'model.md3' for i in range(183,187)}
    lines = [s for s in old if s.partition('=')[0].strip().upper() not in bindings]
    files['sprite2model.txt'] = ('\n'.join(lines+[k+'='+v for k,v in bindings.items()])+'\n').encode()
    install(pack,files)


if __name__ == '__main__':
    p = argparse.ArgumentParser()
    p.add_argument('sprite', type=Path)
    p.add_argument('rtx_pk3', type=Path)
    args = p.parse_args()
    build(Image.open(args.sprite).convert('RGBA'), args.rtx_pk3)
