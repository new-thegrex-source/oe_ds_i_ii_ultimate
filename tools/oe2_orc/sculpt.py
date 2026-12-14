"""Fit the closed bind-pose volumes in the image space of OE2 SPRITE49."""
from math import pi
import numpy as np

parts = []


def world(x, y, depth):
    return np.stack(np.broadcast_arrays(depth, x-500, 1015-y), axis=-1)/16


def unit(v):
    return v / np.maximum(np.linalg.norm(v, axis=-1, keepdims=True), 1.e-12)


def part(joint, mat, sampler, chart, resolution, front=1, back=1):
    parts.append((joint, mat, sampler, chart, resolution, front, back))


def loft(joint, mat, rows, chart, n=20, front=1, back=1, brow=0):
    """Horizontal sections (y, left, right, depth, half-depth), viewed head on."""
    data = np.array(rows,dtype=float)
    def at(u,v):
        cap = np.clip(np.minimum(v,1-v)/.055,.001,1)
        height = np.clip((v-.055)/.89,0,1)
        y = data[0,0] + height*(data[-1,0]-data[0,0])
        left,right,depth,radius = [np.interp(y,data[:,0],col) for col in data.T[1:]]
        a = 2*pi*u
        x = (left+right)*.5 + (right-left)*.5*np.sin(a)*cap
        depth = depth + radius*np.cos(a)*cap
        y = y + brow*np.maximum(0,np.cos(a))**4*v**2
        return world(x,y,depth)
    part(joint,mat,at,chart,(n, min(27,max(len(rows)*2,7))),front,back)


def oval(joint,mat,x,y,d,w,h,r,chart=(44,36),front=1,back=1,n=14):
    def at(u,v):
        a,b = 2*pi*u,pi*(v-.5)
        return world(x+w*np.cos(b)*np.sin(a),y+h*np.sin(b),d+r*np.cos(b)*np.cos(a))
    part(joint,mat,at,chart,(n,10),front,back)


def sweep(joint,mat,path,radii,chart=(76,28),front=1,back=1,sides=10,flat=1):
    centers = np.array([world(*p) for p in path])
    length = np.r_[0,np.cumsum(np.linalg.norm(np.diff(centers,axis=0),axis=1))]
    length /= length[-1]
    tangents = unit(np.gradient(centers,axis=0))
    # Keep one frame along a curved horn, rather than twisting its UV seam at each joint.
    ref = np.array([1.,0,0])
    if np.max(abs(tangents@ref))>.94: ref=np.eye(3)[np.argmin(np.max(abs(tangents),axis=0))]
    side = unit(np.cross(tangents,ref))
    out = unit(np.cross(side,tangents))
    def at(u,v):
        center = np.stack([np.interp(v,length,c) for c in centers.T],-1)
        s = unit(np.stack([np.interp(v,length,c) for c in side.T],-1))
        o = unit(np.stack([np.interp(v,length,c) for c in out.T],-1))
        radius = np.interp(v,length,radii)[...,None]/16
        a = (2*pi*u)[...,None]
        return center + radius*(s*np.sin(a)+o*np.cos(a)*flat)
    part(joint,mat,at,chart,(sides,min(26,max(5,2*len(path)))),front,back)


def hoop(joint,x,y,d,w,h,gauge,mat="gold",front=1):
    def at(u,v):
        a,b=2*pi*u,2*pi*v
        return world(x+(w+gauge*np.cos(b))*np.cos(a),
                     y+(h+gauge*np.cos(b))*np.sin(a),d+gauge*np.sin(b))
    part(joint,mat,at,(64,22),(20,8),front,0)


def cloak_plate(joint,mat,outline,mid,depth,thickness,chart,front=1,back=0,rear_depth=None):
    """Convex armour plate with a bevelled lip and a closed backside."""
    xy = np.array(outline+[outline[0]],float)
    arc = np.r_[0,np.cumsum(np.linalg.norm(np.diff(xy,axis=0),axis=1))]
    arc /= arc[-1]
    rear=thickness*.5 if rear_depth is None else rear_depth
    def at(u,v):
        edge=np.stack([np.interp(u,arc,c) for c in xy.T],-1)
        rad=np.interp(v,[0,.24,.43,.50,.58,.76,1],[.001,.62,.94,1,.97,.65,.001])
        z=np.interp(v,[0,.24,.43,.50,.58,.76,1],[depth+thickness,depth+.78*thickness,depth+.25*thickness,depth,depth-.37*rear,depth-.82*rear,depth-rear])
        p=mid+(edge-mid)*rad[...,None]
        return world(p[...,0],p[...,1],z)
    part(joint,mat,at,chart,(32,14),front,back)


# Torso, pelvis and an underlayer behind the axe head.
loft("body","hide",[(214,466,513,-28,28),(244,430,557,-40,58),(276,396,587,-39,76),
    (306,365,625,-29,97),(354,327,668,-20,117),
    (407,324,668,-12,122),(453,344,652,-4,115),(497,350,653,4,126),(552,318,677,9,142),
    (592,306,688,9,136),(626,348,659,5,111),(653,402,598,1,70),(664,485,509,0,3)],(640,384),28)
loft("body","leather",[(596,420,579,-4,79),(617,329,679,-4,117),(655,310,687,-8,118),
    (696,332,670,-8,104),(727,408,584,-10,66),(735,485,502,-5,2)],(348,130),24,.55,1)
loft("body","belt",[(585,352,648,5,99),(606,305,683,7,128),(626,306,685,7,129),
    (651,334,672,6,118),(660,391,619,6,89)],(430,75),28)
cloak_plate("body","leather",[(425,635),(537,625),(586,653),(534,724),(510,783),(493,760),
    (476,791),(458,757),(430,740),(411,667)],np.array([492,688]),82,22,(178,146),0,.7)
# Baldric follows the chest around to the back, as on SPRITE56.
def strap(u,v):
    a=2*pi*u
    py=427+98*np.sin(a)-7*np.cos(a)+(v-.5)*32
    wide=np.interp(py,[285,350,407,453,497,552],[84,168,173,155,156,182])
    deep=np.interp(py,[285,350,407,453,497,552],[83,122,136,135,143,150])
    return world(497+(wide+3*np.sin(pi*v))*np.sin(a),py,
                 -5+(deep+4*np.sin(pi*v))*np.cos(a))
part("body","leather",strap,(386,46),(46,5),.95,1)
cloak_plate("body","gold",[(500,466),(539,480),(531,504),(493,488)],np.array([516,484]),124,6,(52,28),.75)

# Head has a real snout, jaw, tusks, nose rings, beard, helmet and crest.
loft("head","face",[(171,455,504,34,10),(204,412,542,39,62),(234,393,553,50,82),
    (271,397,552,65,84),(297,410,550,77,83),(321,421,540,70,78),(350,425,536,58,66),
    (379,444,515,48,42),(388,472,494,51,9)],(326,228),24)
oval("head","face",479,281,132,48,28,40,(110,65),1,0,18)
oval("head","mouth",479,332,122,45,46,22,(116,94),1,0,20)
for x in (454,507):
    sweep("head","ivory",[(x,376,118),(x-1,368,144),(x,353,159),(x+(-5 if x<470 else 5),321,163)],[3,12,11,.5],(55,72),1,0)
loft("head","beard",[(346,452,506,99,27),(370,433,524,104,39),(391,437,518,119,28),
    (415,446,507,125,21),(449,459,490,134,13),(481,471,477,142,2)],(152,172),18,1,0)
for x,y,w,h in [(449,286,9,14),(478,292,12,10),(504,284,10,12)]:
    hoop("head",x,y,171,w,h,4.2)
hoop("head",551,309,94,23,30,6)
hoop("head",548,310,91,16,24,4)
loft("head","iron",[(108,457,497,34,13),(126,420,538,34,59),(147,395,560,39,79),
    (173,382,565,43,91),(196,377,564,44,96),(207,376,562,45,93),(217,377,561,44,87)],
    (374,160),32,1,1,32)
for s in (-1,1):
    x=381 if s==-1 else 561
    cloak_plate("head","iron",[(x-10,174),(x+14,175),(x+12,265),(x-6,280),(x-15,265)],np.array([x,220]),53,28,(70,117))
    if s<0: horn=[(419,185,69),(409,168,77),(371,139,92),(323,96,109),(286,61,118)]
    else: horn=[(528,180,69),(548,161,77),(581,132,90),(613,94,108),(639,68,124)]
    sweep("head","iron",horn,[17,23,19,10,.4],(125,77),1,1,14)
sweep("head","crest",[(469,142,38),(477,125,32),(489,97,7),(481,63,-7),(462,72,-31),(459,54,-58),
    (481,24,-83),(500,31,-96),(516,65,-105),(531,102,-102),(538,135,-92)],
    [6,17,26,32,23,21,19,18,14,9,1],(195,97),1,1,14)
# The front view foreshortens the trailing part of the crest. Its length is visible on the rear sprite.
sweep("head","crest",[(495,45,-67),(500,68,-83),(500,107,-95),(495,146,-109),(490,206,-122),
      (486,264,-141),(483,315,-153),(481,356,-159)], [9,20,20,17,15,12,8,.6],(168,72),.2,.95,12,.48)

# Paired asymmetric armour, arms, gloves, trousers and clawed boots.
for left in (False,True):
    suffix="l" if left else "r"
    arm,hand,thigh,boot=("arm_"+suffix,"hand_"+suffix,"thigh_"+suffix,"boot_"+suffix)
    def xx(x): return 995-x if left else x
    def rr(rows):
        return [(y,min(xx(a),xx(b)),max(xx(a),xx(b)),z,r) for y,a,b,z,r in rows]
    def pts(path): return [(xx(x),y,z) for x,y,z in path]
    loft(arm,"hide",rr([(265,278,318,-11,11),(289,230,348,-9,71),(329,207,350,-2,79),
        (366,196,347,0,76),(394,202,331,1,72),(425,220,313,8,56),(454,233,302,9,41)]),(250,203),20)
    loft(hand,"hide",rr([(372,242,300,9,36),(399,213,312,16,56),(429,198,312,24,60),
        (464,193,304,29,60),(504,192,303,33,49),(521,215,289,38,34)]),(215,152),18)
    loft(hand,"leather",rr([(481,198,291,38,45),(495,182,308,40,64),(509,181,315,41,66),
        (536,187,309,42,63),(551,199,296,42,52)]),(227,83),20)
    loft(hand,"leather",rr([(523,219,287,39,48),(552,200,288,42,48),(578,193,296,48,55),
        (608,178,302,58,59),(636,177,296,60,55),(661,191,277,59,39),(681,222,256,57,15)]),(214,167),20)
    for x,y,ex,ey in [(193,617,149,652),(232,645,205,704)]:
        sweep(hand,"ivory",pts([(x+7,y-14,79),(x,y,92),((x+ex)/2,(y+ey)/2,101),(ex,ey,94)]),
              [6,12,8,.35],(43,58),1,.1)
    outline=[(207,271),(227,249),(260,241),(311,229),(356,217),(385,234),(399,269),
             (383,311),(361,355),(338,405),(311,385),(275,350),(236,306)]
    cloak_plate(arm,"iron",[(xx(x),y) for x,y in outline],np.array([xx(302),294]),8,102,(315,236),1,.95,113)
    for x,y in [(229,276),(260,309),(304,350),(331,382)]:
        oval(arm,"iron",xx(x),y,43+(y==309)*9,7,7,7,(18,18),.9,.4,8)
    for path,width in [([(279,247,11),(269,229,14),(250,194,25),(241,174,31)],18),
                       ([(345,236,4),(331,213,12),(312,177,19),(305,159,21)],15)]:
        sweep(arm,"iron",pts(path),[width,width*.85,width*.38,.35],(70,67),1,.85,12)
    shift=-32 if left else 0
    legrows=[(619,363,452,-21,38),(650,318,465,-19,76),(684,301,455,-16,78),
             (720,294,436,-11,72),(755,297,409,-4,62),(789,305,402,2,47),(805,327,383,7,34)]
    loft(thigh,"hide",rr([(y+shift*(y-619)/186,a,b,d,r) for y,a,b,d,r in legrows]),(259,199),20)
    dy=-42 if left else 0
    loft(boot,"leather",rr([(773+dy,311,397,4,43),(789+dy,300,412,3,56),(815+dy,306,409,4,55),
        (829+dy,316,401,4,50),(850+dy,322,391,10,44),(891+dy,318,385,15,37),
        (922+dy,314,381,25,42),(944+dy,318,371,40,32)]),(222,197),20)
    # The rear foot in the perspective sprite points outward.
    if not left:
        toes=[(299,944,217,989),(349,958,340,1018)]
        fc=(326,942,73,55,49,65)
    else:
        toes=[(685,876,784,912),(665,897,750,938)]
        fc=(644,884,48,80,40,65)
    oval(boot,"leather",*fc,chart=(162,109),n=18)
    for x,y,ex,ey in toes:
        sweep(boot,"ivory",[(x-4,y-8,85),(x,y,99),((x+ex)/2,(y+ey)/2,113),(ex,ey,117)],
              [6,14,10,.35],(72,40),1,.4)

# The metal object across the knees in the idle frame is the axe head.
# The two other melee sprites show it raised and then at ground level.
sweep("axe","wood",[(154,577,88),(177,585,103),(246,611,103),(398,666,155),(538,710,185),(605,727,186)],
      [4,15,12,12,9,.7],(275,34),1,.25,12)
cloak_plate("axe","iron",[(468,546),(500,542),(532,545),(537,572),(548,579),(552,551),
    (598,580),(594,602),(575,610),(543,695),(529,774),(527,833),(510,854),
    (504,826),(490,817),(481,840),(417,827),(394,805),(425,751),(452,683),(464,617)],
    np.array([501,692]),153,21,(221,313),1,0)
bow=[(481,454,65),(519,472,74),(581,503,79),(636,550,81),(685,600,92),
     (717,624,100),(747,621,101),(793,600,96),(835,582,87),(866,551,74),(899,521,62),(927,512,58),(957,517,58)]
sweep("bow","wood",bow,[.5,6,8,9,10,11,11,10,9,8,7,6,.45],(325,40),1,.45,12)
for name,p in [('string_a',bow[0]),('string_b',bow[-1])]:
    sweep(name,"cord",[p,(719,486,62)],[1.3,1.3],(30,8),0,0,6)
