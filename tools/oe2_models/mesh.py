"""OE2 model authoring in the image coordinates of the original 1024px sprites.

Each joint is baked into the animated MD3 and into a bind mesh plus MD3 tags
for the ray tracer. The bind mesh and its reference image share one UV atlas.
"""
from pathlib import Path
from tempfile import TemporaryDirectory
import struct
import sys
import numpy as np
from PIL import Image, ImageFilter

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "oe2_orc"))
import md3

I = np.eye(3)
Z = np.zeros(3)
def unit(v):
    return v / np.maximum(np.linalg.norm(v, axis=-1, keepdims=True), 1.e-10)

def world(p):
    p = np.asarray(p, dtype=float)
    return np.stack((p[...,2], p[...,0]-512, 1024-p[...,1]), axis=-1)/16

def rotation(angles):
    x,y,z = np.radians(angles)
    a,b,c = np.cos((x,y,z)); d,e,f = np.sin((x,y,z))
    return np.array([[b*c,c*e*d-f*a,c*e*a+f*d],[b*f,f*e*d+c*a,f*e*a-c*d],[-e,b*d,b*a]])

def solid_image(im):
    # Pull valid colour down through the pyramid, then extend it back out to the UV seam.
    im = im.convert("RGBA")
    if im.width <= 2: return im.convert("RGB")
    bg = solid_image(im.resize((max(1,im.width//2),max(1,im.height//2)),Image.Resampling.BOX))
    return Image.composite(im.convert("RGB"),bg.resize(im.size,Image.Resampling.BILINEAR),im.getchannel("A"))

def write_model(path, groups, poses, tags=()):
    # The existing writer splits surfaces at the renderer's index/vertex limits.
    with TemporaryDirectory() as temp:
        sections = []; head = None; total = 0
        for material, islands in groups.items():
            tmp = Path(temp)/"part.md3"
            md3.write(tmp, material, islands, poses, tags)
            raw = tmp.read_bytes(); start = struct.unpack_from("<i",raw,100)[0]
            count = struct.unpack_from("<i",raw,84)[0]
            if head is None: head = bytearray(raw[:start])
            else:
                for f in range(len(poses)):
                    at = 108+56*f
                    a=np.array(struct.unpack_from("<6f",head,at)); b=np.array(struct.unpack_from("<6f",raw,at))
                    lo,hi=np.minimum(a[:3],b[:3]),np.maximum(a[3:],b[3:]); center=(lo+hi)*.5
                    struct.pack_into("<10f",head,at,*lo,*hi,*center,np.linalg.norm(hi-center)+.04)
            while start < len(raw):
                length=struct.unpack_from("<i",raw,start+104)[0]
                piece=bytearray(raw[start:start+length])
                piece[4:68]=md3.string("surface_%02d"%len(sections),64)
                sections.append(piece); start+=length
            total+=count
        assert 0<total<=32 and len(tags)<=16
        head[8:72]=md3.string(path.parent.name+"_"+path.stem,64)
        struct.pack_into("<i",head,84,total)
        struct.pack_into("<i",head,104,len(head)+sum(map(len,sections)))
        path.parent.mkdir(parents=True,exist_ok=True)
        path.write_bytes(head+b"".join(sections))


def combine_frames(path, frames, labels):
    """Keep the per-surface topology once, followed by all MD3 vertex morphs."""
    header=bytearray(frames[0][:108])
    cursor=[struct.unpack_from("<i",f,100)[0] for f in frames]
    sections=[]
    for _ in range(struct.unpack_from("<i",header,84)[0]):
        o=cursor[0]; verts,end=struct.unpack_from("<2i",frames[0],o+100)
        surface=bytearray(frames[0][o:o+verts])
        struct.pack_into("<i",surface,72,len(frames))
        struct.pack_into("<i",surface,104,verts+(end-verts)*len(frames))
        sections.extend((surface,*(f[c+verts:c+end] for c,f in zip(cursor,frames))))
        cursor=[c+end for c in cursor]
    buff=bytearray()
    for f,label in zip(frames,labels): buff.extend(f[108:148]+md3.string(label,16))
    start=108+len(buff);struct.pack_into("<i",header,76,len(frames))
    struct.pack_into("<3i",header,96,start,start,start+sum(map(len,sections)))
    path.write_bytes(header+buff+b"".join(sections))

class Model:
    def __init__(self,name,im,swatches,rear=None):
        self.name=name; self.prefix="models/oe2hd/"+name+"/"
        self.swatches=swatches
        self.atlas=None
        if im is not None:
            self.front=solid_image(im)
            self.atlas=Image.new("RGB",(1024,1024))
            self.atlas.paste(self.front.resize((512,1024),Image.Resampling.LANCZOS))
            if rear: self.atlas.paste(solid_image(rear).resize((512,512)),(512,512))
            for i,box in enumerate(swatches):
                tile=self.front.crop(box).resize((128,128),Image.Resampling.LANCZOS)
                self.atlas.paste(tile,(512+(i%4)*128,i//4*128))
        self.meshes=[]; self.parents={}; self.pivots={}; self.poses=[]
        self.extra={}; self.metal_boxes=[]
        self.morph=None
        self.joint("base",(512,1024,0))

    def joint(self,name,pivot,parent="base"):
        self.parents[name]=None if name=="base" else parent
        self.pivots[name]=world(pivot)
        return name

    def frame(self,name,moves=None,ground=False):
        moves=moves or {}; transforms={}
        for j,parent in self.parents.items():
            spec=moves.get(j,())
            rot=rotation(spec[:3]) if spec else I
            shift=np.array(spec[3:6]) if len(spec)>3 else Z
            p=self.pivots[j]; t=p-rot@p+shift
            if parent:
                pr,pt=transforms[parent]; t=pr@t+pt;rot=pr@rot
            transforms[j]=(rot,t)
        if ground:
            low=min((v@transforms[j][0].T+transforms[j][1])[:,2].min() for _,(j,v,*_) in self.meshes)
            transforms={j:(r,t-np.array((0,0,low))) for j,(r,t) in transforms.items()}
        self.poses.append((name,transforms))

    def uv(self,p,uv,kind):
        if kind=="front": return np.stack((np.clip(p[...,0],1,1022)/2048,np.clip(p[...,1],1,1022)/1024),-1)
        if kind=="rear": return np.stack((1-np.clip(p[...,0],1,1022)/2048,.5+np.clip(p[...,1],1,1022)/2048),-1)
        if isinstance(kind,int):
            return (np.array((512+128*(kind%4)+2,128*(kind//4)+2))+np.clip(uv,0,1)*124)/1024
        return uv

    def grid(self,j,p,uv,kind,out,mat="skin"):
        xyz=world(p)
        n=unit(np.cross(np.gradient(xyz,axis=1),np.gradient(xyz,axis=0)))
        flip=np.sum(n*out)<0
        if flip: n=-n
        v,u=xyz.shape[:2]; a=(np.arange(v-1)[:,None]*u+np.arange(u-1)).ravel()
        tri=np.stack((np.stack((a,a+1,a+u+1),1),np.stack((a,a+u+1,a+u),1)),1).reshape(-1,3)
        if not flip: tri=tri[:,::-1]
        self.meshes.append((mat,(j,xyz.reshape(-1,3),n.reshape(-1,3),self.uv(p,uv,kind).reshape(-1,2),tri)))

    def loft(self,j,rows,back=0,front="front",mat="skin",segments=16,along_x=False):
        """Rows are (y, left, right, centre depth, radius), or (x, top, bottom, ...) along X."""
        rows=np.array(rows,float)
        def surface(p,uv,material,normal):
            if along_x:
                # Exchange the screen axes. In model space Y is right and Z is up.
                p=p[...,[1,0,2]]
                normal=np.asarray(normal)[...,[0,2,1]]*np.array([1,-1,-1])
            self.grid(j,p,uv,material,normal,mat)
        for far in (False,True):
            u,v=np.meshgrid(np.linspace(0,1,segments+1),np.linspace(0,1,len(rows)))
            a=(u-.5)*np.pi+(np.pi if far else 0)
            y,left,right,depth,radius=[x[:,None] for x in rows.T]
            p=np.stack(((right+left)/2+(right-left)/2*np.sin(a),np.broadcast_to(y,u.shape),depth+radius*np.cos(a)),-1)
            guide=np.stack((np.cos(a),np.sin(a),np.zeros_like(a)),-1)
            surface(p,np.stack((u,v),-1),back if far else front,guide)
        # Close both ends, including flat cut ends of poles and sleeve cuffs.
        for row,direction in ((rows[0],1),(rows[-1],-1)):
            y,l,r,d,h=row
            a,t=np.meshgrid(np.linspace(0,2*np.pi,segments*2+1),(.001,1.))
            p=np.stack(((l+r)/2+(r-l)/2*t*np.sin(a),np.full_like(a,y),d+h*t*np.cos(a)),-1)
            surface(p,np.stack((.5+.49*t*np.sin(a),.5+.49*t*np.cos(a)),-1),back,(0,0,direction))

    def oval(self,j,x,y,d,rx,ry,rz,back=0,front="front",mat="skin"):
        rows=[(y-ry*np.cos(t),x-max(.3,rx*np.sin(t)),x+max(.3,rx*np.sin(t)),d,max(.3,rz*np.sin(t))) for t in np.linspace(.015,np.pi-.015,11)]
        self.loft(j,rows,back,front,mat,12)

    def tube(self,j,path,radii,back=0,front="front",sides=12,flat=1,mat="skin"):
        path=np.array(path,float)
        centers=world(path); direction=unit(np.gradient(centers,axis=0))
        reference=np.array([1.,0,0])
        if np.max(abs(direction@reference))>.96:reference=np.eye(3)[np.argmin(np.max(abs(direction),axis=0))]
        side=unit(np.cross(direction,reference));toward=unit(np.cross(side,direction))
        for far in (False,True):
            u,v=np.meshgrid(np.linspace(0,1,sides+1),np.linspace(0,1,len(path)))
            a=((u-.5)*np.pi+(np.pi if far else 0))[...,None]
            out=side[:,None,:]*np.sin(a)+toward[:,None,:]*np.cos(a)*flat
            xyz=centers[:,None,:]+out*np.asarray(radii)[:,None,None]/16
            p=np.stack((512+16*xyz[...,1],1024-16*xyz[...,2],16*xyz[...,0]),-1)
            self.grid(j,p,np.stack((u,v),-1),back if far else front,out,mat)

    def sheet(self,j,rows,kind=0,mat="skin",normal=(1,0,0),double=False,tex=None):
        p=np.array(rows,float); v,u=p.shape[:2]
        s,t=np.meshgrid(np.linspace(0,1,u),np.linspace(0,1,v))
        self.grid(j,p,np.stack((s,t),-1) if tex is None else tex,kind,normal,mat)
        if double:
            m,(joint,pos,n,uv,tr)=self.meshes[-1]
            self.meshes.append((m,(joint,pos,-n,uv,tr[:,::-1])))

    def save(self,pak):
        if not self.poses:self.frame("idle")
        dest=pak/self.prefix
        dest.mkdir(parents=True,exist_ok=True)
        if self.atlas is not None:
            self.atlas.save(dest/"skin.png")
            # Low-frequency roughness and material masks use the same UV chart as the skin.
            lum=np.array(self.atlas.convert("L").resize((256,256)),float)/255
            metallic=np.zeros(lum.shape,float)
            for (x0,y0,x1,y1) in self.metal_boxes:
                metallic[int(y0*256):int(y1*256),int(x0*256):int(x1*256)]=1
            for name,value in (("roughness",.77-.35*metallic-.08*lum),("metallic",.82*metallic),
                               ("specular",.20+.50*metallic),("ao",.89+.11*lum)):
                Image.fromarray((255*value.clip(0,1)).astype("uint8")).save(dest/(name+".png"))
        for key,image in self.extra.items():image.save(dest/(key+".png"))
        def groups(meshes):
            out={}
            for mat,island in meshes:out.setdefault(mat if "/" in mat else self.prefix+mat,[]).append(island)
            return out
        if self.morph:
            samples=[]; labels=[]
            for idx,(label,_) in enumerate(self.poses):
                islands=[]
                for mat,(j,v,n,uv,tr) in self.meshes:
                    pos=self.morph(idx,v)
                    # Inverse-transpose normal of the same continuous cloth deformation.
                    jac=np.stack([(self.morph(idx,v+axis*.01)-pos)/.01 for axis in I],axis=-1)
                    cofactor=np.stack((np.cross(jac[:,:,1],jac[:,:,2]),np.cross(jac[:,:,2],jac[:,:,0]),
                                       np.cross(jac[:,:,0],jac[:,:,1])),axis=-1)
                    normals=unit(np.einsum("nij,nj->ni",cofactor,n))
                    islands.append((mat,("base",pos,normals,uv,tr)))
                sample=dest/("f%02d.md3"%idx)
                write_model(sample,groups(islands),[(label,{"base":(I,Z)})])
                samples.append(sample.read_bytes()); labels.append(label)
            combine_frames(dest/"model.md3",samples,labels)
            print(self.name,len(labels),"continuous cloth poses")
            return
        write_model(dest/"model.md3",groups(self.meshes),self.poses)
        # Named tags use the joint pivots so interpolating rotations keeps limbs attached.
        joints=list(dict.fromkeys(island[0] for _,island in self.meshes))
        assert len(joints)<=16
        tag={j:"p%d"%i for i,j in enumerate(joints)}
        ident={j:(I,Z) for j in self.parents}
        tagged=[]
        for name,pose in self.poses:
            state={tag[j]:(pose[j][0],pose[j][0]@self.pivots[j]+pose[j][1]) for j in joints}
            state["_proxy"]=(I,Z);tagged.append((name,state))
        proxy=("_proxy",np.array([[0,0,0],[.04,0,0],[0,.04,0]]),np.array([[0,0,1]]*3),np.zeros((3,2)),np.array([[0,2,1]]))
        proxy_material = self.prefix+"skin" if self.atlas is not None else next(iter(groups(self.meshes)))
        write_model(dest/"rig.md3",{proxy_material:[proxy]},tagged,list(tag.values()))
        for j in joints:
            part=[(m,(k,p-self.pivots[j],n,uv,t)) for m,(k,p,n,uv,t) in self.meshes if k==j]
            write_model(dest/(tag[j]+".md3"),groups(part),[("bind",ident)])
        print(self.name,len(self.poses),"frames,",len(joints),"parts,",sum(len(it[-1]) for _,it in self.meshes),"triangles")
