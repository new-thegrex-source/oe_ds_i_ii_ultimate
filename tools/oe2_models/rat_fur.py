"""Short body fur and longer guard hairs, grown on the articulated rat skin."""
import sys
from pathlib import Path
import numpy as np
from PIL import Image, ImageFilter
from mesh import unit

sys.path.insert(0,str(Path(__file__).resolve().parents[1]))
from oe2_bob.groom import strand_atlas, coverage_atlas, filtered_coverage, QUAD_INDICES, VARIANTS, TONES


def coat_maps(model):
    portrait=np.asarray(model.front)
    # Sample actual guard-hair colours from the crown, shoulder and thigh of this rank.
    patches=[portrait[52:97,468:531],portrait[324:393,385:436],portrait[612:674,324:382]]
    palette=np.percentile(np.concatenate([p.reshape(-1,3) for p in patches]),(6,14,25,37,51,65,80,94),axis=0)
    atlas=strand_atlas(palette)
    model.extra["groom"]=Image.fromarray(atlas)
    model.extra["groom_coverage"]=coverage_atlas(atlas)
    # Keep the direction and small clumps of the photographed undercoat in the normal map.
    lum=model.atlas.convert("L")
    relief=(np.asarray(lum,dtype=float)-np.asarray(lum.filter(ImageFilter.GaussianBlur(2)),dtype=float))/255
    dy,dx=np.gradient(relief)
    normal=unit(np.stack((-2.8*dx,2.1*dy,np.ones_like(dx)),axis=-1))
    model.extra["undercoat_normal"]=Image.fromarray(np.rint((normal*.5+.5)*255).astype(np.uint8))
    return palette


def grow(model, carriers):
    rng=np.random.default_rng(5766)
    palette=coat_maps(model)
    skin=np.asarray(model.atlas)
    # Roots are distributed by physical triangle area within each joint.
    triangles={}
    for idx in carriers:
        _,island=model.meshes[idx]
        joint,pos,norm,uv,tri=island
        model.meshes[idx]=("undercoat",island)
        p=pos[tri]
        area=np.linalg.norm(np.cross(p[:,1]-p[:,0],p[:,2]-p[:,0]),axis=1)
        keep=area>.0008
        triangles.setdefault(joint,[]).append((area[keep],p[keep],norm[tri][keep],uv[tri][keep]))
    for joint,chunks in triangles.items():
        area,p,n,st=(np.concatenate(values) for values in zip(*chunks))
        total=np.cumsum(area)
        count={"body":660,"head":365}.get(joint,125 if joint.startswith(("arm","leg")) else 86)
        selected=np.searchsorted(total,total[-1]*(np.arange(count)+rng.random(count))/count)
        weights=rng.random((count,2));fold=weights.sum(1)>1
        weights[fold]=1-weights[fold]
        bary=np.column_stack((1-weights.sum(1),weights))
        points=(p[selected]*bary[:,:,None]).sum(1)
        normals=unit((n[selected]*bary[:,:,None]).sum(1))
        tex=(st[selected]*bary[:,:,None]).sum(1)
        positions=[]; shading=[]; charts=[]
        for root,normal,uv in zip(points,normals,tex):
            depth,side,z=root
            x,y=512+16*side,1024-16*z
            if joint=="head":
                # The eye sockets, wet muzzle and incisors stay bare.
                if normal[0]>.25 and (y>175 and abs(x-496)<49 or
                     ((abs(x-496)-66)/27)**2+((y-137)/23)**2<1.):
                    continue
                cheek=abs(side)>3.8
                direction=np.array([-.57,.66*np.tanh(side/2),-.78 if cheek else -.30])
                length=1.84 if cheek or normal[0]<-.2 else .93
            elif joint=="body":
                direction=np.array([-.38,.16*np.tanh(side/3),-1.])
                length=2.2 if normal[0]<.16 and z>30 else 1.48
            else:
                # Follow the bend of the elbow or hock towards the hairless digits.
                outer=joint[-1]=="r"
                if joint.startswith("arm"): direction=np.array([.12,.38 if outer else -.38,-1.])
                elif joint.startswith("claw"):direction=np.array([.15,.85 if outer else -1.,-.58])
                elif joint.startswith("leg"):direction=np.array([.18,.38 if outer else -.72,-1.])
                else:direction=np.array([.22,-.14 if outer else .28,-1.])
                length=1.15 if joint.startswith(("arm","leg")) else .77
            along=direction-normal*np.dot(direction,normal)
            if np.linalg.norm(along)<.1:along=np.cross(normal,[0,1,0])
            along=unit(along);across=unit(np.cross(normal,along))
            along=unit(along+rng.uniform(-.29,.29)*across)
            across=unit(np.cross(normal,along))
            length*=rng.uniform(.78,1.30)
            rise=length*rng.uniform(.36,.70)
            width=length*rng.uniform(.27,.46)
            rgb=skin[int(uv[1]*1024)%1024,int(uv[0]*1024)%1024]
            tone=np.argmin(((palette-rgb.astype(float))**2).sum(1))
            pattern=rng.integers(VARIANTS)
            for f,w,h,v in [(0,1,-.068,.009),(.52,.90,.48*rise,.52),(1,.58,rise,.991)]:
                centre=root+along*(length*f)+normal*h
                for sign,u in [(-1,.009),(1,.991)]:
                    positions.append(centre+sign*width*w*across)
                    shading.append(unit(normal+sign*.10*across-.08*f*along))
                    charts.append(((pattern+u)/VARIANTS,(tone+v)/TONES))
        # The MD3 loader accepts fewer than 1000 vertices per surface.
        for off in range(0,len(positions),960):
            pos=np.asarray(positions[off:off+960]);size=len(pos)
            indices=(QUAD_INDICES[None]+np.arange(0,size,6)[:,None,None]).reshape(-1,3)
            model.meshes.append(("groom",(joint,pos,np.asarray(shading[off:off+size]),np.asarray(charts[off:off+size]),indices)))
