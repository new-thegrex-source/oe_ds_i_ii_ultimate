"""Build 64-unit wall tiles from landmarks on the six original OE2 HD skins."""
import argparse
from pathlib import Path

import numpy as np

from mesh import I, Z, unit, write_model


class Tile:
    def __init__(self, number):
        self.number = number
        self.islands = []

    def grid(self, u, v, h, skin=None, outward=(1, 0, 0)):
        u, v, h = np.broadcast_arrays(u, v, h)
        p = np.stack((h, 64*u, 64*(1-v)), -1)
        uv = np.stack((u,v), -1) if skin is None else np.broadcast_to(skin, p.shape[:-1]+(2,))
        n = unit(np.cross(np.gradient(p,axis=1), np.gradient(p,axis=0)))
        flip = np.sum(n*np.asarray(outward)) < 0
        if flip: n = -n
        ny,nx = u.shape
        a = (np.arange(ny-1)[:,None]*nx+np.arange(nx-1)).ravel()
        tri = np.stack((np.stack((a,a+1,a+nx+1),1), np.stack((a,a+nx+1,a+nx),1)),1).reshape(-1,3)
        if not flip: tri = tri[:,::-1]
        self.islands.append(("base",p.reshape(-1,3),n.reshape(-1,3),uv.reshape(-1,2),tri))

    def panel(self, corners, depths, foot=.10, inset=.006, skin=None):
        """A quad with a bevel and a return down to its mounting surface."""
        p=np.array(corners,dtype=float)
        center=p.mean(axis=0)
        inner=p+np.sign(center-p)*np.minimum(inset,.14*abs(center-p))
        heights=np.broadcast_to(depths,(4,))
        self.grid(inner[[0,1,3,2],0].reshape(2,2),inner[[0,1,3,2],1].reshape(2,2),
                  heights[[0,1,3,2]].reshape(2,2),skin)
        for i in range(4):
            j=(i+1)%4
            border=p[[i,j]]
            rim=inner[[i,j]]
            uv=np.stack((border, rim))
            tangent=p[j]-p[i]
            out=(.15,tangent[1],tangent[0])
            self.grid(uv[:,:,0],uv[:,:,1],[[foot,foot],heights[[i,j]]],outward=out)

    def rect(self,x0,y0,x1,y1,h,**kw):
        self.panel([(x0,y0),(x1,y0),(x1,y1),(x0,y1)],h,**kw)

    def disc(self,x,y,rx,ry,rings,sides=48):
        a=np.linspace(0,2*np.pi,sides+1)[None,:]
        r,h=np.asarray(rings).T[:,:,None]
        u=x+rx*r*np.cos(a); v=y+ry*r*np.sin(a)
        out=np.stack((np.ones_like(u)*.55,np.broadcast_to(np.cos(a),u.shape),
                      np.broadcast_to(-np.sin(a),u.shape)),-1)
        self.grid(u,v,h,outward=out)

    def strip(self,x,y1,y2,depths):
        x=np.asarray(x)
        self.grid(np.stack((x,x)), np.stack((y1,y2)), depths)

    def save(self,out):
        base=f"models/walls/WTEXELS_HD/WALL{self.number}"
        write_model(out/(base+".md3"),{base:self.islands},[("tile",{"base":(I,Z)})])
        return base


def wooden_door(number):
    wall=Tile(number)
    wall.rect(0,0,1,1,.125,foot=.02,inset=.0005)
    for left,right in [(0,.234),(.239,.451),(.549,.739),(.744,1)]:
        wall.rect(left,.092,right,.86,.7,foot=.13,inset=.002)
    cx,cy,ry=(.501,.481,.207) if number in (4,5) else (.505,.495,.211)
    wall.rect(.441,.088,.557,cy-ry+.009,1.35,foot=.25)
    wall.rect(.441,cy+ry-.009,.557,.851,1.35,foot=.25)
    # Pull just the hidden wood below the boss from its perimeter. The grain
    # remains continuous across the entire visible length of every plank.
    theta=np.linspace(0,2*np.pi,57)[None,:]
    r=np.array([.001,.58,1])[:,None]
    x=.216*np.cos(theta); y=ry*np.sin(theta)
    wood=np.stack((cx+1.018*x,cy+1.018*y),-1)
    wall.grid(cx+r*x,cy+r*y,.76,skin=wood)
    for y0,y1 in [(0,.104),(.848,.945)]:
        wall.rect(0,y0,1,y1,1.6,foot=.15)
        for x in np.linspace(.024,.972,12):
            y=y0+.039
            wall.disc(x,y,.012,.014,[(1,1.57),(.82,1.93),(.43,2.14),(.001,2.2)],8)
    wall.rect(0,.965,1,1,.85,foot=.13)
    for y in (.145,.228,.736,.815):
        wall.disc(.496,y,.012,.014,[(1,1.31),(.74,1.75),(.001,1.93)],8)
    if number in (4,5):
        wall.disc(.501,.481,.216,.207,[(1,.78),(.987,2.1),(.94,3.8),(.84,4.75),
                                      (.77,4.44),(.727,3.1),(.70,2.30)])
        wall.disc(.501,.481,.164,.162,[(1,1.25),(.94,2.75),(.80,3.15),(.001,3.34)])
        wall.rect(.464,.315,.542,.378,5.1,foot=2.8,inset=.008)
        # The hanging shield tapers independently of the circular escutcheon.
        ys=[.387,.402,.431,.481,.532,.552,.565]
        half=np.array([.008,.055,.077,.068,.045,.025,.002])
        x=.498+np.array([-half,-.88*half,np.zeros(7),.88*half,half]).T
        wall.grid(x,np.array(ys)[:,None],np.array([[3.1,4.35,4.85,4.35,3.1]])+.18*np.sin(np.linspace(0,np.pi,7))[:,None])
        wall.rect(.488,.554,.528,.652,3.95,foot=2.5,inset=.004)
    else:
        wall.disc(.505,.495,.216,.211,[(1,.8),(.985,2.2),(.90,3.5),(.69,4.8),(.35,5.52),(.001,5.85)])
        for sign in (-1,1):
            wall.panel([(.51,.29),(.51+sign*.063,.434),(.51+sign*.038,.468),(.51,.485)],
                       [3.1,5.55,6.1,5.9],foot=2.9,inset=.002)
            wall.panel([(.511,.51),(.511+sign*.057,.557),(.511+sign*.039,.627),(.511,.696)],
                       [6.2,5.75,4.85,3.45],foot=3.1,inset=.003)
    return wall


def runic_door():
    wall=Tile(8)
    wall.rect(0,0,1,1,.125)
    for reflect in (False,True):
        def part(l,t,r,b,h,**kw):
            if reflect: l,r=1-r,1-l
            wall.rect(l,t,r,b,h,**kw)
        part(.103,.002,.495,.997,.74)
        part(.105,.001,.204,.995,2.65)
        part(.387,.001,.495,.999,2.85)
        part(.207,.002,.385,.104,2.32)
        part(.127,.324,.383,.481,4.4,foot=.75,inset=.007)
        part(.201,.864,.388,.996,1.42)
        part(.301,.247,.383,.321,1.42,inset=.002)
        part(.301,.483,.383,.541,1.42,inset=.002)
        x=np.linspace(0,.126,15)
        d=.2+4.4*np.sin(np.pi*x/.126)**.73
        if reflect: x=1-x
        wall.strip(x,np.zeros_like(x),np.ones_like(x),d[None,:])
    return wall


def facade(number):
    wall=Tile(number)
    base=.125
    wall.rect(0,0,1,1,base,foot=.02,inset=.0004)
    # Dark glazing occupies the back wall. Extend it behind the freestanding
    # shutters and columns so an oblique view reveals the inside of the niche.
    def backing(l,t,r,b,a,c):
        wall.rect(l,t,r,b,.23,foot=base,inset=.0005,
                  skin=np.array([[(a,t),(c,t)],[(a,b),(c,b)]]))
    x=np.linspace(0,1,65)
    if number==3:
        backing(.214,.304,.366,.904,.367,.454)
        backing(.626,.303,.773,.904,.545,.626)
        # Trace the deep profile of the white cornice, including its two scalloped ends.
        crest=np.interp(x,[0,.065,.185,.31,.48,.60,.77,.91,1],[.11,.092,.040,.026,.004,.025,.03,.075,.112])
        hem=np.interp(x,[0,.018,.045,.078,.152,.19,.237,.35,.49,.63,.77,.815,.844,.9,.946,.978,1],
                      [.247,.281,.304,.246,.243,.166,.151,.152,.148,.154,.156,.238,.246,.239,.303,.290,.246])
        arch=.248+.172*(abs((x-.50)/.50)**2.4)
        wall.strip(x,0*x,crest,np.array([[3.6],[4.3]]))
        ys=np.stack((crest,crest*.83+hem*.17,crest*.22+hem*.78,hem,hem+.018))
        wall.grid(x[None,:],ys,np.array([[4.4],[8.65],[10.4],[9.65],[6.02]]))
        wall.strip(x,hem+.015,np.maximum(hem+.026,arch),np.array([[5.9],[4.9]]))
        wall.strip(x,arch,arch+.022,np.array([[4.9],[1.15]]))
        for side in (-1,1):
            l,r=(.002,.087) if side<0 else (.900,.999)
            wall.rect(l,.305,r,.974,4.3,foot=.25,inset=.017)
        wall.rect(.356,.347,.635,.853,.61,foot=.23)
        wall.rect(.357,.345,.636,.373,1.05,foot=.6)
        wall.rect(.478,.368,.502,.838,1.17,foot=.6)
        wall.rect(.365,.537,.627,.559,1.08,foot=.6)
        for l,r,depth in [(.212,.364,[5.2,1.0,1.0,5.2]),(.627,.769,[1.0,5.2,5.2,1.0])]:
            wall.panel([(l,.302 if l<.5 else .285),(r,.285 if l<.5 else .302),
                        (r,.846 if l<.5 else .901),(l,.901 if l<.5 else .846)],depth,foot=.39)
        sill=.82+.118*abs((x-.50)/.5)**1.28
    else:
        backing(.419,.263,.505,.921,.508,.541)
        backing(.841,.299,.912,.916,.793,.831)
        backing(.61,.752,.741,.901,.569,.599)
        hem=np.interp(x,[0,.032,.087,.19,.28,.37,.45,.54,.67,.76,.86,.956,1],
                       [.261,.357,.248,.190,.155,.091,.068,.078,.109,.177,.212,.301,.348])
        crest=np.interp(x,[0,.14,.31,.47,.63,.82,1],[.111,.057,.024,.003,.022,.071,.122])
        arch=np.interp(x,[0,.065,.135,.205,.28,.37,.417,.437,.456,.481,.510,.63,.75,.83,.88,1],
                       [.561,.517,.312,.238,.185,.164,.172,.215,.255,.210,.183,.166,.177,.217,.289,.363])
        wall.strip(x,0*x,crest,np.array([[2.8],[5.35]]))
        f=np.linspace(0,1,8)[:,None]
        drape=crest*(1-f)+hem*f
        depth=5.1+3.1*np.sin(np.pi*f)+1.4*np.sin(9*np.pi*x[None,:]+f*2.7)*np.sin(np.pi*f)
        wall.grid(x[None,:],drape,depth)
        wall.strip(x,hem,hem+.012,np.array([[5.1],[3.25]]))
        wall.strip(x,hem+.010,np.maximum(hem+.014,arch),np.array([[3.3],[4.05]]))
        wall.strip(x,arch,arch+.015,np.array([[4.06],[.55]]))
        # Turned mullions include the moulded collars and splayed feet.
        for center,shift in [(.460,0),(.875,.044)]:
            rows=np.array([.239,.262,.275,.286,.305,.456,.482,.515,.539,.558,.575,.591,.609,.743,.899,.925,.947])
            widths=np.array([.019,.031,.023,.029,.015,.021,.022,.030,.037,.044,.024,.037,.023,.028,.022,.039,.043])
            angle=np.linspace(-np.pi/2,np.pi/2,11)[None,:]
            y=np.minimum(.952,rows+shift*(1-rows))[:,None]
            wall.grid(center+widths[:,None]*np.sin(angle),y,3.05+widths[:,None]*67*np.cos(angle))
        for outer in (0,1):
            y=np.linspace(.207,.984,29)
            w=np.interp(y,[.207,.30,.48,.64,.78,.88,.984],[.18,.117,.072,.062,.067,.112,.207])
            width=w if not outer else .67*w
            wall.grid(np.stack((outer+0*y, np.abs(outer-width*.67),np.abs(outer-width)),1),
                      y[:,None],np.array([[3.,5.,1.35]]))
        # The candle sits inside the niche, forward of the dark glazing.
        wall.disc(.672,.838,.061,.057,[(1,.24),(.89,1.5),(.56,2.42),(.001,2.6)],28)
        wall.rect(.665,.759,.68,.804,.92,foot=.25,inset=.002)
        sill=.9+.061*abs((x-.5)/.5)**1.4
    # Individual balusters stand free of the glazing, below a continuous handrail.
    for u in np.linspace(.167,.844,18):
        top=np.interp(u,x,sill)
        wall.rect(u-.009,top+.011,u+.009,1,4.8,foot=3.55,inset=.003)
    ys=np.stack((sill,sill+.009,np.minimum(1,sill+.037),np.minimum(1,sill+.043)))
    wall.grid(x[None,:],ys,np.array([[4.9],[7.95],[7.55],[4.5]]))
    return wall


def build(out):
    shaders=[]; materials=[]
    for number in (3,4,5,7,8,23):
        wall=facade(number) if number in (3,23) else runic_door() if number==8 else wooden_door(number)
        path=wall.save(out)
        image=f"Textures/WTEXELS_HD/WALL{number}"
        shaders.append(f"{path}\n{{\n    cull none\n    {{\n        map {image}.png\n        rgbGen lightingDiffuse\n    }}\n}}\n")
        maps=[f"diffusemap {image}.png",f"bumpmap {image}_norm.png"]
        if number in (4,5):
            for key,suffix in [("roughness","roughness"),("metallic","metallic"),("specular","specular"),("occlusion","ao")]:
                maps.append(f"{key}map {image}_{suffix}.png")
        materials.append(path+"\n{\n    "+"\n    ".join(maps)+"\n}\n")
    for name,blocks in [("scripts/oe2_walls.shader",shaders),("materials/oe2_walls.mtr",materials)]:
        dest=out/name;dest.parent.mkdir(exist_ok=True,parents=True)
        dest.write_text("\n".join(blocks),encoding="ascii")


if __name__=="__main__":
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument("out",type=Path)
    build(parser.parse_args().out)
