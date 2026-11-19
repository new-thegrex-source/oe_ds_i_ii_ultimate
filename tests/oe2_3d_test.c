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
/* First destination pixel and the row stride in pixels. */
static inline uint16_t *span_dest(Render *r, int x, int y, int *stride)
{
	*stride = r->fbDib->nPitch >> 1;
	return r->framebuffer + rmul(*stride, y) + x;
}

/* 0x000403c4 */
void Ref_Span_drawAdditive(void *drawer, int x, int y, int u, int du, int n)
{
	Render *r = ((SpanDrawer *)drawer)->render;
	const uint8_t *tex = r->curTexels;
	const uint16_t *pal = r->curPalette;
	int stride;
	uint16_t *dst = span_dest(r, x, y, &stride);

	while (--n >= 0) {
		/* drop each channel's low bit, add, then smear the carries back
		 * down into their channel to saturate */
		uint32_t sum = (uint32_t)(*dst & ~0x821u) + pal[tex[u >> 12]];
		uint32_t carry = sum & 0x10820;
		u += du;
		sum = (sum & ~0x821u) | (carry >> 1) | (carry >> 2) | (carry >> 3);
		*dst = (uint16_t)sum;
		dst += stride;
	}
}

/* 0x00040464 */
void Ref_Span_drawMultiply(void *drawer, int x, int y, int u, int du, int n)
{
	Render *r = ((SpanDrawer *)drawer)->render;
	const uint8_t *tex = r->curTexels;
	const uint16_t *pal = r->curPalette;
	int stride;
	uint16_t *dst = span_dest(r, x, y, &stride);

	while (--n >= 0) {
		uint32_t d = *dst;
		uint32_t s = pal[tex[u >> 12]];
		uint32_t red = ((s >> 11) * (d >> 11) << 6) & 0xf800;
		uint32_t green = (((s >> 5) & 0x3f) * ((d >> 5) & 0x3f) >> 1) & 0x7e0;
		uint32_t blue = ((s & 0x1f) * (d & 0x1f)) >> 5;
		u += du;
		*dst = (uint16_t)(red | green | blue);
		dst += stride;
	}
}

/* 0x00040524 */
void Ref_Span_drawNone(void *drawer, int x, int y, int u, int du, int n)
{
	(void)drawer; (void)x; (void)y; (void)u; (void)du; (void)n;
}

/* 0x00040528 (unrolled 8x in the original) */
void Ref_Span_drawNormal(void *drawer, int x, int y, int u, int du, int n)
{
	Render *r = ((SpanDrawer *)drawer)->render;
	const uint8_t *tex = r->curTexels;
	const uint16_t *pal = r->curPalette;
	int stride;
	uint16_t *dst = span_dest(r, x, y, &stride);

	while (--n >= 0) {
		*dst = pal[tex[u >> 12]];
		u += du;
		dst += stride;
	}
}

/* 0x00040668 desaturate (and darken) what is already on screen; the texture
 * is not read and u is not advanced */
void Ref_Span_drawGray(void *drawer, int x, int y, int u, int du, int n)
{
	Render *r = ((SpanDrawer *)drawer)->render;
	int stride;
	uint16_t *dst = span_dest(r, x, y, &stride);

	while (--n >= 0) {
		uint32_t c = *dst;
		int gray = (int)(((c >> 5) & 0x3f) + ((c >> 11) << 1) + ((c & 0x1f) << 1)) / 6;
		gray = (int8_t)gray;
		*dst = (uint16_t)(((gray & ~1) << 10) | (gray << 5) | (gray >> 1));
		dst += stride;
	}
}

/* 0x000406f0 dst*3/4 + palette (palette pre-scaled to 1/4) */
void Ref_Span_drawBlend75(void *drawer, int x, int y, int u, int du, int n)
{
	Render *r = ((SpanDrawer *)drawer)->render;
	const uint8_t *tex = r->curTexels;
	const uint16_t *pal = r->curPalette;
	int stride;
	uint16_t *dst = span_dest(r, x, y, &stride);

	while (--n >= 0) {
		uint32_t d = *dst;
		uint32_t v = ((d & ~0x820u) >> 1) + ((d & ~0x1860u) >> 2);
		v += pal[tex[u >> 12]];
		u += du;
		*dst = (uint16_t)v;
		dst += stride;
	}
}

/* 0x0004077c dst/2 + palette (palette pre-scaled to 1/2) */
void Ref_Span_drawBlend50(void *drawer, int x, int y, int u, int du, int n)
{
	Render *r = ((SpanDrawer *)drawer)->render;
	const uint8_t *tex = r->curTexels;
	const uint16_t *pal = r->curPalette;
	int stride;
	uint16_t *dst = span_dest(r, x, y, &stride);

	while (--n >= 0) {
		uint32_t v = pal[tex[u >> 12]] + ((*dst & ~0x820u) >> 1);
		u += du;
		*dst = (uint16_t)v;
		dst += stride;
	}
}

/* 0x000407f8 dst/4 + palette (palette pre-scaled to 3/4) */
void Ref_Span_drawBlend25(void *drawer, int x, int y, int u, int du, int n)
{
	Render *r = ((SpanDrawer *)drawer)->render;
	const uint8_t *tex = r->curTexels;
	const uint16_t *pal = r->curPalette;
	int stride;
	uint16_t *dst = span_dest(r, x, y, &stride);

	while (--n >= 0) {
		uint32_t v = pal[tex[u >> 12]] + ((*dst & ~0x1860u) >> 2);
		u += du;
		*dst = (uint16_t)v;
		dst += stride;
	}
}

/* 0x0001f00c One horizontal row of floor/ceiling. tex is the 32x32 tile
 * map of 64x64 RGB565 flats (uint16_t *[1024]); u/v are world 16.16.
 * perTile=0 means the whole plane uses one flat (tex[0]). */
void Ref_Render_drawFlatSpan(Render *render, int x, int y, void *tex, int u, int v, int du, int dv, int count, int perTile)
{
	uint16_t *const *tiles = (uint16_t *const *)tex;
	uint16_t *dst = render->framebuffer + rmul(render->fbDib->nPitch >> 1, y) + x;
	uint32_t uu = (uint32_t)u, vv = (uint32_t)v;

	if (perTile == 0) {
		const uint16_t *flat = tiles[0];
		while (--count >= 0) {
			*dst++ = flat[((vv >> 10) & 0xfc0) + ((uu & 0x3fffff) >> 16)];
			uu += (uint32_t)du;
			vv += (uint32_t)dv;
		}
	} else {
		while (--count >= 0) {
			const uint16_t *flat = tiles[((vv >> 17) & 0x3e0) + ((uu & 0x7ffffff) >> 22)];
			*dst++ = flat[((vv >> 10) & 0xfc0) + ((uu & 0x3fffff) >> 16)];
			uu += (uint32_t)du;
			vv += (uint32_t)dv;
		}
	}
}

/* 0x0003b79c Perspective-correct floor (y >= height/2) or ceiling row. */
void Ref_Render_drawFlatRow(Render *render, int x, int y, void *tex64, int width, int mode)
{
	int vx16 = rshl(render->viewX, 16);
	int vy16 = rshl(render->viewY, 16);
	int y2 = y * 2;
	int x2 = x * 2;
	int viewW = render->width;
	int sinA = render->viewPlane[3];
	int cosA = render->viewPlane[4];
	int dz, rows, dist, k, du, dv, center;

	if (render->height <= y2) { /* floor */
		dz = render->viewZ - render->effFloor;
		rows = y2 - render->height;
	} else { /* ceiling */
		dz = render->effCeil - render->viewZ;
		rows = render->height - y2;
	}
	/* distance to the row on the plane, then per-pixel world step */
	dist = rmul(viewW, rshl(dz, 3)) / (rows + 1);
	k = rshl(dist, 19) / rshl(viewW, 5);
	dv = rmul(k >> 8, cosA >> 8);
	du = rmul(sinA >> 8, k >> 8);
	center = x2 - viewW + 1;

	Ref_Render_drawFlatSpan(render, x2 >> 1, y2 >> 1, tex64,
	                    vx16 + (rmul(cosA, dist) >> 3) + (rmul(du, center) >> 1),
	                    vy16 + (rmul(-sinA, dist) >> 3) + (rmul(dv, center) >> 1),
	                    du, dv, width, mode);
}

/* 0x000119c4 Fill the view with ceiling rows (above centerY) then floor rows. */
void Ref_Render_drawFloorCeiling(Render *render)
{
	int x = render->clipX1;
	int y = render->clipY1;
	int width = render->clipX2 - x;
	int yEnd = render->clipY2 - y;

	for (; y < render->centerY; y++)
		Ref_Render_drawFlatRow(render, x, y, render->ceilTiles, width, render->ceilUniform == 0);
	for (; y < yEnd; y++)
		Ref_Render_drawFlatRow(render, x, y, render->floorTiles, width, render->floorUniform == 0);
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
  Ref_Span_drawNormal(&drawer,3,2,12288,891,40);
  { oeSpan_t c={2,0,64,40,12288,0,891,4096};R_OE_Span(&c,b+2*64+3,tex,pal); }
  assert(!memcmp(a,b,sizeof(a)));
  for(i=0;i<4096;i++) { seed=seed*1664525+1013904223;a[i]=b[i]=(uint16_t)seed; }
  r.framebuffer=a;
  Ref_Span_drawAdditive(&drawer,3,2,12288,891,40);
  { oeSpan_t c={2,1,64,40,12288,0,891,4096};R_OE_Span(&c,b+2*64+3,tex,pal); }
  assert(!memcmp(a,b,sizeof(a)));
  for(i=0;i<4096;i++) { seed=seed*1664525+1013904223;a[i]=b[i]=(uint16_t)seed; }
  r.framebuffer=a;
  Ref_Span_drawBlend75(&drawer,3,2,12288,891,40);
  { oeSpan_t c={2,3,64,40,12288,0,891,4096};R_OE_Span(&c,b+2*64+3,tex,pal); }
  assert(!memcmp(a,b,sizeof(a)));
  for(i=0;i<4096;i++) { seed=seed*1664525+1013904223;a[i]=b[i]=(uint16_t)seed; }
  r.framebuffer=a;
  Ref_Span_drawBlend50(&drawer,3,2,12288,891,40);
  { oeSpan_t c={2,4,64,40,12288,0,891,4096};R_OE_Span(&c,b+2*64+3,tex,pal); }
  assert(!memcmp(a,b,sizeof(a)));
  for(i=0;i<4096;i++) { seed=seed*1664525+1013904223;a[i]=b[i]=(uint16_t)seed; }
  r.framebuffer=a;
  Ref_Span_drawBlend25(&drawer,3,2,12288,891,40);
  { oeSpan_t c={2,5,64,40,12288,0,891,4096};R_OE_Span(&c,b+2*64+3,tex,pal); }
  assert(!memcmp(a,b,sizeof(a)));
  for(i=0;i<4096;i++) { seed=seed*1664525+1013904223;a[i]=b[i]=(uint16_t)seed; }
  r.framebuffer=a;
  Ref_Span_drawMultiply(&drawer,3,2,12288,891,40);
  { oeSpan_t c={2,6,64,40,12288,0,891,4096};R_OE_Span(&c,b+2*64+3,tex,pal); }
  assert(!memcmp(a,b,sizeof(a)));
  for(i=0;i<4096;i++) { seed=seed*1664525+1013904223;a[i]=b[i]=(uint16_t)seed; }
  r.framebuffer=a;
  Ref_Span_drawGray(&drawer,3,2,12288,891,40);
  { oeSpan_t c={2,8,64,40,12288,0,891,4096};R_OE_Span(&c,b+2*64+3,tex,pal); }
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
