"""Hunched raider, troll and blue fighter. All scales are in source sprite coordinates."""
from beast_mesh import Beast, SIDES, stride


def legs(m,side,hip,knee,ankle,width,cloth,boot,foot,front="front"):
    x,y,d=ankle
    thigh=m.joint("leg"+side,hip)
    shin=m.joint("shin"+side,knee,thigh)
    mid=tuple(.5*(a+b) for a,b in zip(hip,knee))
    m.strand(thigh,[hip,mid,knee],[width,width*1.12,width*.87],cloth,front,9)
    m.ball(shin,knee,(width*.91,)*3,cloth,front)
    m.strand(shin,[knee,tuple(.5*(a+b) for a,b in zip(knee,ankle)),ankle],
             [width*.89,width*.83,width*.68],boot,front,9)
    m.ball(shin,(x,y,d+34),(width,foot,1.58*width),boot,front,steps=8)
    return shin


def arms(m,side,p,q,r,radii,skin):
    a,b,c,d,e=radii
    arm=m.joint("arm"+side,p,"body")
    hand=m.joint("hand"+side,q,arm)
    def mid(x,y): return tuple(.5*(i+j) for i,j in zip(x,y))
    m.ball(arm,p,(a,a,a),skin,"front",steps=9)
    m.strand(arm,[p,mid(p,q),q],[a*.91,b,c],skin,"front",10)
    m.ball(hand,q,(c,)*3,skin,"front")
    m.strand(hand,[q,mid(q,r),r],[c,d,e],skin,"front",10)
    return arm,hand


def raider(sprite):
    m=Beast("raider",sprite(74),[(472,564,550,581),(315,451,357,515),
            (437,675,469,720),(389,350,409,390),(470,315,495,343),(432,859,457,889),
            (452,525,472,552)],sprite(77))
    m.joint("body",(517,610,-51))
    m.joint("head",(509,463,111),"body")
    m.loft("body",[(282,414,604,-84,64),(334,346,657,-56,123),(459,363,677,-44,152),
                   (559,417,640,-25,113),(660,429,609,-33,90)],"rear")
    m.loft("base",[(609,447,597,-51,73),(654,408,634,-44,106),(782,422,628,-52,91),
                   (862,505,561,-40,35)],2)
    m.ball("body",(510,376,-134),(206,141,117),"rear",3,steps=9)
    for k in range(-2,3):
        x=512+34*k
        m.strand("body",[(x,283,-192),(x+18,349,-239),(x+7,422,-244),
                         (x-12,492,-192)],[12,24,17,1],4,"rear",6,.61)
    m.loft("head",[(302,479,529,95,34),(342,447,561,101,68),(393,442,558,118,71),
                   (456,454,561,133,66),(515,475,555,145,48),(549,489,534,148,19)],1)
    m.ball("head",(499,449,197),(18,27,19),1,"front")
    for side,s in SIDES:
        x=503+s*64
        m.strand("head",[(503,327,138),(x,369,141),(x,449,147),
                (x+3*s,535 if s<0 else 476,164),(x+6*s,614 if s<0 else 491,167)],
                [22,18,14,9,1],4,"front",7)
        m.strand("body",[(501+s*107,321,-135),(501+147*s,261,-143),(502+164*s,222,-148)],
                 [43,25,1],3,"front")
        m.strand("body",[(517+158*s,384,-123),(516+219*s,350,-139),(526+253*s,347,-145)],
                 [34,19,1],3)
        p=(515+s*162,418,-7);q=(531+s*213,640,27);r=(552+s*196,871,149)
        a,h=arms(m,side,p,q,r,(58,48,42,46,30),1)
        m.ball(a,(p[0],374,-31),(76,73,91),3,"front")
        m.ball(h,(r[0],907,159),(44,62,33),1,"front")
        for i in range(-2,3):
            off=i*17
            m.strand(h,[(r[0]+off,923,162),(r[0]+off*1.49,967-9*i*i,191),
                  (r[0]+off*2,1012-14*i*i,203)],[12,10,2],1,"front",5)
        legs(m,side,(519+72*s,692,-54),(540+117*s,759,103),(517+132*s,947,-16),
             65,2,5,50)
    def run(s,c):
        p=stride(s,c,14,26)
        p["body"]=(7*s,-4,8*s)
        return p
    raise_up={"body":(0,-29,-6,0,0,4),"head":(0,21,0),"arml":(-28,-126,0),"armr":(31,-97,0)}
    hit={"body":(6,23,-22,4,0,1),"head":(0,-17,17),"arml":(0,-105,30),"handl":(0,-9,11)}
    m.cycle({},{"body":(0,-6,6),"head":(-5,8,-9),"handr":(-10,9,0)},run,
            [{"body":(0,-19,0),"handl":(-19,-34,0)},{"body":(0,-11,156),"arml":(11,10,0)},
             raise_up,hit,{"body":(12,21,19,0,0,-4),"head":(15,13,0),"armr":(-30,20,0)}])
    m.fall((89,-17,8),{"body":(0,21,0),"arml":(0,-38,0),"handr":(5,-58,0),"shinl":(0,38,0)})
    return m


def troll(sprite):
    m=Beast("troll",sprite(108),[(170,477,214,566),(391,580,454,628),
          (261,653,291,716),(545,720,585,762),(463,276,489,285),(453,309,491,354)])
    m.enamel(2)
    m.joint("body",(486,586,-61))
    m.joint("head",(463,281,121),"body")
    m.joint("jaw",(454,333,233),"head")
    m.loft("body",[(75,397,522,-104,74),(157,269,673,-86,151),(270,213,734,-56,189),
           (424,234,717,-31,154),(542,331,659,-34,131),(641,332,642,-56,125)],0)
    m.loft("base",[(526,361,634,-42,117),(586,291,701,-51,152),(694,343,647,-78,91)],1)
    m.loft("head",[(8,460,487,112,21),(62,390,540,121,86),(122,352,581,132,122),
            (208,361,572,144,122),(272,373,567,164,103),(309,389,548,166,75)],0)
    m.ball("head",(464,239,254),(60,35,34),0,"front")
    m.ball("head",(471,325,213),(85,70,44),5)
    m.ball("jaw",(475,375,206),(92,38,61),0,"front")
    for k in range(7):
        x=420+k*17
        m.ball("head",(x,282+abs(k-3)*2,264),(10,10,9),4,steps=4)
        m.ball("jaw",(x,380-abs(k-3)*3,262),(10,12,10),4,steps=4)
    for side,s in SIDES:
        m.strand("head",[(469+s*80,279,226),(468+s*93,304,237),(469+s*104,361,256)],
                 [18,13,1],4,"front")
        m.strand("head",[(471+s*9,178,252),(466+s*54,150,249),(461+s*84,144,224)],
                 [14,23,12],0,"front")
        p=(482+s*238,297,-10);q=(471+s*313,554,49)
        r=(308,769,223) if s<0 else (773,672,225)
        arm,hand=arms(m,side,p,q,r,(123,93,91,93,71),0)
        m.ball(arm,(464+s*194,305,56),(113,131,110),0,"front")
        band=[tuple(x+t*(y-x) for x,y in zip(q,r)) for t in (.47,.51,.86,.89)]
        m.strand(hand,band,[95,103,91,83],2,"front",10)
        m.ball(hand,(r[0]-s*49,r[1]+24,246),(102,93,72),0,"front")
        for i in range(-1,3):
            m.strand(hand,[(r[0]-s*19+i*33,r[1]+3,288),(r[0]-s*69+i*33,r[1]+66,309),
                      (r[0]-s*64+i*33,r[1]+101,278)],[20,20,10],0,"front")
        leg=legs(m,side,(484+s*108,595,-56),(479+s*172,676,29),
                 (485+s*165,914,-40),104,1,0,66)
        for k in range(4):
            x=477+s*(124+39*k)
            m.strand(leg,[(x,939,72),(x,971,143),(x+9*s,991,173)],[24,18,4],0)
    m.joint("club",(509,735,224),"body")
    m.strand("club",[(202,853,214),(240,839,217),(491,745,235),(704,691,237),(870,637,216)],
             [11,34,53,79,29],3,"front",10)
    m.ball("club",(772,666,231),(108,99,82),3,"front")
    for p,q in [((725,615,245),(696,496,217)),((825,641,237),(987,603,241)),
                ((793,713,229),(845,882,241)),((778,666,292),(840,705,382))]:
        m.strand("club",[p,q],[32,1],2,"front")
    # Both hands and the club pivot about the same shoulder line.
    m.pivots["club"]=m.pivots["arml"]
    def swing(a):
        return {part:(0,a,0) for part in ("arml","armr","club")}
    def run(s,c):
        p=stride(s,c,14,0)
        p.update(swing(s*6),handl=(0,0,0),handr=(0,0,0))
        return p
    high=dict(swing(-124),body=(0,-12,6),jaw=(0,17,0))
    slam=dict(swing(-29),body=(0,17,-8),head=(0,-17,0))
    m.cycle({},dict(swing(-6),head=(-6,3,-4),jaw=(0,12,0)),run,
            [high,slam,dict(high,body=(0,-10,-14)),dict(slam,body=(0,16,19)),
             dict(swing(14),body=(0,-24,-9),head=(8,-17,12))])
    m.fall((9,-95,15),dict(swing(8),shinl=(0,15,0),head=(0,9,21),jaw=(0,-14,0)))
    return m


def fighter(sprite):
    m=Beast("fighter",sprite(113),[(450,281,492,328),(452,599,484,678),
        (424,820,462,908),(476,59,513,81),(485,524,543,541),(344,318,370,337)],sprite(119))
    m.enamel(3,5)
    m.joint("body",(511,512,-6))
    m.joint("head",(509,219,29),"body")
    m.joint("sash",(436,524,-33))
    m.loft("body",[(185,458,559,6,56),(225,449,568,5,61),(257,373,648,1,87),
        (307,371,646,2,111),(371,404,607,0,86),(479,427,600,0,74),(523,434,596,0,72)],"rear")
    m.loft("head",[(43,490,535,16,24),(62,462,555,22,47),(101,438,582,27,73),
        (139,435,580,35,78),(178,448,568,41,71),(221,476,544,49,47),(246,494,530,51,27)],"rear")
    m.strand("head",[(510,154,109),(509,189,125),(507,201,112)],[6,17,5],3,"front")
    m.loft("base",[(528,440,607,0,78),(562,420,627,0,86),(647,431,604,0,64)],1)
    m.loft("base",[(491,427,600,2,85),(527,414,611,2,91),(551,432,610,4,87)],4)
    m.strand("sash",[(436,520,-23),(409,586,-61),(388,671,-70),(378,754,-77)],[15,21,17,2],4,flat=.38)
    for side,s in SIDES:
        m.strand("head",[(507+s*55,137,32),(511+s*79,126,17),(508+s*92,112,4)],[22,14,1],0,"front")
        m.eye("head",(508+s*34,158,106),(11,6,4),(255,26,6))
        m.ball("body",(511+s*50,321,76),(55,53,43),0,"front")
        p=(510+s*120,290,0);q=(510+s*177,409,32);r=(510+s*141,459,139)
        arm,hand=arms(m,side,p,q,r,(51,47,37,44,32),0)
        for j,start,end,t in [(arm,p,q,.35),(hand,q,r,.18),(hand,q,r,.61)]:
            band=[tuple(x+(t+v)*(y-x) for x,y in zip(start,end)) for v in (0,.03,.18,.2)]
            m.strand(j,band,[44,47,47,42],5,"front",10)
        m.ball(hand,r,(44,47,47),0,"front")
        for k in range(4):
            m.ball(hand,(r[0]-s*13,431+16*k,162),(29,10,19),0,"front",steps=4)
        l=legs(m,side,(516+s*51,607,-7),(521+s*66,765,15),(516+s*68,970,0),62,1,2,49)
        m.strand(l,[(521+s*66,762,15),(521+s*66,789,13),(516+s*68,824,10)],[63,66,59],2,"front")
    prepare={"body":(0,-6,38),"head":(3,8,-35),"arml":(-16,29,0),"handl":(0,-14,0),"sash":(14,32,3)}
    punch={"body":(0,10,-32),"head":(0,-14,31),"arml":(18,-93,20),"handl":(-5,31,9),
           "armr":(24,7,-4),"sash":(-46,12,0)}
    m.cycle({},{"body":(1,-3,4),"head":(-2,3,-7),"handl":(0,-15,0),"sash":(-12,23,0)},stride,
        [prepare,punch,{"body":(-11,-13,-23),"head":(6,13,28),"armr":(42,-94,8)},
         {"body":(5,16,21),"head":(-5,-16,-23),"armr":(-13,-100,-9),"handr":(8,33,-17)},
         {"body":(5,-26,20),"head":(0,-16,11),"arml":(-31,12,0),"armr":(43,12,0)}])
    m.fall((76,-60,32),{"handl":(0,-33,0),"legl":(0,-49,0),"shinl":(0,72,0),"head":(-18,8,7)})
    return m
