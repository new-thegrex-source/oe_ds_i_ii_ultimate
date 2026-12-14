"""Write id Tech 3 vertex animations and the same poses as MD3 attachment tags."""
from math import tau
from struct import pack

import numpy as np


def string(value, count):
    return value.encode("ascii")[:count - 1].ljust(count, b"\0")


def write(path, shader, islands, poses, tags=()):
    chunks = []
    bounds = [[np.full(3, np.inf), np.full(3, -np.inf)] for _ in poses]
    batches = []
    batch = []
    count = 0
    for island in islands:
        n = len(island[1])
        assert n < 1000
        if count + n >= 1000:
            batches.append(batch)
            batch, count = [], 0
        batch.append(island)
        count += n
    if batch:
        batches.append(batch)
    assert 0 < len(batches) <= 32
    for index, batch in enumerate(batches):
        triangles, coords, vertices = [], [], []
        start = 0
        for joint, pos, normal, uv, tri in batch:
            triangles.append(tri + start)
            coords.append(uv)
            start += len(pos)
        tris = np.concatenate(triangles).astype("<i4")
        uv = np.concatenate(coords).astype("<f4")
        assert len(tris) < 2000
        for frame, (_, transforms) in enumerate(poses):
            packed = []
            for joint, pos, normal, _, _ in batch:
                matrix, offset = transforms[joint]
                xyz = np.rint((pos @ matrix.T + offset) * 64)
                assert np.max(abs(xyz)) < 32768
                lo, hi = bounds[frame]
                np.minimum(lo, xyz.min(axis=0)/64, out=lo)
                np.maximum(hi, xyz.max(axis=0)/64, out=hi)
                n = normal @ matrix.T
                polar = np.rint(np.arccos(n[:,2].clip(-1,1))*255/tau).astype(int)
                az = np.rint(np.arctan2(n[:,1],n[:,0])*255/tau).astype(int)
                data = np.empty((len(xyz),4),dtype="<i2")
                data[:,:3] = xyz
                data[:,3] = (((az & 255) << 8) | (polar & 255)).astype("uint16").view("int16")
                packed.append(data)
            vertices.append(np.concatenate(packed).tobytes())
        offsets = [108,108+tris.nbytes,108+tris.nbytes+68,108+tris.nbytes+68+uv.nbytes]
        end = offsets[-1] + sum(map(len,vertices))
        chunks.extend([pack("<4s64s10i",b"IDP3",string("body_%02d"%index,64),0,len(poses),1,start,len(tris),*offsets,end),
                       tris.tobytes(),pack("<64si",string(shader,64),0),uv.tobytes(),*vertices])
    frames, attachments = [], []
    for (name, transforms), (lo, hi) in zip(poses,bounds):
        origin = (lo+hi)*.5
        frames.append(pack("<10f16s",*lo,*hi,*origin,np.linalg.norm(hi-origin)+.03,string(name,16)))
        for tag in tags:
            matrix, offset = transforms[tag]
            attachments.append(pack("<64s12f",string(tag,64),*offset,*matrix.T.ravel()))
    ofs_tags = 108 + len(frames)*56
    ofs_surfaces = ofs_tags + len(attachments)*112
    data = b"".join(chunks)
    header = pack("<4si64s9i",b"IDP3",15,string(path.stem,64),0,len(poses),len(tags),len(batches),0,
                  108,ofs_tags,ofs_surfaces,ofs_surfaces+len(data))
    path.parent.mkdir(parents=True,exist_ok=True)
    path.write_bytes(b"".join([header,*frames,*attachments,data]))
