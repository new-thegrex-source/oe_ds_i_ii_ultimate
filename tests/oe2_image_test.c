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

static int Reference_blend_saturate(uint32_t sum)
{
	uint32_t carry = sum & 0x10820;
	return (int)((((sum & ~0x821u) | (carry >> 1) | (carry >> 2) | (carry >> 3))) & ~0x10000u);
}
static int Reference_blend_add25(int dst, int src, int arg) /* 0x00007f80 mode 7 */
{
	(void)arg;
	return Reference_blend_saturate((uint32_t)(dst & ~0x821) + ((uint32_t)(src & ~0x38e4) >> 2));
}
static int Reference_blend_add50(int dst, int src, int arg) /* 0x00007fbc mode 6 */
{
	(void)arg;
	return Reference_blend_saturate((uint32_t)(dst & ~0x821) + ((uint32_t)(src & ~0x1862) >> 1));
}
static int Reference_blend_add75(int dst, int src, int arg) /* 0x00007ff8 mode 5 */
{
	uint32_t sum = (uint32_t)(dst & ~0x821) + ((uint32_t)(src & ~0x1862) >> 1) + ((uint32_t)(src & ~0x38e4) >> 2);
	uint32_t carry = sum & 0x10820;
	(void)arg;
	return (int)(((sum & ~0x821u) | (carry >> 1) | (carry >> 2) | (carry >> 3)) & ~0x30000u);
}
static int Reference_blend_add(int dst, int src, int arg) /* 0x00008040 mode 4 */
{
	(void)arg;
	return Reference_blend_saturate((uint32_t)(dst & ~0x821) + (uint32_t)(src & ~0x821));
}
static int Reference_blend_mix25(int dst, int src, int arg) /* 0x0000807c mode 1: 3/4 dst + 1/4 src */
{
	(void)arg;
	return (int)((((uint32_t)(dst & ~0x820) >> 1) + ((uint32_t)(dst & ~0x1860) >> 2) +
	              ((uint32_t)(src & ~0x1860) >> 2)) & ~0x10000u);
}
static int Reference_blend_mix50(int dst, int src, int arg) /* 0x000080a4 mode 2 */
{
	(void)arg;
	return (int)(((uint32_t)(dst & ~0x820) >> 1) + ((uint32_t)(src & ~0x820) >> 1));
}
static int Reference_blend_mix75(int dst, int src, int arg) /* 0x000080b8 mode 3: 1/4 dst + 3/4 src */
{
	(void)arg;
	return (int)((((uint32_t)(dst & ~0x1860) >> 2) + ((uint32_t)(src & ~0x820) >> 1) +
	              ((uint32_t)(src & ~0x1860) >> 2)) & ~0x10000u);
}
/* 0x000080e0 mode 10: replace colour pair[0] by pair[1] (Render.blendArg/blendArg2) */
static uint16_t g_replacePair[2];
static int Reference_blend_replace(int dst, int src, int arg)
{
	(void)dst; (void)arg;
	return (g_replacePair[0] == (uint16_t)src) ? g_replacePair[1] : src;
}
static int Reference_blend_mul(int dst, int src, int arg) /* 0x000080f4 mode 11 */
{
	(void)arg;
	return Reference_Color565_mul(dst, src);
}

/* 0x00031d4c Draw part of an image at screen (dx, dy): blend 0/8/9 = plain
 * blit (colour-keyed if the image is transparent), 1..7/10/11 per-pixel
 * blend into the screen, 12 = nothing. */
void Reference_Render_drawImage(Render *render, Image *img, int dx, int dy, int sx, int sy, int w, int h, int blend, int arg)
{
	Canvas *canvas = g_app->canvas;
	int (*fn)(int dst, int src, int arg);
	const uint8_t *srcBits;
	int srcPitch, dstPitch, i, j;

	if (dx < 0) {
		w += dx;
		sx -= dx;
		dx = 0;
	} else if (canvas->screenRect[2] < dx) {
		return;
	}
	if (dx + w > canvas->screenRect[2])
		w = canvas->screenRect[2] - dx;
	if (dy < 0) { /* note: the original does not move sy here */
		h += dy;
		dy = 0;
	} else if (canvas->screenRect[3] < dy) {
		return;
	}
	if (dy + h > canvas->screenRect[3])
		h = canvas->screenRect[3] - dy;

	switch (blend) {
	case 1: fn = Reference_blend_mix25; break;
	case 2: fn = Reference_blend_mix50; break;
	case 3: fn = Reference_blend_mix75; break;
	case 4: fn = Reference_blend_add; break;
	case 5: fn = Reference_blend_add75; break;
	case 6: fn = Reference_blend_add50; break;
	case 7: fn = Reference_blend_add25; break;
	case 10:
		/* the original passes a pointer to a colour pair; callers pass 0,
		 * which selects Render.blendArg/blendArg2 */
		if (arg != 0)
			OE2_UNIMPLEMENTED("Reference_Render_drawImage mode 10 with an explicit colour pair");
		g_replacePair[0] = (uint16_t)render->blendArg;
		g_replacePair[1] = (uint16_t)render->blendArg2;
		fn = Reference_blend_replace;
		break;
	case 11: fn = Reference_blend_mul; break;
	case 12: return;
	default: { /* 0, 8, 9 and anything else: IBITMAP_BltIn */
		IBitmap *dst = g_app->deviceBitmap ? g_app->deviceBitmap : Brew_screen();
		if (img->bitmap == NULL)
			return; /* the original fell back to the image's IDIB */
		IBITMAP_BltIn(dst, dx, dy, w, h, img->bitmap, sx, sy,
		              img->transparent == 0 ? AEE_RO_COPY : AEE_RO_TRANSPARENT);
		return;
	}
	}

	if (img->bitmap != NULL && img->bitmap->scale != 1 && Brew_screen() != NULL) {
		/* port: a mod's HD picture (Brew_hdBitmap), blended at the screen's resolution */
		IBitmap *scr = Brew_screen();
		int s = scr->scale, r, k;
		for (j = 0; j < h; j++) {
			for (r = 0; r < s; r++) {
				uint16_t *d = scr->px + ((dy + j) * s + r) * scr->pitch + dx * s;
				for (i = 0; i < w; i++) {
					for (k = 0; k < s; k++, d++) {
						uint16_t v = Brew_hdPixel(img->bitmap, sx + i, sy + j, k, r, s);
						if (img->transparent == 0 || v != 0xf81f)
							*d = (uint16_t)fn(*d, v, arg);
					}
				}
			}
		}
		return;
	}
	/* the original reads the source through the image's IDIB */
	if (img->dib != NULL) {
		srcBits = img->dib->pBmp;
		srcPitch = img->dib->nPitch >> 1;
	} else if (img->bitmap != NULL) {
		srcBits = (const uint8_t *)img->bitmap->px;
		srcPitch = img->bitmap->pitch;
	} else {
		return;
	}
	dstPitch = render->fbDib->nPitch >> 1;

	if (Brew_screenScale() > 1) {
		/* HD screen: each source pixel blends into a scale x scale block */
		int s = Brew_screenScale(), r, k;
		for (j = 0; j < h; j++) {
			const uint16_t *src = (const uint16_t *)srcBits + rmul(srcPitch, sy + j) + sx;
			for (r = 0; r < s; r++) {
				uint16_t *d = (uint16_t *)render->fbDib->pBmp + (ptrdiff_t)dstPitch * ((dy + j) * s + r) + dx * s;
				for (i = 0; i < w; i++, d += s) {
					if (img->transparent != 0 && src[i] == 0xf81f)
						continue;
					for (k = 0; k < s; k++)
						d[k] = (uint16_t)fn(d[k], src[i], arg);
				}
			}
		}
		return;
	}

	for (i = 0; i < w; i++) {
		const uint16_t *s = (const uint16_t *)srcBits + rmul(srcPitch, sy) + sx + i;
		uint16_t *d = (uint16_t *)render->fbDib->pBmp + rmul(dstPitch, dy) + dx + i;
		for (j = 0; j < h; j++) {
			if (img->transparent == 0 || *s != 0xf81f)
				*d = (uint16_t)fn(*d, *s, arg);
			d += dstPitch;
			s += srcPitch;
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
void Adapter_drawImage(Render *render,Image *img,int dx,int dy,int sx,int sy,int w,int h,int blend,int arg) {
    IBitmap fallback,*source;IBitmap *dst=Brew_screen();short key[2];
    if(!img || !dst)return;
    source=img->bitmap;
    if((!source || source->scale==1) && img->dib) { memset(&fallback,0,sizeof(fallback));fallback.transparent=source?source->transparent:0xf81f;fallback.px=(uint16_t *)img->dib->pBmp;fallback.pitch=img->dib->nPitch>>1;fallback.width=img->width;fallback.height=img->height;fallback.scale=1;source=&fallback; }
    if(!source)return;
    key[0]=(short)render->blendArg;key[1]=(short)render->blendArg2;
    Brew_renderImage(dst,source,dx,dy,sx,sy,w,h,2,blend,img->transparent,key);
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
  c.operation=2;c.dstW=16;c.dstH=12;c.dstPitch=dst.pitch;c.dstScale=ds;c.srcW=20;c.srcH=18;c.srcPitch=src.pitch;c.srcScale=ss;c.dx=n%7-3;c.dy=n%5-2;c.sx=3;c.sy=3;c.w=10;c.h=8;c.keyed=keyed;c.color=0xf81f;c.game=2;c.blend=blend;c.keyFrom=0x1234;c.keyTo=0xabcd;
  R_OE_Raster(&c,b,pixels);assert(!memcmp(a,b,sizeof(a)));
  memcpy(b,initial,sizeof(b));dst.px=b;dib.pBmp=(uint8_t *)b;
  Adapter_drawImage(&r,&img,n%7-3,n%5-2,3,3,10,8,blend,0);assert(!memcmp(a,b,sizeof(a)));
 }
 puts("4352 image blend/scaling/clipping comparisons passed");return 0;
}
