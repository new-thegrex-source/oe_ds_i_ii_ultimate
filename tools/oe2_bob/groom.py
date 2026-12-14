"""Bake Bob's short coat into both the animated MD3 and the bind-pose DXR meshes.

Run with the current oe2pak1.pk3 and an output directory. Output paths are PK3
member names. The same groom can be rebuilt from a package that already has it.
"""
import argparse
from io import BytesIO
from pathlib import Path
from shutil import copyfile
from struct import pack_into, unpack_from
import sys
from tempfile import TemporaryDirectory
from zipfile import ZipFile

import numpy as np
from PIL import Image, ImageFilter

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "oe2_orc"))
import md3


ROOT = "models/players/bob/"
SHADER = ROOT + "groom"
SIZE, VARIANTS, TONES = 128, 4, 8
QUAD_INDICES = np.array([(0, 3, 1), (0, 2, 3), (2, 5, 3), (2, 4, 5)])


def string(data):
    return data.split(b"\0", 1)[0].decode("ascii")


def unit(v):
    return v / max(np.linalg.norm(v), 1e-10)


def surfaces(data):
    if data[:4] != b"IDP3" or unpack_from("<i", data, 4)[0] != 15:
        raise ValueError("Expected an MD3 version 15")
    count = unpack_from("<i", data, 84)[0]
    offset, end = unpack_from("<ii", data, 100)
    if end != len(data):
        raise ValueError("Incomplete MD3")
    for _ in range(count):
        size = unpack_from("<i", data, offset + 104)[0]
        if size < 108 or offset + size > end:
            raise ValueError("Invalid MD3 surface")
        block = data[offset:offset+size]
        shader_offset = unpack_from("<i", block, 92)[0]
        yield string(block[shader_offset:shader_offset+64]), block
        offset += size
    if offset != end:
        raise ValueError("Invalid MD3 surface count")


def poses(rig, feet):
    frames, tags = unpack_from("<2i", rig, 76)
    foot_frames, extra_tags = unpack_from("<2i", feet, 76)
    if frames != foot_frames:
        raise ValueError("The tag tables must have the same number of frames")
    result = []
    for frame in range(frames):
        table = {}
        for data, count in ((rig, tags), (feet, extra_tags)):
            offset = unpack_from("<i", data, 96)[0] + frame * count * 112
            for idx in range(count):
                name, *values = unpack_from("<64s12f", data, offset + idx*112)
                table[string(name)] = (np.array(values[3:]).reshape(3, 3).T, np.array(values[:3]))
        start = unpack_from("<i", rig, 92)[0] + 56*frame
        result.append((string(rig[start+40:start+56]), table))
    return result


def skin_triangles(data):
    triangles = []
    for shader, s in surfaces(data):
        if shader not in (ROOT+"portrait", ROOT+"tailcoat"):
            continue
        verts, count, idx, _, uv, xyz = unpack_from("<6i", s, 80)
        ids = np.frombuffer(s, "<i4", count=count*3, offset=idx).reshape(-1, 3)
        st = np.frombuffer(s, "<f4", count=verts*2, offset=uv).reshape(-1, 2)
        packed = np.frombuffer(s, "<i2", count=verts*4, offset=xyz).reshape(-1, 4)
        angles = packed[:, 3].astype(np.uint16)
        az, el = (angles >> 8) * (2*np.pi/255), (angles & 255) * (2*np.pi/255)
        normal = np.column_stack((np.cos(az)*np.sin(el), np.sin(az)*np.sin(el), np.cos(el)))
        pos = packed[:, :3] / 64.
        for tri in ids:
            a, b = np.diff(st[tri], axis=0)
            # The original guard hairs have deliberately tiny UV footprints.
            # Grow only from the skin and keep the original whiskers and guards.
            if abs(a[0]*b[1] - a[1]*b[0]) < 2e-6:
                continue
            p = pos[tri]
            weight = np.linalg.norm(np.cross(p[1]-p[0], p[2]-p[0]))
            if weight > .0004:
                triangles.append((weight, p, normal[tri], st[tri]))
    return triangles


def coat_atlas(portrait):
    # Each swatch is a bundle of individually tapering, curved fibres. Binary
    # coverage gives the same holes to GL alpha testing and to DXR any-hit rays.
    # Choose the swatch's colour from the existing photographic coat.
    samples = portrait[452:891, 5:634, :3].reshape(-1, 3)
    palette = np.percentile(samples, (6, 14, 25, 37, 51, 65, 80, 94), axis=0)
    return palette, strand_atlas(palette)


def strand_atlas(palette):
    atlas = np.zeros((TONES*SIZE, VARIANTS*SIZE, 4), dtype=np.uint8)
    x, y = np.meshgrid((np.arange(SIZE)+.5)/SIZE, (np.arange(SIZE)+.5)/SIZE)
    for pattern in range(VARIANTS):
        rng = np.random.default_rng(8143 + pattern)
        shade = np.ones_like(x)
        covered = np.zeros(x.shape, dtype=bool)
        for lock in range(13):
            root = .09 + .82*(lock + rng.random())/13
            bend = rng.uniform(-.11, .11)
            for _ in range(5):
                start = root + rng.uniform(-.036, .036)
                end = .5 + .81*(start-.5) + rng.uniform(-.07, .07)
                length = rng.uniform(.53, .97)
                t = np.clip((y-.025)/length, 0, 1)
                centre = start*(1-t) + end*t + (bend+rng.uniform(-.035,.035))*np.sin(t*np.pi)
                width = rng.uniform(.0045,.012) * (1-.91*t**1.65)
                distance = abs(x-centre)
                mask = (y >= .025) & (y < length+.025) & (distance < width)
                covered |= mask
                lit = rng.uniform(.78, 1.14) * (.78+.27*t+.12*(1-distance/(width+1e-9)))
                shade[mask] = lit[mask]
        for tone, base in enumerate(palette):
            cell = atlas[tone*SIZE:(tone+1)*SIZE, pattern*SIZE:(pattern+1)*SIZE]
            cell[:, :, :3] = np.clip(base*shade[:, :, None], 0, 255).astype(np.uint8)
            cell[:, :, 3] = 255*covered
    return atlas


def filtered_coverage(mask):
    return Image.merge("RGBA", [mask.filter(ImageFilter.GaussianBlur(radius)) for radius in (.55, 1.6, 3.8, 8.)])


def coverage_atlas(atlas):
    coverage = Image.new("RGBA", (VARIANTS*SIZE, TONES*SIZE))
    for tone in range(TONES):
        for pattern in range(VARIANTS):
            x, y = pattern*SIZE, tone*SIZE
            mask = Image.fromarray(atlas[y:y+SIZE, x:x+SIZE, 3])
            coverage.paste(filtered_coverage(mask), (x,y))
    return coverage


def groom_direction(joint, world, normal, uv, rotation):
    # All guides are defined in the held bind pose; they subsequently rotate with
    # the joint, including the near-horizontal torso in the crawl animation.
    x, y, z = world
    if joint == "body":
        return rotation.T @ np.array([-.28, .15*np.tanh(y), -1.]), 1.14
    if joint == "head":
        if uv[0] > .625:  # pinnae, with much shorter fuzz on the concave inner ear
            radius = np.clip((uv[1]*1024-4)/216, 0, 1)
            length = .19+.40*radius**2 if uv[1] < .218 else .55
            return rotation.T @ np.array([-.27, .7*np.sign(y), .72]), length
        if x > 1:
            px, py = 504 + 32*y, 849 - 32*z
            orbit = ((abs(px-504)-35.5)/22.)**2 + ((py-455)/21.)**2
            nose = ((px-499)/18.)**2 + ((py-511)/15.)**2
            if min(orbit, nose) < 1:
                return normal, 0
        guide = np.array([-.77, .87*np.tanh(y*1.6), .70*np.tanh((z-10.65)*1.5)])
        return rotation.T @ guide, .73
    if joint.startswith("tail"):
        return np.array([1., 0, 0]), .24
    return np.array([1., 0, 0]), .48


def cards(joint, data, bind, count, rng, skin, palette):
    rotation, origin = bind
    triangles = skin_triangles(data)
    weights = np.cumsum([tri[0] for tri in triangles])
    islands = []
    # Area-stratified sampling avoids a concentration at the poles of the ears.
    for index in range(count):
        sample = weights[-1]*(index + rng.random())/count
        _, xyz, normals, coords = triangles[np.searchsorted(weights, sample)]
        s, t = rng.random(2)
        if s+t > 1:
            s, t = 1-s, 1-t
        bary = np.array([1-s-t, s, t])
        p, n, uv = bary @ xyz, unit(bary @ normals), bary @ coords
        guide, length = groom_direction(joint, rotation@p+origin, n, uv, rotation)
        if not length:
            continue
        along = guide - n*np.dot(n,guide)
        if np.linalg.norm(along) < .05:
            along = xyz[1]-xyz[0]
        side = unit(np.cross(n,along))
        along = unit(unit(along) + rng.uniform(-.21,.21)*side)
        side = unit(np.cross(n,along))
        length *= rng.uniform(.80,1.26)
        lift = length*rng.uniform(.32,.51)
        width = length*rng.uniform(.25,.43)
        drift = side*length*rng.uniform(-.12,.12)
        positions, shading = [], []
        for f, breadth, rise in ((0,1,-.065),(.52,.90,.52*lift),(1,.58,lift)):
            mid = p+along*(length*f)+n*rise+drift*f*f
            for sign in (-1,1):
                positions.append(mid + sign*side*width*breadth)
                shading.append(unit(n + sign*.10*side - .08*f*along))
        h, w = skin.shape[:2]
        rgb = skin[int((uv[1]%1)*h), int((uv[0]%1)*w), :3].astype(float)
        tone = np.argmin(((palette-rgb)**2).sum(axis=1))
        pattern = rng.integers(VARIANTS)
        chart = np.array([[(pattern+u)/VARIANTS, (tone+v)/TONES]
                          for v in (.009,.52,.991) for u in (.009,.991)])
        islands.append((joint, np.array(positions), np.array(shading), chart, QUAD_INDICES))
    return islands


def append_groom(data, extra):
    # Preserve the original material surfaces, tags, names and frame timebase.
    blocks = [s for shader, s in surfaces(data) if shader != SHADER]
    for index, (_, s) in enumerate(surfaces(extra)):
        blocks.append(s[:4] + md3.string("groom_%02d" % index, 64) + s[68:])
    if len(blocks) > 32:
        raise ValueError("Groom exceeds the MD3 surface limit")
    frames = unpack_from("<i", data, 76)[0]
    if frames != unpack_from("<i", extra, 76)[0]:
        raise ValueError("Incompatible groom and skin frame counts")
    data_frames, groom_frames = (unpack_from("<i", d, 92)[0] for d in (data, extra))
    header = bytearray(data[:unpack_from("<i", data, 100)[0]])
    for i in range(frames):
        offset = data_frames+56*i
        a = unpack_from("<6f", data, offset)
        b = unpack_from("<6f", extra, groom_frames+56*i)
        lo, hi = np.minimum(a[:3], b[:3]), np.maximum(a[3:], b[3:])
        centre = (lo+hi)*.5
        pack_into("<10f", header, offset, *lo, *hi, *centre, np.linalg.norm(hi-centre)+.03)
    pack_into("<i", header, 84, len(blocks))
    pack_into("<i", header, 104, len(header) + sum(map(len,blocks)))
    return header + b"".join(blocks)


def build(package, dest):
    rng = np.random.default_rng(71803)
    out = dest/ROOT
    (out/"parts").mkdir(parents=True, exist_ok=True)
    with ZipFile(package) as pak, TemporaryDirectory() as scratch:
        tmp = Path(scratch)/"groom.md3"
        def image(name):
            return np.array(Image.open(BytesIO(pak.read(ROOT+name+".png"))).convert("RGB"))
        portrait, tail = image("portrait"), image("tailcoat")
        palette, atlas = coat_atlas(portrait)
        Image.fromarray(atlas).save(out/"groom.png")
        # Four independently filtered footprints. Filter within a swatch so
        # neighbouring strands never borrow the colour or coverage of another UV island.
        coverage_atlas(atlas).save(out/"groom_coverage.png")
        # The eye patches include a rim of photographed fur. A uniform wet finish
        # on that rim creates two pale disks even when the eyelids are in shadow.
        eye = image("cornea")
        luminance = eye @ np.array([.21,.72,.07])
        wet = np.clip((165-luminance)/90., 0, 1)
        for channel, values in (("roughness", 212-128*wet), ("specular", 27+8*wet)):
            Image.fromarray(values.round().astype(np.uint8)).save(out/("eye_"+channel+".png"))
        motion = poses(pak.read(ROOT+"rig.md3"), pak.read(ROOT+"feet.md3"))
        islands = []
        for joint, bind in motion[0][1].items():
            if joint == "eyes" or joint.startswith("pad_"):
                continue
            name = "parts/"+joint+".md3"
            original = pak.read(ROOT+name)
            is_tail = joint.startswith("tail")
            count = {"body": 416, "head": 284}.get(joint, 5 if is_tail else 23)
            group = cards(joint, original, bind, count, rng, tail if is_tail else portrait, palette)
            md3.write(tmp, SHADER, group, [("bind", {joint: (np.eye(3), np.zeros(3))})])
            (out/name).write_bytes(append_groom(original, tmp.read_bytes()))
            islands.extend(group)
        md3.write(tmp, SHADER, islands, motion)
        (out/"bob.md3").write_bytes(append_groom(pak.read(ROOT+"bob.md3"), tmp.read_bytes()))
    for member in ("materials/bob_groom.mtr", "scripts/bob_groom.shader"):
        (dest/member).parent.mkdir(parents=True, exist_ok=True)
        copyfile(Path(__file__).parent/member, dest/member)
    print(f"{len(islands)} tufts, {4*len(islands)} triangles, {len(motion)} poses")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("package", type=Path)
    parser.add_argument("dest", type=Path)
    args = parser.parse_args()
    build(args.package, args.dest)
