#include <string.h>
#include <SDL.h>
#include "upstream/DoomRPG.h"
#include "upstream/Render.h"
#include "../cgame_common/oe_hw.h"

extern void DoomPort_GetViewportRect(int *x, int *y, int *w, int *h);

#define DOOM_HW_WALL_HEIGHT 64
#define DOOM_HW_FLOOR_Z 0
#define DOOM_HW_CEILING_Z 64

static int hwTextures[1024];
static int hwFlats[24];
static int hwSprites[2048];
static int hwSkyTexture;

void DoomHw_ResetMap(void)
{
	memset(hwTextures, 0, sizeof(hwTextures));
	memset(hwFlats, 0, sizeof(hwFlats));
	memset(hwSprites, 0, sizeof(hwSprites));
	hwSkyTexture = 0;
	Hw_resetTextures();
}

int DoomHw_Active(void)
{
	return Hw_enabled();
}

static int DoomHw_Texture(Render_t *r, int media)
{
	unsigned char pixels[64 * 64];
	unsigned short palette[256];
	int id, texel, pal, x, y, i;
	if (media < 0 || media >= r->mediaTexelCount || media >= 1024 ||
	    !r->mediaTexelOffsets || !r->mediaTexels || !r->mediaPalettes)
		return 0;
	if (hwTextures[media]) return hwTextures[media];
	texel = r->mediaTexelOffsets[media * 2];
	pal = r->mediaTexelOffsets[media * 2 + 1];
	if (texel < 0 || pal < 0 || pal + 16 > r->mediaPalettesLength ||
	    (texel >> 1) + 2048 > r->mediaTexelsLength)
		return 0;
	for (y = 0; y < 64; y++) for (x = 0; x < 64; x++) {
		/* Wall spans address the original packed data by column. */
		i = x * 64 + y;
		pixels[x * 64 + y] = (unsigned char)((r->mediaTexels[(texel >> 1) + (i >> 1)] >> ((i & 1) * 4)) & 15);
	}
	for (i = 0; i < 256; i++) palette[i] = r->mediaPalettes[pal + (i & 15)];
	id = Hw_allocTexture();
	if (!id) return 0;
	Hw_texture(id, OE_HWTEX_COLS8, 64, 64, OE_HWTEX_REPEAT,
	           OE_HWSRC(OE_HWSRC_WALL, media), pixels, NULL, palette);
	hwTextures[media] = id;
	return id;
}

static int DoomHw_Flat(Render_t *r, int flat)
{
	int id, media;
	if (flat < 0 || flat >= r->planeTexturesCnt || flat >= 24 ||
	    !r->mediaTexturesIds || r->planeTextureIds[flat] < 0 ||
	    r->planeTextureIds[flat] >= r->textureCnt)
		return 0;
	if (hwFlats[flat]) return hwFlats[flat];
	media = r->mediaTexturesIds[r->planeTextureIds[flat]];
	id = Hw_allocTexture();
	if (!id) return 0;
	Hw_texture(id, OE_HWTEX_RGB565, 64, 64, OE_HWTEX_REPEAT,
	           OE_HWSRC(OE_HWSRC_FLAT, media), r->mediaPlanes[flat], NULL, NULL);
	hwFlats[flat] = id;
	return id;
}

/* The software renderer fills the background with the map's ceiling color.
 * Keep that fallback in the GPU view, which skips the software clear. */
static int DoomHw_SkyTexture(Render_t *r)
{
	unsigned int red = 0, green = 0, blue = 0;
	unsigned short color;
	int samples = 0, x, step, width = r->screenWidth > 0 ? r->screenWidth : 1;
	if (!r->ceilingColor)
		return 0;
	step = width > 32 ? width / 32 : 1;
	for (x = 0; x < width; x += step) {
		unsigned short c = (unsigned short)r->ceilingColor[x];
		red += (c >> 11) & 31;
		green += (c >> 5) & 63;
		blue += c & 31;
		samples++;
	}
	if (!samples)
		return 0;
	color = (unsigned short)(((red / samples) << 11) | ((green / samples) << 5) | (blue / samples));
	if (!hwSkyTexture)
		hwSkyTexture = Hw_allocTexture();
	if (hwSkyTexture)
		Hw_texture(hwSkyTexture, OE_HWTEX_RGB565, 1, 1, OE_HWTEX_REPEAT, 0, &color, NULL, NULL);
	return hwSkyTexture;
}

static void DoomHw_AddSky(Render_t *r)
{
	const int distance = 4096, halfWidth = 4096, halfHeight = 4096;
	int tex = DoomHw_SkyTexture(r);
	int cx, cy, cz, hx, hy;
	oeHwQuad_t *q;
	if (!tex || !(q = Hw_addQuad(tex, OE_HWB_OPAQUE, 255)))
		return;
	/* Doom coordinates use +Y south; the engine flips Y when submitting. */
	cx = (r->viewX << 16) + r->viewCos * distance;
	cy = (r->viewY << 16) - r->viewSin * distance;
	cz = r->viewZ << 16;
	hx = r->viewSin * halfWidth;
	hy = r->viewCos * halfWidth;
	q->xyz[0][0] = cx - hx; q->xyz[0][1] = cy - hy; q->xyz[0][2] = cz - (halfHeight << 16);
	q->xyz[1][0] = cx + hx; q->xyz[1][1] = cy + hy; q->xyz[1][2] = cz - (halfHeight << 16);
	q->xyz[2][0] = cx + hx; q->xyz[2][1] = cy + hy; q->xyz[2][2] = cz + (halfHeight << 16);
	q->xyz[3][0] = cx - hx; q->xyz[3][1] = cy - hy; q->xyz[3][2] = cz + (halfHeight << 16);
	q->st[0][0] = q->st[0][1] = 0;
	q->st[1][0] = 1 << 16; q->st[1][1] = 0;
	q->st[2][0] = q->st[2][1] = 1 << 16;
	q->st[3][0] = 0; q->st[3][1] = 1 << 16;
}

static int DoomHw_SpriteTexture(Render_t *r, int media)
{
	unsigned char pixels[88 * 88], mask[88 * 88];
	unsigned short palette[256];
	const short *shape;
	int id, ofs, base, col0, col1, c, i, pal;
	if (media < 0 || media >= r->mediaBitShapeCount || media >= 2048 ||
	    !r->mediaBitShapeOffsets || !r->shapeData || !r->mediaTexels || !r->mediaPalettes)
		return 0;
	if (hwSprites[media]) return hwSprites[media];
	ofs = r->mediaBitShapeOffsets[media * 2];
	if (ofs < 0 || ofs + 4 > r->shapeDataLength) return 0;
	shape = r->shapeData;
	base = (unsigned short)shape[ofs] | ((unsigned short)shape[ofs + 1] << 16);
	col0 = shape[ofs + 2];
	col1 = shape[ofs + 3];
	if (col0 < 0 || col1 < col0 || col1 >= 88 || ofs + 4 + col1 - col0 >= r->shapeDataLength) return 0;
	memset(pixels, 0, sizeof(pixels));
	memset(mask, 0, sizeof(mask));
	for (c = col0; c <= col1; c++) {
		int runOfs = ofs + shape[ofs + 4 + c - col0] + 2;
		int guard = 0;
		if (runOfs < ofs || runOfs >= r->shapeDataLength) return 0;
		for (;;) {
			int word, start, len, k, pixelOffset;
			if (runOfs >= r->shapeDataLength || guard++ > 128) return 0;
			word = shape[runOfs];
			start = word & 255;
			len = (unsigned short)word >> 8;
			if (start == 127) break;
			if (runOfs + 1 >= r->shapeDataLength) return 0;
			pixelOffset = (unsigned short)shape[runOfs + 1];
			for (k = 0; k < len && start + k < 88; k++) {
				int nibble = base + pixelOffset + k;
				unsigned char packed;
				if (nibble < 0 || (nibble >> 1) >= r->mediaTexelsLength) continue;
				packed = r->mediaTexels[nibble >> 1];
				pixels[(start + k) * 88 + c] = (packed >> ((nibble & 1) * 4)) & 15;
				mask[(start + k) * 88 + c] = 255;
			}
			runOfs += 2;
		}
	}
	pal = r->mediaBitShapeOffsets[media * 2 + 1];
	if (pal < 0 || pal + 16 > r->mediaPalettesLength) return 0;
	for (i = 0; i < 256; i++) palette[i] = r->mediaPalettes[pal + (i & 15)];
	id = Hw_allocTexture();
	if (!id) return 0;
	Hw_texture(id, OE_HWTEX_ROWS8, 88, 88, 0,
	           OE_HWSRC(OE_HWSRC_SPRITE, media), pixels, mask, palette);
	hwSprites[media] = id;
	return id;
}

static int DoomHw_SpriteBlend(int mode, int *alpha)
{
	*alpha = 255;
	switch (mode) {
	case 1: *alpha = 64; return OE_HWB_ALPHA;
	case 2: *alpha = 128; return OE_HWB_ALPHA;
	case 3: *alpha = 192; return OE_HWB_ALPHA;
	case 4: *alpha = 64; return OE_HWB_ALPHA;
	case 5: *alpha = 128; return OE_HWB_ALPHA;
	case 6: *alpha = 192; return OE_HWB_ALPHA;
	case 7: return OE_HWB_ADD;
	case 8: return OE_HWB_MULTIPLY;
	default: return OE_HWB_OPAQUE;
	}
}

void DoomHw_BeginFrame(Render_t *r, int x, int y, int z, unsigned int angle)
{
	oeHwScene_t *s;
	short *tiles;
	int i, vx, vy, vw, vh;
	if (!Hw_enabled()) return;
	Hw_beginScene();
	s = Hw_scene();
	s->viewX = x << 16;
	s->viewY = y << 16;
	s->viewZ = z << 16;
	s->angle = (angle & 255) * 4;
	s->floorZ = DOOM_HW_FLOOR_Z << 16;
	s->ceilZ = DOOM_HW_CEILING_Z << 16;
	DoomPort_GetViewportRect(&vx, &vy, &vw, &vh);
	Hw_setRect(vx, vy, vw, vh);
	DoomHw_AddSky(r);
	tiles = Hw_flatTiles();
	for (i = 0; i < 2048; i++) {
		int flat;
		for (flat = 0; flat < r->planeTexturesCnt; flat++)
			if (r->planeTextures[i] == r->mediaPlanes[flat]) break;
		tiles[i] = (short)DoomHw_Flat(r, flat);
	}
}

/* Called from the native renderer after BSP/frustum clipping, with the line's
 * original world-space endpoints. The GPU depth buffer handles surface depth;
 * the game's per-column traversal still controls which map lines get submitted. */
void DoomHw_Line(Render_t *r, Line_t *line)
{
	int tex, s1, s2, blend = OE_HWB_OPAQUE, alpha = 255;
	if (!Hw_inScene() || !line || (line->flags & 0x20000000)) return;
	if (line->flags & DOOM_HW_LINE_SPRITE) {
		int media = line->texture, ofs, col0, col1, reverse;
		tex = DoomHw_SpriteTexture(r, media);
		if (!tex) return;
		ofs = r->mediaBitShapeOffsets[media * 2];
		col0 = r->shapeData[ofs + 2];
		col1 = r->shapeData[ofs + 3];
		s1 = (col0 << 16) / 88;
		s2 = ((col1 + 1) << 16) / 88;
		reverse = line->vert1.z > line->vert2.z;
		if (reverse) { int tmp = s1; s1 = s2; s2 = tmp; }
		blend = DoomHw_SpriteBlend(r->spanMode, &alpha);
		{
			int x2 = line->vert2.x, y2 = line->vert2.y;
			/* Sprite columns cover texel-wide spans; include the final column edge. */
			if (line->vert1.x == line->vert2.x && line->vert1.y != line->vert2.y)
				y2 += line->vert2.y > line->vert1.y ? 1 : -1;
			else if (line->vert1.y == line->vert2.y && line->vert1.x != line->vert2.x)
				x2 += line->vert2.x > line->vert1.x ? 1 : -1;
			Hw_wall(tex, blend, alpha,
			        line->vert1.x << 16, line->vert1.y << 16,
			        x2 << 16, y2 << 16,
			        (DOOM_HW_WALL_HEIGHT - 88) * 65536, DOOM_HW_WALL_HEIGHT << 16, s1, s2, 0, 1 << 16);
		}
		return;
	}
	tex = DoomHw_Texture(r, line->texture);
	if (!tex) return;
	s1 = line->vert1.z << 10;
	s2 = line->vert2.z << 10;
	blend = DoomHw_SpriteBlend(r->spanMode, &alpha);
	Hw_wall(tex, blend, alpha,
	        line->vert1.x << 16, line->vert1.y << 16,
	        line->vert2.x << 16, line->vert2.y << 16,
	        0, DOOM_HW_WALL_HEIGHT << 16, s1, s2, 0, 1 << 16);
}

/* The native renderer has a special point-sprite path which projects the
 * sprite directly and does not pass through Render_drawLines. Recreate that
 * case as a camera-facing world quad so it is present in the GPU scene too. */
void DoomHw_Billboard(Render_t *r, int x, int y, const Line_t *line, int left, int right)
{
	int blend, alpha, tex, s1, s2, bottom;
	int sn = r->viewSin, cs = r->viewCos;
	/* Invert the native view transform, including its 16-unit depth bias. */
	int cx = x * 65536 - 16 * cs;
	int cy = y * 65536 + 16 * sn;

	if (!Hw_inScene()) return;
	if (line->flags & DOOM_HW_LINE_SPRITE) {
		tex = DoomHw_SpriteTexture(r, line->texture);
		s1 = (left + 32) * 65536 / 88;
		s2 = (right + 33) * 65536 / 88;
		bottom = (DOOM_HW_WALL_HEIGHT - 88) * 65536;
	} else {
		tex = DoomHw_Texture(r, line->texture);
		s1 = 0;
		s2 = 65536;
		bottom = 0;
	}
	blend = DoomHw_SpriteBlend(r->spanMode, &alpha);
	Hw_wall(tex, blend, alpha, cx + left * sn, cy + left * cs,
	        cx + (right + 1) * sn, cy + (right + 1) * cs, bottom,
	        DOOM_HW_WALL_HEIGHT << 16, s1, s2, 0, 65536);
}

void DoomHw_EndFrame(void)
{
	if (Hw_inScene()) Hw_endScene();
}
