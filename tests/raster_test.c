#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <string.h>
#undef NDEBUG
#include <assert.h>
#include "../src/renderer/tr_oe_raster.c"
typedef unsigned NativeColor;
typedef struct { uint16_t *px; int width,height,pitch; NativeColor transparent;int ownsPixels,scale; } IBitmap;
typedef struct { int x,y,dx,dy; } AEERect;
enum { SUCCESS=0,EFAILED=1,AEE_RO_TRANSPARENT=7 };
static void put_span(IBitmap *b, int x, int y, int w, uint16_t c)
{
	int s = b->scale, i, r;
	for (r = 0; r < s; r++) {
		uint16_t *p = b->px + (y * s + r) * b->pitch + x * s;
		for (i = 0; i < w * s; i++)
			p[i] = c;
	}
}

static int clip_rect(int *x, int *y, int *w, int *h, int bw, int bh)
{
	if (*x < 0) { *w += *x; *x = 0; }
	if (*y < 0) { *h += *y; *y = 0; }
	if (*x + *w > bw) *w = bw - *x;
	if (*y + *h > bh) *h = bh - *y;
	return *w > 0 && *h > 0;
}

#define IBITMAP_FillRect ReferenceFill
#define IBITMAP_BltIn ReferenceBlit
#include "raster_bitmap_reference.inc"
#undef IBITMAP_FillRect
#undef IBITMAP_BltIn
int main(void) {
    int n,ss,ds;unsigned seed=8127;
    for(ss=1;ss<=4;ss++) for(ds=1;ds<=4;ds++) for(n=0;n<2000;n++) {
        uint16_t src[64*64],a[64*64],b[64*64];int i;
        IBitmap source={src,13,11,16*ss,0xf81f,0,ss};
        IBitmap dst={a,15,12,16*ds,0,0,ds};
        oeRaster_t c={0}; AEERect rc;
        for(i=0;i<64*64;i++) { seed=seed*1664525+1013904223;src[i]=(i%3)?(uint16_t)seed:0xf81f;a[i]=b[i]=(uint16_t)(seed>>16); }
        c.dstW=dst.width;c.dstH=dst.height;c.dstPitch=dst.pitch;c.dstScale=ds;
        c.srcW=source.width;c.srcH=source.height;c.srcPitch=source.pitch;c.srcScale=ss;
        c.dx=n%23-6;c.dy=n%21-5;c.sx=n%19-4;c.sy=n%17-3;c.w=n%24;c.h=n%23;c.color=0xf81f;c.keyed=n%2;c.operation=n%3?1:0;
        if(c.operation) ReferenceBlit(&dst,c.dx,c.dy,c.w,c.h,&source,c.sx,c.sy,c.keyed?7:2);
        else { rc.x=c.dx;rc.y=c.dy;rc.dx=c.w;rc.dy=c.h;ReferenceFill(&dst,&rc,c.color,2); }
        R_OE_Raster(&c,b,src);assert(!memcmp(a,b,sizeof(a)));
    }
    puts("32000 bitmap raster comparisons passed");return 0;
}
