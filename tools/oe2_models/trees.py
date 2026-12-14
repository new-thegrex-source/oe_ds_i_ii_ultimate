"""SPRITE236 + SPRITE235, in game units. Shared by standalone and instanced trees."""
from math import cos, sin, tau
import numpy as np

from mesh import Model, unit
from tree_materials import bark, foliage

UP=np.array([0.,0.,1.])
WOOD="models/oe2hd/tree/bark"


def radial(a):
    return np.array([cos(a),sin(a),0.])


def grid(model,joint,mat,p,n,uv):
    rows,cols=p.shape[:2]
    i=(np.arange(rows-1)[:,None]*cols+np.arange(cols-1)).ravel()
    # MD3 fronts wind clockwise. Weld the normals, not the UVs, at the wrap.
    triangles=np.array([i,i+cols+1,i+1,i,i+cols,i+cols+1]).T.reshape(-1,3)
    model.meshes.append((mat,(joint,p.reshape(-1,3),n.reshape(-1,3),
                              uv.reshape(-1,2),triangles)))


def limb(m,points,radii,sides,phase=0,joint="base",flute=.075,flatten=1,hollow=False):
    """Transport a ring down a curved limb, without flipping its tangent frame."""
    path=np.asarray(points,dtype=float)
    radii=np.asarray(radii,dtype=float)
    delta=np.diff(path,axis=0)
    tangents=unit(delta)
    directions=np.vstack((tangents[0],unit(tangents[1:]+tangents[:-1]),tangents[-1]))
    distances=np.r_[0,np.cumsum(np.linalg.norm(delta,axis=1))]
    # Each ring spans the same U interval. V follows local circumference as
    # the limb narrows so knots stay round even on bent branches.
    v=phase-np.r_[0,np.cumsum(np.diff(distances)/(np.pi*(radii[1:]+radii[:-1])))]
    u=np.arange(sides)/sides
    angle=tau*u+phase
    t=directions[0]
    a=unit(np.cross(UP,t)) if abs(t[2])<.9 else radial(phase)
    rings=[]
    for i,(center,t,r) in enumerate(zip(path,directions,radii)):
        b=unit(np.cross(t,a))
        a=np.cross(b,t)
        theta=angle+.41*distances[i]/distances[-1]
        scale=1+flute*(np.sin(5*theta+.085*distances[i])+.63*np.sin(3*theta-.1*distances[i])
                       +.43*np.cos(8*theta+.042*distances[i]))
        p=center+(r*scale)[:,None]*(np.cos(theta)[:,None]*a+flatten*np.sin(theta)[:,None]*b)
        rings.append(p)
    if hollow:
        # Also seen as a lone hollow stump. Turn the chipped lip back into
        # the trunk, leaving room for the collar of the separate crown.
        rings[-1][:,2]+=1.45*np.sin(3*angle)+.77*np.cos(7*angle)
        rings.extend([path[-1]+(rings[-1]-path[-1])*.76-.44*UP,
                      path[-1]+(rings[-1]-path[-1])*.58-6*UP,
                      path[-1]+(rings[-1]-path[-1])*.035-8*UP])
        v=np.r_[v,v[-1]-np.array([.05,.23,.36])]
    p=np.asarray(rings)
    n=unit(np.cross(np.roll(p,-1,axis=1)-np.roll(p,1,axis=1),np.gradient(p,axis=0)))
    uv=np.stack(np.meshgrid(np.linspace(0,1,sides+1),v),axis=-1)
    mat='bark' if m.name=='tree' else WOOD
    grid(m,joint,mat,np.concatenate((p,p[:,:1]),1),np.concatenate((n,n[:,:1]),1),uv)


def trunk():
    m=Model('hollow',None,[])
    rng=np.random.default_rng(236)
    # A slightly asymmetric trunk. The top centre is the socket for the
    # upper sprite, translated by (0,1,48) in the forest instance transform.
    limb(m,[(0,0,-2),(0,0,2),(.3,.3,5),(.6,.4,8),(1,.5,12),(1.2,.9,16),
            (1,1.3,20),(.4,1.7,24),(-.6,2.1,29),(-1.3,2,34),(-1.6,1.8,38),
            (-1.4,1.6,42),(-.8,1.1,46),(-.2,.5,49),(.2,.3,52),(.4,.1,55)],
         [16,14.4,12.15,10.7,9.3,8.5,8,7.6,7.25,7.1,7.22,7.04,6.6,6.33,6.18,6.28],
         32,.83,flute=.091,hollow=True)
    for i in range(7):
        a=tau*i/7+rng.uniform(-.14,.14)
        d=radial(a)
        s=np.cross(UP,d)
        curve=rng.uniform(-4,4)
        base=d*5+UP*rng.uniform(14,18)
        knee=d*14+s*curve+UP*5.2
        tip=d*rng.uniform(23,28)+s*(curve-1.6)-UP*.4
        limb(m,[base,d*8+s*curve*.4+UP*10,knee,d*17+s*curve+UP*3.1,
                tip*.55+knee*.45-UP*.75,tip],
             [2.4,4.35,3.54,2.81,1.64,.42],10,a,flatten=1.16)
        if i%2:
            limb(m,[knee,knee+s*3+d*3-UP*1.6,knee+s*5+d*4-UP*3.1,
                    knee+s*10+d*7-UP*5.8],[1.68,1.41,.84,.21],6,a)
    # Buttress ridges merge into the shoulder of the trunk. Both ends are
    # buried in the wood, including on standalone stumps without a crown.
    for a,z in ((.15,16),(3.38,22)):
        d=radial(a)
        s=np.cross(UP,d)
        start=np.array([-1.,2.,z])
        limb(m,[start+d*4-s*2,start+d*6-s*2+UP*6,start+d*7+UP*10,
                start+d*6+s*2+UP*15,start+d*4+s*4+UP*21,start+s*4+UP*28],
             [2.4,2.71,2.84,2.40,2.0,1.28],10,a)
    m.frame('rest')
    return m


def spray(m,anchor,direction,length,width,roll,drop,index):
    """A two-sided curved leafy stem with a slight fold and a drooping tip."""
    axis=unit(direction)
    side=unit(np.cross(axis,UP))
    side=cos(roll)*side+sin(roll)*np.cross(axis,side)
    across,along=np.meshgrid(np.array([-1.,0.,1.]),np.array([0.,.54,1.]))
    x,t=across[...,None],along[...,None]
    p=(anchor+length*t*axis+x*side*width*.5*(.84+.16*t)
       -UP*length*(drop*t*t+.115*x*x)+np.cross(axis,side)*.11*width*x*t)
    n=unit(np.cross(np.gradient(p,axis=1),np.gradient(p,axis=0)))
    uv=np.stack(((across*.5+.5)*.996+.002+index%2, .998-.996*along+index//2),-1)*.5
    grid(m,'bough','spray',p,n,uv)


def crown():
    m=Model('tree',None,[])
    m.joint('bough',(512,1024-16*10,0))
    rng=np.random.default_rng(235)
    f=rng.uniform
    # A short overlapping collar keeps both parts attached when the wind blows.
    limb(m,[(0,-1,-5),(.2,-.8,1),(.41,-.5,6),(0,0,10),(-1,.35,15)],
         [4.5,5.3,5.21,4.83,4.34],16)
    limb(m,[(0,0,10),(-1,.35,15),(-1.67,.65,21),(-.9,1,27),
            (1,1.38,33),(2,1.52,40),(1.7,2.3,47)],
         [4.82,4.34,3.52,3.03,2.01,1.28,.38],13,.7,'bough')
    for i in range(13):
        angle=i*2.39996+.32
        out=radial(angle)
        side=np.cross(UP,out)
        center=UP*(10.3+i*1.97)+[-.8,.4,0]
        radius=f(18,23) if i<8 else f(8,16)
        height=f(24,35)+max(0,i-4)*2.16
        elbow=center+radius*.53*out+side*f(-3.2,3.2)+UP*f(6,11)
        tip=radius*out+side*f(-3,3)+UP*height
        fork=elbow*.57+tip*.43-out
        limb(m,[center,center*.52+elbow*.48-UP*1.1,elbow,fork,tip*.67+fork*.33+side,tip],
             [2.4,2.08,1.69,1.36,.74,.29],8,angle,'bough')
        ends=[tip]
        for sign in (-1,1):
            root=elbow if sign<0 else fork
            q=tip+side*sign*f(4.5,7.5)+out*f(-3,1.5)-UP*f(2,7)
            limb(m,[root,.54*root+.46*q+out,.22*root+.78*q+side*sign,q],
                 [1.01,.81,.53,.20],6,angle+.77*sign,'bough')
            ends.append(q)
        for end in ends:
            for j in range(10):
                a=angle+j*2.39996+f(-.36,.36)
                direction=radial(a)+UP*f(-.64,1.6)
                if j==0:
                    direction=out-UP*f(.88,1.88)
                size=f(10.2,15.4)
                anchor=end+(fork-end)*f(.04,.31)
                spray(m,anchor,direction,size,size*f(.72,1.02),f(-1.17,1.17),
                      f(.13,.41),int(rng.integers(4)))
    m.extra.update(bark())
    m.extra.update(foliage())
    m.frame('still')
    m.frame('wind_l',{'bough':(-1.9,1,1.3)})
    m.frame('wind_r',{'bough':(1.7,-1,-1.1)})
    return m
