"""Spectral robe and walking tree."""
from math import sin, cos, pi, tau
from beast_mesh import Beast, SIDES


def wraith(sprite):
    m=Beast("wraith",sprite(82),[(368,305,426,435),(218,632,242,652),(472,226,488,301),
                               (715,255,739,273),(380,518,403,595)])
    m.joint("body",(506,409,-38))
    m.joint("hood",(494,284,12),"body")
    m.joint("hem",(496,584,-32),"body")
    m.loft("body",[(185,465,577,-46,31),(239,337,670,-51,109),(297,292,733,-38,119),
                   (422,331,702,-45,113),(602,354,652,-36,125)],0)
    m.loft("hood",[(7,495,546,-51,26),(30,435,593,-23,76),(71,394,601,3,118),
                (127,376,605,27,146),(207,391,609,20,131),(311,435,586,14,92)],0)
    # The dark lining recedes between the raised rolled edges.
    m.ball("hood",(460,228,124),(56,109,26),2,2)
    for side,s in SIDES:
        path=[(462,101,156),(459+s*56,128,165),(458+s*64,239,144),
              (468+s*50,361,127),(478+s*28,470,101),(477,580,92)]
        m.strand("hood",path,[15,17,19,23,21,5],0,"front")
        x=512+186*s
        arm=m.joint("arm"+side,(x,295,-5),"body")
        cuff=m.joint("cuff"+side,(x+s*32,488,27),arm)
        hand=m.joint("hand"+side,(x-60,652,195),cuff)
        m.ball(arm,(x,301,-6),(65,64,76),0,"front")
        m.ball(arm,(x+18*s,266,52),(25,22,22),3,"front")
        m.strand(arm,[(x,297,-10),(x+s*19,387,1),(x+s*32,499,31)],[64,48,54],0,"front",10)
        m.strand(cuff,[(x+s*32,467,24),(x,519,68),(x-22,572,129),(x-53,666,183)],
                 [51,54,76,108],0,"front",12)
        cx=x-66
        m.ball(cuff,(cx+8,658,185),(103,102,37),4,2)
        for k in range(6):
            dx=(k-2.5)*34
            m.strand(cuff,[(cx+dx,665,167),(cx+dx*1.04,748,143),
                     (cx+dx*1.15,802+38*sin(k*9),103)],[27,23,1],0,flat=.38)
        m.ball(hand,(cx,657,229),(49,25,22),1)
        for k in range(4):
            dx=(k-1.5)*26
            p=(cx+dx,652,227)
            q=(cx+dx*2.7,807-22*abs(k-1),250)
            m.strand(hand,[p,q,(cx+dx*2.97,909-26*abs(k-1),241),
                       (cx+dx*2.8,936-26*abs(k-1),225)],[12,9,7,2],1,sides=5)
            m.ball(hand,q,(12,13,12),1,steps=4)
    for k in range(17):
        a=k*tau/17
        rows=[]
        for t in (0,.42,.8,1):
            width=.23*(1-t**6)+.006
            rows.append([(506+(136+30*t)*sin(b)+21*sin(t*4+a),
                          557+t*(345+91*cos(k*8.6)), -38+(118+25*t)*cos(b)+16*sin(k+6*t))
                         for b in (a-width,a,a+width)])
        m.sheet("hem",rows,0,normal=(cos(a),sin(a),0),double=True)
    m.enamel(3)
    def drift(s,c):
        return {"body":(5*s,5*c,4*s,0,0,2+c*2),"hood":(-3*s,5*s,-4*s),"hem":(-14*s,-21,0),
                "arml":(0,12*s,0),"armr":(0,-12*s,0),"handl":(5,9*s,0),"handr":(-8,-11*s,0)}
    charge={"arml":(-19,-38,0),"cuffl":(21,-34,0),"handl":(0,-52,0),"hood":(6,19,0)}
    spell={"arml":(-22,-67,0),"armr":(17,-32,0),"cuffl":(31,-19,0),"handl":(19,-40,-20),"hood":(-7,-12,0)}
    m.cycle({},drift(.63,.9),drift,[charge,spell,dict(charge,armr=(9,-48,0)),
            {"body":(0,19,0,4,0,1),"hood":(0,-21,0),"arml":(26,-51,0),"armr":(-30,-51,0)},
            {"body":(0,-16,0),"hood":(6,26,0),"arml":(31,-57,0),"armr":(-31,-41,-30)}])
    m.fall((34,87,18),{"hem":(0,31,0),"arml":(0,51,0),"armr":(11,79,0),"hood":(-15,19,0)})
    return m


def treant(sprite):
    m=Beast("treant",sprite(89),[(394,343,446,390),(354,748,413,811),
        (440,618,495,727),(351,107,446,194),(482,578,498,622),(562,480,590,506)])
    m.joint("body",(500,760,0))
    m.joint("crown",(506,314,-20),"body")
    m.joint("jaw",(503,790,51),"body")
    m.loft("body",[(169,428,592,-32,95),(325,346,615,-40,158),(435,289,647,-27,165),
        (525,264,670,-19,153),(593,335,671,-29,139),(757,281,730,-11,159),
        (877,211,811,0,180)],0)
    m.ball("body",(490,661,91),(145,143,54),2)
    # Fold the tongue up inside the trunk, then unroll it past the fangs.
    m.joint("tongue",(496,656,49),"body")
    m.strand("tongue",[(496,656,49),(480,587,47),(440,504,39),
                       (374,423,25),(365,370,15)],[36,44,32,19,2],3,sides=8,flat=.48)
    m.ball("jaw",(503,812,147),(192,99,112),1,"front")
    m.strand("jaw",[(356,784,179),(500,887,220),(659,827,168)],[48,64,61],1,"front")
    m.strand("body",[(308,550,142),(393,512,195),(470,521,217),(577,530,201),(649,554,140)],
             [39,35,26,38,43],0,"front")
    for x,y,z in [(322,545,157),(406,549,210),(489,560,225),(382,745,220),(497,768,236),(607,741,183)]:
        sign=1 if y<600 else -1
        m.strand("body" if sign>0 else "jaw",[(x,y,z),(x+5,y+sign*45,z+8),
                 (x+sign*23,y+sign*98,z+15)],[29,19,1],4,"front",7)
    for x,y in [(377,457),(548,469)]:
        m.ball("body",(x,y,151),(45,32,28),2)
        m.eye("body",(x,y,180),(20,13,9),(244,9,2))
    for k in range(5):
        x=482+(k-2)*56
        m.strand("body",[(465+(k-2)*42,500,164),(x,366,140),(x+39*cos(k*8),254,156),
             (x+(k-2)*58,145,132),(x+(k-2)*73+48*cos(k),61+42*abs(k-2),96)],
             [28,53,28,21,2],0,"front",7)
    for k in range(9):
        a=k*tau/9
        m.ball("crown",(526+258*sin(a),157+57*cos(a*3),-50+128*cos(a)),(154,119,132),3,
               "front" if cos(a)>.1 else 3,steps=7)
    for k in range(42):
        a=k*2.4
        x=523+342*sin(a)
        y=114+63*cos(4*a)
        d=211*cos(a)-71
        m.strand("crown",[(x,y,d),(x+53*sin(a),y+23,d+44*cos(a)),
                 (x+104*sin(a),y+81,d+99*cos(a))],[6,42,.8],3,flat=.31,sides=4)
    for side,s in SIDES:
        j=m.joint("vine"+side,(500+174*s,715,0),"body")
        m.strand(j,[(500+155*s,716,0),(500+249*s,733,12),(500+338*s,792,71),
                 (500+370*s,852,179),(500+305*s,887,226),(500+250*s,838,222)],
                 [31,45,43,33,23,2],0,"front",8)
        for k in range(3):
            root=m.joint(side+str(k),(496+105*s,802,0))
            z=(1-k)*195
            m.strand(root,[(497+103*s,794,0),(491+171*s,838,z*.7),
                     (516+(234-79*k)*s,924,z),(506+(354-61*k)*s,972,z+38),
                     (491+(449-86*k)*s,990,z+122)],[74,79,59,39,2],1,"front" if k==0 else 1,8)
    def crawl(s,c):
        p={"body":(5*s,4*c,8*s),"crown":(-8*s,4*c,6*s),"jaw":(0,7*c,0),
           "vinel":(12*c,-17*s,0),"viner":(12*c,17*s,0)}
        for side,sign in SIDES:
            for k in range(3):
                p[side+str(k)]=(sign*12*max(0,s*(-1)**k*sign),0,17*c*(-1)**k)
        return p
    howl={"body":(0,-11,0),"jaw":(0,23,0),"vinel":(-47,-12,0),"viner":(47,-12,0),
          "tongue":(-24,43,0)}
    grab={"body":(0,11,0,3,0,0),"jaw":(0,16,0),"vinel":(-88,0,-94),"viner":(88,0,94),
          "tongue":(6,89,-9)}
    m.cycle({},crawl(.25,.36),crawl,[howl,grab,dict(howl,crown=(0,8,-33)),dict(grab,tongue=(-16,91,36)),
            {"body":(16,-9,24),"crown":(15,9,-38),"jaw":(0,27,0)}])
    m.fall((24,-87,22),{"crown":(0,-11,23),"jaw":(0,-21,0),"vinel":(7,-14,31)})
    return m
