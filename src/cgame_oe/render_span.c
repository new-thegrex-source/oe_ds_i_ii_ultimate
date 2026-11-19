/* Renderer command adapters and view/shape preparation for Orcs & Elves.
 * Rasterization, image blending, palette effects and framebuffer effects
 * execute natively in renderer/tr_oe_*.c through validated syscalls. */

#include "render_local.h"
#include "oe_hw.h"

/* Keep Render.dib describing the screen bitmap. The original obtained it once
 * in Render_startup with IBITMAP_QueryInterface(AEECLSID_DIB) on the device
 * bitmap (RGB565, nDepth 16). In the HD mode it describes the device pixels:
 * the renderer works at Brew_screenScale() times the game's resolution (see
 * Render_setScreenRect). */
void Render_syncScreenDib(Render *r)
{
	IBitmap *screen = Brew_screen();

	if (r->dib == NULL)
		r->dib = calloc(1, sizeof(IDIB));
	if (r->dib == NULL || screen == NULL)
		return;
	r->dib->pBmp = (uint8_t *)screen->px;
	r->dib->cx = (uint16_t)(screen->width * screen->scale);
	r->dib->cy = (uint16_t)(screen->height * screen->scale);
	r->dib->nPitch = (int16_t)(screen->pitch * 2);
	r->dib->nDepth = 16;
	r->dib->nColorScheme = 16; /* IDIB_COLORSCHEME_565 */
}

/* ======================================================================
 * Span drawers. One call draws n pixels down column x from row y of the 3D
 * view (Render.framebuffer). Texel = Render.texels[u >> 12] (u is a 64-bit
 * 20.12 value stepped by du), colour = Render.curPalette[texel]. The blend
 * palettes are pre-scaled by Render_setPalette.
 * ==================================================================== */

static void submitSpan(Render *r,int mode,int x,int y,long long u,int du,int n) {
    oeSpan_t cmd;long long end,min,max;
    if(n<=0) return;
    end=u+(long long)du*(n-1);min=u<end?u:end;max=u>end?u:end;
    if(mode!=8 && (min<0 || (max>>12)>=16777216)) return;
    cmd.game=1;cmd.mode=mode;cmd.pitch=Render_pitch(r);cmd.count=n;
    cmd.uLo=(int)(unsigned)u;cmd.uHi=(int)(u>>32);cmd.du=du;cmd.texCount=mode==8?0:(int)(max>>12)+1;
    trap_Span(&cmd,Render_viewPixel(r,x,y),r->texels,r->curPalette);
}
void Span_drawNormal(void *rv,int x,int y,long long u,int du,int n) { submitSpan((Render *)rv,0,x,y,u,du,n); }
void Span_drawAdditive(void *rv,int x,int y,long long u,int du,int n) { submitSpan((Render *)rv,1,x,y,u,du,n); }
void Span_drawAnd(void *rv,int x,int y,long long u,int du,int n) { submitSpan((Render *)rv,2,x,y,u,du,n); }
void Span_drawBlend75(void *rv,int x,int y,long long u,int du,int n) { submitSpan((Render *)rv,3,x,y,u,du,n); }
void Span_drawBlend50(void *rv,int x,int y,long long u,int du,int n) { submitSpan((Render *)rv,4,x,y,u,du,n); }
void Span_drawBlend25(void *rv,int x,int y,long long u,int du,int n) { submitSpan((Render *)rv,5,x,y,u,du,n); }
void Span_drawMultiply(void *rv,int x,int y,long long u,int du,int n) { submitSpan((Render *)rv,6,x,y,u,du,n); }
void Span_drawOr(void *rv,int x,int y,long long u,int du,int n) { submitSpan((Render *)rv,7,x,y,u,du,n); }
void Span_drawGray(void *rv,int x,int y,long long u,int du,int n) { submitSpan((Render *)rv,8,x,y,u,du,n); }
void Span_drawNone(void *rv,int x,int y,long long u,int du,int n) { (void)rv;(void)x;(void)y;(void)u;(void)du;(void)n; }
void Span_drawSubtract(void *rv,int x,int y,long long u,int du,int n) { submitSpan((Render *)rv,9,x,y,u,du,n); }
void Span_drawXor(void *rv,int x,int y,long long u,int du,int n) { submitSpan((Render *)rv,10,x,y,u,du,n); }

/* ======================================================================
 * Palette selection
 * ==================================================================== */

/* 0x00025c58 Select palette `pal` (index into Render.palettes, already <<8),
 * apply the Render.segFlags colour effects (bit 2 grey, bit 3 brighten) and
 * the blend `mode` (pre-scaling the palette into Render.workPalette); stores
 * and returns the span drawer to use (Render.spanFunc). */
void *Render_setPalette(Render *r,int pal,int mode) {
    SpanFn span=Span_drawNormal;
    r->curPalette=r->palettes+pal;
    if(Hw_fastPass()) { r->spanFunc=(void *)Span_drawNone;return r->spanFunc; }
    trap_Palette(1,r->curPalette,r->workPalette,r->segFlags,mode);r->curPalette=r->workPalette;
    switch(mode) {
    case 1:span=Span_drawXor;break;case 2:span=Span_drawOr;break;case 3:span=Span_drawAnd;break;
    case 4:span=Span_drawBlend75;break;case 5:span=Span_drawBlend50;break;case 6:span=Span_drawBlend25;break;
    case 7:case 8:case 9:case 10:span=Span_drawAdditive;break;
    case 11:span=Span_drawSubtract;break;case 12:span=Span_drawGray;break;case 15:span=Span_drawMultiply;break;case 255:span=Span_drawNone;break;
    }
    if(r->rNoTexture)span=Span_drawNone;r->spanFunc=(void *)span;return r->spanFunc;
}
/* ======================================================================
 * Floor and ceiling
 * ==================================================================== */

/* Submit each plane once; projection and pixel sampling live in renderer. */
static void submitPlane(Render *r,void *tiles,int y0,int y1,int uniform) {
    oeFlat_t c;
    c.pitch=Render_pitch(r);c.x=r->clipX0;c.y0=y0;c.y1=y1;c.width=r->clipX1-c.x;
    if(c.width<=0 || y1<=y0)return;
    c.viewW=r->viewW;c.viewH=r->viewH;c.viewX=r->viewX;c.viewY=r->viewY;c.viewZ=r->viewZ;
    c.floorZ=r->floorZ;c.ceilZ=r->ceilZ;c.sinA=r->viewMatrix[3];c.cosA=r->viewMatrix[4];c.perTile=!uniform;
    trap_Flat(&c,r->framebuffer+(ptrdiff_t)c.pitch*y0+c.x,tiles);
}
void Render_drawFloorCeiling(Render *r) {
    int y=r->clipY0, end=r->clipY1-y, half=r->halfH;
    if(y<half) { submitPlane(r,&r->flatTile[0x400],y,half,r->ceilFlat);y=half; }
    submitPlane(r,&r->flatTile[0],y,end,r->floorFlat);
}
/* ======================================================================
 * Bitshapes (sprites as column run lists, Render.shapeData)
 *
 * Shape at shapeData[ofs]: [0],[1] texel offset (low, high half), [2]/[3]
 * first/last column, then per column the offset of its run list (relative to
 * ofs+2). A run is {start | len << 8, texel offset}; the list ends with a
 * word whose low byte is 0x7f.
 * ==================================================================== */

/* Width the first-person weapon is sized for: the view width, but at most
 * 1.5 view heights, so that on a wide (landscape) screen the weapon keeps the
 * size it has next to the view height on the phone instead of growing with the
 * width. Device pixels like the view. */
int Render_spriteRefW(Render *render)
{
	int cap = render->viewH * 3 / 2;
	return render->viewW > cap ? cap : render->viewW;
}

/* 0x00008be0 Draw a bitshape frame in 2D over the 3D view (the first-person
 * weapon): 0xb000/viewW shape units per pixel (1:1 on a 176-pixel view),
 * blend mode `blend`, colour effects `arg` (Render.segFlags). Follows the
 * screen shake and the drunk wobble. x, y are device pixels of the view. */
void Render_draw2DSprite(Render *render, int shapeIdx, int frame, int x, int y, int blend, int arg)
{
	const int16_t *shape = render->shapeData;
	int viewW = render->viewW;
	int colStep = 0xb000 / Render_spriteRefW(render); /* shape units per pixel, 8.8 */
	int pixPerUnit = 0x10000 / colStep; /* pixels per shape unit, 8.8 */
	int media = render->spriteBase[shapeIdx] + frame;
	int ofs = render->spriteMap[media].ofs;
	Canvas *canvas = render->canvas;
	int s = Brew_screenScale();
	int colAcc = 0, x0, x1, xs, xe, width, du;
	int64_t texBase;
	void *span;

	if (render->drunkLevel != 0) {
		x += render->drunkOfs[3] * s;
		y += render->drunkOfs[4] * s;
	}
	render->clipX0 = -canvas->shakeX * s;
	render->clipY0 = -canvas->shakeY * s;
	render->clipX1 = viewW - canvas->shakeX * s;
	render->clipY1 = render->viewH - canvas->shakeY * s;
	render->segFlags = arg;
	span = Render_setPalette(render, render->spriteMap[media].palette, blend);

	texBase = (int32_t)((uint32_t)(uint16_t)shape[ofs] | ((uint32_t)(uint16_t)shape[ofs + 1] << 16));
	if(blend==0 && arg==0){
        oeHdSprite_t hd;memset(&hd,0,sizeof(hd));
        hd.source=Hw_sourceOf(OE_HWSRC_SPRITE,(int)texBase);hd.x=x;hd.y=y;
        hd.drawW=hd.drawH=(pixPerUnit*88)>>8;hd.width=viewW;hd.height=render->viewH;hd.pitch=Render_pitch(render);
        if(hd.source && trap_HdSprite(&hd,render->framebuffer))return;
    }
    x0 = (rmul(pixPerUnit, shape[ofs + 2]) >> 8) + x;
	x1 = (rmul(pixPerUnit, shape[ofs + 3]) >> 8) + x;
	width = x1 - x0;
	xs = x0;
	if (render->clipX0 > xs) {
		colAcc = -rmul(xs - render->clipX0, colStep);
		xs = render->clipX0;
	}
	xe = x1;
	if (render->clipX1 < xe)
		xe = render->clipX1;
	du = colStep << 4;

	for (; xs < xe; xs++) {
		int column = colAcc >> 8;
		int run;

		if (column >= width)
			break;
		colAcc += colStep;
		run = shape[ofs + 4 + column] + ofs + 2;
		for (;; run += 2) {
			int word = shape[run];
			int start = word & 0xff;
			int top, len;
			int64_t u;

			if (start == SHAPE_END)
				break;
			u = rlsl64(texBase + shape[run + 1], 12);
			len = rmul(pixPerUnit, word >> 8) >> 8;
			top = (rmul(pixPerUnit, start) >> 8) + y;
			if (render->clipY0 > top) {
				int d = top - render->clipY0;
				/* the original steps u back by colStep, not du, per clipped row */
				u -= rmul(d, colStep);
				len += d;
				top = render->clipY0;
			}
			if (top + len > render->clipY1)
				len = render->clipY1 - top;
			SPAN_CALL(span, render, xs, top, u, du, len);
		}
	}
}

/* 0x00029f40 Total run length of a sprite media's bitshape (all columns),
 * rounded up to even: the number of texels it needs. */
int Render_getShapeWidth(Render *r, int idx)
{
	const int16_t *shape = r->shapeData;
	int ofs = r->spriteMap[idx].ofs;
	int total = 0;
	int col;

	for (col = shape[ofs + 2]; col <= shape[ofs + 3]; col++) {
		int run = shape[ofs + 4 + (col - shape[ofs + 2])] + ofs;
		while ((shape[run + 2] & 0xff) != SHAPE_END) {
			total += shape[run + 2] >> 8;
			run += 2;
		}
	}
	return (int)((uint32_t)(total + 1) & ~1u);
}

/* ======================================================================
 * Per-pixel blend ops of Render_drawImage (RGB565 in the low 16 bits).
 * Saturating adds clear each channel's low bit, add, and smear the carry
 * bits (0x10820) back down into their channel.
 * ==================================================================== */

void Render_drawImage(Render *render,void *imgp,int dx,int dy,int sx,int sy,int w,int h,int blend,intptr_t arg) {
    IBitmap fallback,*source;IBitmap *dst=Brew_screen();short key[2];
    Image *img=imgp;
    if(!img || !dst)return;
    source=img->bitmap;
    if((!source || source->scale==1) && img->dib) { memset(&fallback,0,sizeof(fallback));fallback.transparent=source?source->transparent:0xf81f;fallback.px=(uint16_t *)img->dib->pBmp;fallback.pitch=img->dib->nPitch>>1;fallback.width=img->width;fallback.height=img->height;fallback.scale=1;source=&fallback; }
    if(!source)return;
    { const short *pair=(blend==14 && arg)?(const short *)arg:render->blendColors;key[0]=pair[0];key[1]=pair[1]; }
    Brew_renderImage(dst,source,dx,dy,sx,sy,w,h,1,blend,img->transparent,key);
}
/* 0x00010a48 Fade the 3D view toward black: every channel is clamped to
 * level (0..255) scaled to its width. */
void Render_fadeView(Render *render, int level)
{
    oeRaster_t c;memset(&c,0,sizeof(c));c.operation=OE_RASTER_FADE;c.dstScale=1;
    c.dstW=render->viewW;c.dstH=render->viewH;c.dstPitch=render->dib->nPitch>>1;c.w=c.dstW;c.h=c.dstH;
    c.color=level;
    trap_Raster(&c,(unsigned short *)(render->dib->pBmp+render->dib->nPitch*render->viewportY+render->viewportX*2),NULL);
    Hw_fadeScene(level);
}
/* 0x00008b90 RGB -> native pixel: 565, or 555 when the display is 15-bit. */
int Render_rgbToPixel(Render *render, int b, int g, int r)
{
	int gBits = (render->dib->nColorScheme == 0xf) ? 5 : 6;
	int hi = (int16_t)((((uint32_t)g >> (8 - gBits)) << 5) | (((uint32_t)r >> 3) << (gBits + 5)));
	return hi | (int)((uint32_t)b >> 3);
}

/* 0x00025878 Colour pair used by blit mode 0xe (0xRRGGBB each). */
void Render_setBlendColors(Render *render, int a, int b)
{
	render->blendColors[0] = (int16_t)Color_rgb888to565(render, a);
	render->blendColors[1] = (int16_t)Color_rgb888to565(render, b);
}
