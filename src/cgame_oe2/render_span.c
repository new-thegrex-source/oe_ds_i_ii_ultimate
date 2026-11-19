/* Renderer command adapters and view/shape preparation for Orcs & Elves.
 * Rasterization, image blending, palette effects and framebuffer effects
 * execute natively in renderer/tr_oe_*.c through validated syscalls. */

#include "render_local.h"
#include "oe_hw.h"

/* Keep Render.fbDib describing the screen bitmap. The original obtained it
 * once with IBITMAP_QueryInterface(AEECLSID_DIB) on the device bitmap. In the
 * HD mode it describes the device pixels: the renderer works at
 * Brew_screenScale() times the game's resolution (see Render_setScreenRect). */
void Render_syncScreenDib(Render *r)
{
	IBitmap *screen = Brew_screen();
	if (r->fbDib == NULL)
		r->fbDib = calloc(1, sizeof(IDIB));
	if (r->fbDib == NULL || screen == NULL)
		return;
	r->fbDib->pBmp = (uint8_t *)screen->px;
	r->fbDib->cx = (uint16_t)(screen->width * screen->scale);
	r->fbDib->cy = (uint16_t)(screen->height * screen->scale);
	r->fbDib->nPitch = (int16_t)(screen->pitch * 2);
	r->fbDib->nDepth = 16;
	r->fbDib->nColorScheme = 16; /* IDIB_COLORSCHEME_565 */
}

/* ======================================================================
 * Span drawers. One call draws n pixels of a vertical column starting at
 * (x, y) of the 3D view (Render.framebuffer). The texel for each pixel is
 * curTexels[u >> 12] (u is 20.12), looked up in curPalette (RGB565).
 * The blend palettes are pre-scaled by Render_setPalette.
 * ==================================================================== */

static void submitSpan(Render *r,int mode,int x,int y,long long u,int du,int n) {
    oeSpan_t cmd;long long end,min,max;
    if(n<=0) return;
    end=u+(long long)du*(n-1);min=u<end?u:end;max=u>end?u:end;
    if(mode!=8 && (min<0 || (max>>12)>=16777216)) return;
    cmd.game=2;cmd.mode=mode;cmd.pitch=r->fbDib->nPitch>>1;cmd.count=n;
    cmd.uLo=(int)(unsigned)u;cmd.uHi=(int)(u>>32);cmd.du=du;cmd.texCount=mode==8?0:(int)(max>>12)+1;
    trap_Span(&cmd,r->framebuffer+(ptrdiff_t)cmd.pitch*y+x,r->curTexels,r->curPalette);
}
void Span_drawAdditive(void *rv,int x,int y,int u,int du,int n) { submitSpan(((SpanDrawer *)rv)->render,1,x,y,u,du,n); }
void Span_drawMultiply(void *rv,int x,int y,int u,int du,int n) { submitSpan(((SpanDrawer *)rv)->render,6,x,y,u,du,n); }
void Span_drawNone(void *rv,int x,int y,int u,int du,int n) { (void)rv;(void)x;(void)y;(void)u;(void)du;(void)n; }
void Span_drawNormal(void *rv,int x,int y,int u,int du,int n) { submitSpan(((SpanDrawer *)rv)->render,0,x,y,u,du,n); }
void Span_drawGray(void *rv,int x,int y,int u,int du,int n) { submitSpan(((SpanDrawer *)rv)->render,8,x,y,u,du,n); }
void Span_drawBlend75(void *rv,int x,int y,int u,int du,int n) { submitSpan(((SpanDrawer *)rv)->render,3,x,y,u,du,n); }
void Span_drawBlend50(void *rv,int x,int y,int u,int du,int n) { submitSpan(((SpanDrawer *)rv)->render,4,x,y,u,du,n); }
void Span_drawBlend25(void *rv,int x,int y,int u,int du,int n) { submitSpan(((SpanDrawer *)rv)->render,5,x,y,u,du,n); }

/* ======================================================================
 * Palette selection
 * ==================================================================== */

/* The 13 drawer slots Render.spanNormal..spanNone, indexed like the
 * original (Render + 4 + mode*4). Unused slots are NULL. */
static void *span_slot(Render *r, int mode)
{
	switch (mode) {
	case 0: return r->spanNormal;
	case 1: return r->spanBlend75;
	case 2: return r->spanBlend50;
	case 3: return r->spanBlend25;
	case 4: return r->spanAdditive;
	case 5: return r->span18;
	case 6: return r->span1c;
	case 7: return r->span20;
	case 8: return r->spanGray;
	case 9: return r->span28;
	case 10: return r->span2c;
	case 11: return r->spanMultiply;
	case 12: return r->spanNone;
	default: return NULL;
	}
}

/* 0x0003a818 Select palette `pal` (index into Render.palettes, already <<8),
 * apply Render.effectFlags colour effects and the blend mode `shade`
 * (pre-scaling the palette), and return the span drawer to use. */
void *Render_setPalette(Render *r,int pal,int mode) {
    void *drawer;
    if(mode==12)return r->spanNone;
    r->curPalette=r->palettes+pal;
    if(Hw_fastPass())return r->spanNone;
    trap_Palette(2,r->curPalette,r->tmpPalette,r->effectFlags,mode);r->curPalette=r->tmpPalette;
    drawer=span_slot(r,mode);if(mode>=5 && mode<=7)drawer=r->spanAdditive;
    if(r->dbgForceDrawer || !drawer)drawer=r->spanNone;return drawer;
}
/* ======================================================================
 * Floor and ceiling
 * ==================================================================== */

/* Submit each plane once; projection and pixel sampling live in renderer. */
static void submitPlane(Render *r,void *tiles,int y0,int y1,int uniform) {
    oeFlat_t c;
    c.pitch=r->fbDib->nPitch>>1;c.x=r->clipX1;c.y0=y0;c.y1=y1;c.width=r->clipX2-c.x;
    if(c.width<=0 || y1<=y0)return;
    c.viewW=r->width;c.viewH=r->height;c.viewX=r->viewX;c.viewY=r->viewY;c.viewZ=r->viewZ;
    c.floorZ=r->effFloor;c.ceilZ=r->effCeil;c.sinA=r->viewPlane[3];c.cosA=r->viewPlane[4];c.perTile=!uniform;
    trap_Flat(&c,r->framebuffer+(ptrdiff_t)c.pitch*y0+c.x,tiles);
}
void Render_drawFloorCeiling(Render *r) {
    int y=r->clipY1, end=r->clipY2-y, half=r->centerY;
    if(y<half) { submitPlane(r,r->ceilTiles,y,half,r->ceilUniform);y=half; }
    submitPlane(r,r->floorTiles,y,end,r->floorUniform);
}
/* ======================================================================
 * Bitshapes (sprites as column run lists)
 *
 * Shape at shapeSpans[ofs]: [0],[1] texel offset (bits 30-31 of [1] = page),
 * [2]/[3] first/last column, then one entry per column giving the offset of
 * its run list (relative to ofs+2). A run is {start | len<<8, texel offset},
 * the list ends with a word whose low byte is 0x7f.
 * ==================================================================== */

/* Width the 2D bitshapes (the first-person weapon) are sized for: the view
 * width, but at most 1.5 view heights, so that on a wide (landscape) screen
 * they keep the size they have next to the view height on the phone instead of
 * growing with the width. Device pixels like the view. */
int Render_spriteRefW(Render *render)
{
	int cap = render->height * 3 / 2;
	return render->width > cap ? cap : render->width;
}

/* 0x0000c828 Draw a bitshape frame in 2D (weapons, HUD icons). scale is
 * 8.8 (0x100 = 1:1 on a 176-pixel-wide view); blend = Render.effectFlags.
 * x, y are device pixels of the view. */
void Render_draw2DSprite(Render *render, int sprite, int frame, int x, int y, int a, int blend, int scale, int flip)
{
	int width = render->width;
	int colStep = 0xb000 / Render_spriteRefW(render);     /* 16.16 shape columns per pixel, *scale */
	int vStep = rdiv64((int64_t)rshl(colStep, 8), scale);  /* 20.12 texels per pixel >> 4 */
	int k = 0x10000 / colStep;                             /* pixels per column, 16.16 */
	int idx = render->spriteRemap[sprite] + frame;
	int ofs = render->spriteMap[idx].ofs;
	const int16_t *shape = (const int16_t *)render->shapeSpans;
	void *drawer;
	int texBase, col0, col1, numCols, xs, xe, colAcc = 0;

	if (render->drunkLevel != 0) {
		x += render->oscOut[3] * Brew_screenScale();
		y += render->oscOut[4] * Brew_screenScale();
	}
	render->clipX1 = 0;
	render->clipY1 = 0;
	render->clipX2 = width;
	render->clipY2 = render->height;
	render->effectFlags = (uint32_t)blend;
	drawer = Render_setPalette(render, render->spriteMap[idx].palette, a);

	render->curTexels = render->texelPages + ((render->shapeSpans[ofs + 1] >> 14) & 3) * TEXEL_PAGE_SIZE;
	texBase = (int)(render->shapeSpans[ofs] | ((uint32_t)(render->shapeSpans[ofs + 1] & ~0xc000u) << 16));
	col0 = shape[ofs + 2];
	col1 = shape[ofs + 3];
    if(a==0 && blend==0){
        oeHdSprite_t hd;memset(&hd,0,sizeof(hd));
        hd.source=Hw_sourceOf(OE_HWSRC_SPRITE,(int)(render->curTexels-render->texelPages)+texBase);
        hd.x=x;hd.y=y;hd.drawW=hd.drawH=(int)((long long)k*88*scale>>16);
        hd.width=width;hd.height=render->height;hd.pitch=render->fbDib->nPitch>>1;hd.flip=flip;
        if(flip)hd.x=x+(int)((long long)k*(col0+col1-88)*scale>>16)+1;
        if(hd.source && trap_HdSprite(&hd,render->framebuffer))return;
    }

	xs = x + (rmul(rmul(k, col0), scale) >> 16);
	xe = x + (rmul(rmul(k, col1), scale) >> 16);
	numCols = col1 - col0;

	if (render->clipX1 > xs) {
		colAcc = -rmul(xs - render->clipX1, colStep);
		xs = render->clipX1;
	}
	if (render->clipX2 < xe)
		xe = render->clipX2;
	if (flip) { /* mirrored: walk the columns right to left */
		int t = xe;
		xe = xs;
		xs = t;
	}

	while (xs != xe) {
		int col = colAcc / scale;
		int run;
		if (col >= numCols)
			break;
		colAcc += colStep;
		run = shape[ofs + 4 + col] + ofs + 2;
		for (;; run += 2) {
			int word = shape[run];
			int start = word & 0xff;
			int len, sy, u;
			if (start == SHAPE_END)
				break;
			len = rmul(rmul(k, word >> 8), scale) >> 16;
			u = rshl(shape[run + 1] + texBase, 12);
			sy = y + (rmul(rmul(k, start), scale) >> 16);
			if (render->clipY1 > sy) {
				int d = sy - render->clipY1;
				len += d;
				u -= rmul(vStep, d);
				sy = render->clipY1;
			}
			if (sy + len > render->clipY2)
				len = render->clipY2 - sy;
			SPAN_DRAW(drawer, xs, sy, u, rshl(vStep, 4), len);
		}
		if (flip)
			xs--;
		else
			xs++;
	}
}

/* 0x00041f0c Total texel count of a bitshape (sum of its run lengths), even. */
int Render_getShapeWidth(Render *r, int idx)
{
	int ofs = r->spriteMap[idx].ofs;
	const int16_t *shape = (const int16_t *)r->shapeSpans;
	int total = 0;
	int col;

	for (col = shape[ofs + 2]; col <= shape[ofs + 3]; col++) {
		int run = shape[ofs + 4 + (col - shape[ofs + 2])] + ofs;
		while ((shape[run + 2] & 0xff) != SHAPE_END) {
			total += shape[run + 2] >> 8;
			run += 2;
		}
	}
	return (total + 1) & ~1;
}

/* ======================================================================
 * Render_drawImage blend functions (dst, src -> new dst), RGB565.
 * In the original these are free functions at 0x7f80..0x80e0 picked
 * through a table; Color565_mul (0x80f4) is mode 11.
 * ==================================================================== */

/* saturating add of an already-scaled source: clear low bits, add, smear carries */
void Render_drawImage(Render *render,Image *img,int dx,int dy,int sx,int sy,int w,int h,int blend,int arg) {
    IBitmap fallback,*source;IBitmap *dst=Brew_screen();short key[2];
    if(!img || !dst)return;
    source=img->bitmap;
    if((!source || source->scale==1) && img->dib) { memset(&fallback,0,sizeof(fallback));fallback.transparent=source?source->transparent:0xf81f;fallback.px=(uint16_t *)img->dib->pBmp;fallback.pitch=img->dib->nPitch>>1;fallback.width=img->width;fallback.height=img->height;fallback.scale=1;source=&fallback; }
    if(!source)return;
    key[0]=(short)render->blendArg;key[1]=(short)render->blendArg2;
    Brew_renderImage(dst,source,dx,dy,sx,sy,w,h,2,blend,img->transparent,key);
}
/* ======================================================================
 * Whole-view effects
 * ==================================================================== */


/* 0x00018ca4 Darken the 3D view: clamp every channel to `level` (0..255). */
void Render_fadeFramebuffer(Render *render, int level)
{
    oeRaster_t c;memset(&c,0,sizeof(c));c.operation=OE_RASTER_FADE;c.dstScale=1;
    c.dstW=render->width;c.dstH=render->height;c.dstPitch=render->fbDib->nPitch>>1;c.w=c.dstW;c.h=c.dstH;
    c.color=level;
    trap_Raster(&c,(unsigned short *)(render->fbDib->pBmp+render->fbDib->nPitch*render->fbOffsetY+render->fbOffsetX*2),NULL);
    Hw_fadeScene(level);
}
/* 0x00030f08 Purple tint over the 3D view (red +10, blue +14, saturating). */
void Render_tintScreen(Render *render)
{
    oeRaster_t c;memset(&c,0,sizeof(c));c.operation=OE_RASTER_TINT;c.dstScale=1;
    c.dstW=render->width;c.dstH=render->height;c.dstPitch=render->fbDib->nPitch>>1;c.w=c.dstW;c.h=c.dstH;
    trap_Raster(&c,(unsigned short *)(render->fbDib->pBmp+render->fbDib->nPitch*render->fbOffsetY+render->fbOffsetX*2),NULL);
}
/* 0x00039c8c Colour pair used by Render_drawImage mode 10 (find, replace). */
void Render_setBlendColors(Render *render, int a, int b)
{
	render->blendArg = (int16_t)Color_rgb888to565(render, a);
	render->blendArg2 = (int16_t)Color_rgb888to565(render, b);
}

/* 0x00015294 amplitude (16.16) * sin(time * freq + phase), rounded to an
 * integer. time is in ms (only the low word is used), freq is 6.10 angle
 * units (1024 per turn) per second, phase in angle units. */
int Render_sinWave(Render *render, int timeLo, int timeHi, int amplitude, int freq, int phase)
{
	/* seconds as 16.16, with a 64-bit integer part */
	int64_t t = rlsl64((int64_t)timeLo, 32) / 0x3e80000;
	int64_t tInt = t >> 16;
	int32_t tFrac = (int32_t)(t & 0xffff);
	int32_t f = rshl(freq, 10); /* 16.16 */
	int32_t fHi = f >> 16;
	int32_t fLo = (int32_t)((uint32_t)f & 0xffff);
	int64_t mid;
	int32_t angle, idx;
	int64_t v;
	(void)timeHi;

	/* integer part of t * f (both 16.16), built from 16-bit halves exactly
	 * like the original: tInt*fHi + (tInt*fLo + tFrac*fHi + (tFrac*fLo >> 16)) >> 16 */
	mid = (rmul64(rlsl64(tInt, 16), fLo) >> 16) + (rmul64(rlsl64((int64_t)fHi, 16), tFrac) >> 16);
	mid += rmul(tFrac, fLo) >> 16;
	angle = (int32_t)(uint32_t)((uint64_t)(mid >> 16) + (uint64_t)rmul64(tInt, fHi) + (uint64_t)(int64_t)phase);

	idx = angle % 1024;
	if (idx < 0) /* the phone indexed before the table here; never happens in play */
		idx &= 0x3ff;
	v = ((int64_t)render->sinTable[idx] * amplitude) >> 16;
	return (int32_t)((v + 0x8000) >> 16);
}

/* 0x0001bbd0 Torch flicker frame (1..5) for a time in ms. */
int Render_getFlickerFrame(Render *render, int timeMs)
{
	int r = (timeMs / 300) % 36;
	int v = r + 1;

	if (v < 30)
		return (v == 10 || v == 15 || v == 25) ? 2 : 1;
	if (v < 33)
		return r - 27;
	return r - 30;
}

/* 0x00018f28 Mark every column of the view as uncovered. */
void Render_clearColumnDepth(Render *render)
{
	int x = render->width;
	while (--x >= 0)
		render->columnDepth[x] = DEPTH_EMPTY;
}

/* 0x0002cc64 Occluder pass: mark the columns covered by a projected solid wall. */
void Render_occludeColumns(Render *render, Line *seg)
{
	int x;
	if (seg->x2 - seg->x1 <= 0)
		return;
	for (x = (seg->x1 + 0xffff) >> 16; x < (seg->x2 + 0xffff) >> 16; x++)
		render->columnDepth[x] = DEPTH_SOLID;
}
