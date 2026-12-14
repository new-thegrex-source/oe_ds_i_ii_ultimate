"""Bind pivots, two-bone arm poses, and the original BREW combat actions."""
import numpy as np
from math import sin, cos, pi
from sculpt import world, unit


def rotation(roll=0,pitch=0,yaw=0):
    a,b,c=np.radians([roll,pitch,yaw])
    ca,sa,cb,sb,cc,sc=cos(a),sin(a),cos(b),sin(b),cos(c),sin(c)
    return np.array([[cc*cb,cc*sb*sa-sc*ca,cc*sb*ca+sc*sa],
                     [sc*cb,sc*sb*sa+cc*ca,sc*sb*ca-cc*sa],[-sb,cb*sa,cb*ca]])


def turn(a,b):
    a,b=unit(a),unit(b)
    v=np.cross(a,b)
    c=np.dot(a,b)
    if c < -.99999:
        n=unit(np.cross(a,np.eye(3)[np.argmin(abs(a))]))
        return 2*np.outer(n,n)-np.eye(3)
    k=np.array([[0,-v[2],v[1]],[v[2],0,-v[0]],[-v[1],v[0],0]])
    return np.eye(3)+k+(k@k)/(1+c)


I=np.eye(3)
center=world(497,638,-4)
anchors={"body":center,"head":world(482,330,38)}
for side,pts in (("r",[(290,298,0),(255,413,17),(242,612,86),(382,661,-12),(351,797,4)]),
                 ("l",[(706,298,0),(748,413,17),(744,615,84),(615,661,-23),(647,758,-3)])):
    for k,p in zip(("arm_","elbow_","grip_","thigh_","boot_"),pts):
        anchors[k+side]=world(*p)
    anchors["hand_"+side]=anchors["elbow_"+side]
anchors["axe"]=anchors["grip_r"]
anchors["bow"]=anchors["grip_l"]
ends=[world(481,454,65),world(957,517,58)]
string_mid=world(719,486,62)
anchors.update(zip(("string_a","string_b"),ends))
tags=("body","head","arm_r","hand_r","arm_l","hand_l","thigh_r","boot_r",
      "thigh_l","boot_l","axe","bow","string_a","string_b")


def around(p,r,shift=0):
    return r,p-r@p+shift


def compose(a,b):
    return a[0]@b[0],a[0]@b[1]+a[1]


def moved(tf,p):
    return tf[0]@p+tf[1]


def arm(s,target,pole):
    a,e,h=(anchors[n+s] for n in ("arm_","elbow_","grip_"))
    l1,l2=np.linalg.norm(e-a),np.linalg.norm(h-e)
    delta=target-a
    axis=unit(delta)
    d=np.clip(np.linalg.norm(delta),abs(l1-l2)+.001,l1+l2-.001)
    target=a+axis*d
    d1=(l1*l1-l2*l2+d*d)/(2*d)
    off=pole-a
    side=unit(off-axis*np.dot(off,axis))
    k=a+axis*d1+side*np.sqrt(max(0,l1*l1-d1*d1))
    return around(a,turn(e-a,k-a)),around(e,turn(h-e,target-k),k-e)


def pose(name,phase=0):
    local={j:(I,np.zeros(3)) for j in tags}
    walk=name.startswith("walk")
    motion=sin(phase) if walk else 0
    breath=1 if name=="breathe" else 0
    torso=around(center,rotation(2*motion,-.9*breath,4*motion),np.array([0,0,.4*breath+.6*motion*motion]))
    head=rotation(-1.5*motion,-1.7*breath,-3*motion)
    pose_angles={"ready":(3,-9,24),"strike":(-6,18,-22),"nock":(-2,10,-10),
                 "loose":(5,-6,16),"pain":(-10,-16,5),"fall":(12,-15,8),"dead":(8,-5,9)}
    if name in pose_angles:
        torso=around(center,rotation(*pose_angles[name]))
        head=rotation(-pose_angles[name][0]/2,-pose_angles[name][1]*.45,-pose_angles[name][2]*.75)
    local["head"]=around(anchors["head"],head)
    for side,sign in (("r",1),("l",-1)):
        e,h=anchors["elbow_"+side],anchors["grip_"+side]
        if walk:
            target=h+np.array([-4.4*sign*motion,0,abs(motion)*.65])
            local["arm_"+side],local["hand_"+side]=arm(side,target,e+np.array([-4,-sign*3,0]))
        poses={
          "ready":((381,265,185),(460,315,200)),
          "strike":((469,608,225),(512,552,232)),
          "nock":((478,404,217),(636,542,215)),
          "loose":((446,354,128),(576,386,315)),
          "pain":((190,650,65),(798,655,44)),
          "fall":((214,588,172),(802,537,126)),
          "dead":((223,572,144),(760,491,115))}
        if name in poses:
            target=world(*poses[name][0 if side=="r" else 1])
            local["arm_"+side],local["hand_"+side]=arm(side,target,e+np.array([-4,-sign*7,-1]))
        stride=sign*motion
        bend=max(0,-stride)
        leg=around(anchors["thigh_"+side],rotation(0,-21*stride,0))
        shin=around(anchors["boot_"+side],rotation(0,29*bend,0))
        if name in ("ready","strike","nock","loose","pain","fall","dead"):
            squat={"ready":11,"strike":28,"nock":19,"loose":6,"pain":14,"fall":30,"dead":17}[name]
            leg=around(anchors["thigh_"+side],rotation(sign*squat*.23,-squat,0))
            shin=around(anchors["boot_"+side],rotation(0,squat*1.65,sign*6))
        local["thigh_"+side]=leg
        local["boot_"+side]=compose(leg,shin)
    for weapon,side in (("axe","r"),("bow","l")):
        grip=anchors["grip_"+side]
        dest=moved(local["hand_"+side],grip)
        angles={
          "axe":{"ready":(133,-14,2),"strike":(-47,14,10),"nock":(-84,4,-68),"loose":(-97,4,-57),
                 "pain":(-63,8,-9),"fall":(-43,2,-14),"dead":(-45,3,-12)},
          "bow":{"ready":(-62,4,-70),"strike":(-71,-10,-75),"nock":(25,-3,-5),
                 "loose":(76,0,-12),"pain":(-21,5,14),"fall":(15,9,13),"dead":(22,4,8)}}
        r=rotation(*angles[weapon].get(name,(3*motion,0,3*motion)))
        # Both combat references use two hands. Sling the spare weapon behind the hip.
        if weapon=="bow" and name in ("ready","strike"):
            r=rotation(55,7,-4);dest=world(576,441,-148)
        if weapon=="axe" and name in ("nock","loose"):
            r=rotation(-82,-9,10);dest=world(332,606,-82)
        local[weapon]=around(grip,r,dest-grip)
    bow=local["bow"]
    mid=moved(bow,string_mid)
    if name=="nock":
        mid+=np.array([-4.0,0,0])
    for tag,end in zip(("string_a","string_b"),ends):
        newend=moved(bow,end)
        r=turn(string_mid-end,mid-newend)
        local[tag]=around(end,r,newend-end)
    # Upper body follows the pelvis; legs keep their own weight-bearing pivots.
    for tag in tags:
        if tag.startswith(("boot_","thigh_")): continue
        local[tag]=compose(torso,local[tag])
    if name in ("fall","dead"):
        # SPRITE55 lies face up, with the head at the player's right.
        fallen=rotation(3,-46,-44) if name=="fall" else rotation(7,-87,-89)
        drop=around(center,fallen,np.array([0,0,-9 if name=="fall" else -28]))
        local={k:compose(drop,tf) for k,tf in local.items()}
    return name,local


poses=[pose("idle"),pose("breathe")]+[pose("walk%d"%i,i*pi/4) for i in range(8)]
poses += [pose(s) for s in ("ready","strike","nock","loose","pain","fall","dead")]
