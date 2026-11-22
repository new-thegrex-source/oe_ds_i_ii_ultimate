"""Small IBSP 46 writer and source readers used by the Orcs & Elves map tools.

The generated files are render-only BSPs. Original game data remains the authority
for collision, doors, triggers, actors and progression.
"""
from __future__ import annotations

import json
import math
import struct
import zipfile
from collections import defaultdict
from pathlib import Path

from PIL import Image

IDENT = int.from_bytes(b"IBSP", "little")
LUMP_COUNT = 17


def p(fmt: str, *values) -> bytes:
    return struct.pack("<" + fmt, *values)


def q3_string(value: str) -> bytes:
    return value.encode("utf-8") + b"\0"


def norm(v):
    n = math.sqrt(sum(x*x for x in v)) or 1.0
    return tuple(x/n for x in v)


def tri(material, a, b, c):
    """Triangle: material, (xyz,uv,color) x 3."""
    return (material, a, b, c)


def write_bsp(path: Path, triangles, material_names, spawn, title, extra_entities=None, spawn_angle=0):
    """Write a minimal, renderer-loadable Q3 IBSP v46 with one leaf and surfaces."""
    bymat = defaultdict(list)
    for t in triangles:
        bymat[t[0]].append(t)
    if not bymat:
        raise ValueError(f"{title}: conversion produced no triangles")
    names = list(dict.fromkeys(material_names.get(k, f"oe/missing_{k}") for k in bymat))
    collision_name = "textures/common/caulk"
    if extra_entities and collision_name not in names:
        names.append(collision_name)
    shader_index = {name: i for i, name in enumerate(names)}
    shaders = b"".join(
        name.encode("ascii", "replace")[:63].ljust(64, b"\0")
        + p("ii", 0, 1 if name == collision_name else 0)
        for name in names
    )
    drawverts = bytearray(); indexes = bytearray(); surfaces = bytearray(); leavesurfaces = bytearray()
    worldmins = [float("inf")]*3; worldmaxs = [float("-inf")]*3
    # Tremulous/Quake III keeps each surface in a 1000-vertex tessellation
    # buffer. Keep a margin so later renderer stages can append safely.
    chunks = [(mat, ts[i:i+300]) for mat, ts in bymat.items() for i in range(0, len(ts), 300)]
    for surface_num, (mat, ts) in enumerate(chunks):
        first_v = len(drawverts)//44; first_i = len(indexes)//4
        for _, a, b, c in ts:
            points = [a, b, c]
            n = norm(( (b[0][1]-a[0][1])*(c[0][2]-a[0][2])-(b[0][2]-a[0][2])*(c[0][1]-a[0][1]),
                        (b[0][2]-a[0][2])*(c[0][0]-a[0][0])-(b[0][0]-a[0][0])*(c[0][2]-a[0][2]),
                        (b[0][0]-a[0][0])*(c[0][1]-a[0][1])-(b[0][1]-a[0][1])*(c[0][0]-a[0][0]) ))
            for xyz, uv, color in points:
                xyz = tuple(float(v) for v in xyz); uv = tuple(float(v) for v in uv)
                for j in range(3): worldmins[j] = min(worldmins[j], xyz[j]); worldmaxs[j] = max(worldmaxs[j], xyz[j])
                color = tuple(color[:3]) + (255,)
                drawverts.extend(p("3f2f2f3f4B", *xyz, *uv, 0.0, 0.0, *n, *color))
        nv = len(ts)*3
        indexes.extend(p("i"*(nv), *range(nv)))
        surfaces.extend(p("12i12f2i", shader_index[material_names.get(mat, f"oe/missing_{mat}")],
                           -1, 3, first_v, nv, first_i, nv, -1, 0, 0, 0, 0,
                           *([0.0]*12), 0, 0))
        leavesurfaces.extend(p("i", surface_num))
    # One decision node with both sides referencing the one visible leaf. It is
    # sufficient for loading and world-surface traversal; source gameplay owns collision.
    planes_data = bytearray(p("4f", 1.0, 0.0, 0.0, 0.0))
    brushes_data = bytearray()
    brushsides_data = bytearray()
    leafbrushes_data = bytearray()
    brush_count = 0
    # These small invisible collision pads let Tremulous finish and count the
    # temporary team spawn buildables. The converted maps are render-only and
    # have no source collision brushes, so without pads the spawns fall forever.
    if extra_entities:
        for _, origin, _ in extra_entities:
            x, y, z = map(float, origin)
            top = z - 32.0
            bottom = top - 64.0
            half = 128.0
            for axis, low, high in ((0, x-half, x+half), (1, y-half, y+half), (2, bottom, top)):
                worldmins[axis] = min(worldmins[axis], low)
                worldmaxs[axis] = max(worldmaxs[axis], high)
            bounds = ((1.0, 0.0, 0.0, x+half), (-1.0, 0.0, 0.0, -(x-half)),
                      (0.0, 1.0, 0.0, y+half), (0.0, -1.0, 0.0, -(y-half)),
                      (0.0, 0.0, 1.0, top), (0.0, 0.0, -1.0, -bottom))
            first_side = len(brushsides_data) // 8
            for normal_x, normal_y, normal_z, dist in bounds:
                plane_num = len(planes_data) // 16
                planes_data.extend(p("4f", normal_x, normal_y, normal_z, dist))
                brushsides_data.extend(p("2i", plane_num, shader_index[collision_name]))
            brushes_data.extend(p("3i", first_side, 6, shader_index[collision_name]))
            leafbrushes_data.extend(p("i", brush_count))
            brush_count += 1
    mins = [math.floor(x-32) for x in worldmins]; maxs = [math.ceil(x+32) for x in worldmaxs]
    for j in range(3):
        if mins[j] >= maxs[j]: maxs[j] = mins[j]+1
    nodes = p("i2i6i", 0, -1, -1, *mins, *maxs)
    leafs = p("ii6i4i", 0, 0, *mins, *maxs, 0, len(chunks), 0, brush_count)
    models = p("6f4i", *[float(x) for x in mins], *[float(x) for x in maxs], 0, len(chunks), 0, brush_count)
    entity = ("{\n\"classname\" \"worldspawn\"\n\"message\" \"" + title.replace('"','') +
              "\"\n}\n{\n\"classname\" \"info_player_start\"\n\"origin\" \"%g %g %g\"\n\"angle\" \"%g\"\n}\n" % (*tuple(spawn), float(spawn_angle)))
    entity += "{\n\"classname\" \"info_player_deathmatch\"\n\"origin\" \"%g %g %g\"\n\"angle\" \"0\"\n}\n" % tuple(spawn)
    for classname, origin, angle in extra_entities or []:
        entity += ("{\n\"classname\" \"%s\"\n\"origin\" \"%g %g %g\"\n"
                   "\"angle\" \"%g\"\n}\n") % (classname, *origin, angle)
    lumps = [q3_string(entity), shaders, bytes(planes_data), nodes, leafs, bytes(leavesurfaces), bytes(leafbrushes_data), models, bytes(brushes_data), bytes(brushsides_data),
             bytes(drawverts), bytes(indexes), b"", bytes(surfaces), b"", b"", p("iiB", 1, 1, 1)]
    header_size = 8 + LUMP_COUNT*8
    out = bytearray(p("ii", IDENT, 46) + b"\0"*(LUMP_COUNT*8))
    desc=[]
    for lump in lumps:
        desc.append((len(out), len(lump))); out.extend(lump)
    for i,(ofs,size) in enumerate(desc): struct.pack_into("<ii", out, 8+i*8, ofs, size)
    path.parent.mkdir(parents=True, exist_ok=True); path.write_bytes(out)
    return {"name": path.name, "triangles": sum(map(len, bymat.values())), "materials": names, "bytes": len(out)}


def add_floor_ceiling(triangles, material_names, floor_key, floor_z, ceiling_z):
    """Add repeat-textured, render-only planes to the BREW maps (whose source
    conversion currently provides wall lines but no explicit floor meshes)."""
    points=[v[0] for t in triangles for v in t[1:]]
    if not points: return
    x0=max(0.0, min(v[0] for v in points)-32.0); x1=min(2048.0,max(v[0] for v in points)+32.0)
    y0=max(-2048.0,min(v[1] for v in points)-32.0); y1=min(0.0,max(v[1] for v in points)+32.0)
    if x1-x0<64: x0,x1=0.0,2048.0
    if y1-y0<64: y0,y1=-2048.0,0.0
    u=(x1-x0)/64.0; v=(y1-y0)/64.0
    white=(255,255,255)
    fl=((x0,y0,float(floor_z)),(0.0,0.0),white)
    fr=((x1,y0,float(floor_z)),(u,0.0),white)
    br=((x1,y1,float(floor_z)),(u,v),white)
    bl=((x0,y1,float(floor_z)),(0.0,v),white)
    # Orient the floor toward the room (normal points up).
    triangles.extend([(floor_key,fl,fr,br),(floor_key,fl,br,bl)])
    if ceiling_z>floor_z:
        cl=((x0,y0,float(ceiling_z)),(0.0,0.0),white)
        cr=((x1,y0,float(ceiling_z)),(u,0.0),white)
        cb=((x1,y1,float(ceiling_z)),(u,v),white)
        ct=((x0,y1,float(ceiling_z)),(0.0,v),white)
        # Orient the ceiling toward the room (normal points down).
        triangles.extend([(floor_key,cl,cb,cr),(floor_key,cl,ct,cb)])
    material_names[floor_key]=material_names.get(floor_key)


def write_map(path: Path, triangles, material_names, title, spawn):
    """Write a NetRadiant-compatible Q3 .map using one exact flat patch per triangle.

    A 3x3 quadratic patch with one collapsed edge parametrizes a triangle exactly.
    This keeps arbitrary source meshes editable and preserves per-vertex UVs without
    giving every polygon artificial brush thickness.
    """
    def mix(a, b, wa, wb):
        xyz=tuple(a[0][i]*wa+b[0][i]*wb for i in range(3))
        uv=tuple(a[1][i]*wa+b[1][i]*wb for i in range(2))
        color=tuple(a[2][i]*wa+b[2][i]*wb for i in range(3))
        return xyz,uv,color
    def fmt(v):
        return f"{v:.6f}".rstrip("0").rstrip(".") if abs(v)>1e-8 else "0"
    def vert(v):
        return "( " + " ".join(fmt(x) for x in (*v[0],*v[1])) + " )"
    # NetRadiant starts its camera around world origin. Rebase each export on
    # the original player start so the actual room is in view when opened.
    origin=tuple(float(x) for x in spawn)
    def rebase(v):
        return (tuple(v[0][i]-origin[i] for i in range(3)),v[1],v[2])
    triangles=[(key,rebase(a),rebase(b),rebase(c)) for key,a,b,c in triangles]
    spawn=(0.0,0.0,0.0)
    lines=["// Generated from the original Orcs & Elves map geometry.",
           "// Visual/editor geometry only; game collision and scripts remain in the original game data.",
           "{", '"classname" "worldspawn"', f'"message" "{title.replace(chr(34), "")}"']
    count=0
    for material,a,b,c in triangles:
        # Parametric rows map square (u,v) to barycentric weights
        # A=(1-v)(1-u), B=(1-v)u, C=v, making a true triangle.
        ab=mix(a,b,0.5,0.5)
        ac=mix(a,c,0.5,0.5)
        bc=mix(b,c,0.5,0.5)
        center=tuple((a0+b0+2*c0)/4.0 for a0,b0,c0 in zip((*a[0],*a[1]),(*b[0],*b[1]),(*c[0],*c[1])))
        center=(center[:3],center[3:],tuple((a[2][i]+b[2][i]+2*c[2][i])/4.0 for i in range(3)))
        shader=material_names.get(material, f"oe/missing_{material}")
        # Q3 .map face names are relative to the textures/ directory. The
        # corresponding shader stage below keeps the full virtual image path.
        if shader.startswith("textures/"):
            shader=shader[len("textures/"):]
        lines.extend(["{", "patchDef2", "{", shader, "( 3 3 0 0 0 )", "(",
                      "( "+" ".join((vert(a),vert(ab),vert(b)))+" )",
                      "( "+" ".join((vert(ac),vert(center),vert(bc)))+" )",
                      "( "+" ".join((vert(c),vert(c),vert(c)))+" )",
                      ")", "}", "}"])
        count+=1
    lines.extend(["}", "{", '"classname" "info_player_start"',
                  f'"origin" "{fmt(spawn[0])} {fmt(spawn[1])} {fmt(spawn[2])}"', '"angle" "0"', "}", ""])
    path.parent.mkdir(parents=True,exist_ok=True)
    path.write_text("\n".join(lines),encoding="utf-8",newline="\n")
    return count


def obj_triangles(path: Path, texture_prefix: str):
    positions=[]; uvs=[]; colors=[]; current="missing"; mats={}; out=[]
    for line in path.read_text(encoding="utf-8", errors="replace").splitlines():
        t=line.split()
        if not t: continue
        if t[0]=="v":
            positions.append(tuple(map(float,t[1:4]))); colors.append(tuple(max(0,min(255,round(float(v)*255))) for v in t[4:7]) if len(t)>=7 else (255,255,255))
        elif t[0]=="vt": uvs.append(tuple(map(float,t[1:3])))
        elif t[0]=="usemtl":
            current=t[1]; mats[current]=f"{texture_prefix}/{current}"
        elif t[0]=="f" and len(t)>=4:
            verts=[]
            for v in t[1:]:
                ids=v.split("/"); vi=int(ids[0])-1; ti=int(ids[1])-1 if len(ids)>1 and ids[1] else -1
                uv=uvs[ti] if 0<=ti<len(uvs) else (0,0)
                verts.append((positions[vi],uv,colors[vi]))
            for i in range(1,len(verts)-1): out.append(tri(current,verts[0],verts[i],verts[i+1]))
    return out,mats


def parse_lz10(data):
    if not data or data[0]!=0x10: raise ValueError("expected LZ10")
    size=data[1]|data[2]<<8|data[3]<<16; src=4; out=bytearray()
    while len(out)<size:
        flags=data[src];src+=1
        for bit in range(7,-1,-1):
            if len(out)>=size: break
            if flags&(1<<bit):
                a,b=data[src],data[src+1];src+=2; n=(a>>4)+3; back=((a&15)<<8|b)+1
                for _ in range(n): out.append(out[-back])
            else: out.append(data[src]);src+=1
    return bytes(out)


GX_PARAMS={0x1b:3,0x29:1,0x20:1,0x2a:1,0x40:1,0x22:1,0x23:2,0x41:0}
def brew_lz_triangles(data, source_map):
    if data and data[0] == 0x10:
        data = parse_lz10(data)
    out=[]; shader_to_source={}
    if len(source_map)>=4:
        n=struct.unpack_from("<I",source_map)[0]
        if 4+n*8<=len(source_map):
            for i in range(n): shader,src=struct.unpack_from("<II",source_map,4+i*8);shader_to_source[shader]=src
    pos=0
    while pos+12<=len(data):
        hdr,size,npatch=struct.unpack_from("<III",data,pos)
        if hdr<12 or pos+hdr+size>len(data): break
        patch={struct.unpack_from("<I",data,pos+12+i*12)[0]:struct.unpack_from("<I",data,pos+20+i*12)[0] for i in range(npatch)}
        s=pos+hdr;end=s+size;uv=(0.,0.);xyz=(0.,0.,0.);scale=1.;material=0;poly=False;verts=[]
        while s+4<=end:
            op=data[s];s+=4; np=GX_PARAMS.get(op)
            if np is None: break
            at=s; vals=struct.unpack_from("<"+"I"*np,data,s) if np else ();s+=np*4
            if op==0x1b: scale=vals[0]/4096.0
            elif op==0x2a: material=patch.get(at-(pos+hdr),0)
            elif op==0x40: poly=True;verts=[]
            elif op==0x41:
                for i in range(1,len(verts)-1): out.append(tri(shader_to_source.get(material,material),verts[0],verts[i],verts[i+1]))
                poly=False
            elif op==0x22:
                uv=(struct.unpack("<h",struct.pack("<H",vals[0]&65535))[0]/16/128,
                    struct.unpack("<h",struct.pack("<H",vals[0]>>16))[0]/16/128)
            elif op==0x23:
                x=struct.unpack("<h",struct.pack("<H",vals[0]&65535))[0]/4096*scale
                y=struct.unpack("<h",struct.pack("<H",vals[0]>>16))[0]/4096*scale
                z=struct.unpack("<h",struct.pack("<H",vals[1]&65535))[0]/4096*scale
                xyz=(x,y,z)
                if poly: verts.append((xyz,uv,(255,255,255)))
        pos+=hdr+size
    return out


def write_shader_scripts(folder: Path, game: str, materials):
    scripts=folder/"scripts";scripts.mkdir(parents=True,exist_ok=True)
    (scripts/"shaderlist.txt").write_text("oe_"+game+"\n",encoding="ascii")
    lines=[]
    for mat in sorted(set(materials.values())):
        lines += [mat, "{"]
        if mat.endswith("/flat_floor"):
            # The source floors are thin render planes, so keep them visible from
            # either side while preserving their room-facing winding and normals.
            lines.append("  cull disable")
        lines += ["  {", f"    map {mat}", "    rgbGen identity", "  }", "}", ""]
    (scripts/f"oe_{game}.shader").write_text("\n".join(lines),encoding="ascii")

