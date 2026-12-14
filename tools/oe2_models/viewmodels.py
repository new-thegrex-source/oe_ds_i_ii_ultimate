"""First-person hand, weapon and lantern rigs. Both hands have proper winding."""
import math
import struct
import numpy as np
from mesh import Model,world
from props import band,flame


def mirror_hand(m,j,other):
    p=m.pivots[j]
    m.joint(other,(512-p[1]*16,1024-p[2]*16,p[0]*16))
    for mat,(joint,pos,n,uv,tr) in list(m.meshes):
        if joint!=j:continue
        scale=np.array([1,-1,1])
        m.meshes.append((mat,(other,pos*scale,n*scale,uv,tr[:,::-1])))


def transfer(m,object_joint,hand,other,grip,turn):
    # The same two arms throw both props. Their receiving grips enter the view
    # only once their sending grips have cleared it, in either playback direction.
    def drop(t):
        x=np.clip((t-.16)/.30,0.,1.)
        return -90*x*x*(3-2*x)
    for i in range(9):
        t=i/8; s=t*t*(3-2*t);arc=math.sin(math.pi*t)
        lamp=object_joint=="lamp"
        roll=turn*s+(12*math.sin(math.tau*t) if lamp else 0)
        p={object_joint:(roll,4*arc,-5*arc,-2*arc if lamp else 0,-2*grip*s,(2 if lamp else 5)*arc),
           hand:(-9*arc,6*arc,0,0,-grip*.55*arc,drop(t)),
           other:(9*arc,6*arc,0,0,grip*.55*arc,drop(1-t))}
        m.frame(("right","reach","release","cross_a","cross","cross_b","catch","settle","left")[i],p)


def grip_mesh(m,raw,grip,hand,shaft):
    start=struct.unpack_from("<i",raw,100)[0]
    while start<len(raw):
        nf,ns,nv,nt,ot,os,ou,ov,end=struct.unpack_from("<9i",raw,start+72)
        shader=raw[start+os:start+os+64].split(b"\0")[0].decode()
        tr=np.frombuffer(raw,"<i4",nt*3,start+ot).reshape(-1,3)
        uv=np.frombuffer(raw,"<f4",nv*2,start+ou).reshape(-1,2)
        data=np.frombuffer(raw,"<i2",nv*4,start+ov).reshape(-1,4)
        pos=data[:,:3].astype(float)/64;packed=data[:,3].view("uint16")
        az=(packed>>8)*(math.tau/255);pol=(packed&255)*(math.tau/255)
        n=np.stack((np.cos(az)*np.sin(pol),np.sin(az)*np.sin(pol),np.cos(pol)),1)
        scale=np.array((-1,-1,1));name=shader.rsplit("/",1)[-1]
        # Reuse the shipped, fully textured oak staff and its sculpted grip.
        joint=shaft if name=="wood" else hand
        m.meshes.append((shader,(joint,pos*scale*2+world(grip),n*scale,uv,tr)))
        start+=end


def staff(image,raw):
    m=Model("staff",image,[(417,682,451,721)])
    grip=(315,850,0)
    m.joint("staff",grip);m.joint("right",grip)
    grip_mesh(m,raw,grip,"right","staff")
    mirror_hand(m,"right","left")
    transfer(m,"staff","right","left",world(grip)[1],85)
    return m


def lantern(image):
    m=Model("lantern",image,[(269,807,307,858),(728,615,765,639),(785,822,810,852),(771,410,789,444)])
    grip=(778,258,8);m.joint("lamp",grip);m.joint("left",grip)
    # One continuous thumb, fist, wrist and forearm silhouette. The back half
    # is rounded in depth and the near half keeps the original knuckle texture.
    m.loft("left",[(159,754,765,11,3),(167,707,777,11,12),(180,680,789,12,20),
                   (197,663,813,14,30),(210,651,821,15,32),(225,635,803,15,32),
                   (238,622,809,14,34),(255,615,820,14,32),(275,604,806,13,31),
                   (292,597,801,12,32),(305,591,804,11,30),(323,582,787,10,32),
                   (340,567,792,8,31),(359,553,775,7,33),(380,539,772,4,36),
                   (401,524,702,2,32),(421,508,672,0,32),(440,496,634,-2,35),
                   (484,467,613,-8,39),(536,425,594,-14,44),(597,373,573,-22,49),
                   (658,318,555,-30,54),(720,265,530,-40,63),(780,225,506,-49,66),
                   (840,192,473,-59,68),(901,132,438,-70,66),(960,55,405,-82,66),
                   (1024,-14,372,-92,71),(1100,-98,326,-105,78)],0)
    mirror_hand(m,"left","right")
    path=[(699,442,1),(704,374,3),(717,298,4),(740,246,7),(773,228,8),(802,244,6),(832,287,3),(860,361,2),(873,439,1)]
    m.tube("lamp",path,[7,7,7,7,8,7,7,7,7],1,sides=8)
    m.loft("lamp",[(431,752,829,0,35),(448,713,867,0,61),(481,708,877,0,70),(503,735,852,0,47),
                   (532,693,889,0,81),(544,681,899,0,90)],1)
    m.loft("lamp",[(763,695,887,0,79),(788,682,901,0,91),(812,698,887,0,79),(849,694,889,0,82),
                   (864,700,888,0,80)],1)
    m.joint("wick",(788,754,0),"lamp");flame(m,"wick",789,753,0,121)
    for i in range(8):
        a=i*math.tau/8
        def rail(y,r,angle):return (790+r*math.sin(angle),y,r*.82*math.cos(angle))
        pts=[rail(539,91,a),rail(624,103,a+.22),rail(683,108,a+.37),rail(772,91,a+.69)]
        m.tube("lamp",pts,[4,4,4,4],1,1,sides=5)
        if i%2==0:m.tube("lamp",[rail(550,85,a),rail(655,108,a-.42),rail(764,91,a-.83)],[4,4,4],1,1,sides=5)
    for y,r in ((534,102),(765,97),(805,99)):band(m,"lamp",790,y,0,r,r*.79,5,1,"horizontal")
    transfer(m,"lamp","left","right",world(grip)[1],0)
    m.metal_boxes=[(.625,0,.75,.125),(.75,0,.875,.125)]
    return m


def blade(m,j,sections,back):
    # A ridged steel blade with a real spine, two bevels and a pointed silhouette.
    rows=[];rear=[]
    for p,w,r in sections:
        x,y,d=p;dx,dy=w*.76,w*.65
        rows.append([(x-dx,y-dy,d),(x,y,d+r),(x+dx,y+dy,d)])
        rear.append([(x-dx,y-dy,d),(x,y,d-r),(x+dx,y+dy,d)])
    m.sheet(j,rows,"front");m.sheet(j,rear,back,normal=(-1,0,0))


def weapon(image,sword=False):
    m=Model("blackblade" if sword else "dagger",image,[(395,517,419,538) if not sword else (568,727,585,766),
        (281,653,328,695) if not sword else (556,926,584,945),(65,761,84,790) if not sword else (427,968,441,989)])
    grip=(486,951,-4) if sword else (202,706,2);m.joint("grip",grip)
    if sword:
        blade(m,"grip",[((480,933,0),68,18),((543,803,4),65,20),((653,632,9),58,18),
                         ((775,411,15),44,14),((902,182,21),29,9),((977,25,24),1,.6)],0)
        m.tube("grip",[(408,1039,0),(438,986,0),(482,929,0)],[24,28,21],2)
        m.tube("grip",[(342,779,0),(334,824,0),(367,867,0),(450,918,0),(533,949,0),(641,966,0),(715,955,0),(720,902,0)],
               [3,16,22,22,22,20,16,3],1,sides=9)
        for side in (-1,1):
            m.tube("grip",[(504,905,0),(543+side*67,863,0),(589+side*133,707 if side<0 else 786,0)],[22,14,2],0,sides=8)
        m.joint("flames",(515,883,7),"grip")
        for i in range(13):
            t=i/14;x=505+458*t+(-1 if i%2 else 1)*(27-16*t);y=890-800*t
            start=len(m.meshes);flame(m,"flames",x,y,13+17*t,75+28*math.sin(1.7*i))
            # The tongues curl up the blade as well as over its two bevels.
            for mat,(j,v,n,uv,tr) in m.meshes[start:]:
                base=(1024-y)/16;v[:,1]+=.37*(v[:,2]-base)
    else:
        blade(m,"grip",[((309,616,8),50,15),((372,569,14),46,16),((430,525,20),32,13),((512,464,27),23,9),((573,414,32),1,.4)],0)
        m.tube("grip",[(12,812,-12),(112,752,-4),(201,690,2),(304,617,7)],[24,31,26,21],2)
        m.tube("grip",[(274,576,9),(300,587,10),(327,610,10),(345,640,8)],[6,9,10,6],0)
        m.joint("hand",grip)
        m.loft("hand",[(50,688,726,4,6),(59,677,747,3,14),(72,663,772,3,24),
                       (85,642,750,4,38),(103,614,741,6,47),(120,604,829,7,55),
                       (144,579,847,8,61),(178,560,846,9,65),(211,557,828,8,69),
                       (242,559,814,8,68),(273,584,799,6,59),(304,607,790,4,48),
                       (338,634,802,0,46),(371,640,820,-4,52),(402,634,834,-8,56),
                       (435,660,848,-13,62),(496,675,894,-19,71),(564,690,939,-27,80),
                       (627,711,990,-37,92),(693,730,1044,-49,99),(755,751,1094,-61,103),
                       (818,773,1130,-76,106),(883,810,1160,-86,111),(945,863,1190,-99,114),
                       (1012,964,1210,-112,116),(1090,1040,1240,-119,113)],1,along_x=True)
    if sword:
        # The next sprite shows the foreshortened blade to the left of the guard.
        frames=[("held",(0,0,0)),("strike",(62,-52,32,-1,-5,0)),("flare_a",(0,0,0)),("flare_b",(0,0,0))]
    else:
        frames=[("held",(0,0,0)),("thrust",(-56,-10,-6,0,13,15)),
                ("guard",(-86,4,0,0,25.5,31)),("release",(-103,5,0,0,9,29))]
    for index,(label,p) in enumerate(frames):
        spec={"grip":p}
        if not sword:
            spec["hand"]=p
            if index==3:spec["grip"]=(-103,5,0,0,9,-78)
        elif index>=2:
            spec["flames"]=(-1 if index==2 else 1,0,0,0,0,.24 if index==2 else -.2)
        m.frame(label,spec)
    m.metal_boxes=[(0,0,.5,.89),(.5,0,.625,.125)]
    return m


def orb(name,source):
    from PIL import Image,ImageOps
    ball=source.crop(source.getchannel("A").getbbox())
    front=Image.new("RGBA",(1024,1024))
    front.paste(ImageOps.fit(ball,(198,198)),(413,445))
    m=Model(name,front,[(469,497,551,580)])
    m.oval("base",512,544,13,99,99,99,0)
    m.frame("hover")
    return m


def spellhands(image):
    m=Model("spellhands",image,[(125,688,153,758),(781,900,809,951)])
    m.joint("left",(110,834,-4));m.joint("right",(852,955,-3))
    # Follow the photographed palm into the wrist without an intersecting wrist cap.
    m.loft("left",[(462,126,180,-5,9),(488,97,217,-3,19),(514,92,245,0,26),
      (545,82,265,3,33),(572,80,265,4,36),(592,75,303,6,40),(622,69,304,6,42),
      (650,61,290,5,45),(690,48,274,4,42),(731,35,255,1,39),(770,29,235,-2,34),
      (809,23,208,-5,34),(850,15,197,-9,35),(910,12,197,-13,38),
      (970,12,205,-18,42),(1023,7,225,-21,46),(1100,0,246,-23,50)],0)
    m.loft("right",[(752,860,925,-4,9),(771,815,967,-2,18),(794,785,984,0,24),
      (818,789,978,0,30),(844,744,977,2,35),(865,721,969,4,40),(886,666,965,4,42),
      (914,641,965,3,42),(935,678,957,1,41),(953,699,953,0,39),(978,710,953,-4,33),
      (1000,725,953,-7,34),(1023,739,956,-10,38),(1090,765,975,-13,42)],1)
    # Digit outlines are measured separately where the fingers overlap in projection.
    # Each root sits inside the palm so bending exposes the rounded back of the joint.
    fingers={
      "left":[[(308,239,244),(321,215,257),(333,196,256),(349,171,254),(372,144,234),
               (394,126,202),(420,115,184),(450,104,174),(480,94,168),(505,94,170)],
              [(357,329,353),(366,288,368),(381,257,365),(403,217,329),
               (432,196,285),(454,183,259),(480,167,240),(506,153,219),(529,143,198)],
              [(416,383,397),(425,358,407),(443,326,409),(461,291,393),
               (479,262,353),(507,240,311),(535,218,285),(563,195,264)],
              [(518,419,431),(527,384,445),(546,342,445),(565,311,422),
               (588,284,380),(607,257,347),(624,237,313)],
              [(503,202,213),(515,180,224),(531,159,216),(553,139,203),
               (583,132,195),(614,124,186),(638,112,171)]],
      "right":[[(821,556,568),(831,546,590),(848,546,627),(868,563,666),
                (889,598,699),(909,635,733),(925,663,753),(938,683,777)],
               [(729,631,642),(739,614,652),(753,616,671),(774,626,695),
                (801,645,725),(830,683,752),(855,704,791),(879,729,804)],
               [(673,711,724),(686,696,745),(706,703,767),(731,727,794),
                (754,749,819),(776,772,834),(804,786,852),(833,802,863)],
               [(626,811,819),(639,794,841),(654,791,856),(674,808,870),
                (701,822,897),(728,838,907),(754,850,911),(785,857,926)],
               [(632,973,978),(649,959,987),(674,942,988),(696,934,990),
                (721,930,999),(753,928,998),(779,913,991),(806,908,980)]]}
    for arm,profiles in fingers.items():
        for i,profile in enumerate(profiles):
            root_y,root_l,root_r=profile[-1]
            depth=23 if arm=="left" and i==4 else 6
            digit=m.joint(arm+str(i),((root_l+root_r)*.5,root_y,depth),arm)
            rows=[]
            for y,left,right in profile:
                t=(y-profile[0][0])/(root_y-profile[0][0])
                depth_radius=min((right-left)*.46,18+6*t)
                rows.append((y,left,right,depth+15*(1-t),depth_radius))
            m.loft(digit,rows,0 if arm=="left" else 1,segments=12)
    m.frame("gather")
    cast={"left":(-28,3,118,-1,12,5),"right":(16,-9,-41,0,1,0)}
    for k in range(5):
        cast["left"+str(k)]=(1.8*k,12+4*k,-3*k)
        cast["right"+str(k)]=(-3*k,72+4*k,-11 if k<4 else 23)
    m.frame("cast",cast)
    return m
