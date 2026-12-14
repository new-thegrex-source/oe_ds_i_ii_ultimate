"""Model-space construction of the OE2 interactives and forest props."""
import math
import numpy as np
from PIL import Image
from mesh import Model


def box(m,j,left,top,right,bottom,near,far,side=0,front="front"):
    def rect(a,b,c,d,material,n):
        m.sheet(j,[[a,b],[d,c]],material,normal=n)
    l,t,r,b,n,f=left,top,right,bottom,near,far
    rect((l,t,n),(r,t,n),(r,b,n),(l,b,n),front,(1,0,0))
    rect((r,t,f),(l,t,f),(l,b,f),(r,b,f),side,(-1,0,0))
    rect((l,t,f),(l,t,n),(l,b,n),(l,b,f),side,(0,-1,0))
    rect((r,t,n),(r,t,f),(r,b,f),(r,b,n),side,(0,1,0))
    rect((l,t,f),(r,t,f),(r,t,n),(l,t,n),side,(0,0,1))
    rect((l,b,n),(r,b,n),(r,b,f),(l,b,f),side,(0,0,-1))


def band(m,j,x,y,d,rx,ry,radius,kind,plane="face"):
    pts=[]
    for a in np.linspace(0,math.tau,41):
        pts.append((x+rx*math.cos(a),y+ry*math.sin(a),d) if plane=="face" else
                   (x+rx*math.cos(a),y,d+ry*math.sin(a)))
    m.tube(j,pts,[radius]*len(pts),kind,kind,sides=5)


def chest(name,image,mimic):
    m=Model(name,image,[(384,827,430,895),(536,721,604,735),(455,873,476,895),(374,661,419,690)])
    m.joint("lid",(510,742,-145));m.joint("latch",(493,761,151),"lid")
    # Hollow coffer: a visible dark interior and a separate, hollow, vaulted lid.
    for l,r in [(242,265),(749,772)]:
        box(m,"base",l,739,r,987,151,-146)
    box(m,"base",260,749,752,982,150,128)
    box(m,"base",260,739,752,982,-127,-146)
    box(m,"base",263,952,750,987,131,-130)
    for l in (245,739):
        box(m,"base",l,742,l+27,988,155,-151,1)
    box(m,"base",243,953,772,985,155,144,1)
    def lid(l,r,offset,kind):
        rows=[]
        for a in np.linspace(0,math.pi,19):
            y=740-(149+offset)*math.sin(a);d=(151+offset)*math.cos(a)
            rows.append([(l,y,d),(r,y,d)])
        # The curved top follows the vault all the way to the rear hinge.
        for i in range(len(rows)-1):
            a=math.pi*(i+.5)/(len(rows)-1)
            m.sheet("lid",rows[i:i+2],kind,normal=(math.cos(a),0,math.sin(a)),double=True)
    lid(244,771,0,3)
    for l in (244,736):lid(l,l+33,4,1)
    for a in (.27,.95,1.67,2.77):
        y=740-151*math.sin(a);d=153*math.cos(a)
        m.tube("lid",[(245,y,d),(505,y,d),(770,y,d)],[8,8,8],1,1,sides=5)
    for x in (247,767):
        for a,b in zip(np.linspace(0,math.pi,15)[:-1],np.linspace(0,math.pi,15)[1:]):
            m.sheet("lid",[[(x,739,0),(x,739,.1)],[(x,740-148*math.sin(a),150*math.cos(a)),(x,740-148*math.sin(b),150*math.cos(b))]],0,normal=(0,1 if x>500 else -1,0),double=True)
    box(m,"latch",438,771,546,900,165,155,2)
    for x in (312,676):box(m,"base",x-18,775,x+18,830,159,148,1)
    if mimic:
        # Each jaw has its own row, with the upper teeth carried by the hinge.
        m.extra["ivory"]=Image.new("RGB",(8,8),(212,196,151))
        for i in range(12):
            x=278+i*41
            for upper in (False,True):
                y=748 if upper else 778
                v=1 if upper else -1; length=27+((i*17)%27)
                m.tube("lid" if upper else "base",[(x,y,106),(x+3,y+v*17,104),(x+5,y+v*length,99)],
                       [10,7,.6],"uv","uv",sides=6,mat="ivory")
    m.metal_boxes=[(.625,0,.75,.125),(.75,0,.875,.125)]
    for title,angle,shift in [("closed",0,0),("rattle",4,0),("ajar",24,0),("open",73,0),("lunge",39,2.4),
                              ("snap",7,1),("recoil",51,-1),("buckled",101,-2),("wreck",132,-6)]:
        m.frame(title,{"lid":(0,-angle,0),"latch":(0,angle*.47,0),"base":(0,0,0,shift,0,0 if shift>=0 else shift*.15)})
    return m


def barrel(image):
    m=Model("cask",image,[(443,576,530,600),(374,612,389,664),(170,787,212,821),(314,926,370,970)])
    m.joint("tap",(214,790,76))
    # Elliptical sections across the full length; raised iron hoops follow them.
    for start,end,radius in [(244,285,175),(285,365,192),(365,500,207),(500,642,207),(642,714,193),(714,752,176),
                             (342,366,199),(657,680,201)]:
        hoop=(end-start)<30
        for i in range(20):
            a,b=i*math.tau/20,(i+1)*math.tau/20
            row=lambda x,r:[(x,714-r*math.cos(t),r*.70*math.sin(t)) for t in (a,b)]
            m.sheet("base",[row(start,radius),row(end,radius if hoop else radius+(-3 if start>500 else 3))],
                    1 if hoop else "front" if math.sin((a+b)/2)>0 else 0,
                    normal=(math.sin((a+b)/2),0,math.cos((a+b)/2)))
    for x in (245,751):
        for a,b in zip(np.linspace(0,math.tau,25)[:-1],np.linspace(0,math.tau,25)[1:]):
            m.sheet("base",[[(x,714,.1),(x,714,0)],[(x,714-177*math.cos(a),126*math.sin(a)),(x,714-177*math.cos(b),126*math.sin(b))]],0,normal=(0,1 if x>500 else -1,0))
    for x in (318,651):
        box(m,"base",x-32,887,x+32,1006,86,-84,3)
    m.tube("base",[(453,521,0),(453,481,0),(453,445,0)],[35,34,32],1,sides=10)
    m.tube("base",[(252,800,65),(211,801,70),(171,803,75),(166,829,75)],[24,27,23,14],2,sides=9)
    m.tube("tap",[(209,794,75),(198,749,75),(165,630,74),(172,598,73)],[14,12,16,6],1,sides=9)
    for label,angle in (("idle",0),("open",42),("pour",46),("return",17)):m.frame(label,{"tap":(angle,0,0)})
    return m


def flame(m,j,x,y,d,size,mat="fire"):
    # A closed luminous tongue around a smaller ivory core.
    im=Image.new("RGB",(32,64)); pix=im.load()
    for v in range(64):
        for u in range(32):
            g=(v/63)**.65
            pix[u,v]=(255,int(101+152*g),int(7+167*g*g))
    m.extra[mat]=im
    rows=[(y-size,x+size*.09,x+size*.11,d,.6),(y-.78*size,x-size*.01,x+.12*size,d+2,.06*size),
          (y-.60*size,x-.13*size,x+.03*size,d,.10*size),(y-.38*size,x-.10*size,x+.20*size,d,.15*size),
          (y-.16*size,x-.23*size,x+.23*size,d,.20*size),(y,x-.14*size,x+.16*size,d,.13*size)]
    m.loft(j,rows,"uv","uv",mat,8)


def sconce(image):
    m=Model("sconce",image,[(406,376,435,426),(480,537,535,586),(443,487,465,500)])
    m.joint("flame",(508,493,91))
    m.loft("base",[(222,500,526,-6,5),(237,460,565,-6,8),(273,414,612,-6,10),
                   (319,388,642,-6,12),(543,382,645,-5,13),(620,405,625,-5,12),
                   (673,455,575,-7,11),(727,485,542,-8,8),(753,509,521,-7,4)],0)
    arch=[(396,551,10),(396,391,10),(398,311,10),(417,271,10),(457,240,10),(508,229,10),
          (560,239,10),(604,268,10),(632,311,10),(636,394,10),(636,551,10)]
    m.tube("base",arch,[7]*len(arch),0)
    m.loft("base",[(474,423,603,80,74),(484,419,607,80,78),(505,425,599,80,72),(555,432,591,72,61),
                   (595,455,571,65,41),(611,481,550,54,30)],1)
    band(m,"base",513,482,80,91,72,5,2,"horizontal")
    flame(m,"flame",510,487,81,151)
    for name,p in (("lit",(0,0,0)),("flicker_a",(3,2,-3)),("flicker_b",(-5,-1,2)),("flicker_c",(2,-4,-1)),
                   ("unlit",(0,0,0,-.8,0,-9.6))):m.frame(name,{"flame":p})
    m.metal_boxes=[(0,0,1,1)]
    return m


def tent(image):
    m = Model("tent", image, [(686,722,770,802), (416,495,488,527),
                              (238,645,253,785), (327,939,380,970),
                              (168,856,205,909), (605,775,690,850)])
    # Orthogonal ground axes. The nearer gable is open, including the space behind the pole.
    length, half_width, floor = 684., 328., 1017.
    along = np.array((-.40, 0., .916515))
    across = np.array((.916515, 0., .40))
    def place(t, w, y):
        return np.array((512., y, 0.)) + (.5-t)*length*along + w*across

    def cloth(t, s):
        u = abs(s)
        sign = -1 if s < 0 else 1
        ridge = 370 + 83*math.sin(math.pi*t) + 10*t
        # The eaves stand clear of the ground, with tension folds running towards the pegs.
        bell = math.sin(math.pi*u)
        pleat = (9*math.sin(9*math.pi*t+4*u) + 4*math.cos(15*math.pi*t-u))*bell
        w = sign*(half_width*u**1.15 - 16*bell + pleat)
        hem = 984 + 11*math.sin(5*math.pi*t)**2
        return place(t, w, ridge + (hem-ridge)*u + 17*bell)

    def skin_uv(x, y):
        return (x*.5, y)
    def roof_uv(t, u):
        a = .44 + .50*u
        ridge = .424-.06*t+.066*math.sin(math.pi*t)
        return skin_uv(.263+.483*t+(.232-.013*t)*a, ridge*(1-a)+(.990-.137*t)*a)
    def fly_uv(t, u):
        crest = .413-.076*t+.080*math.sin(math.pi*t)
        return skin_uv(.266+.481*t+.055*u, crest+(.055+.029*math.sin(math.pi*t))*u)
    def fabric(sign, fly):
        ts = np.linspace(0, 1, 39)
        us = np.linspace(0, 1, 7 if fly else 17)
        rows, tex = [], []
        for u in us:
            row, st = [], []
            for t in ts:
                depth = (.25+.030*math.sin(25*math.pi*t)+.015*math.sin(39*math.pi*t+1)) if fly else 1.
                p = cloth(t, sign*u*depth)
                if fly: p += sign*across*(4+4*u)-[0,6+3*u,0]
                row.append(p)
                st.append(fly_uv(t,u) if fly else roof_uv(t,u))
            rows.append(row); tex.append(st)
        m.sheet("base", rows, "uv", normal=(sign*.40,sign*.9165,.55), double=True, tex=np.array(tex))
    for sign in (-1,1):
        fabric(sign,False); fabric(sign,True)
        hem=[cloth(t,sign) for t in np.linspace(0,1,25)]
        m.tube("base",hem,[4]*len(hem),0,0,sides=4)
        # Loose, parted entrance curtains run from the ridge to the side hems.
        rows=[]
        for u in np.linspace(.035,.99,15):
            lip=cloth(0,sign*u)
            inner=place(.050+.05*u, sign*(half_width*(.58*u**.82+.065*math.sin(math.pi*u))),
                        lip[1]+13*math.sin(math.pi*u))
            rows.append([lip, (lip+inner)/2 + along*(12*math.sin(4*math.pi*u)), inner])
        m.sheet("base",rows,0,normal=(.9165,-.4,.04),double=True)
        # Stitched, closed rear gable shades the inside of the shelter.
        rows=[]
        for u in np.linspace(.01,1,15):
            edge=cloth(1,sign*u)
            rows.append([place(.985,0,edge[1]),(edge+place(.985,0,edge[1]))/2-along*6,edge])
        m.sheet("base",rows,4,normal=(-.9165,.40,0),double=True)
    for t in (0.,1.):
        peak=cloth(t,0)
        pole=[place(t,0,floor),peak,peak-[0,36,0],peak-[0,84,0]]
        m.tube("base",pole,[13,12,16,5],2,2,sides=9)
        for k in range(3):
            y=peak[1]+8*k
            m.tube("base",[place(t,0,y),place(t,0,y+5)],[16,16],3,3,sides=9)
        for sign in (-1,1):
            end=place(t+(.055 if t else -.055),sign*(half_width+53),floor-7)
            takeoff=cloth(t,sign*.38)
            m.tube("base",[takeoff,(takeoff+end)/2+[0,11,0],end],[3,2.4,2.4],3,3,sides=5)
            m.tube("base",[end+[0,7,0],end+sign*across*6-[0,23,0]],[7,4],2,2,sides=7)
    ridge=[cloth(t,0)-[0,3,0] for t in np.linspace(0,1,27)]
    m.tube("base",ridge,[7]*len(ridge),1,1,sides=6)
    # A groundsheet and a rolled blanket are visible through the mouth from an angle.
    floor_rows=[[place(t,w,floor-3) for w in (-260,260)] for t in (.008,.98)]
    m.sheet("base",floor_rows,4,normal=(0,0,1),double=True)
    for t,w in ((.15,-138),(.19,130)):
        ends=[place(t+d,w,992) for d in (-.135,.045,.24)]
        m.tube("base",ends,[19,22,18],3,3,sides=10)

    def collapse(idx,v):
        # Bend around the planted feet. The rear pole hits first, then the loose fly settles.
        screen=(np.stack((v[:,1],np.zeros(len(v)),v[:,0]),axis=1))*16
        t=np.clip(.5-screen@along/length,0,1)
        w=screen@across/half_width
        h=np.maximum(0,v[:,2]-(1024-floor)/16)
        progress=min(idx,16)/16
        ease=progress*progress*(3-2*progress)
        angle=np.radians(56+25*t)*(ease+.04*np.exp(-((progress-.8)/.12)**2)*ease)
        shift=h*np.sin(angle); res=v.copy()
        sideways=.80-1.42*t
        res[:,1]+=shift*(sideways*across[0]+.45*along[0])
        res[:,0]+=shift*(sideways*across[2]+.45*along[2])
        sag=np.sin(np.pi*t)*np.clip(h/18,0,1)
        res[:,2]=np.maximum((1024-floor)/16,v[:,2]-h*(1-np.cos(angle))-sag*(1.9+.6*np.cos(7*w))*ease)
        if idx==17:
            res[:,2]+=.64*sag*(1+.4*np.sin(7*w))
            res[:,0]+=.32*sag
        return res
    for idx in range(18):
        m.frame("pitched" if idx==0 else "loose_fly" if idx==17 else "fall_%02d"%idx)
    m.morph=collapse
    return m
