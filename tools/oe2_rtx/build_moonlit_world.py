"""Build the OE2 night cubemap and Dark Forest instance layer in the DX12 RTX pack."""

import argparse
from io import BytesIO
from math import cos, exp, floor, hypot, pi, radians, sin, sqrt
from pathlib import Path
from random import Random
import re
import struct
import sys
from zipfile import ZipFile

from PIL import Image
from import_karith_sky import install

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from extract_localization import bar_entries


def cube_faces(x, y, z):
    return ((x, -y, -z), (-x, y, -z), (y, x, -z), (-y, -x, -z),
            (z, -y, x), (-z, -y, -x))


def lunar_surface(seed):
    rng = Random(seed)
    noise = [rng.random() - .5 for _ in range(256 * 256)]
    craters = [(rng.uniform(-1, 1), rng.uniform(-1, 1), rng.uniform(.018, .125)) for _ in range(42)]

    def grain(x, y):
        left, top = floor(x), floor(y)
        dx, dy = x - left, y - top
        index = (left + top * 256) % len(noise)
        return ((1 - dx) * noise[index] + dx * noise[(index + 1) % len(noise)]) * (1 - dy) + (
            (1 - dx) * noise[(index + 256) % len(noise)] + dx * noise[(index + 257) % len(noise)]) * dy

    def shade(x, y):
        depth = sqrt(max(0, 1 - x*x - y*y))
        value = 184 + 45 * depth - 22*x - 12*y
        value += sum(grain(x * scale, y * scale) * amplitude for scale, amplitude in
                     ((3, 104), (7, 68), (13, 45), (29, 34), (61, 32)))
        for cx, cy, radius in craters:
            distance = hypot(x - cx, y - cy) / radius
            if distance < 1.2:
                value += 21 if distance > .88 else -17 + 20 * (y - cy) / radius
        return value

    return shade


def sky_files(size=1024):
    material = (Path(__file__).parent / 'materials/oe2_sky.mtr').read_bytes()
    azimuth, elevation, radius = map(lambda value: radians(float(value)),
                                     material.split(b'skyDirectionalLight')[1].split()[:3])
    moon = (cos(azimuth)*cos(elevation), sin(azimuth)*cos(elevation), sin(elevation))
    shade = lunar_surface(2041)
    atlas = Image.new('RGB', (3*size, 2*size))
    pixels = atlas.load()
    rng = Random(2004)
    half = size / 2
    for _ in range(8400):
        longitude, height = rng.random()*2*pi, rng.uniform(-1, 1)
        width = sqrt(1 - height*height)
        power = rng.random()**3
        sigma, brightness = .39 + .47*power, 54 + 214*power
        warmth = rng.uniform(-.18, .16)
        for face, (major, across, down) in enumerate(cube_faces(width*cos(longitude), width*sin(longitude), height)):
            if major <= 0 or max(abs(across), abs(down)) > major * 1.012:
                continue
            cx, cy = half*(1 + across/major) - .5, half*(1 + down/major) - .5
            for row in range(max(0, int(cy)-3), min(size, int(cy)+4)):
                for col in range(max(0, int(cx)-3), min(size, int(cx)+4)):
                    distance = hypot(row-cy, col-cx)
                    light = brightness * exp(-.5*(distance/sigma)**2)
                    if power > .85:
                        light += 48 * exp(-distance*.65 - 2*min(abs(row-cy), abs(col-cx)))
                    if light < 1:
                        continue
                    point = (face%3*size + col, face//3*size + row)
                    pixels[point] = tuple(max(old, min(255, round(light*tint))) for old, tint in
                                          zip(pixels[point], (.93+warmth, .96, 1-warmth)))
    for face, (major, across, down) in enumerate(cube_faces(*moon)):
        if major < .35:
            continue
        for row in range(size):
            vertical = (row+.5)/half - 1
            for col in range(size):
                horizontal = (col+.5)/half - 1
                cosine = (major + horizontal*across + vertical*down)/sqrt(1 + horizontal**2 + vertical**2)
                if cosine < cos(7*radius):
                    continue
                distance = sqrt(max(0, (1-cosine)/(1-cos(radius))))
                halo = 41*exp(-max(0, distance-1)*3.1) + 22*exp(-distance**2/9)
                point = (face%3*size + col, face//3*size + row)
                color = [old + halo*tint for old, tint in zip(pixels[point], (.42, .62, 1))]
                if distance < 1.03:
                    opacity = min(1, max(0, .5 + (1-distance)*radius*half))
                    light = shade((horizontal*major-across)/radius, (vertical*major-down)/radius)
                    color = [old*(1-opacity) + opacity*light*tint for old, tint in zip(color, (.89, .95, 1.06))]
                pixels[point] = tuple(min(255, max(0, round(value))) for value in color)
    encoded = BytesIO()
    atlas.save(encoded, format='PNG')
    return {'env/oe2/moonlit.png': encoded.getvalue(), 'materials/oe2_sky.mtr': material}


def forest_layer(proc, bsp, map_id):
    flags = bsp[-2560:-2048]
    paths = {(x, y) for y in range(32) for x in range(32)
             if not (flags[16*y + x//2] & (1 << (4*(x%2))))}
    if not paths or len(paths) == 1024:
        raise ValueError('Missing Dark Forest collision grid')
    lines = 27 + 10*struct.unpack_from('<H', bsp, 25)[0]
    sprites = lines + 2 + 10*struct.unpack_from('<H', bsp, lines)[0]
    standing, placed = struct.unpack_from('<HH', bsp, sprites)
    occupied = [(8*x, 8*y) for x, y, *_ in struct.iter_unpack('<BBBH', bsp[sprites+4:sprites+4+standing*5])]
    start = sprites + 4 + standing*5
    occupied.extend((8*x, 8*y) for x, y, height, *_ in struct.iter_unpack('<5BH', bsp[start:start+7*placed]) if height <= 64)
    edges, grass = set(), set()
    palettes = {}
    for kind, number, block in re.findall(r'"textures/oe2/(tile|flat)_(\d+)"([^}]*)', proc):
        if int(number) not in ({*range(55, 59), *range(184, 192)} if kind == 'tile' else {212, 215}):
            continue
        points = [tuple(map(float, text.split()[:2])) for text in re.findall(r'\(([^()]*)\)', block)]
        for first, last in zip(points[::6], points[2::6]):
            x, y = (first[0]+last[0])/2, -(first[1]+last[1])/2
            if kind == 'flat':
                grass.add((floor(x/64), floor(y/64)))
            else:
                edges.add((x, y, first[0] == last[0]))
                # Same texels, different palettes in the original mappings.bin.
                palette = 2 if int(number) >= 188 else 1 if int(number) >= 184 else 0
                palettes.setdefault((x, y), palette)
    if not edges or not grass:
        raise ValueError('Unexpected Dark Forest geometry')
    def zone(x, y):
        return palettes[min(palettes, key=lambda p: (x-p[0])**2 + (y-p[1])**2)]

    grid = [' '.join(str(zone(64*x+32, 64*y+32)) for x in range(32)) for y in range(32)]
    rng = Random(5235)
    trees = []

    def plant(x, y, scale, spacing, palette=None):
        if (floor(x/64), floor(y/64)) in paths:
            return False
        if any((x-px)**2 + (y-py)**2 < spacing**2 for px, py in occupied):
            return False
        occupied.append((x, y))
        if palette is None:
            palette = zone(x, y)
        trees.append(f'{x:.2f} {-y:.2f} {scale*rng.uniform(.78, 1.14):.3f} {scale:.3f} {rng.uniform(-pi, pi):.4f} {palette}')
        return True

    for x, y, vertical in sorted(edges):
        for _ in range(6):
            offset, jitter = rng.uniform(12, 26), rng.uniform(-20, 20)
            dx, dy = (offset, jitter) if vertical else (jitter, offset)
            if (floor((x+dx)/64), floor((y+dy)/64)) in paths:
                dx, dy = -dx, -dy
            if plant(x+dx, y+dy, rng.uniform(.98, 1.53), 27, palettes[x, y]):
                break
    for x, y in sorted(grass - paths):
        for _ in range(3):
            if plant(64*x+rng.uniform(13, 51), 64*y+rng.uniform(13, 51), rng.uniform(1.05, 2.04), 44):
                break
    # The tunnel exit occupies only a small clearing. Fill its backdrop, not
    # the underground rooms on the opposite side of the level.
    if map_id == 2002:
        for x, y, vertical in sorted(edges):
            for depth in (65, 123, 194, 275):
                dx, dy = depth+rng.uniform(-18, 18), rng.uniform(-35, 35)
                if not vertical:
                    dx, dy = dy, dx
                if (floor((x+dx*.2)/64), floor((y+dy*.2)/64)) in paths:
                    dx, dy = -dx, -dy
                plant(x+dx, y+dy, rng.uniform(1.24, 2.12), 53)
    for row in range(4 if map_id == 2004 else 0):
        margin = 52 + row*91
        for step in range(-margin, 2048+margin, 89):
            for side in range(4):
                x, y = step+rng.uniform(-29, 29), -margin+rng.uniform(-29, 29)
                for _ in range(side):
                    x, y = 2048-y, x
                plant(x, y, rng.uniform(1.13, 1.75)+row*.21, 54)
    print(f'{map_id}: palettes {[sum(t.endswith(str(i)) for t in trees) for i in range(3)]}, {len(edges)} edges, {len(trees)} trees, {len(paths)} walkable cells excluded')
    return ('OE2Forest2\n' + '\n'.join(grid + trees) + '\n').encode('ascii')


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('rtx_pk3', type=Path)
    parser.add_argument('oe2_bar', type=Path)
    args = parser.parse_args()
    files = sky_files()
    maps = {rid: data for kind, rid, _, data in bar_entries(args.oe2_bar.read_bytes())
            if kind == 6 and rid in (2002, 2004)}
    with ZipFile(args.rtx_pk3) as pack:
        for rid in (2002, 2004):
            stem = f'maps/oe2_{rid}'
            files[stem+'.forest'] = forest_layer(pack.read(stem+'.proc').decode('ascii'), maps[rid], rid)
    install(args.rtx_pk3, files)
