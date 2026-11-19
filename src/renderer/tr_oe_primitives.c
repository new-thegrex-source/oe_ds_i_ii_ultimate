/* BREW primitive rasterization, isolated from the game module. */
#include <stdint.h>
#include <stdlib.h>
#include "tr_oe_raster.h"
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

static void g_pixel(IGraphics *g, int x, int y, NativeColor c)
{
	if (x < g->clip.x || y < g->clip.y || x >= g->clip.x + g->clip.dx || y >= g->clip.y + g->clip.dy)
		return;
	if (x < 0 || y < 0 || x >= g->dst->width || y >= g->dst->height)
		return;
	put_span(g->dst, x, y, 1, (uint16_t)c);
}

static void g_hspan(IGraphics *g, int x0, int x1, int y, NativeColor c)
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

static int IGRAPHICS_DrawLine(IGraphics *g, const AEELine *ln)
{
	int x0 = ln->sx + g->tx, y0 = ln->sy + g->ty, x1 = ln->ex + g->tx, y1 = ln->ey + g->ty;
	int dx = abs(x1 - x0), sx = x0 < x1 ? 1 : -1;
	int dy = -abs(y1 - y0), sy = y0 < y1 ? 1 : -1;
	int err = dx + dy;
	if (!g->dst)
		return EFAILED;
	for (;;) {
		g_pixel(g, x0, y0, g->color);
		if (x0 == x1 && y0 == y1)
			break;
		int e2 = 2 * err;
		if (e2 >= dy) { err += dy; x0 += sx; }
		if (e2 <= dx) { err += dx; y0 += sy; }
	}
	return SUCCESS;
}

static int IGRAPHICS_DrawRect(IGraphics *g, const AEERect *rc)
{
	int x = rc->x + g->tx, y = rc->y + g->ty, w = rc->dx, h = rc->dy;
	if (!g->dst || w <= 0 || h <= 0)
		return SUCCESS;
	if (g->fill)
		for (int j = y + 1; j < y + h - 1; j++)
			g_hspan(g, x + 1, x + w - 2, j, g->fillColor);
	g_hspan(g, x, x + w - 1, y, g->color);
	g_hspan(g, x, x + w - 1, y + h - 1, g->color);
	for (int j = y; j < y + h; j++) {
		g_pixel(g, x, j, g->color);
		g_pixel(g, x + w - 1, j, g->color);
	}
	return SUCCESS;
}

static int IGRAPHICS_DrawCircle(IGraphics *g, const AEECircle *c)
{
	int cx = c->cx + g->tx, cy = c->cy + g->ty, r = c->r;
	int x = r, y = 0, err = 1 - r;
	if (!g->dst || r < 0)
		return SUCCESS;
	while (x >= y) {
		if (g->fill) {
			g_hspan(g, cx - x, cx + x, cy + y, g->fillColor);
			g_hspan(g, cx - x, cx + x, cy - y, g->fillColor);
			g_hspan(g, cx - y, cx + y, cy + x, g->fillColor);
			g_hspan(g, cx - y, cx + y, cy - x, g->fillColor);
		}
		g_pixel(g, cx + x, cy + y, g->color); g_pixel(g, cx - x, cy + y, g->color);
		g_pixel(g, cx + x, cy - y, g->color); g_pixel(g, cx - x, cy - y, g->color);
		g_pixel(g, cx + y, cy + x, g->color); g_pixel(g, cx - y, cy + x, g->color);
		g_pixel(g, cx + y, cy - x, g->color); g_pixel(g, cx - y, cy - x, g->color);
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

static int IGRAPHICS_ClearRect(IGraphics *g, const AEERect *rc)
{
	int x = rc->x + g->tx, y = rc->y + g->ty;
	if (!g->dst)
		return EFAILED;
	for (int j = y; j < y + rc->dy; j++)
		g_hspan(g, x, x + rc->dx - 1, j, g->background);
	return SUCCESS;
}

void R_OE_Primitive(const oeRaster_t *c,unsigned short *dst) {
    IBitmap bitmap={dst,c->dstW,c->dstH,c->dstPitch,c->dstScale};
    IGraphics g={0};AEELine line={c->dx,c->dy,c->sx,c->sy};AEERect rect={c->dx,c->dy,c->w,c->h};AEECircle circle={c->dx,c->dy,c->w};
    g.dst=&bitmap;g.color=(unsigned)c->color;g.fillColor=(unsigned)c->fillColor;g.background=(unsigned)c->color;g.fill=c->fill;
    g.clip.x=c->clipX;g.clip.y=c->clipY;g.clip.dx=c->clipW;g.clip.dy=c->clipH;
    switch(c->operation) {
    case OE_RASTER_LINE:IGRAPHICS_DrawLine(&g,&line);break;
    case OE_RASTER_RECT:IGRAPHICS_DrawRect(&g,&rect);break;
    case OE_RASTER_CIRCLE:IGRAPHICS_DrawCircle(&g,&circle);break;
    case OE_RASTER_CLEAR:IGRAPHICS_ClearRect(&g,&rect);break;
    }
}
