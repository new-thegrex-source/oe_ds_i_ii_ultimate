"""Bake tileable bark and four different leafy shoots for the OE2 tree pair."""
import numpy as np
from PIL import Image


def sat(a):
    return np.clip(a,0,1)


def smooth(a):
    x=sat(a)
    return x*x*(3-2*x)


def noise(rng,u,v,n,m):
    """Periodic value noise. Both coordinates are in repeats."""
    data=rng.uniform(-1,1,(m,n)).astype('f')
    x=u*n
    y=v*m
    i,j=np.floor(x).astype('i'),np.floor(y).astype('i')
    a,b=smooth(x-i),smooth(y-j)
    p=data[j%m,i%n]*(1-a)+data[j%m,(i+1)%n]*a
    q=data[(j+1)%m,i%n]*(1-a)+data[(j+1)%m,(i+1)%n]*a
    return (p+(q-p)*b).astype('f')


def plates(rng,u,v,n,m):
    """Distance from boundaries of elongated cells, plus a tint per scale."""
    data=rng.uniform(.09,.91,(m,n,3)).astype('f')
    x,y=u*n,v*m
    i,j=np.floor(x).astype('i'),np.floor(y).astype('i')
    a,b,tint=np.full_like(x,10),np.full_like(x,10),np.zeros_like(x)
    for dy in (-1,0,1):
        for dx in (-1,0,1):
            p=data[(j+dy)%m,(i+dx)%n]
            d=(x-i-dx-p[...,0])**2+(y-j-dy-p[...,1])**2
            tint=np.where(d<a,p[...,2],tint)
            a,b=np.minimum(a,d),np.minimum(b,np.maximum(a,d))
    return np.sqrt(b)-np.sqrt(a),tint-.5


def bake(name,rgb,height,ao,roughness,specular,slope,alpha=None):
    """Tangent-space +V follows the MD3 V axis. All maps share the diffuse UVs."""
    def img(a):
        return Image.fromarray(np.rint(sat(a)*255).astype('uint8'))
    h=sat(height)
    du,dv=[(np.roll(h,1,k)-np.roll(h,-1,k))*slope for k in (1,0)]
    n=np.stack((du,dv,np.ones_like(h)),axis=-1)
    n/=np.linalg.norm(n,axis=-1,keepdims=True)
    diffuse=img(rgb)
    if alpha is not None:
        diffuse.putalpha(img(alpha))
    result={name:diffuse}
    for key,channel in [('normal',.5+.5*n),('height',h),('roughness',roughness),
                        ('ao',ao),('specular',specular),('metallic',np.zeros_like(h))]:
        result[name+'_'+key]=img(channel)
    return result


def bark(size=1024):
    rng=np.random.default_rng(236)
    v,u=(np.indices((size,size),dtype='f')+.5)/size
    x=u+.026*noise(rng,u,v,6,3)+.010*noise(rng,u,v,13,7)
    y=v+.021*noise(rng,u,v,7,5)
    # Bend the grain around old branch sockets. Periodic offsets keep both
    # the albedo and its derivatives continuous at the UV seam.
    knots=np.zeros_like(u)
    for cx,cy,r in ((.08,.7,.027),(.31,.17,.019),(.7,.47,.035),(.48,.88,.023),(.92,.08,.016)):
        dx=(x-cx+.5)%1-.5
        dy=((y-cy+.5)%1-.5)*.51
        t=np.sqrt(dx*dx+dy*dy)/r
        x-=dx*np.exp(-.32*t*t)*.92
        knots+=(.055*np.sin(t*15)-.23*np.exp(-t*t*5))*np.exp(-.48*t*t)
    x+=.004*noise(rng,x,y,39,18)+.0016*noise(rng,x,y,101,49)+.00085*noise(rng,x,y,253,116)
    y+=.008*noise(rng,x,y,30,19)+.003*noise(rng,x,y,93,61)
    edge,tint=plates(rng,x,y,26,6)
    small,chip=plates(rng,x,y,64,16)
    grain=noise(rng,x,y,174,31)
    fibres=noise(rng,x,y,357,81)
    wear=noise(rng,u,v,105,73)
    fine=noise(rng,u,v,423,376)
    ridge=smooth(edge*4.5)
    fissure=1-smooth(edge*11)
    splits=(1-smooth(small*8))*smooth(.43+.81*noise(rng,x,y,35,16))
    corrugation=noise(rng,x,y,45,9)
    grit=rng.normal(0,.015,x.shape).astype('f')
    growth=1.1*noise(rng,u,v,9,7)+.62*noise(rng,u,v,34,27)+.39*wear+.28*fine
    lichen=smooth((growth-.75)*2.8)
    h=sat(.38+.26*ridge-.18*fissure-.15*splits+.09*tint+.045*chip+
          .094*corrugation+.052*grain+.028*fibres+.042*wear+.032*fine+grit+knots+.046*lichen)
    # Local horizon at four scales. Concave splits receive more occlusion
    # than convex ridges with the same absolute height.
    shadow=np.zeros_like(h)
    for r,weight in ((1,.54),(3,.43),(9,.32),(23,.20)):
        for axis in (0,1):
            for sign in (-1,1):
                shadow+=weight*.25*np.maximum(0,np.roll(h,r*sign,axis)-h)
    ao=sat(.98-1.11*shadow-.11*fissure-.055*splits)
    tone=.44+.85*(h-.52)+.088*grain+.052*fibres+.050*fine+.076*wear+.07*tint+.038*chip+grit
    rgb=np.array([.146,.079,.049])+tone[...,None]*np.array([.61,.50,.40])
    rgb+=noise(rng,u,v,11,8)[...,None]*np.array([.053,.040,.026])
    rgb+=(np.array([.39,.404,.239])+.1*wear[...,None]+.07*fine[...,None]-rgb)*(.74*lichen[...,None])
    return bake('bark',rgb,h,ao,.84-.13*ridge+.055*wear+.05*lichen+.042*fine,
                .155+.104*ridge+.022*grain-.069*lichen-.054*fissure,4.1)


def shoot(seed,size):
    """Sweep individual leaf blades from lateral stems, with raised ribs."""
    rng=np.random.default_rng(seed)
    f=rng.uniform
    y,x=(np.indices((size,size),dtype='f')+.5)/size
    rgb=np.full((size,size,3),[.15,.275,.065],dtype='f')
    h=np.full_like(x,.36)
    alpha=np.zeros_like(x)
    rough=np.full_like(x,.62)
    speckle=rng.normal(0,.022,h.shape).astype('f')
    def blade(start,end,radius,layer,stem=False):
        axis=end-start
        length=np.linalg.norm(axis)
        axis/=length
        spread=radius*1.6
        left,top=(sat(np.minimum(start,end)-spread)*size).astype(int)
        right,bottom=np.ceil(sat(np.maximum(start,end)+spread)*size).astype(int)
        box=np.s_[top:bottom,left:right]
        dx,dy=x[box]-start[0],y[box]-start[1]
        t=sat((dx*axis[0]+dy*axis[1])/length)
        s=(dx*axis[1]-dy*axis[0])/radius
        if stem:
            w=1-.70*t
            mask=(abs(s)<w)&(t>0)&(t<1)
            color=np.array([.30,.235,.093])+(.12*t-.09*abs(s))[...,None]
            depth=layer+.07*(1-abs(s))
            finish=.78
        else:
            s+=f(-.37,.37)*np.sin(np.pi*t)
            edge=sat(np.sin(t*np.pi))**.77*(1.17-.43*t)
            w=edge*(.97+.052*np.sin(t*76+np.sign(s)))
            mask=(abs(s)<w)&(t>0)&(t<1)
            mid=np.exp(-np.abs(s)*22)
            veins=np.exp(-np.abs(np.sin((t-.155*abs(s)+.05*s*s)*19.))*6)
            relief=.37*mid+.19*veins
            tone=f(.55,1.08)+.24*t+.072*np.sign(s)-.12*abs(s)+relief+speckle[box]
            color=tone[...,None]*np.array([f(.145,.30),f(.354,.534),f(.08,.169)])
            color[...,0]+=.09*mid+.025*veins
            depth=layer+.119*(edge-abs(s))+.14*relief+.009*np.sin(48*t+5*abs(s))+speckle[box]*.30
            finish=.54+.095*abs(s)-.092*veins+.12*speckle[box]
        rgb[box]=np.where(mask[...,None],color,rgb[box])
        h[box]=np.where(mask,depth,h[box])
        rough[box]=np.where(mask,finish,rough[box])
        alpha[box][mask]=1
    root=np.array([.50,.982])
    tip=np.array([f(.435,.565),.161])
    blade(root,tip,.010,.42,True)
    for level in range(5):
        for sign in (-1,1):
            t=.055+.175*level+f(0,.06)
            start=root+(tip-root)*t
            d=(.25+.092*np.sin(level*.95+.4))*(.81 if level==4 else 1)
            end=start+[d*sign,-f(.105,.205)]
            blade(start,end,.0058,.48,True)
            for i in range(7):
                k=.12+i*.13
                p=start+(end-start)*k
                angle=f(.39,1.28) if i%2 else f(-.79,-.08)
                direction=np.array([sign*np.cos(angle),-np.sin(angle)])
                dest=np.clip(p+direction*f(.116,.193),.026,.974)
                if np.linalg.norm(dest-p)>.055:
                    blade(p,dest,f(.034,.059),.465+.048*k+.018*level+f(-.025,.032))
    blade(tip,np.array([tip[0]-.008,.018]),.051,.63)
    return rgb,h,alpha,rough


def foliage(size=1024):
    tiles=[shoot(seed,size//2) for seed in range(235,239)]
    rgb,h,alpha,rough=[np.concatenate((np.concatenate((a,b),1),np.concatenate((c,d),1)))
                       for a,b,c,d in zip(*tiles)]
    # Dilate the colour/relief into transparent margins for filtered sampling.
    seen=alpha>0
    for step in (1,2,3):
        for axis in (0,1):
            for offset in (-step,step):
                new=np.roll(seen,offset,axis)&~seen
                for values in (rgb,h,rough):
                    values[new]=np.roll(values,offset,axis)[new]
                seen|=new
    ao=.77+.21*smooth((h-.46)*4.3)
    return bake('spray',rgb,h,ao,rough,.43-.27*rough,3.8,alpha)
