#!/usr/bin/env python3
"""Locally upscale Orcs & Elves textures while preserving transparent edges."""
import argparse
import hashlib
import json
from pathlib import Path

from PIL import Image, ImageFilter, ImageEnhance


STARTER_FILES = (
    'tex0055_pal049.png',
    'tex0066_pal067.png',
    'tex0065_pal066.png',
)


def resize_lanczos(image, size):
    return image.resize((size, size), Image.Resampling.LANCZOS)


def resize_premultiplied(image, size):
    """LANCZOS on premultiplied RGBA prevents dark/colored alpha fringes."""
    image = image.convert('RGBA')
    r, g, b, a = image.split()
    premul = [ImageChops_multiply(c, a) for c in (r, g, b)]
    scaled_a = resize_lanczos(a, size)
    scaled = [resize_lanczos(c, size) for c in premul]
    channels = []
    alpha = scaled_a.load()
    for plane in scaled:
        src = plane.load()
        out = Image.new('L', (size, size))
        dst = out.load()
        for y in range(size):
            for x in range(size):
                av = alpha[x, y]
                dst[x, y] = min(255, (src[x, y] * 255 + av // 2) // av) if av else 0
        channels.append(out)
    result = Image.merge('RGBA', (*channels, scaled_a))
    return result


def ImageChops_multiply(left, right):
    # Integer alpha multiplication avoids bringing in a heavier imaging stack.
    from PIL import ImageChops
    return ImageChops.multiply(left, right)


def upscale(source, target_size):
    original = Image.open(source).convert('RGBA')
    if original.width == original.height:
        base = resize_premultiplied(original, target_size)
    else:
        # Current Orcs assets are square; preserve aspect if future inputs differ.
        scale = target_size / max(original.size)
        dims = (max(1, round(original.width * scale)), max(1, round(original.height * scale)))
        base = resize_premultiplied(original, dims[0]) if dims[0] == dims[1] else _resize_rect_premul(original, dims)

    # Mild local contrast sharpening brings back outlines after the large resize.
    rgb = base.convert('RGB')
    crisp = rgb.filter(ImageFilter.UnsharpMask(radius=2.2, percent=115, threshold=3))
    rgb = Image.blend(rgb, crisp, 0.62)
    # A small contrast lift helps 16-bit DS palette ramps read at HD size.
    rgb = ImageEnhance.Contrast(rgb).enhance(1.035)
    out = rgb.convert('RGBA')
    out.putalpha(base.getchannel('A'))
    alpha = out.getchannel('A')
    out_rgb = out.load()
    alpha_px = alpha.load()
    for y in range(out.height):
        for x in range(out.width):
            if alpha_px[x, y] == 0:
                out_rgb[x, y] = (0, 0, 0, 0)
    return out


def _resize_rect_premul(image, dims):
    image = image.convert('RGBA')
    r, g, b, a = image.split()
    alpha = a.resize(dims, Image.Resampling.LANCZOS)
    planes = [c.resize(dims, Image.Resampling.LANCZOS) for c in (ImageChops_multiply(r, a), ImageChops_multiply(g, a), ImageChops_multiply(b, a))]
    al = alpha.load(); channels=[]
    for p in planes:
        pp=p.load(); out=Image.new('L',dims); op=out.load()
        for y in range(dims[1]):
            for x in range(dims[0]):
                av=al[x,y];op[x,y]=min(255,(pp[x,y]*255+av//2)//av) if av else 0
        channels.append(out)
    return Image.merge('RGBA',(*channels,alpha))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--input', type=Path, default=Path(r'C:\OrcsSDK\TEXTURES\oeds\textures'))
    parser.add_argument('--output', type=Path, default=Path(r'C:\OrcsSDK\TEXTURES\oeds\upscaled\1024'))
    parser.add_argument('--size', type=int, default=1024)
    parser.add_argument('--files', nargs='*', default=list(STARTER_FILES))
    args = parser.parse_args()
    args.output.mkdir(parents=True, exist_ok=True)
    results = []
    for name in args.files:
        src = args.input / name
        if not src.is_file():
            raise FileNotFoundError(src)
        image = upscale(src, args.size)
        dst = args.output / name
        image.save(dst, format='PNG', optimize=True)
        results.append({
            'source': str(src), 'source_sha256': hashlib.sha256(src.read_bytes()).hexdigest(),
            'output': str(dst), 'width': image.width, 'height': image.height,
            'source_size': list(Image.open(src).size), 'algorithm': 'premultiplied Lanczos + mild unsharp mask + contrast lift',
        })
        print(f'{name}: {results[-1]["source_size"][0]}x{results[-1]["source_size"][1]} -> {image.width}x{image.height}')
    (args.output / 'manifest.json').write_text(json.dumps(results, ensure_ascii=False, indent=2) + '\n', encoding='utf-8')


if __name__ == '__main__':
    main()
