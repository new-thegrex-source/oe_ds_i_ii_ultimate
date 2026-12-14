"""Shared monster modelling primitives. Coordinates are (sprite x, y, depth), in pixels."""
from math import sin, cos, tau, pi
import numpy as np
from mesh import Model, rotation, world

SIDES = (("l", -1), ("r", 1))


class Beast(Model):
    def ball(self, j, center, radii, tile=0, front=None, mat="skin", steps=6):
        x,y,d = center
        w,h,r = radii
        self.loft(j, [(y-h*cos(t), x-w*sin(t), x+w*sin(t), d, r*sin(t))
                      for t in np.linspace(.035,pi-.035,steps+1)],
                  tile, tile if front is None else front, mat, steps)

    def strand(self, j, points, radii, tile=0, front=None, sides=6, flat=1):
        self.tube(j, points, radii, tile, tile if front is None else front, sides, flat)

    def enamel(self, *indices):
        for i in indices:
            x,y = .5+(i%4)/8, (i//4)/8
            self.metal_boxes.append((x,y,x+.125,y+.125))

    def eye(self, j, center, radii, color):
        from PIL import Image
        self.extra["eyes"] = Image.new("RGB",(8,8),color)
        self.ball(j,center,radii,0,mat="eyes",steps=4)

    def cycle(self, rest, breath, gait, actions):
        # The client plays 0..1 for idle, 2..9 for locomotion, then the
        # two pairs of windup/strike poses and the hit reaction.
        planted = self.name != "wraith"
        self.frame("rest", rest, planted)
        self.frame("breath", breath, planted)
        for k in range(8):
            a = tau*k/8
            self.frame(f"stride{k}", gait(sin(a),cos(a)), True)
        for label,pose in zip(("prepare","strike","prepare2","strike2","hurt"), actions, strict=True):
            self.frame(label,pose, planted)

    def fall(self, angles, fold, pivot=(512,540,0)):
        # Rotate about the mass centre, not the feet. Ground each sample
        # independently so that a large head or extended arm stops the fall.
        self.pivots["base"] = world(pivot)
        for k in range(10):
            t = k/9
            a = min(1., (t/.79)**1.55)
            if k == 8:
                a = .955
            pose = {j:tuple(min(1.,t*1.6)*x for x in v) for j,v in fold.items()}
            pose["base"] = tuple(a*x for x in angles)
            self.frame(f"fall{k}",pose, True)

    def scatter(self, pieces, attached=None):
        """Second death clip: spin about each fragment's centroid, with one rebound.
        pieces maps joint -> (lateral landing, depth landing, three local angles).
        Joints not listed remain attached during the regular fall.
        """
        attached = attached or {}
        clouds = {j: np.concatenate([p for _,(part,p,*_) in self.meshes
                                    if part==j or attached.get(part)==j]) for j in pieces}
        for k in range(10):
            t = k/9
            pose = self.poses[15+k][1].copy()
            if k == 0:
                self.poses.append(("burst0",pose))
                continue
            for n,(j,(side,depth,angles)) in enumerate(pieces.items()):
                points = clouds[j]
                center = (points.min(0)+points.max(0))/2
                arc = min(1., t/(.66+.05*(n%3)))
                spin = rotation(np.array(angles)*(arc*.78 + t*.22))
                dst = center + (np.array((depth,side,0))-center)*(1-(1-t)**2)
                floor = -((points-center)@spin[2]).min()
                dst[2] = max(floor, center[2]*(1-arc**2)+(9+n%5)*4*arc*(1-arc))
                if arc >= 1:
                    dst[2] += (1.35+.3*(n%4))*max(0,sin(pi*(t-.74)/.26))
                pose[j] = spin, dst-spin@center
            for child,parent in attached.items():
                pose[child] = pose[parent]
            self.poses.append((f"burst{k}",pose))


def stride(s, c, swing=21, arm=24):
    moves = {"body":(2*s,-2,5*s),"head":(-2*s,2,-5*s)}
    for side,sign in SIDES:
        f = s*sign
        moves["leg"+side] = (0,swing*f,0)
        moves["shin"+side] = (0,1.3*swing*max(0,c*sign),0)
        moves["arm"+side] = (0,-arm*f,0)
        moves["hand"+side] = (0,-12*max(0,f),0)
    return moves
