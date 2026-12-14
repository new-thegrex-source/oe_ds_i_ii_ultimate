"""Meshes, UVs and articulated poses for the BREW actors."""
import math
import numpy as np
from PIL import Image, ImageOps
from mesh import Model
import rat_fur


def hair(m, dwarf, blond):
    rng = np.random.default_rng(136)
    h,w=128,96
    yy,xx=np.mgrid[:h,:w]; t=yy/(h-1)
    opacity=np.zeros((h,w))
    for k in range(90):
        x=rng.uniform(3,w-3)
        line=x+(x-w/2)*(-.58*t)+rng.uniform(-5,5)*np.sin(3*t)+1.2*np.sin(t*7+x)
        end=rng.uniform(.68,1.08)
        opacity=np.maximum(opacity,np.clip((end-t)*16,0,1)*np.exp(-((xx-line)/.85)**2))
    rgb=(224,215,193) if dwarf else (195,157,86) if blond else (50,36,32)
    rgba=np.zeros((h,w,4),np.uint8)
    rgba[:,:,:3]=(np.array(rgb)[None,None,:]*(.60+.35*opacity[:,:,None]+.05*t[:,:,None])).astype(np.uint8)
    rgba[:,:,3]=(255*np.clip(opacity*1.6,0,1)).astype(np.uint8)
    m.extra["hair"]=Image.fromarray(rgba)
    m.extra["hair_coverage"]=rat_fur.filtered_coverage(Image.fromarray(rgba[:,:,3]))
    def lock(x,y,d,bend,dy,dz,width):
        rows=[]
        for t,weight in [(0,1),(.38,.94),(.75,.68),(1,.12)]:
            cx=x+bend*t+2*math.sin(4*t+x); depth=d+dz*t+4*math.sin(math.pi*t)
            rows.append([(cx-width*weight,y+dy*t,depth),(cx+width*weight,y+dy*t,depth+1)])
        m.sheet("head",rows,"uv","hair",double=True)
    if dwarf:
        for k in range(112):
            s=rng.uniform(-1,1); y=390-27*abs(s)+rng.uniform(-12,10)
            lock(499+s*61,y,78-20*s*s+rng.uniform(0,8),-s*31+rng.uniform(-4,4),
                 126-60*abs(s)+rng.uniform(-8,10),10-13*abs(s),rng.uniform(2,5))
    for k in range(96):
        a=rng.uniform(.70,math.tau-.70)
        if dwarf: x,y,d,rx,length=501,278,4,80,113
        elif blond: x,y,d,rx,length=511,65,-3,75,143
        else: x,y,d,rx,length=510,73,-3,66,170
        sx=x+rx*math.sin(a); sz=d+58*math.cos(a)
        lock(sx,y+rng.uniform(-15,12),sz,10*math.sin(a)+rng.uniform(-6,6),length+rng.uniform(-17,15),-11,4)


def humanoid(name, image, dwarf=False, blond=False):
    if dwarf:
        sw=[(455,420,536,480),(461,537,572,595),(463,709,538,791),(385,901,455,940),
            (305,471,358,551),(451,217,515,242),(355,726,413,786)]
        torso=[(365,412,588,-1,58),(400,359,639,0,96),(467,373,633,0,103),
               (543,367,636,7,111),(610,370,638,7,108),(654,390,617,4,91)]
        skirt=[(623,384,618,3,94),(678,366,631,2,106),(745,354,652,0,111),(809,337,669,0,113)]
        head=(500,326,16,76,87,69)
        arms=[[(353,404,1),(342,475,3),(325,547,9),(325,625,27),(333,660,38)],
              [(643,404,1),(665,478,3),(675,548,11),(683,617,26),(679,660,38)]]
        legs=[[(435,784,-1),(432,845,0),(417,930,4),(406,982,24)],
              [(570,784,-1),(574,845,0),(583,932,4),(596,982,24)]]
    elif blond:
        sw=[(467,50,516,70),(468,326,548,412),(487,540,545,601),(451,850,491,922),
            (378,414,400,503),(455,471,521,481),(466,202,563,234)]
        torso=[(193,451,565,-1,48),(227,389,616,0,70),(300,413,607,0,73),(389,430,595,0,61),(465,425,599,0,60),(485,418,603,0,65)]
        skirt=[(468,428,596,0,62),(504,409,609,0,75),(581,404,624,0,81),(635,405,622,0,84)]
        head=(511,121,13,66,85,58)
        arms=[[(398,262,0),(384,336,3),(374,421,5),(370,521,18),(380,582,24)],
              [(602,254,0),(618,335,0),(631,431,2),(652,505,18),(657,565,24)]]
        legs=[[(462,608,0),(462,731,8),(455,863,0),(467,965,22)],[(561,603,-6),(572,730,-3),(582,864,-8),(586,954,14)]]
    else:
        sw=[(463,158,483,209),(466,333,556,436),(525,543,560,632),(491,846,528,894),
            (360,396,379,446),(485,471,537,485),(624,680,654,737)]
        torso=[(212,444,559,-1,51),(242,388,613,0,72),(304,394,633,1,86),(373,418,621,1,77),(453,458,619,2,64),(487,459,625,2,64)]
        skirt=[(476,462,618,3,71),(535,430,640,8,84),(632,411,663,7,102),(688,402,672,6,101),(730,434,617,10,78),(823,510,529,18,16)]
        head=(511,136,18,62,81,61)
        arms=[[(406,260,0),(383,329,0),(359,410,12),(355,496,28),(386,548,44)],
              [(617,267,-3),(650,337,0),(662,418,14),(690,486,22),(714,544,34)]]
        legs=[[(477,663,-12),(468,763,-7),(503,856,-3),(488,935,14)],[(604,660,5),(627,765,15),(653,892,10),(665,977,30)]]
    m=Model(name,image,sw)
    m.joint("chest",(503,torso[-1][0],0))
    m.joint("head",(head[0],head[1]+48,8),"chest")
    m.loft("chest",torso,1);m.loft("base",skirt,2)
    m.oval("head",*head,back=4)
    if dwarf:
        m.loft("head",[(182,490,517,-2,10),(191,455,550,0,42),(214,432,574,0,63),(249,416,586,1,75),(266,416,584,1,74)],5)
        for side in (-1,1):
            m.tube("head",[(500+side*64,239,-1),(500+side*91,222,-5),(500+side*106,191,-4),(500+side*110,160,1)],[26,22,17,2],5)
        m.loft("head",[(376,456,545,61,23),(399,447,551,70,30),(443,459,539,76,31),(495,478,518,80,19),(523,497,502,84,2)],0)
    else:
        for side in (-1,1):
            m.tube("head",[(head[0]+side*50,head[1]+2,5),(head[0]+side*69,head[1]-3,2),(head[0]+side*83,head[1]-29,-7)],[14,11,1],4)
        m.loft("head",[(35,491,534,-10,22),(47,465,557,-13,49),(67,449,568,-14,62),(91,447,570,-20,59)],0)
        if not blond:
            m.loft("head",[(36,474,546,0,41),(46,448,556,1,55),(73,445,559,2,56)],5)
        m.loft("chest",[(222,432,583,-38,37),(298,394,629,-56,44),(516,380,660,-77,36),
                          (720,374,694,-85,29),(905 if not blond else 622,386,725,-98,21)],6)
    hair(m,dwarf,blond)
    for i,side in enumerate(("l","r")):
        pts=arms[i];leg=legs[i]
        upper=m.joint("arm"+side,pts[0],"chest"); lower=m.joint("hand"+side,pts[2],upper)
        m.tube(upper,pts[:3],[38 if dwarf else 29,40 if dwarf else 30,32 if dwarf else 22],4)
        m.tube(lower,pts[2:],[32 if dwarf else 24,27 if dwarf else 18,24 if dwarf else 20],4)
        x,y,d=pts[-1];m.oval(lower,x,y,d,31 if dwarf else 23,34,19,4)
        for k in range(4):
            a=x+(k-1.5)*9
            m.tube(lower,[(a,y+8,d+5),(a+(k-1)*2,y+24,d+12),(a+(k-1)*3,y+33-abs(k-1)*3,d+5)],[6,5,3],4,sides=5)
        if not dwarf and not blond and i==0:
            m.tube(lower,[(302,788,49),(365,644,49),(407,561,49),(454,482,50)],[2,18,12,8],5,sides=5,flat=.38)
            m.tube(lower,[(386,558,47),(411,573,49),(440,581,47)],[5,11,5],5)
        thigh=m.joint("leg"+side,leg[0]);boot=m.joint("boot"+side,leg[1],thigh)
        m.tube(thigh,leg[:2],[54 if dwarf else 42,46 if dwarf else 35],2 if dwarf else 4)
        m.tube(boot,leg[1:],[46 if dwarf else 36,40 if dwarf else 29,44 if dwarf else 36],3)
        x,y,d=leg[-1];m.oval(boot,x,y,d+14,60 if dwarf else 51,36,65,3)
    m.frame("rest");m.frame("breath",{"chest":(0,1.8,0,0,0,.26),"head":(0,-2,2.4)})
    for i in range(8):
        s=math.sin(math.tau*i/8); phase={"chest":(0,-2,3*s,0,0,.3*abs(s)),"head":(0,2,-2*s)}
        for k,side in enumerate(("l","r")):
            d=s*(1-2*k);phase["leg"+side]=(0,20*d,0);phase["boot"+side]=(0,-21*max(0,d),0);phase["arm"+side]=(0,-15*d,0)
        m.frame("walk%d"%i,phase,True)
    for label,move in [("speak",{"head":(3,4,-7),"armr":(-13,15,0),"handr":(-8,28,5)}),
                       ("gesture",{"head":(-4,-6,8),"arml":(19,24,0),"handl":(7,44,6)}),
                       ("surprise",{"head":(0,-9,0),"arml":(36,43,0),"armr":(-36,43,0),"handl":(8,38,0),"handr":(-8,38,0)})]:
        m.frame(label,move)
    return m


def rat(name,image,rear,tint=None):
    if tint:
        def dye(im):
            a=im.convert("RGBA"); c=ImageOps.colorize(a.convert("L"),tint[0],tint[1])
            # Keep exposed ears/tail, eyes, teeth and claws in their native colours.
            rgb=np.array(a.convert("RGB"),int); neutral=np.max(rgb,2)-np.min(rgb,2)<42
            out=Image.composite(c,a.convert("RGB"),Image.fromarray((neutral*225).astype(np.uint8)));out.putalpha(a.getchannel("A"));return out
        image,rear=dye(image),dye(rear)
    m=Model(name,image,[(458,329,527,400),(367,459,389,499),(548,939,585,969),(437,102,458,143),(491,249,505,271)],rear)
    m.joint("body",(516,567,8));m.joint("head",(498,285,18),"body")
    m.loft("body",[(237,447,553,12,52),(269,390,597,13,83),(323,373,624,13,98),(391,392,606,6,89),
                   (456,430,576,5,61),(516,445,570,3,59),(566,398,599,1,74),(608,390,595,-2,57)],"rear")
    m.loft("head",[(16,500,518,-3,6),(55,452,549,0,44),(91,406,587,5,66),(137,401,590,12,76),
                   (182,424,564,26,81),(218,443,550,45,63),(236,445,548,45,48)],"rear")
    fur_carriers=list(range(len(m.meshes)))
    m.oval("head",496,266,48,44,66,31,0)
    m.oval("head",497,200,101,32,28,23,2)
    for side in (-1,1):
        # A cupped pinna anchored inside the skull. The folds share a closed outer rim.
        center=np.array((498+side*119,104,-4))
        outline=[(62,115),(69,75),(94,49),(137,43),(169,50),(178,62),(154,94),(172,115),
                 (149,142),(119,158),(88,175),(69,155),(62,115)]
        rim=np.array([(498+side*x,y,2+8*math.cos(i*.72)) for i,(x,y) in enumerate(outline)])
        for i in range(len(rim)-1):
            edge=rim[i:i+2]
            rings=[center+(edge-center)*t+[0,0,d] for t,d in ((.002,-5),(.43,0),(.80,10),(1,3))]
            m.sheet("head",rings,"front",normal=(1,side*.3,0))
            back=[center+(edge-center)*t+[0,0,d] for t,d in ((.002,-21),(.68,-13),(1,3))]
            m.sheet("head",back,3,normal=(-1,side*.3,0))
        m.oval("head",496+side*66,136,69,16,18,9,3)
        for y in (232,307):
            dy=28 if y<250 else -16
            m.tube("head",[(496+side*18,y,81),(496+side*16,y+dy*.53,84),(496+side*13,y+dy,82)],[5.3,3.8,.7],4,sides=6)
    arms=[[(405,297,5),(373,435,13),(345,522,24),(122,606,41),(95,638,50)],
          [(607,298,5),(667,424,10),(710,513,18),(772,619,34),(834,714,49)]]
    legs=[[(439,566,-3),(312,688,17),(439,787,-16),(353,904,24)],
          [(551,571,-6),(600,707,26),(574,825,-17),(577,938,22)]]
    for i,side in enumerate(("l","r")):
        a=arms[i];l=legs[i];sign=1 if i else -1
        upper=m.joint("arm"+side,a[0],"body");fore=m.joint("claw"+side,a[2],upper)
        first=len(m.meshes)
        m.tube(upper,a[:3],[46,38,33],0);m.tube(fore,a[2:],[33,24,24],0)
        # A rounded joint fills the two open limb rings at every bend angle.
        m.oval(fore,*a[2],33,35,33,0)
        fur_carriers.extend(range(first,len(m.meshes)))
        x,y,d=a[-1];m.oval(fore,x,y,d,48,32,22,2)
        for k in range(4):
            shift=(k-1.5)*21
            m.tube(fore,[(x+shift,y+8,d),(x+1.4*shift+sign*13,y+27,d+13),(x+1.5*shift+sign*19,y+66-abs(k-1)*7,d+18),(x+1.4*shift+sign*17,y+86-abs(k-1)*7,d+9)],[10,9,6,1],2,sides=6)
        hip=m.joint("leg"+side,l[0]);ank=m.joint("foot"+side,l[1],hip)
        first=len(m.meshes)
        m.tube(hip,l[:2],[57,46],0);m.tube(ank,l[1:],[45,29,26],0)
        m.oval(ank,*l[1],46,46,46,0)
        fur_carriers.extend(range(first,len(m.meshes)))
        x,y,d=l[-1];m.oval(ank,x,y,d,44,30,30,2)
        for k in range(4):
            shift=(k-1.5)*19
            m.tube(ank,[(x+shift,y,d),(x+1.5*shift-16,y+31,d+27),(x+2.2*shift-38,y+55-abs(k-1)*4,d+57),(x+2.4*shift-43,y+69-abs(k-1)*4,d+67)],[12,10,6,.8],2,sides=6)
    tail=[(556,572,-39),(652,537,-58),(779,469,-74),(905,372,-69),(950,287,-57),(940,202,-38),(869,127,-20),(753,54,-8),(678,10,0)]
    m.joint("tail",tail[0]);m.joint("tip",tail[4],"tail")
    m.tube("tail",tail[:5],[47,44,38,30,25],2);m.tube("tip",tail[4:],[25,23,17,12,2],2)
    m.oval("tip",*tail[4],25,25,25,2)
    m.frame("rest");m.frame("breath",{"body":(0,-3,0,0,0,.32),"head":(1,3,2),"tail":(3,0,-3),"tip":(-6,1,3)})
    for i in range(8):
        s=math.sin(math.tau*i/8); p={"body":(2*s,-5,4*s,0,0,.63*abs(s)),"head":(0,4,-3*s),"tail":(0,0,12*s),"tip":(7*s,0,13*s)}
        for j,side in enumerate(("l","r")):
            v=s*(1-2*j);p["arm"+side]=(4*v,29*v,0);p["claw"+side]=(0,-22*max(0,v),0);p["leg"+side]=(0,-28*v,0);p["foot"+side]=(0,32*max(0,v),0)
        m.frame("scurry%d"%i,p,True)
    keys=[("coil",{"body":(0,23,5,0,0,-4),"head":(0,-16,0),"arml":(9,-24,0),"armr":(-12,-27,0),"tail":(8,4,8)}),
          ("pounce",{"base":(0,13,0,3,0,11),"body":(0,21,0),"head":(0,-27,0),"arml":(18,-90,0),"armr":(-19,-87,0),"legl":(0,37,0),"legr":(0,49,0),"tip":(-24,0,0)}),
          ("slash_left",{"body":(8,15,-24),"head":(-6,-14,16),"arml":(29,-84,-18),"clawl":(0,-29,-10),"armr":(-14,28,11)}),
          ("slash_right",{"body":(-9,17,28),"head":(6,-14,-19),"armr":(-31,-83,18),"clawr":(0,-30,10),"arml":(14,32,-12)}),
          ("pain",{"body":(-18,-28,9),"head":(18,-21,-14),"arml":(23,37,0),"armr":(-31,32,0)}),
          ("stagger",{"base":(16,-24,1),"body":(6,-12,8),"head":(11,-8,0),"legl":(0,22,0),"tail":(-26,0,0)}),
          ("fall",{"base":(39,-44,4),"body":(8,-13,0),"arml":(36,24,0),"armr":(-28,12,0),"tail":(-35,14,-27)}),
          ("dead",{"base":(71,-71,9),"body":(4,-12,2),"head":(0,17,-28),"arml":(34,27,6),"armr":(-28,-20,-9),"legl":(0,-27,0),"legr":(0,23,0),"tail":(-41,12,-44),"tip":(7,9,3)})]
    for i,(label,p) in enumerate(keys):m.frame(label,p,i>=5)
    rat_fur.grow(m,fur_carriers)
    return m
