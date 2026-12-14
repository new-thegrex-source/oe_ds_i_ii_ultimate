"""An articulated skeleton and a two-headed hound, including the optional breakup clips."""
from math import sin, cos, pi
from beast_mesh import Beast, SIDES, stride


def skeleton(sprite):
    m = Beast("skeleton",sprite(122),[(400,110,449,132),(460,291,475,319),
        (440,188,454,194),(443,212,454,221),(230,471,261,485)])
    m.joint("hip",(500,495,0))
    m.joint("body",(489,481,0),"hip")
    m.joint("skull",(439,243,28),"body")
    m.joint("jaw",(430,184,47),"skull")
    # Keep the tilted face and the deep sockets from the supplied attack frame.
    m.loft("skull",[(87,411,442,22,17),(98,390,461,25,42),(134,378,478,30,58),
         (170,385,478,33,53),(193,405,471,46,34),(210,418,463,56,22)],0)
    for x,y in [(402,163),(445,150)]:
        m.eye("skull",(x,y,82),(5,6,5),(255,43,9))
    m.ball("skull",(422,176,87),(8,9,3),2)
    m.strand("jaw",[(398,181,54),(411,217,72),(425,230,83),(456,223,80),(476,191,51)],
             [7,8,11,10,7],1,"front")
    for n in range(6):
        x=416+n*8
        m.strand("skull",[(x,199-n*2,77),(x,205-n*2,79)],[4,2],0,sides=4)
        m.strand("jaw",[(x+6,226-n,83),(x+6,220-n,85)],[4,2],0,sides=4)
    for i in range(15):
        m.ball("body",(446+i*3.5,238+i*17,-28),(19,13,16),1,steps=4)
    for side,sign in SIDES:
        m.strand("body",[(455,268,22),(456+sign*44,258-sign*9,13),(465+sign*85,253-sign*16,0)],
                 [10,11,15],1,"front")
        for i in range(6):
            y=281+i*18
            a=454+4*i
            w=70+18*sin(i*pi/5)
            path=[(a,y,69),(a+sign*w*.62,y+i*4-7,53),(a+sign*w,y+9+i*3,9),
                  (a+sign*w*.77,y+4,-34),(a,y+2,-40)]
            m.strand("body",path,[6,9,8,7,5],1,"front",5)
        m.strand("hip",[(494,492,-5),(493+sign*57,471,-19),(497+sign*73,501,0),
            (499+sign*48,544,13),(500,558,15)],[15,26,20,16,10],1,"front")
    m.strand("body",[(451,262,68),(458,306,74),(473,365,73),(478,388,67)],[13,12,10,2],1,"front")

    def bone(j, p, q, r):
        def at(t):
            return tuple(x+t*(y-x) for x,y in zip(p,q))
        m.strand(j,[p,at(.12),at(.49),at(.88),q],[r*1.35,r,r*.79,r,r*1.4],4)
        for end in (p,q):
            m.ball(j,end,(1.39*r,1.3*r,1.35*r),1,steps=4)

    bits={"skull":(-20,12,(109,199,124)), "jaw":(-25,-4,(120,-144,60)),
          "hip":(5,6,(83,29,-67)), "body":(-6,-3,(22,-101,-19))}
    for side,s in SIDES:
        p=(467+s*90,253-s*16,0); q=(475+s*139,405-s*13,0); end=(475+s*179,560,42)
        arm=m.joint("arm"+side,p,"body"); hand=m.joint("hand"+side,q,arm)
        bone(arm,p,q,14)
        for dx in (-9,9):
            bone(hand,(q[0]+dx,q[1],0),(end[0]+dx,560,42),7)
        fingers=m.joint("claw"+side,end,hand)
        m.ball(fingers,(end[0],587,50),(32,32,14),1)
        for i in range(-2,3):
            x=end[0]+i*13
            m.strand(fingers,[(x,593,53),(x+i*9,622-3*i*i,69),(x+i*11,648-6*i*i,89),
                 (x+i*10,653-6*i*i,109)],[7,6,5,1.4],0,sides=4)
        h=(500+s*54,538,0); k=(507+s*68,760,19); a=(510+s*102,978,-2)
        thigh=m.joint("leg"+side,h,"hip"); shin=m.joint("shin"+side,k,thigh)
        foot=m.joint("foot"+side,a,shin)
        bone(thigh,h,k,18)
        bone(shin,k,a,14)
        bone(shin,(k[0]+s*18,765,20),(a[0]+s*16,975,-5),6)
        for i in range(-2,3):
            x=a[0]+i*13
            m.strand(foot,[a,(x,1005,45),(x+9*s,1014,93-4*i*i),(x+10*s,1018,103-4*i*i)],
                     [10,8,7,3],4,sides=4)
        bits.update({arm:(s*14,8,(50*s,104,121*s)),hand:(s*19,-10,(122*s,-83,198*s)),
                     fingers:(s*24,-16,(93*s,160,91)),thigh:(s*7,-13,(24,91,36*s)),
                     shin:(s*13,17,(91*s,170,-32)),foot:(s*23,6,(66,-33*s,87))})

    # Raise and splay the hands, lifting the left knee as in SPRITE122.
    raised={"body":(-6,-8,0),"skull":(3,10,-10),"jaw":(0,25,0),
            "arml":(-25,-25,0),"armr":(11,-15,0),"handl":(-80,-57,0),"handr":(117,-40,0),
            "legl":(-58,-62,0),"shinl":(68,76,0)}
    strike={"body":(6,23,0),"skull":(-12,-19,0),"jaw":(0,32,0),
            "arml":(-12,-108,-16),"armr":(9,-95,23),"handl":(0,-11,31),"handr":(0,-32,-32)}
    hurt={"body":(-21,-22,-9),"skull":(-16,-11,14),"jaw":(0,20,0),"handl":(35,-67,0),"armr":(0,-50,0)}
    m.cycle({},{"body":(5,-3,4),"skull":(-8,1,7),"jaw":(0,12,0),"handl":(-7,-8,0)},
            stride,[raised,strike,dict(raised,armr=(31,-60,0)),dict(strike,body=(-12,17,-19)),hurt])
    m.fall((6,-94,19),{"handl":(7,-12,0),"handr":(0,-19,0),"legl":(4,-30,0),
          "shinl":(0,33,0),"skull":(0,11,33),"jaw":(0,14,0)})
    m.scatter(bits)
    return m


def cerberus(sprite):
    m=Beast("cerberus",sprite(98),[(361,565,406,648),(363,388,406,421),
        (254,615,291,667),(424,449,436,471),(449,451,462,469),(520,427,531,437)])
    m.joint("body",(500,612,-10))
    m.ball("body",(488,600,-69),(216,150,276),0,steps=10)
    m.ball("body",(517,581,62),(182,154,158),0,"front",steps=9)
    for side,s in SIDES:
        x=440 if s<0 else 670
        h=m.joint("head"+side,(x,472,119),"body")
        jaw=m.joint("jaw"+side,(x,420,223),h)
        m.strand("body",[(509+s*82,566,71),(x,478,127),(x,408,176)],[104,97,79],0,"front",10)
        m.loft(h,[(267,x-26,x+30,192,25),(286,x-78,x+72,197,72),
                  (321,x-108,x+98,201,87),(375,x-115,x+110,211,91),
                  (404,x-116,x+110,212,83),(441,x-88,x+86,218,58),
                  (466,x-53,x+52,212,41)],0)
        m.ball(h,(x,398,278),(88,43,59),0,"front",steps=8)
        m.ball(h,(x,379,328),(30,19,17),2,"front")
        m.ball(jaw,(x,471,248),(65,49,60),0,"front")
        m.ball(jaw,(x,458,296),(42,37,19),4,"front")
        for a in (-1,1):
            m.strand(h,[(x+76*a,323,179),(x+89*a,278,182),(x+126*a,226,194)],
                     [46,31,2],0,"front",8,.56)
            m.strand(h,[(x+a*37,425,318),(x+a*35,454,321),(x+a*28,478,319)],[13,9,1],3)
            m.strand(jaw,[(x+a*43,491,302),(x+a*43,464,309)],[9,1],3)
        for dx,y in ([(-56,353),(52,334)] if s<0 else [(-38,349),(79,367)]):
            m.eye(h,(x+dx,y,201+92*(1-(dx/110)**2)**.5),(10,6,6),(72,255,19))
        for k in range(3):
            m.strand(h,[(x+s*91,384+19*k,201),(x+s*131,427+18*k,169),
                        (x+s*143,466+16*k,129)],[24,18,1],1,sides=5,flat=.48)
        # Forelegs, hocks, pads and claws.
        for rear in (False,True):
            leg=("back" if rear else "front")+side
            X=478+s*155 if not rear else 474+s*174
            D=-248 if rear else 86
            p=(X,580,D);q=(X+13*s,782,D+(-84 if rear else -17))
            m.joint(leg,p,"body")
            paw=m.joint(leg+"paw",q,leg)
            m.ball(leg,p,(84,119,99),0,0 if rear else "front")
            m.strand(leg,[p,(X+s*16,663,D+29),q],[76,66,34],0,sides=8)
            m.ball(paw,q,(36,38,38),0)
            m.strand(paw,[q,(X+6*s,880,D),(X+12*s,974,D+9)],[32,25,36],0)
            m.ball(paw,(X+12*s,982,D+34),(51,31,56),0)
            for toe in range(-1,2):
                v=X+12*s+toe*29
                m.ball(paw,(v,996,D+67),(21,26,34),0,steps=4)
                m.strand(paw,[(v,996,D+91),(v,1016,D+111)],[8,1],1,sides=4)
    m.joint("tail",(453,551,-281),"body")
    m.strand("tail",[(453,551,-281),(310,512,-387),(217,563,-399),(145,686,-410),
              (153,788,-383),(192,831,-401)],[37,28,21,17,14,2],0)
    def trot(s,c):
        moves={"body":(3*s,5*c,2*s),"headl":(3,-8*c,4*s),"headr":(-4,-6*c,-4*s),"tail":(0,7,24*c)}
        for side,sign in SIDES:
            for leg,phase in (("front",sign),("back",-sign)):
                moves[leg+side]=(0,phase*s*26,0)
                moves[leg+side+"paw"]=(0,30*max(0,c*phase),0)
        return moves
    wind={"body":(4,-8,0),"headl":(9,-17,13),"jawl":(0,37,0),"headr":(-4,7,6)}
    snap={"body":(-3,6,0,3,0,0),"headr":(-13,-12,-12),"jawr":(0,32,0),
          "headl":(3,14,9,2,0,0),"jawl":(0,-14,0)}
    hurt={"body":(-7,-12,8),"headl":(-17,-18,-9),"headr":(12,11,13),"jawl":(0,28,0),"tail":(0,-21,-17)}
    m.cycle({},{"headl":(6,-6,-8),"headr":(-7,6,4),"jawl":(0,11,0),"tail":(0,15,25)},trot,
            [wind,snap,dict(wind,headr=(16,-14,-13)),dict(snap,headr=(-19,10,8,3,0,0)),hurt])
    m.fall((86,-9,-18),{"headl":(21,-10,0),"headr":(-18,10,28),"tail":(16,0,23),
             "frontl":(0,-66,0),"frontr":(0,-55,0),"backl":(0,59,0),"backr":(0,54,0)},(479,615,-68))
    m.scatter({"headl":(-23,19,(141,86,111)),"headr":(23,16,(88,-32,-104))},
              {"jawl":"headl","jawr":"headr"})
    # Native frame 9 is the wounded hound. Keep the second head lowered.
    m.frame("wounded", {"headl":(-6,-9,-8),"jawl":(0,20,0),"headr":(26,44,12),
                        "jawr":(0,12,0),"tail":(0,-18,-12)}, True)
    m.frame("pant", {"headl":(-3,-14,2),"jawl":(0,29,0),"headr":(22,39,9),
                     "jawr":(0,6,0),"tail":(0,-9,4)}, True)
    return m
