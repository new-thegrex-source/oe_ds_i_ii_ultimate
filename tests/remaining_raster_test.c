#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <string.h>
#undef NDEBUG
#include <assert.h>
#include "../src/renderer/tr_oe_raster.c"
#include "../src/renderer/tr_oe_palette.c"
typedef unsigned NativeColor;
typedef struct { unsigned short *px;int width,height,pitch,scale; } IBitmap;
typedef struct { int x,y,dx,dy; } AEERect;
typedef struct { int sx,sy,ex,ey; } AEELine;
typedef struct { int cx,cy,r; } AEECircle;
typedef struct { IBitmap *dst;NativeColor color,fillColor,background;int fill;AEERect clip;int tx,ty; } IGraphics;
enum { SUCCESS=0,EFAILED=1 };
static void put_span(IBitmap *b, int x, int y, int w, uint16_t c)
{
	int s = b->scale, i, r;
	for (r = 0; r < s; r++) {
		uint16_t *p = b->px + (y * s + r) * b->pitch + x * s;
		for (i = 0; i < w * s; i++)
			p[i] = c;
	}
}

static void Ref_g_pixel(IGraphics *g, int x, int y, NativeColor c)
{
	if (x < g->clip.x || y < g->clip.y || x >= g->clip.x + g->clip.dx || y >= g->clip.y + g->clip.dy)
		return;
	if (x < 0 || y < 0 || x >= g->dst->width || y >= g->dst->height)
		return;
	put_span(g->dst, x, y, 1, (uint16_t)c);
}

static void Ref_g_hspan(IGraphics *g, int x0, int x1, int y, NativeColor c)
{
	int cx0 = g->clip.x, cx1 = g->clip.x + g->clip.dx - 1;
	if (y < g->clip.y || y >= g->clip.y + g->clip.dy || y < 0 || y >= g->dst->height)
		return;
	if (cx0 < 0) cx0 = 0;
	if (cx1 > g->dst->width - 1) cx1 = g->dst->width - 1;
	if (x0 < cx0) x0 = cx0;
	if (x1 > cx1) x1 = cx1;
	if (x0 <= x1)
		put_span(g->dst, x0, y, x1 - x0 + 1, (uint16_t)c);
}

int Ref_IGRAPHICS_DrawLine(IGraphics *g, const AEELine *ln)
{
	int x0 = ln->sx + g->tx, y0 = ln->sy + g->ty, x1 = ln->ex + g->tx, y1 = ln->ey + g->ty;
	int dx = abs(x1 - x0), sx = x0 < x1 ? 1 : -1;
	int dy = -abs(y1 - y0), sy = y0 < y1 ? 1 : -1;
	int err = dx + dy;
	if (!g->dst)
		return EFAILED;
	for (;;) {
		Ref_g_pixel(g, x0, y0, g->color);
		if (x0 == x1 && y0 == y1)
			break;
		int e2 = 2 * err;
		if (e2 >= dy) { err += dy; x0 += sx; }
		if (e2 <= dx) { err += dx; y0 += sy; }
	}
	return SUCCESS;
}

int Ref_IGRAPHICS_DrawRect(IGraphics *g, const AEERect *rc)
{
	int x = rc->x + g->tx, y = rc->y + g->ty, w = rc->dx, h = rc->dy;
	if (!g->dst || w <= 0 || h <= 0)
		return SUCCESS;
	if (g->fill)
		for (int j = y + 1; j < y + h - 1; j++)
			Ref_g_hspan(g, x + 1, x + w - 2, j, g->fillColor);
	Ref_g_hspan(g, x, x + w - 1, y, g->color);
	Ref_g_hspan(g, x, x + w - 1, y + h - 1, g->color);
	for (int j = y; j < y + h; j++) {
		Ref_g_pixel(g, x, j, g->color);
		Ref_g_pixel(g, x + w - 1, j, g->color);
	}
	return SUCCESS;
}

int Ref_IGRAPHICS_DrawCircle(IGraphics *g, const AEECircle *c)
{
	int cx = c->cx + g->tx, cy = c->cy + g->ty, r = c->r;
	int x = r, y = 0, err = 1 - r;
	if (!g->dst || r < 0)
		return SUCCESS;
	while (x >= y) {
		if (g->fill) {
			Ref_g_hspan(g, cx - x, cx + x, cy + y, g->fillColor);
			Ref_g_hspan(g, cx - x, cx + x, cy - y, g->fillColor);
			Ref_g_hspan(g, cx - y, cx + y, cy + x, g->fillColor);
			Ref_g_hspan(g, cx - y, cx + y, cy - x, g->fillColor);
		}
		Ref_g_pixel(g, cx + x, cy + y, g->color); Ref_g_pixel(g, cx - x, cy + y, g->color);
		Ref_g_pixel(g, cx + x, cy - y, g->color); Ref_g_pixel(g, cx - x, cy - y, g->color);
		Ref_g_pixel(g, cx + y, cy + x, g->color); Ref_g_pixel(g, cx - y, cy + x, g->color);
		Ref_g_pixel(g, cx + y, cy - x, g->color); Ref_g_pixel(g, cx - y, cy - x, g->color);
		y++;
		if (err < 0) {
			err += 2 * y + 1;
		} else {
			x--;
			err += 2 * (y - x) + 1;
		}
	}
	return SUCCESS;
}

int Ref_IGRAPHICS_ClearRect(IGraphics *g, const AEERect *rc)
{
	int x = rc->x + g->tx, y = rc->y + g->ty;
	if (!g->dst)
		return EFAILED;
	for (int j = y; j < y + rc->dy; j++)
		Ref_g_hspan(g, x, x + rc->dx - 1, j, g->background);
	return SUCCESS;
}

int main(void) {
 uint16_t a[8192],b[8192],pal[256],wide[8192];uint8_t bytes[8192];int n,i,scale,op,bpp;unsigned seed=42;
 for(scale=1;scale<=4;scale++)for(op=5;op<=8;op++)for(n=0;n<1000;n++) {
  IBitmap dst={a,17,13,20*scale,scale};IGraphics g={0};oeRaster_t c={0};AEERect rc={n%29-6,n%23-5,n%19,n%17};AEELine ln={rc.x,rc.y,n%24-3,n%22-4};AEECircle circle={rc.x,rc.y,n%12};
  for(i=0;i<8192;i++){seed=seed*1664525+1013904223;a[i]=b[i]=(uint16_t)seed;}
  g.dst=&dst;g.clip.x=n%4;g.clip.y=n%3;g.clip.dx=15;g.clip.dy=11;g.tx=2;g.ty=-1;g.color=0xf123;g.fillColor=0x7182;g.background=0x9324;g.fill=n%2;
  c.operation=op;c.dstW=17;c.dstH=13;c.dstPitch=dst.pitch;c.dstScale=scale;c.dx=rc.x+2;c.dy=rc.y-1;c.w=rc.dx;c.h=rc.dy;c.clipX=g.clip.x;c.clipY=g.clip.y;c.clipW=g.clip.dx;c.clipH=g.clip.dy;c.color=op==8?g.background:g.color;c.fill=g.fill;c.fillColor=g.fillColor;
  switch(op){case 5:Ref_IGRAPHICS_DrawLine(&g,&ln);c.sx=ln.ex+2;c.sy=ln.ey-1;break;case 6:Ref_IGRAPHICS_DrawRect(&g,&rc);break;case 7:Ref_IGRAPHICS_DrawCircle(&g,&circle);c.w=circle.r;break;case 8:Ref_IGRAPHICS_ClearRect(&g,&rc);break;}
  R_OE_Raster(&c,b,NULL);assert(!memcmp(a,b,sizeof(a)));
 }
 for(n=0;n<256;n++){
  oeRaster_t c={0};c.operation=3;c.dstW=32;c.dstH=16;c.dstPitch=40;c.dstScale=1;c.w=32;c.h=16;c.color=n;
  for(i=0;i<8192;i++){seed=seed*1664525+1013904223;a[i]=b[i]=(uint16_t)seed;}
  R_OE_Raster(&c,b,NULL);
  for(i=0;i<16;i++){int x;for(x=0;x<32;x++){unsigned v=a[i*40+x],r=v>>11,g=(v>>5)&63,z=v&31;r=r>(unsigned)n/8?n/8:r;g=g>(unsigned)n/4?n/4:g;z=z>(unsigned)n/8?n/8:z;a[i*40+x]=(uint16_t)((r<<11)|(g<<5)|z);}}
  assert(!memcmp(a,b,sizeof(a)));
  c.operation=OE_RASTER_TINT;R_OE_Raster(&c,b,NULL);
  for(i=0;i<16;i++){int x;for(x=0;x<32;x++){unsigned v=a[i*40+x],r=(v>>11)+10,g=(v>>5)&63,z=(v&31)+14;if(r>31)r=31;if(z>31)z=31;a[i*40+x]=(uint16_t)((r<<11)|(g<<5)|z);}}
  assert(!memcmp(a,b,sizeof(a)));
 }
 for(i=0;i<256;i++)pal[i]=(uint16_t)(i*91);
 for(i=0;i<8192;i++)bytes[i]=(uint8_t)(i*47);
 for(bpp=4;bpp<=8;bpp+=4)for(n=0;n<5;n++) {
  oeConvert_t c={0};c.mode=n;c.count=128;c.width=16;c.height=8;c.srcPitch=20;c.dstPitch=24;c.bpp=bpp;
  memset(a,0,sizeof(a));memset(b,0,sizeof(b));
  for(i=0;i<8192;i++)wide[i]=bytes[i];
  if(n==3){for(i=0;i<128;i++)a[i]=b[i]=(uint16_t)(i*991);}
  R_OE_Convert(&c,n==4?(const void *)wide:bytes,b,pal);
  for(i=0;i<128;i++) {
   if(n==0){int y=i/16,x=i%16;unsigned v=bytes[(7-y)*20+(bpp==4?x/2:x)];a[y*24+x]=pal[bpp==8?v:(x&1?v&15:v>>4)];}
   else if(n==3){unsigned v=a[i],g=((v>>11)*2+((v>>5)&63)+(v&31)*2)/3;a[i]=(uint16_t)((g<<5)|((g>>1)<<11)|(g>>1));}
   else {unsigned v=bytes[bpp==4?i/2:i];a[i]=pal[bpp==8?v:(i&1?v>>4:v&15)];}
  }
  assert(!memcmp(a,b,sizeof(a)));
 }
 puts("16000 primitive comparisons, 256 fades/tints and 4/8-bit indexed conversions passed");return 0;
}
