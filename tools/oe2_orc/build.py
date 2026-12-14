"""Rebuild the orc from the HD reference sprites, BREW palette ramps and PBR swatches."""
import argparse
from pathlib import Path
import sys
import numpy as np
from PIL import Image
import md3
import sculpt
import motion
from bake import Bake
sys.path.insert(0,str(Path(__file__).resolve().parents[1]))
from extract_game_textures import bar_entries,read_palettes,rgb565


def layout(parts):
    width,pad=2048,5
    places={}
    x=y=shelf=0
    for k in sorted(range(len(parts)),key=lambda i:-parts[i][3][1]):
        w,h=parts[k][3]
        if x+w+2*pad>width: y+=shelf;x=shelf=0
        places[k]=(x+pad,y+pad,w,h)
        x+=w+2*pad;shelf=max(shelf,h+2*pad)
    return (width,2**(y+shelf-1).bit_length()),places,pad


def normal(sampler,u,v):
    # One-sided differences keep tip and bevel normals finite at chart boundaries.
    v=np.clip(v,.0006,.9994);du=dv=.0003
    a=sampler(u+du,v)-sampler(u-du,v)
    b=sampler(u,v+dv)-sampler(u,v-dv)
    return sculpt.unit(np.cross(a,b))


def build(game,swatches,stage,bake_images):
    prefix="models/monsters/oe2_orc/"
    pak=stage/"pak"; dest=pak/prefix
    dest.mkdir(parents=True,exist_ok=True)
    size,places,pad=layout(sculpt.parts)
    sprite=game/"STEXELS_HD"
    if bake_images:
        bar={i:d for _,i,_,d in bar_entries((game/"orcsandelves2.bar").read_bytes())}
        pals=read_palettes(bar[1003])
        ramps=[np.array([rgb565(c)[:3] for c in pals[i]]) for i in (124,125,126)]
        bake=Bake(sprite/"SPRITE49.png",sprite/"SPRITE56.png",swatches,size,ramps)
    islands=[]
    for serial,(joint,kind,sampler,_,resolution,fac,back) in enumerate(sculpt.parts):
        x,y,w,h=places[serial];n,m=resolution
        n=max(6,round(n*.83));m=max(4,round(m*.74))
        u,v=np.meshgrid(np.linspace(0,1,n+1),np.linspace(0,1,m+1))
        p=sampler(u,v)
        normals=normal(sampler,u,v)
        orientation=1 if np.sum((p-p.mean((0,1)))*normals)>=0 else -1
        normals*=orientation
        uv=np.stack([(x+.5+u*(w-1))/size[0],(y+.5+v*(h-1))/size[1]],-1)
        a=(np.arange(m)[:,None]*(n+1)+np.arange(n)).ravel()
        triangles=np.concatenate([np.stack([a,a+1,a+n+2],1),np.stack([a,a+n+2,a+n+1],1)])
        if orientation==1: triangles=triangles[:,::-1]
        p=p.reshape(-1,3)
        if joint=="boot_l":
            # The rear foot sits higher in the perspective sprite. Fit both soles to the world floor.
            knee=motion.anchors["boot_l"][2]
            below=p[:,2]<knee
            p[below,2]-=.40*(knee-p[below,2])
            normals=normals.reshape(-1,3)
            normals[below,2]/=1.40
            normals=sculpt.unit(normals)
        v1=p[triangles[:,1]]-p[triangles[:,0]];v2=p[triangles[:,2]]-p[triangles[:,0]]
        triangles=triangles[np.linalg.norm(np.cross(v1,v2),axis=-1)>.00001]
        islands.append((joint,p,normals.reshape(-1,3),uv.reshape(-1,2),triangles))
        if bake_images:
            s,t=np.meshgrid(np.clip((np.arange(w+2*pad)-pad)/(w-1),0,1),np.clip((np.arange(h+2*pad)-pad)/(h-1),0,1))
            bake.bake((x-pad,y-pad,w+2*pad,h+2*pad),kind,sampler(s,t),orientation*normal(sampler,s,t),fac,back,serial)
    if bake_images: bake.save(dest)
    poses=motion.poses
    # Ground contact per pose, including the shoulder on the floor in the death pose.
    # Use the same translation for the tags and the baked GL vertices.
    for action,transforms in poses:
        floor=min((p@transforms[j][0].T+transforms[j][1])[:,2].min() for j,p,_,_,_ in islands)
        for j,(r,t) in transforms.items(): transforms[j]=r,t-np.array([0,0,floor])
        if action=="dead":
            # The dropped weapons settle beside their last grip positions.
            for weapon in ("axe","bow"):
                old=transforms[weapon]
                pivot=motion.anchors[weapon]
                r=motion.rotation(0,-90,-82 if weapon=="axe" else -110)
                t=motion.moved(old,pivot)-r@pivot
                lowest=min((p@r.T)[:,2].min() for j,p,*_ in islands if j==weapon)
                t[2]=.12-lowest
                transforms[weapon]=r,t
                if weapon=="bow":
                    change=r@old[0].T
                    for j in ("string_a","string_b"):
                        jr,jt=transforms[j]
                        transforms[j]=change@jr,t+change@(jt-old[1])
    identity={tag:(motion.I,np.zeros(3)) for tag in motion.tags}
    for index,name in enumerate(("green","ochre","red")):
        sub=dest/("rank%d"%index)
        md3.write(sub/"orc.md3",prefix+name,islands,poses)
        for j in motion.tags:
            pieces=[(k,p-motion.anchors[k],n,uv,tr) for k,p,n,uv,tr in islands if k==j]
            md3.write(sub/(j+".md3"),prefix+name,pieces,[("bind",identity)])
    # Each tag is the transform applied to that part's bind-space vertices.
    rig=islands[0]
    proxy=(rig[0],rig[1][rig[4][0]],rig[2][rig[4][0]],rig[3][rig[4][0]],np.array([[0,1,2]]))
    tagposes=[(name,{k:(r,r@motion.anchors[k]+t) for k,(r,t) in transforms.items()})
              for name,transforms in poses]
    md3.write(dest/"rig.md3",prefix+"green",[proxy],tagposes,motion.tags)
    (pak/"sprite2model.txt").write_text("".join(f"SPRITE{i}={prefix}rank0/orc.md3\n" for i in range(49,57)),encoding="ascii")
    material=[]
    for name in ("green","ochre","red"):
        maps={"diffusemap":name,"bumpmap":"normal","occlusionmap":"ao","specularmap":"specular",
              "roughnessmap":"roughness","metallicmap":"metallic","heightmap":"height"}
        material.append(prefix+name+"\n{\n"+"".join("    "+k+" "+prefix+v+".png\n" for k,v in maps.items())+"}\n")
    (pak/"materials").mkdir(exist_ok=True)
    (pak/"materials/oe2_orc.mtr").write_text("\n".join(material),encoding="ascii")
    print(len(islands),"UV islands,",sum(len(i[4]) for i in islands),"triangles,",len(poses),"poses, atlas",size,flush=True)


if __name__=="__main__":
    a=argparse.ArgumentParser()
    a.add_argument("game",type=Path);a.add_argument("swatches",type=Path);a.add_argument("output",type=Path)
    a.add_argument("--mesh-only",action="store_true")
    args=a.parse_args()
    build(args.game,args.swatches,args.output,not args.mesh_only)
