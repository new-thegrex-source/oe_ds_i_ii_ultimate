#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <string.h>
#undef NDEBUG
#include <assert.h>
#include "../src/renderer/tr_oe_raster.c"
typedef unsigned NativeColor;
typedef struct { uint16_t *px;int width,height,pitch;NativeColor transparent;int ownsPixels,scale; } IBitmap;
typedef struct { uint8_t *pBmp;int nPitch; } IDIB;
typedef struct { IBitmap *bitmap;IDIB *dib;int width,height,transparent; } Image;
typedef struct { int screenW,screenH,screenRect[4]; } Canvas;
typedef struct { IBitmap *deviceBitmap; } App;
typedef struct { Canvas *canvas;App *app;IDIB *dib,*fbDib;short blendColors[2];int blendArg,blendArg2; } Render;
typedef struct { Canvas *canvas;IBitmap *deviceBitmap; } GlobalApp;
static GlobalApp *g_app;static IBitmap *testScreen;
enum { SUCCESS=0,EFAILED=1,AEE_RO_COPY=2,AEE_RO_TRANSPARENT=7 };
static int rmul(int a,int b){return (int)((unsigned)a*(unsigned)b);}
static int Render_pitch(Render *r){return r->dib->nPitch/2;}
static IBitmap *Brew_screen(void){return testScreen;}
static int Brew_screenScale(void){return testScreen->scale;}
#define OE2_UNIMPLEMENTED(x) assert(0)
static uint16_t Brew_hdPixel(const IBitmap *b,int x,int y,int i,int j,int s){int t=b->scale;return b->px[(y*t+j*t/s)*b->pitch+x*t+i*t/s];}
static void Brew_blendHd(IBitmap *dst,int dx,int dy,int w,int h,const IBitmap *src,int sx,int sy,int keyed,int (*fn)(int,int,void *),void *arg){
 int x,y,i,j,s=dst->scale;
 for(y=0;y<h;y++)for(j=0;j<s;j++)for(x=0;x<w;x++)for(i=0;i<s;i++){
  uint16_t v=Brew_hdPixel(src,sx+x,sy+y,i,j,s);uint16_t *d=dst->px+((dy+y)*s+j)*dst->pitch+(dx+x)*s+i;
  if(!keyed || v!=0xf81f)*d=(uint16_t)fn(*d,v,arg);
 }
}
static int IBITMAP_BltIn(IBitmap *dst,int dx,int dy,int w,int h,IBitmap *src,int sx,int sy,int rop){
 oeRaster_t c={0};c.operation=1;c.dstW=dst->width;c.dstH=dst->height;c.dstPitch=dst->pitch;c.dstScale=dst->scale;
 c.srcW=src->width;c.srcH=src->height;c.srcPitch=src->pitch;c.srcScale=src->scale;c.dx=dx;c.dy=dy;c.sx=sx;c.sy=sy;c.w=w;c.h=h;c.keyed=rop==7;c.color=(int)src->transparent;
 R_OE_Raster(&c,dst->px,src->px);return 0;
}
static int Reference_Color565_mul(int a, int b)
{
	uint32_t ua = (uint32_t)a, ub = (uint32_t)b;
	return (int)((((ub >> 11) * (ua >> 11) + 0x1f) * 0x40 & 0xf800) |
		     ((((ub & 0x7ff) >> 5) * ((ua & 0x7ff) >> 5) + 0x3f) >> 1 & 0x7e0) |
		     ((ub & 0x1f) * (ua & 0x1f) + 0x1f) >> 5);
}

static int Reference_addSaturate(uint32_t dst, uint32_t addend)
{
	uint32_t sum = (dst & 0xfffff7deu) + addend;
	uint32_t carry = sum & 0x10820;
	return (int)(uint16_t)((sum & 0xfffff7deu) | (carry >> 1) | (carry >> 2) | (carry >> 3));
}

/* 0x00005b60 blit mode 10: dst + src/4 */
int Reference_Pixel_addQuarter(int dst, int src)
{
	return Reference_addSaturate((uint32_t)dst, ((uint32_t)src >> 2) & 0xfffff1c6u);
}

/* 0x00005b94 blit mode 9: dst + src/2 */
int Reference_Pixel_addHalf(int dst, int src)
{
	return Reference_addSaturate((uint32_t)dst, ((uint32_t)src >> 1) & 0xfffff3ceu);
}

/* 0x00005bc8 blit mode 8: dst + src*3/4 */
int Reference_Pixel_addThreeQuarter(int dst, int src)
{
	uint32_t s = (uint32_t)src;
	uint32_t sum = ((uint32_t)dst & 0xfffff7deu) + ((s >> 1) & 0xfffff3ceu) + ((s >> 2) & 0xfffff1c6u);
	uint32_t carry = sum & 0x10820;
	return (int)(uint16_t)((sum & 0xfffff7deu) | (carry >> 1) | (carry >> 2) | (carry >> 3));
}

/* 0x00005c0c blit mode 7: dst + src */
int Reference_Pixel_add(int dst, int src)
{
	return Reference_addSaturate((uint32_t)dst, (uint32_t)src & 0xfffff7deu);
}

/* 0x00005c38 blit mode 4: 3/4 dst + 1/4 src */
int Reference_Pixel_blend25(int dst, int src)
{
	uint32_t d = (uint32_t)dst, s = (uint32_t)src;
	return (int)(uint16_t)(((d >> 1) & ~0x410u) + ((d >> 2) & ~0x618u) + ((s >> 2) & ~0x618u));
}

/* 0x00005c58 blit mode 5: dst/2 + src/2 (not truncated to 16 bits) */
int Reference_Pixel_blend50(int dst, int src)
{
	uint32_t d = (uint32_t)dst, s = (uint32_t)src;
	return (int)(((d >> 1) & ~0x410u) + ((s >> 1) & ~0x410u));
}

/* 0x00005c68 blit mode 6: 1/4 dst + 3/4 src */
int Reference_Pixel_blend75(int dst, int src)
{
	uint32_t d = (uint32_t)dst, s = (uint32_t)src;
	return (int)(uint16_t)(((d >> 2) & ~0x618u) + ((s >> 1) & ~0x410u) + ((s >> 2) & ~0x618u));
}

/* 0x00005c8c blit mode 0xe: key[0] -> key[1] colour replacement, else src */
int Reference_Pixel_replaceColor(int dst, int src, short *key)
{
	if ((uint16_t)key[0] == (uint32_t)src)
		return (uint16_t)key[1];
	return src;
}

/* 0x00005c98 blit mode 0xf: per-channel multiply, rounded up */
int Reference_Pixel_multiply(int dst, int src)
{
	uint32_t d = (uint32_t)dst, s = (uint32_t)src;
	uint32_t red = (((s >> 11) * (d >> 11) + 0x1f) << 6) & 0xf800;
	uint32_t green = ((((d << 21) >> 26) * ((s << 21) >> 26) + 0x3f) >> 1) & 0x7e0;
	uint32_t blue = (((d << 27) >> 27) * ((s << 27) >> 27) + 0x1f) >> 5;
	return (int)(red | green | blue);
}

/* ======================================================================
 * 2D blits and screen effects
 * ==================================================================== */

typedef int (*PixelOp)(int dst, int src, void *arg);

/* The blend ops take (dst, src); Reference_Pixel_replaceColor also takes its key. */
static int Reference_op_addQuarter(int d, int s, void *a) { (void)a; return Reference_Pixel_addQuarter(d, s); }
static int Reference_op_addHalf(int d, int s, void *a) { (void)a; return Reference_Pixel_addHalf(d, s); }
static int Reference_op_addThreeQuarter(int d, int s, void *a) { (void)a; return Reference_Pixel_addThreeQuarter(d, s); }
static int Reference_op_add(int d, int s, void *a) { (void)a; return Reference_Pixel_add(d, s); }
static int Reference_op_blend25(int d, int s, void *a) { (void)a; return Reference_Pixel_blend25(d, s); }
static int Reference_op_blend50(int d, int s, void *a) { (void)a; return Reference_Pixel_blend50(d, s); }
static int Reference_op_blend75(int d, int s, void *a) { (void)a; return Reference_Pixel_blend75(d, s); }
static int Reference_op_replaceColor(int d, int s, void *a) { return Reference_Pixel_replaceColor(d, s, (short *)a); }
static int Reference_op_multiply(int d, int s, void *a) { (void)a; return Reference_Pixel_multiply(d, s); }

/* 0x000202d4 Blit (sx, sy, w, h) of an Image to (dx, dy) on the screen,
 * clipped to the canvas screen size. Blend modes 4..10, 0xe and 0xf go pixel
 * by pixel (magenta 0xf81f skipped on transparent images); 0xff draws
 * nothing; anything else is an IBITMAP_BltIn (transparent or copy). `arg`
 * is the colour key pair for mode 0xe (default Render.blendColors).
 * Note: clipping at the top does not advance sy (as in the original). */
void Reference_Render_drawImage(Render *render, void *imgp, int dx, int dy, int sx, int sy, int w, int h, int blend, intptr_t arg)
{
	Image *img = imgp;
	Canvas *canvas = render->canvas;
	int screenW = canvas->screenW;
	PixelOp op;
	void *opArg = NULL;
	const uint16_t *srcPx;
	int srcStride, dstStride, i;

	if (dx < 0) {
		w += dx;
		sx -= dx;
		dx = 0;
	} else if (dx > screenW) {
		return;
	}
	if (dx + w > screenW)
		w = screenW - dx;
	if (dy < 0) {
		h += dy;
		dy = 0;
	} else if (dy > canvas->screenH) {
		return;
	}
	if (dy + h > canvas->screenH)
		h = canvas->screenH - dy;

	switch (blend) {
	case 4: op = Reference_op_blend25; break;
	case 5: op = Reference_op_blend50; break;
	case 6: op = Reference_op_blend75; break;
	case 7: op = Reference_op_add; break;
	case 8: op = Reference_op_addThreeQuarter; break;
	case 9: op = Reference_op_addHalf; break;
	case 10: op = Reference_op_addQuarter; break;
	case 0xe:
		op = Reference_op_replaceColor;
		/* arg is a pointer to a {from, to} colour pair in the original */
		opArg = arg != 0 ? (void *)arg : (void *)render->blendColors;
		break;
	case 0xf: op = Reference_op_multiply; break;
	case 0xff:
		return;
	default: {
		IBitmap *dst = render->app->deviceBitmap ? render->app->deviceBitmap : Brew_screen();
		if (img->bitmap != NULL)
			IBITMAP_BltIn(dst, dx, dy, w, h, img->bitmap, sx, sy,
			              img->transparent ? AEE_RO_TRANSPARENT : AEE_RO_COPY);
		return;
	}
	}

	if (img->bitmap != NULL && img->bitmap->scale != 1 && Brew_screen() != NULL) {
		/* port: a mod's HD picture (Brew_hdBitmap), blended at the screen's resolution */
		Brew_blendHd(Brew_screen(), dx, dy, w, h, img->bitmap, sx, sy, img->transparent != 0, op, opArg);
		return;
	}
	/* the original reads the source through its IDIB (Image.dib) */
	if (img->dib != NULL && img->dib->pBmp != NULL) {
		srcPx = (const uint16_t *)img->dib->pBmp;
		srcStride = img->dib->nPitch >> 1;
	} else if (img->bitmap != NULL) {
		srcPx = img->bitmap->px;
		srcStride = img->bitmap->pitch;
	} else {
		return;
	}
	dstStride = Render_pitch(render);
	if (Brew_screenScale() > 1) {
		/* HD screen: each source pixel blends into a scale x scale block */
		int s = Brew_screenScale(), j, r, k;
		for (j = 0; j < h; j++) {
			const uint16_t *src = srcPx + rmul(srcStride, sy + j) + sx;
			for (r = 0; r < s; r++) {
				uint16_t *dst = (uint16_t *)render->dib->pBmp + (ptrdiff_t)dstStride * ((dy + j) * s + r) + dx * s;
				for (i = 0; i < w; i++, dst += s) {
					if (img->transparent != 0 && src[i] == 0xf81f)
						continue;
					for (k = 0; k < s; k++)
						dst[k] = (uint16_t)op(dst[k], src[i], opArg);
				}
			}
		}
		return;
	}
	for (i = 0; i < w; i++) {
		const uint16_t *src = srcPx + rmul(srcStride, sy) + sx + i;
		uint16_t *dst = (uint16_t *)render->dib->pBmp + i + dx + rmul(dstStride, dy);
		int j;

		for (j = 0; j < h; j++) {
			if (img->transparent == 0 || *src != 0xf81f)
				*dst = (uint16_t)op(*dst, *src, opArg);
			dst += dstStride;
			src += srcStride;
		}
	}
}

static void trap_Raster(const oeRaster_t *c,unsigned short *dst,const unsigned short *src){R_OE_Raster(c,dst,src);}
static void bitmapCommand(oeRaster_t *cmd, IBitmap *dst, IBitmap *src) {
    cmd->dstW=dst->width;cmd->dstH=dst->height;cmd->dstPitch=dst->pitch;cmd->dstScale=dst->scale;
    if(src) { cmd->srcW=src->width;cmd->srcH=src->height;cmd->srcPitch=src->pitch;cmd->srcScale=src->scale; }
    trap_Raster(cmd,dst->px,src?src->px:NULL);
}
void Brew_renderImage(IBitmap *dst,const IBitmap *src,int dx,int dy,int sx,int sy,int w,int h,int game,int blend,int keyed,const short *key) {
    oeRaster_t c;
    if(!dst || !src)return;
    memset(&c,0,sizeof(c));c.operation=OE_RASTER_IMAGE;c.dx=dx;c.dy=dy;c.sx=sx;c.sy=sy;c.w=w;c.h=h;
    c.game=game;c.blend=blend;c.keyed=keyed;c.color=(int)src->transparent;
    if(key) { c.keyFrom=(unsigned short)key[0];c.keyTo=(unsigned short)key[1]; }
    bitmapCommand(&c,dst,(IBitmap *)src);
}
void Adapter_drawImage(Render *render,void *imgp,int dx,int dy,int sx,int sy,int w,int h,int blend,intptr_t arg) {
    IBitmap fallback,*source;IBitmap *dst=Brew_screen();short key[2];
    Image *img=imgp;
    if(!img || !dst)return;
    source=img->bitmap;
    if((!source || source->scale==1) && img->dib) { memset(&fallback,0,sizeof(fallback));fallback.transparent=source?source->transparent:0xf81f;fallback.px=(uint16_t *)img->dib->pBmp;fallback.pitch=img->dib->nPitch>>1;fallback.width=img->width;fallback.height=img->height;fallback.scale=1;source=&fallback; }
    if(!source)return;
    { const short *pair=(blend==14 && arg)?(const short *)arg:render->blendColors;key[0]=pair[0];key[1]=pair[1]; }
    Brew_renderImage(dst,source,dx,dy,sx,sy,w,h,1,blend,img->transparent,key);
}
int main(void){
 uint16_t a[8192],b[8192],initial[8192],pixels[8192];int ds,ss,mode,n,i,keyed;unsigned seed=45;
 Canvas cv={0};Render r={0};App app={0};GlobalApp global={0};IDIB dib={0},srcDib={0};Image img={0};
 IBitmap dst={0},src={0};global.canvas=&cv;g_app=&global;r.canvas=&cv;r.app=&app;r.dib=r.fbDib=&dib;testScreen=&dst;
 cv.screenW=16;cv.screenH=12;cv.screenRect[2]=16;cv.screenRect[3]=12;
 r.blendColors[0]=0x1234;r.blendColors[1]=0xabcd;r.blendArg=0x1234;r.blendArg2=0xabcd;
 for(ds=1;ds<=4;ds++)for(ss=1;ss<=4;ss++)for(keyed=0;keyed<2;keyed++)for(mode=0;mode<=16;mode++)for(n=0;n<8;n++){
  int blend=mode==16?255:mode;oeRaster_t c={0};
  for(i=0;i<8192;i++){seed=seed*1664525+1013904223;a[i]=b[i]=initial[i]=(uint16_t)seed;pixels[i]=i%3?(uint16_t)(seed>>16):0xf81f;}
  dst.px=a;dst.width=16;dst.height=12;dst.pitch=16*ds+4;dst.scale=ds;src.px=pixels;src.width=20;src.height=18;src.pitch=20*ss+4;src.scale=ss;src.transparent=0xf81f;
  app.deviceBitmap=global.deviceBitmap=&dst;dib.pBmp=(uint8_t *)a;dib.nPitch=dst.pitch*2;
  srcDib.pBmp=(uint8_t *)pixels;srcDib.nPitch=src.pitch*2;img.bitmap=&src;img.dib=&srcDib;img.width=20;img.height=18;img.transparent=keyed;
  Reference_Render_drawImage(&r,&img,n%7-3,n%5-2,3,3,10,8,blend,0);
  c.operation=2;c.dstW=16;c.dstH=12;c.dstPitch=dst.pitch;c.dstScale=ds;c.srcW=20;c.srcH=18;c.srcPitch=src.pitch;c.srcScale=ss;c.dx=n%7-3;c.dy=n%5-2;c.sx=3;c.sy=3;c.w=10;c.h=8;c.keyed=keyed;c.color=0xf81f;c.game=1;c.blend=blend;c.keyFrom=0x1234;c.keyTo=0xabcd;
  R_OE_Raster(&c,b,pixels);assert(!memcmp(a,b,sizeof(a)));
  memcpy(b,initial,sizeof(b));dst.px=b;dib.pBmp=(uint8_t *)b;
  Adapter_drawImage(&r,&img,n%7-3,n%5-2,3,3,10,8,blend,0);assert(!memcmp(a,b,sizeof(a)));
 }
 puts("4352 image blend/scaling/clipping comparisons passed");return 0;
}
