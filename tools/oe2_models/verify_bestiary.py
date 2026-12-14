"""Verify the shipped OE2 monster archive, MD3 keyframes and DXR joint bounds."""
from struct import unpack_from
import sys
from zipfile import ZipFile

import numpy as np


def string(data):
    return data.split(b'\0',1)[0].decode('ascii')
def read_model(raw):
    assert raw[:4]==b'IDP3' and unpack_from('<i',raw,4)[0]==15
    _,count,nt,ns,_,of,ot,cursor,end=unpack_from('<9i',raw,72)
    assert count>0 and 0<=nt<=16 and 0<ns<=32 and end==len(raw) and 108==of
    labels=[string(raw[of+56*i+40:of+56*i+56]) for i in range(count)]
    tags=[]
    for i in range(count):
        frame=[]
        for j in range(nt):
            tag, *values=unpack_from('<64s12f',raw,ot+(i*nt+j)*112)
            matrix=np.asarray(values[3:]).reshape(3,3)
            assert np.allclose(matrix@matrix.T,np.eye(3),atol=.00002)
            frame.append((string(tag),np.asarray(values[:3]),matrix))
        tags.append(frame)
    xyz=[];shaders=set()
    for s in range(ns):
        assert raw[cursor:cursor+4]==b'IDP3'
        _,n,k,nv,ntri,tri,sh,st,verts,size=unpack_from('<10i',raw,cursor+68)
        assert n==count and k>=1 and nv>0 and ntri>0 and cursor+size<=end
        indices=np.frombuffer(raw,'<i4',3*ntri,cursor+tri)
        assert indices.min()>=0 and indices.max()<nv
        for j in range(k):
            shaders.add(string(raw[cursor+sh+68*j:cursor+sh+68*j+64]))
        uv=np.frombuffer(raw,'<f4',nv*2,cursor+st)
        assert np.isfinite(uv).all()
        verts=np.frombuffer(raw,'<i2',nv*4*n,cursor+verts).reshape(n,nv,4)
        xyz.append(verts[:,:,:3].astype(float)/64.)
        cursor+=size
    assert cursor==end
    coords=np.concatenate(xyz,axis=1)
    for i,p in enumerate(coords):
        bounds=unpack_from('<6f',raw,108+i*56)
        assert (p.min(axis=0)>=np.array(bounds[:3])-.021).all() and (p.max(axis=0)<=np.array(bounds[3:])+.021).all()
    return coords,labels,tags,shaders


def verify(archive):
    with ZipFile(archive) as z:
        files=set(z.namelist()); assert z.testzip() is None
        bindings=dict(l.split('=',1) for l in z.read('sprite2model.txt').decode().splitlines() if '=' in l)
        assert len(bindings)==53 and all(bindings['SPRITE%d'%i] in files for i in range(74,127))
        declarations=set(z.read('materials/oe2_bestiary.mtr').decode().splitlines())
        gl=set(z.read('scripts/oe2_bestiary.shader').decode().splitlines())
        errmax=0
        for folder in sorted(set(bindings.values())):
            root=folder[:-9]
            coords,labels,tags,shaders=read_model(z.read(folder))
            assert all(sh+'.png' in files and sh in declarations and sh in gl for sh in shaders)
            n=len(coords)
            name=root.split('/')[-2]
            assert n=={'cerberus':37, 'skeleton':35}.get(name,25) and len(set(labels))==n
            assert labels[10:15]==['prepare','strike','prepare2','strike2','hurt']
            assert labels[15:25]==[f'fall{i}' for i in range(10)]
            _,rig_labels,rig,_=read_model(z.read(root+'rig.md3'))
            assert labels==rig_labels
            parts={t:read_model(z.read(root+t+'.md3'))[0][0] for t,_,_ in rig[0]}
            expected={'raider':11,'wraith':9,'treant':12,'cerberus':14,'troll':13,'fighter':12,'skeleton':16}
            assert len(parts)==expected[name]
            for i in range(n):
                gpu=np.concatenate([parts[t]@rotation+origin for t,origin,rotation in rig[i]])
                assert len(gpu)==len(coords[i])
                err=np.max(abs(np.stack([gpu.min(axis=0)-coords[i].min(axis=0),gpu.max(axis=0)-coords[i].max(axis=0)])))
                assert err<.04,(folder,i,err)
                errmax=max(errmax,err)
                assert coords[i,:,2].min()>=-.05,(i,coords[i,:,2].min())
                if 15<=i<=25 or i==34: assert abs(coords[i,:,2].min())<.05,(i,coords[i,:,2].min())
            if n>=35:
                assert labels[25:35]==[f'burst{i}' for i in range(10)]
                assert np.array_equal(coords[15],coords[25])
                assert np.max(abs(coords[24]-coords[34]))>20
            print(root,len(parts),n,coords.shape[1],coords[:, :, 2].min())
        print('max bounds error',errmax)


if __name__ == "__main__":
    verify(sys.argv[1])
