"""Bake registered front/rear photos and ImageGen material channels into UV islands."""
import numpy as np
from PIL import Image


def image(path):
    with Image.open(path) as im: return np.asarray(im.convert("RGBA"),dtype=np.float32)/255


def sample(tex,u,v):
    h,w=tex.shape[:2]
    x=np.clip(u*w-.5,0,w-1.001); y=np.clip(v*h-.5,0,h-1.001)
    i,j=x.astype(int),y.astype(int)
    a,b=(x-i)[...,None],(y-j)[...,None]
    return (tex[j,i]*(1-a)+tex[j,i+1]*a)*(1-b)+(tex[j+1,i]*(1-a)+tex[j+1,i+1]*a)*b


def clamp(x): return np.clip(x,0,1)


def byte(x): return (clamp(x)*255+.5).astype("uint8")


class Bake:
    def __init__(self,front,back,swatches,size,palettes):
        self.front,self.back,self.swatches=map(image,(front,back,swatches))
        self.out={k:Image.new("RGB" if k in ("green","ochre","red","normal") else "L",size)
                  for k in ("green","ochre","red","normal","ao","height","roughness","metallic","specular")}
        # Native palettes replace exactly one ramp for each of the two stronger orcs.
        original,yellow,red=palettes
        changed=(original!=yellow).any(1) & (original!=red).any(1)
        ramp=np.argsort(original[changed,1])
        self.ramps=[p[changed][ramp]/255 for p in (original,yellow,red)]

    def bake(self,rect,kind,coords,norm,fac,backfac,serial):
        x,y,w,h=rect
        u,v=np.meshgrid(np.linspace(0,1,w),np.linspace(0,1,h))
        depth,px,z=np.moveaxis(coords*16,-1,0); px+=500; py=1015-z
        row={"hide":1,"face":1,"iron":0,"gold":3,"crest":3,"beard":2,"mouth":2,
             "wood":2,"cord":2,"leather":2,"belt":2,"ivory":0}[kind]
        # Repeat interior swatch texels with a mirror period so their borders meet continuously.
        def period(t): return .018+.964*(1-abs(np.mod(t,2)-1))
        su=period(u*w/102+serial*.19); sv=period(v*h/102+serial*.31)
        def sw(col):return sample(self.swatches,(col+su)/4,(row+sv)/4)[...,:3]
        diffuse,normal,orm,hs=[sw(i) for i in range(4)]
        if kind in ("ivory","beard","cord","crest","mouth","wood","belt","face"):
            shade=np.maximum(.02,np.mean(diffuse,axis=2))
            tone={"ivory":[.73,.69,.56],"beard":[.32,.27,.15],"cord":[.29,.21,.10],
                  "crest":[.35,.27,.06],"mouth":[.045,.027,.018],"wood":[.34,.265,.13],
                  "belt":[.27,.14,.08],"face":[.31,.45,.17]}[kind]
            diffuse=clamp((.55+.45*shade[...,None]/max(.1,shade.mean()))*tone)
        if kind=="hide":diffuse=clamp(diffuse*[.78,1.04,.74])
        if kind=="iron":diffuse=clamp(diffuse*[1.02,1.06,1.12]+.035)
        front=sample(self.front,px/1024,py/1024)
        # Rear artwork is 352x352 with a different optical centre and shoulder width.
        by=np.interp(py,[0,127,245,325,510,626,785,925,1015],[4,43,82,108,159,198,254,302,340])
        bx=170-(px-496)*np.interp(py,[0,310,620,1015],[.32,.35,.343,.315])
        rear=sample(self.back,bx/352,by/352)
        def likeness(ref,weight,cosine):
            c=ref[...,:3];r,g,b=np.moveaxis(c,-1,0)
            green=clamp((g-r*.93+.006)*16)*clamp((g-b-.005)*13)
            metal=clamp((b-r*.84+.035)*14)*clamp((b-g*.8+.034)*14)
            if kind=="hide":match=green
            elif kind=="iron":match=metal
            elif kind in ("leather","belt","wood","cord"):match=clamp((r-g*.98+.012)*19)*(1-.9*metal)*(1-.85*green)
            elif kind=="gold":match=clamp((np.minimum(r,g)-b+.008)*14)
            else:match=1
            a=clamp((cosine+.11)*2.5)*ref[...,3]**4*match*weight
            return a[...,None] if a.ndim==2 else a
        a=likeness(front,fac,norm[...,0]);b=likeness(rear,backfac,-norm[...,0])
        color=clamp(diffuse*(1-a)*(1-b)+front[...,:3]*a*(1-b)+rear[...,:3]*b)
        colors=[color]
        # Apply the BREW ramp delta to the green skin only, retaining the HD luminance detail.
        r,g,bl=np.moveaxis(color,-1,0)
        skin=clamp((g-r*.97)*13)*clamp((g-bl-.008)*14) if kind in ("hide","face") else np.zeros_like(g)
        base=self.ramps[0]
        for ramp in self.ramps[1:]:
            delta=np.stack([np.interp(g,base[:,1],ramp[:,k]-base[:,k]) for k in range(3)],-1)
            colors.append(clamp(color+skin[...,None]*delta))
        micro=normal*2-1
        micro[...,:2]*=.48 if kind in ("face","mouth","ivory") else .73
        micro[...,2]=np.sqrt(np.maximum(.1,1-np.sum(micro[...,:2]**2,axis=-1)))
        hard=kind in ("iron","gold")
        rough={"iron":.43,"gold":.32,"hide":.68,"face":.59,"leather":.61,"belt":.68,
               "wood":.60,"beard":.83,"cord":.87,"crest":.55,"mouth":.43,"ivory":.46}[kind]
        roughness=clamp(rough+(orm[...,1]-.52)*.38)
        metal=clamp(.65+.32*orm[...,2]) if hard else np.zeros_like(g)
        spec=clamp((.54 if hard else .18)+(.36 if hard else .23)*hs[...,1])
        lum=np.mean(color,-1)
        occlusion=clamp(.81+.16*orm[...,0]+.035*lum)
        for key,data in zip(("green","ochre","red","normal","ao","height","roughness","metallic","specular"),
                            (*colors,micro*.5+.5,occlusion,.3+.44*hs[...,0],roughness,metal,spec)):
            self.out[key].paste(Image.fromarray(byte(data)),(x,y))

    def save(self,dest):
        for key,im in self.out.items():
            if key not in ("green","ochre","red") and im.width>1024:
                im=im.resize((im.width//2,im.height//2),Image.Resampling.LANCZOS)
            im.save(dest/(key+".png"),compress_level=6)
