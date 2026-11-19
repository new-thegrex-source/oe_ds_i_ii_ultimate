#include <stdio.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#undef NDEBUG
#include <assert.h>
#include "../src/renderer/tr_oe_raster.c"
typedef struct { unsigned char *pBmp;int nPitch; } IDIB;
typedef struct Render {
 uint16_t *curPalette,*framebuffer;uint8_t *texels,*curTexels;IDIB *dib,*fbDib;
 int viewMatrix[5],viewPlane[5],viewW,viewH,width,height,viewZ,viewX,viewY,floorZ,ceilZ,effFloor,effCeil;
 int clipX0,clipY0,clipX1,clipY1,clipX2,clipY2,halfH,centerY,ceilFlat,floorFlat,ceilUniform,floorUniform;
 uint16_t *flatTile[2048],*ceilTiles[1024],*floorTiles[1024];
} Render;
typedef struct { void *draw;Render *render; } SpanDrawer;
static int rmul(int a,int b) { return (int)((unsigned)a*(unsigned)b); }
static int rshl(int a,int n) { return (int)((unsigned)a<<n); }
static int Render_pitch(Render *r) { return r->dib->nPitch/2; }
static uint16_t *Render_viewPixel(Render *r,int x,int y) { return r->framebuffer+r->dib->nPitch/2*y+x; }
#define SPAN_SETUP(rv)                                              \
	Render *r = (rv);                                               \
	const uint16_t *pal = r->curPalette;                            \
	const uint8_t *texels = r->texels;                              \
	int stride = Render_pitch(r);                                   \
	uint16_t *dst = Render_viewPixel(r, x, y)

#define SPAN_TEXEL() pal[texels[(int32_t)(u >> 12)]]

/* 0x00029834 blend 0: plain copy (unrolled 8x in the original) */
void Ref_Span_drawNormal(void *rv, int x, int y, long long u, int du, int n)
{
	SPAN_SETUP(rv);

	while (--n >= 0) {
		*dst = SPAN_TEXEL();
		u += du;
		dst += stride;
	}
}

/* 0x000299e8 blends 7..10: saturating add (palette pre-scaled by 1, 3/4,
 * 1/2, 1/4 and with each channel's low bit cleared). The carries are smeared
 * back down into their channel. */
void Ref_Span_drawAdditive(void *rv, int x, int y, long long u, int du, int n)
{
	SPAN_SETUP(rv);

	while (--n >= 0) {
		uint32_t sum = (uint32_t)SPAN_TEXEL() + (*dst & 0xfffff7deu);
		uint32_t carry = sum & 0x10820;
		*dst = (uint16_t)((sum & 0xfffff7deu) | (carry >> 1) | (carry >> 2) | (carry >> 3));
		u += du;
		dst += stride;
	}
}

/* 0x00029a80 blend 3: dst &= colour */
void Ref_Span_drawAnd(void *rv, int x, int y, long long u, int du, int n)
{
	SPAN_SETUP(rv);

	while (--n >= 0) {
		*dst = (uint16_t)(SPAN_TEXEL() & *dst);
		u += du;
		dst += stride;
	}
}

/* 0x00029af8 blend 4: 3/4 screen + 1/4 texture (palette pre-scaled to 1/4) */
void Ref_Span_drawBlend75(void *rv, int x, int y, long long u, int du, int n)
{
	SPAN_SETUP(rv);

	while (--n >= 0) {
		uint32_t d = *dst;
		*dst = (uint16_t)(SPAN_TEXEL() + ((d >> 1) & 0xfbef) + ((d >> 2) & 0xf9e7));
		u += du;
		dst += stride;
	}
}

/* 0x00029b84 blend 5: 1/2 screen + 1/2 texture (palette pre-scaled to 1/2) */
void Ref_Span_drawBlend50(void *rv, int x, int y, long long u, int du, int n)
{
	SPAN_SETUP(rv);

	while (--n >= 0) {
		*dst = (uint16_t)(SPAN_TEXEL() + ((*dst >> 1) & 0xfbef));
		u += du;
		dst += stride;
	}
}

/* 0x00029c04 blend 6: 1/4 screen + 3/4 texture (palette pre-scaled to 3/4) */
void Ref_Span_drawBlend25(void *rv, int x, int y, long long u, int du, int n)
{
	SPAN_SETUP(rv);

	while (--n >= 0) {
		*dst = (uint16_t)(SPAN_TEXEL() + ((*dst >> 2) & 0xf9e7));
		u += du;
		dst += stride;
	}
}

/* 0x00029c8c blend 0xf: per-channel multiply */
void Ref_Span_drawMultiply(void *rv, int x, int y, long long u, int du, int n)
{
	SPAN_SETUP(rv);

	while (--n >= 0) {
		uint32_t d = *dst;
		uint32_t s = SPAN_TEXEL();
		uint32_t blue = ((s & 0x1f) * (d & 0x1f)) >> 5;
		uint32_t red = ((s >> 11) * (d >> 11) * 0x40) & 0xf800;
		uint32_t green = ((((s & 0x7ff) >> 5) * ((d & 0x7ff) >> 5)) >> 1) & 0x7e0;
		*dst = (uint16_t)(blue | red | green);
		u += du;
		dst += stride;
	}
}

/* 0x00029d38 blend 2: dst |= colour */
void Ref_Span_drawOr(void *rv, int x, int y, long long u, int du, int n)
{
	SPAN_SETUP(rv);

	while (--n >= 0) {
		*dst = (uint16_t)(SPAN_TEXEL() | *dst);
		u += du;
		dst += stride;
	}
}

/* 0x00029db0 blend 0xc: desaturate (and darken) what is already on screen;
 * the texture is not read and u is not stepped. */
void Ref_Span_drawGray(void *rv, int x, int y, long long u, int du, int n)
{
	SPAN_SETUP(rv);
	(void)pal;
	(void)texels;

	while (--n >= 0) {
		uint32_t c = *dst;
		int g = (int)((c >> 11) * 2 + ((c & 0x7ff) >> 5) + (c & 0x1f) * 2) / 6;
		g = (int8_t)g;
		*dst = (uint16_t)((((uint32_t)g >> 1) << 11) | ((uint32_t)g << 5) | (uint32_t)(g >> 1));
		dst += stride;
	}
}

/* 0x00029e0c blend 0xff and the r_noTexture debug switch: draw nothing */
void Ref_Span_drawNone(void *r, int x, int y, long long u, int du, int n)
{
	(void)r; (void)x; (void)y; (void)u; (void)du; (void)n;
}

/* 0x00029e10 blend 0xb: saturating subtract (palette with each channel's low
 * bit cleared). Borrow guard bits 0x10820 are set above each channel; a
 * channel whose guard bit was consumed is cleared. */
void Ref_Span_drawSubtract(void *rv, int x, int y, long long u, int du, int n)
{
	SPAN_SETUP(rv);

	while (--n >= 0) {
		int32_t diff = (int32_t)(((uint32_t)*dst | 0x10820) - SPAN_TEXEL());
		int32_t keep = diff | (int32_t)0xfffef7df;
		*dst = (uint16_t)((keep >> 1) & diff & (keep >> 2) & (keep >> 3) & 0xf7de);
		u += du;
		dst += stride;
	}
}

/* 0x00029ea8 blend 1: dst ^= colour */
void Ref_Span_drawXor(void *rv, int x, int y, long long u, int du, int n)
{
	SPAN_SETUP(rv);

	while (--n >= 0) {
		*dst = (uint16_t)(SPAN_TEXEL() ^ *dst);
		u += du;
		dst += stride;
	}
}

/* 0x00014790 One horizontal run of floor/ceiling. `tex` is the 32x32 tile map
 * of 64x64 RGB565 flats (uint16_t *[1024]); u/v are world 16.16 positions.
 * perTile = 0 means the whole plane uses one flat (tex[0]). */
void Ref_Render_drawFlatSpan(Render *render, int x, int y, void *tex, int u, int v, int du, int dv, int count, int perTile)
{
	uint16_t *const *tiles = (uint16_t *const *)tex;
	uint16_t *dst = Render_viewPixel(render, x, y);
	const uint16_t *flat = NULL;

	if (perTile == 0)
		flat = tiles[0];
	while (--count >= 0) {
		if (perTile != 0)
			flat = tiles[(((uint32_t)u & 0x7ffffff) >> 22) + (((uint32_t)v >> 17) & 0x3e0)];
		*dst++ = flat[(((uint32_t)u & 0x3fffff) >> 16) + (((uint32_t)v >> 10) & 0xfc0)];
		u += du;
		v += dv;
	}
}

/* 0x00026510 Perspective-correct floor (row below the horizon) or ceiling
 * row: distance from the row's offset to the horizon and the plane height,
 * then the world step per pixel from the view matrix. */
void Ref_Render_drawFlatRow(Render *render, int x, int y, void *tex, int width, int perTile)
{
	int sinA = render->viewMatrix[3];
	int cosA = render->viewMatrix[4];
	int viewW = render->viewW;
	int y2 = y * 2;
	int rows, dz, dist, k, du, dv, center;

	if (y2 < render->viewH) { /* ceiling */
		rows = render->viewH - y2;
		dz = render->ceilZ - render->viewZ;
	} else { /* floor */
		rows = y2 - render->viewH;
		dz = render->viewZ - render->floorZ;
	}
	dist = rmul(rmul(viewW, dz), 8) / (rows + 1);
	k = rshl(dist, 19) / rshl(viewW, 5);
	du = rmul(k >> 8, sinA >> 8);
	dv = rmul(k >> 8, cosA >> 8);
	center = x * 2 - viewW + 1;

	Ref_Render_drawFlatSpan(render, (x * 2) >> 1, y2 >> 1, tex,
	                    (rmul(du, center) >> 1) + (rmul(cosA, dist) >> 3) + rshl(render->viewX, 16),
	                    (rmul(dv, center) >> 1) + (rmul(-sinA, dist) >> 3) + rshl(render->viewY, 16),
	                    du, dv, width, perTile);
}

/* 0x0000bf80 Fill the view: ceiling rows down to the horizon, then floor rows.
 * A flat flag (Render.ceilFlat/floorFlat) means one texture for the plane. */
void Ref_Render_drawFloorCeiling(Render *render)
{
	int y = render->clipY0;
	int x = render->clipX0;
	int width = render->clipX1 - x;
	int yEnd = render->clipY1 - y;
	uint16_t **ceil = &render->flatTile[0x400];
	uint16_t **floor = &render->flatTile[0];

	for (; y < render->halfH; y++)
		Ref_Render_drawFlatRow(render, x, y, ceil, width, render->ceilFlat == 0);
	for (; y < yEnd; y++)
		Ref_Render_drawFlatRow(render, x, y, floor, width, render->floorFlat == 0);
}


int main(void) {
 uint16_t a[64*64],b[64*64],pal[256],flatPixels[8][4096];uint8_t tex[4096];int i,n,m;
 Render r={0};IDIB dib={0};SpanDrawer drawer={0};unsigned seed=91;
 r.curPalette=pal;r.texels=r.curTexels=tex;r.dib=r.fbDib=&dib;dib.nPitch=128;drawer.render=&r;
 for(n=0;n<200;n++) {
  for(i=0;i<4096;i++) { seed=seed*1664525+1013904223;tex[i]=(uint8_t)seed;{ int t;for(t=0;t<8;t++)flatPixels[t][i]=(uint16_t)(seed+t*1023); } }
  for(i=0;i<256;i++) { seed=seed*1664525+1013904223;pal[i]=(uint16_t)seed; }
  for(i=0;i<4096;i++) { seed=seed*1664525+1013904223;a[i]=b[i]=(uint16_t)seed; }
  r.framebuffer=a;
  Ref_Span_drawNormal(&r,3,2,12288,891,40);
  { oeSpan_t c={1,0,64,40,12288,0,891,4096};R_OE_Span(&c,b+2*64+3,tex,pal); }
  assert(!memcmp(a,b,sizeof(a)));
  for(i=0;i<4096;i++) { seed=seed*1664525+1013904223;a[i]=b[i]=(uint16_t)seed; }
  r.framebuffer=a;
  Ref_Span_drawAdditive(&r,3,2,12288,891,40);
  { oeSpan_t c={1,1,64,40,12288,0,891,4096};R_OE_Span(&c,b+2*64+3,tex,pal); }
  assert(!memcmp(a,b,sizeof(a)));
  for(i=0;i<4096;i++) { seed=seed*1664525+1013904223;a[i]=b[i]=(uint16_t)seed; }
  r.framebuffer=a;
  Ref_Span_drawAnd(&r,3,2,12288,891,40);
  { oeSpan_t c={1,2,64,40,12288,0,891,4096};R_OE_Span(&c,b+2*64+3,tex,pal); }
  assert(!memcmp(a,b,sizeof(a)));
  for(i=0;i<4096;i++) { seed=seed*1664525+1013904223;a[i]=b[i]=(uint16_t)seed; }
  r.framebuffer=a;
  Ref_Span_drawBlend75(&r,3,2,12288,891,40);
  { oeSpan_t c={1,3,64,40,12288,0,891,4096};R_OE_Span(&c,b+2*64+3,tex,pal); }
  assert(!memcmp(a,b,sizeof(a)));
  for(i=0;i<4096;i++) { seed=seed*1664525+1013904223;a[i]=b[i]=(uint16_t)seed; }
  r.framebuffer=a;
  Ref_Span_drawBlend50(&r,3,2,12288,891,40);
  { oeSpan_t c={1,4,64,40,12288,0,891,4096};R_OE_Span(&c,b+2*64+3,tex,pal); }
  assert(!memcmp(a,b,sizeof(a)));
  for(i=0;i<4096;i++) { seed=seed*1664525+1013904223;a[i]=b[i]=(uint16_t)seed; }
  r.framebuffer=a;
  Ref_Span_drawBlend25(&r,3,2,12288,891,40);
  { oeSpan_t c={1,5,64,40,12288,0,891,4096};R_OE_Span(&c,b+2*64+3,tex,pal); }
  assert(!memcmp(a,b,sizeof(a)));
  for(i=0;i<4096;i++) { seed=seed*1664525+1013904223;a[i]=b[i]=(uint16_t)seed; }
  r.framebuffer=a;
  Ref_Span_drawMultiply(&r,3,2,12288,891,40);
  { oeSpan_t c={1,6,64,40,12288,0,891,4096};R_OE_Span(&c,b+2*64+3,tex,pal); }
  assert(!memcmp(a,b,sizeof(a)));
  for(i=0;i<4096;i++) { seed=seed*1664525+1013904223;a[i]=b[i]=(uint16_t)seed; }
  r.framebuffer=a;
  Ref_Span_drawOr(&r,3,2,12288,891,40);
  { oeSpan_t c={1,7,64,40,12288,0,891,4096};R_OE_Span(&c,b+2*64+3,tex,pal); }
  assert(!memcmp(a,b,sizeof(a)));
  for(i=0;i<4096;i++) { seed=seed*1664525+1013904223;a[i]=b[i]=(uint16_t)seed; }
  r.framebuffer=a;
  Ref_Span_drawGray(&r,3,2,12288,891,40);
  { oeSpan_t c={1,8,64,40,12288,0,891,4096};R_OE_Span(&c,b+2*64+3,tex,pal); }
  assert(!memcmp(a,b,sizeof(a)));
  for(i=0;i<4096;i++) { seed=seed*1664525+1013904223;a[i]=b[i]=(uint16_t)seed; }
  r.framebuffer=a;
  Ref_Span_drawSubtract(&r,3,2,12288,891,40);
  { oeSpan_t c={1,9,64,40,12288,0,891,4096};R_OE_Span(&c,b+2*64+3,tex,pal); }
  assert(!memcmp(a,b,sizeof(a)));
  for(i=0;i<4096;i++) { seed=seed*1664525+1013904223;a[i]=b[i]=(uint16_t)seed; }
  r.framebuffer=a;
  Ref_Span_drawXor(&r,3,2,12288,891,40);
  { oeSpan_t c={1,10,64,40,12288,0,891,4096};R_OE_Span(&c,b+2*64+3,tex,pal); }
  assert(!memcmp(a,b,sizeof(a)));

  for(i=0;i<2048;i++)r.flatTile[i]=flatPixels[i%8];
  for(i=0;i<1024;i++)r.ceilTiles[i]=r.floorTiles[i]=flatPixels[i%8];
  r.viewW=r.width=48;r.viewH=r.height=40;r.viewX=123;r.viewY=712;r.viewZ=32;
  r.floorZ=r.effFloor=0;r.ceilZ=r.effCeil=64;r.viewMatrix[3]=r.viewPlane[3]=512;r.viewMatrix[4]=r.viewPlane[4]=1024;
  for(m=0;m<2;m++) {
   const uint16_t *tiles[1024];oeFlat_t c={64,3,0,40,40,48,40,123,712,32,0,64,512,1024,m};
   for(i=0;i<1024;i++)tiles[i]=flatPixels[i%8];
   memset(a,0,sizeof(a));memset(b,0,sizeof(b));r.framebuffer=a;
   for(i=0;i<40;i++)Ref_Render_drawFlatRow(&r,3,i,(void *)tiles,40,m);
   R_OE_Flat(&c,b+3,tiles);assert(!memcmp(a,b,sizeof(a)));
  }
 }
 puts("Span blend modes and floor perspective match original");return 0;
}
