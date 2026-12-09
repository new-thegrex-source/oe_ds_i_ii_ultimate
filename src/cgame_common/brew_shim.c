#include <stdio.h>
/*
 * BREW runtime subset used by Orcs & Elves and Orcs & Elves II (see brew_shim.h),
 * running inside the game module. Bitmaps and 2D drawing are plain C here;
 * files, resources, time and the screen go to the engine through system calls.
 *
 * Based on the brew_shim.c of oe-re / oe2-re (one shim for both games: O&E II
 * uses a subset). Differences from those:
 *   - files live in the engine (save folder of the game), see trap_File*;
 *   - the .bar and .mod are opened by the engine, resources are copied in;
 *   - IDISPLAY_Update is deferred for both games, as BREW did (oe2-re presented
 *     at once; only the last frame of a tick could ever be seen either way).
 */
#include "brew_shim.h"
#include "oe_vm.h"

#include <stdlib.h>
#include <string.h>

#include "moddata.h"
#include "oe_hw.h"

static IBitmap *screen;
static const char *brewGameName = "Orcs & Elves";

/* ---------------------------------------------------------------- colour */

static NativeColor rgb_to_565(unsigned r, unsigned g, unsigned b)
{
	return ((r & 0xf8) << 8) | ((g & 0xfc) << 3) | (b >> 3);
}

NativeColor IBITMAP_RGBToNative(IBitmap *b, RGBVAL rgb)
{
	(void)b;
	return rgb_to_565((rgb >> 8) & 0xff, (rgb >> 16) & 0xff, (rgb >> 24) & 0xff);
}

RGBVAL IBITMAP_NativeToRGB(IBitmap *b, NativeColor c)
{
	unsigned r = (c >> 11) & 0x1f, g = (c >> 5) & 0x3f, bl = c & 0x1f;
	(void)b;
	return MAKE_RGB((r << 3) | (r >> 2), (g << 2) | (g >> 4), (bl << 3) | (bl >> 2));
}

/* ---------------------------------------------------------------- bitmaps */

IBitmap *IBITMAP_Create(int w, int h)
{
	IBitmap *b = calloc(1, sizeof(*b));
	if (!b)
		return NULL;
	b->px = calloc((size_t)(w > 0 ? w : 1) * (size_t)(h > 0 ? h : 1), sizeof(uint16_t));
	if (!b->px) {
		free(b);
		return NULL;
	}
	b->width = w;
	b->height = h;
	b->pitch = w;
	b->ownsPixels = 1;
	b->transparent = 0xf81f; /* magenta, the colour key used by the game's art */
	b->scale = 1;
	return b;
}

/* Fills game pixels [x, x + w) of game row y with c, as scale x scale device
 * blocks (the caller has clipped). */
void IBITMAP_Release(IBitmap *b)
{
	if (!b || b == screen)
		return;
	if (b->ownsPixels)
		free(b->px);
	free(b);
}

static void bitmapCommand(oeRaster_t *cmd, IBitmap *dst, IBitmap *src) {
    cmd->dstW=dst->width;cmd->dstH=dst->height;cmd->dstPitch=dst->pitch;cmd->dstScale=dst->scale;
    if(src) { cmd->srcW=src->width;cmd->srcH=src->height;cmd->srcPitch=src->pitch;cmd->srcScale=src->scale; }
    trap_Raster(cmd,dst->px,src?src->px:NULL);
}
int IBITMAP_FillRect(IBitmap *b,const AEERect *rc,NativeColor color,int rop) {
    oeRaster_t cmd;
    if(!b || rop==AEE_RO_TRANSPARENT) return SUCCESS;
    memset(&cmd,0,sizeof(cmd));cmd.dx=rc->x;cmd.dy=rc->y;cmd.w=rc->dx;cmd.h=rc->dy;cmd.color=color;
    bitmapCommand(&cmd,b,NULL);return SUCCESS;
}
int IBITMAP_BltIn(IBitmap *dst,int xDst,int yDst,int w,int h,IBitmap *src,int xSrc,int ySrc,int rop) {
    oeRaster_t cmd;
    if(!dst || !src) return EFAILED;
    memset(&cmd,0,sizeof(cmd));cmd.operation=OE_RASTER_BITMAP;cmd.dx=xDst;cmd.dy=yDst;cmd.sx=xSrc;cmd.sy=ySrc;cmd.w=w;cmd.h=h;
    cmd.keyed=rop==AEE_RO_TRANSPARENT;cmd.color=src->transparent;
    bitmapCommand(&cmd,dst,src);return SUCCESS;
}

/* A picture shown from another one (OE_TRAP_RES_IMAGE: a mod's HD picture, the id Tech 3
 * font): b keeps its size for the game, its pixels become that picture's (scale x larger).
 * The 2D code draws such a bitmap at the screen's resolution. */
void Brew_hdBitmap(int resId, IBitmap *b)
{
	int info[3];
	uint16_t *px;
	int s;

	if (!b || b->scale != 1 || b->width <= 0 || b->height <= 0)
		return;
	/* Extended Cyrillic atlases keep the original seven rows and add three. */
    if (Loc_Russian() && (resId==5022 || resId==5038 || resId==3011 || resId==3012)) {
        int height=b->height/7*10;
        IBitmap target;AEERect rectangle;
        uint16_t *expanded=malloc((size_t)b->width*height*sizeof(*expanded));
        if(!expanded) return;
        memset(&target,0,sizeof(target));target.px=expanded;target.width=b->width;target.height=height;target.pitch=b->width;target.scale=1;
        rectangle.x=rectangle.y=0;rectangle.dx=(short)target.width;rectangle.dy=(short)height;
        IBITMAP_FillRect(&target,&rectangle,0xf81f,AEE_RO_COPY);
        IBITMAP_BltIn(&target,0,0,b->width,b->height,b,0,0,AEE_RO_COPY);
        if(b->ownsPixels) free(b->px);
        b->px=expanded;b->ownsPixels=1;b->pitch=b->width;b->height=height;
    }
    info[2] = Brew_screenScale();
	if (!trap_ResImage(resId, NULL, 0, info) || info[0] % b->width || info[1] % b->height ||
	    info[0] / b->width != info[1] / b->height)
		return;
	s = info[0] / b->width;
	px = malloc((size_t)info[0] * (size_t)info[1] * sizeof(uint16_t));
	if (!px)
		return;
	if (!trap_ResImage(resId, px, info[0] * info[1], info)) {
		free(px);
		return;
	}
	if (s == 1) {
		/* the same size: the pixels only */
		int y;
		for (y = 0; y < b->height; y++)
			memcpy(b->px + y * b->pitch, px + y * b->width, (size_t)b->width * sizeof(uint16_t));
		free(px);
		return;
	}
	if (b->ownsPixels)
		free(b->px);
	b->px = px;
	b->ownsPixels = 1;
	b->pitch = info[0];
	b->scale = s;
}

/* Brew_hdBitmap's pixel at game pixel (x, y) of the picture, sub-pixel (i, j) of the screen's s x s block */
void Brew_renderImage(IBitmap *dst,const IBitmap *src,int dx,int dy,int sx,int sy,int w,int h,int game,int blend,int keyed,const short *key) {
    oeRaster_t c;
    if(!dst || !src)return;
    memset(&c,0,sizeof(c));c.operation=OE_RASTER_IMAGE;c.dx=dx;c.dy=dy;c.sx=sx;c.sy=sy;c.w=w;c.h=h;
    c.game=game;c.blend=blend;c.keyed=keyed;c.color=(int)src->transparent;
    if(key) { c.keyFrom=(unsigned short)key[0];c.keyTo=(unsigned short)key[1]; }
    bitmapCommand(&c,dst,(IBitmap *)src);
}
void Brew_blendHd(IBitmap *dst,int dx,int dy,int w,int h,const IBitmap *src,int sx,int sy,int keyed,int blend,void *arg) {
    Brew_renderImage(dst,src,dx,dy,sx,sy,w,h,1,blend,keyed,(const short *)arg);
}

int IBITMAP_SetTransparencyColor(IBitmap *b, NativeColor c)
{
	if (b)
		b->transparent = c;
	return SUCCESS;
}

int IBITMAP_GetInfo(IBitmap *b, AEEBitmapInfo *info)
{
	if (!b || !info)
		return EFAILED;
	info->cx = (uint32_t)b->width;
	info->cy = (uint32_t)b->height;
	info->nDepth = 16;
	return SUCCESS;
}

int IBITMAP_CreateCompatibleBitmap(IBitmap *b, IBitmap **out, int w, int h)
{
	(void)b;
	*out = IBITMAP_Create(w, h);
	return *out ? SUCCESS : EFAILED;
}

/* ---------------------------------------------------------------- screen */

static int screenScale = 1;

void Brew_setScreenScale(int scale) { screenScale = scale > 1 ? scale : 1; }
int Brew_screenScale(void) { return screen ? screen->scale : screenScale; }

void Brew_initScreen(int w, int h)
{
	if (screen) {
		screen->ownsPixels = 1;
		free(screen->px);
		free(screen);
	}
	screen = IBITMAP_Create(w * screenScale, h * screenScale);
	if (screen) {
		screen->width = w;
		screen->height = h;
		screen->scale = screenScale;
	}
}

IBitmap *Brew_screen(void) { return screen; }

/* BREW's IDISPLAY_Update is IDISPLAY_UpdateEx(FALSE): deferred until the applet returns to the event loop.
 * vmMain calls Brew_flushDisplay after every event and tick. */
static int displayDirty;

void IDISPLAY_Update(void)
{
	displayDirty = 1;
}

void Brew_flushDisplay(void)
{
	if (displayDirty && screen)
		Hw_flush(); /* end the capture for this frame */
	if (displayDirty && screen)
		trap_ScreenUpdate(screen->px, screen->width * screen->scale, screen->height * screen->scale, screen->pitch);
	displayDirty = 0;
}

void IDISPLAY_Backlight(int on) { (void)on; }

void IDISPLAY_ClearScreen(RGBVAL rgb)
{
	AEERect rc = { 0, 0, 0, 0 };
	if (!screen)
		return;
	rc.dx = (int16_t)screen->width;
	rc.dy = (int16_t)screen->height;
	IBITMAP_FillRect(screen, &rc, IBITMAP_RGBToNative(screen, rgb), AEE_RO_COPY);
}

/* ---------------------------------------------------------------- IGraphics */

IGraphics *IGRAPHICS_Create(IBitmap *dst)
{
	IGraphics *g = calloc(1, sizeof(*g));
	if (!g)
		return NULL;
	g->dst = dst;
	g->alpha = g->fillAlpha = 255;
	g->clip.dx = (int16_t)(dst ? dst->width : 0);
	g->clip.dy = (int16_t)(dst ? dst->height : 0);
	return g;
}

void IGRAPHICS_Release(IGraphics *g) { free(g); }

RGBVAL IGRAPHICS_SetBackground(IGraphics *g, uint8_t r, uint8_t gr, uint8_t b)
{
	g->background = rgb_to_565(r, gr, b);
	return MAKE_RGB(r, gr, b);
}

RGBVAL IGRAPHICS_SetColor(IGraphics *g, uint8_t r, uint8_t gr, uint8_t b, uint8_t a)
{
	g->color = rgb_to_565(r, gr, b);
	g->alpha = a;
	return MAKE_RGB(r, gr, b);
}

RGBVAL IGRAPHICS_SetFillColor(IGraphics *g, uint8_t r, uint8_t gr, uint8_t b, uint8_t a)
{
	g->fillColor = rgb_to_565(r, gr, b);
	g->fillAlpha = a;
	return MAKE_RGB(r, gr, b);
}

boolean IGRAPHICS_SetFillMode(IGraphics *g, boolean fill)
{
	boolean old = g->fill;
	g->fill = fill ? 1 : 0;
	return old;
}

boolean IGRAPHICS_SetClip(IGraphics *g, const AEEClip *clip, uint8_t flags)
{
	(void)flags;
	if (!clip || clip->type == CLIPPING_NONE || !g->dst) {
		g->clip.x = g->clip.y = 0;
		g->clip.dx = (int16_t)(g->dst ? g->dst->width : 0);
		g->clip.dy = (int16_t)(g->dst ? g->dst->height : 0);
	} else {
		g->clip = clip->rect;
	}
	return TRUE;
}

void IGRAPHICS_Translate(IGraphics *g, int16_t x, int16_t y)
{
	g->tx = (int16_t)(g->tx + x);
	g->ty = (int16_t)(g->ty + y);
}

static int graphicsCommand(IGraphics *g,int operation,int x,int y,int w,int h) {
    oeRaster_t c;
    if(!g->dst)return EFAILED;
    memset(&c,0,sizeof(c));c.operation=operation;c.dx=x+g->tx;c.dy=y+g->ty;c.w=w;c.h=h;
    c.color=(int)(operation==8?g->background:g->color);c.fillColor=(int)g->fillColor;c.fill=g->fill;
    c.clipX=g->clip.x;c.clipY=g->clip.y;c.clipW=g->clip.dx;c.clipH=g->clip.dy;
    if(operation==5) { c.sx=w+g->tx;c.sy=h+g->ty;c.w=c.h=0; }
    bitmapCommand(&c,g->dst,NULL);return SUCCESS;
}
int IGRAPHICS_DrawLine(IGraphics *g,const AEELine *r) { return graphicsCommand(g,5,r->sx,r->sy,r->ex,r->ey); }
int IGRAPHICS_DrawRect(IGraphics *g,const AEERect *r) { return graphicsCommand(g,6,r->x,r->y,r->dx,r->dy); }
int IGRAPHICS_DrawCircle(IGraphics *g,const AEECircle *r) { return graphicsCommand(g,7,r->cx,r->cy,r->r,0); }
int IGRAPHICS_ClearRect(IGraphics *g,const AEERect *r) { return graphicsCommand(g,8,r->x,r->y,r->dx,r->dy); }

void IGRAPHICS_Update(IGraphics *g) { (void)g; IDISPLAY_Update(); }

/* ---------------------------------------------------------------- files
 * The engine keeps the files (the game's save folder) and their BREW
 * semantics: create fails over an existing file, a write either completes
 * or returns 0, a seek past the end of a writable file extends it. */

struct IFile {
	int handle;
};

static IFileMgr fileMgr;

IFileMgr *IFILEMGR_Get(void) { return &fileMgr; }

IFile *IFILEMGR_OpenFile(IFileMgr *m, const char *name, int mode)
{
	IFile *file;
	int h = trap_FileOpen(name, mode);
	m->lastError = trap_FileLastError();
	if (h <= 0)
		return NULL;
	file = calloc(1, sizeof(*file));
	if (!file) {
		trap_FileClose(h);
		m->lastError = EFAILED;
		return NULL;
	}
	file->handle = h;
	return file;
}

int IFILEMGR_Remove(IFileMgr *m, const char *name)
{
	m->lastError = trap_FileRemove(name);
	return m->lastError;
}

int IFILEMGR_Test(IFileMgr *m, const char *name)
{
	(void)m;
	return trap_FileExists(name) ? SUCCESS : EFILENOEXISTS;
}

int IFILEMGR_GetLastError(IFileMgr *m) { return m->lastError; }

uint32_t IFILEMGR_GetFreeSpace(IFileMgr *m, uint32_t *total)
{
	(void)m;
	if (total)
		*total = 64u << 20;
	return 32u << 20;
}

int32_t IFILE_Read(IFile *f, void *buf, uint32_t n) { return f ? trap_FileRead(f->handle, buf, (int)n) : 0; }

/* BREW wrote to flash synchronously and a failed write set the IFileMgr's last error, which the save code
 * reads; the game only treats 0 as a failed write, so the engine returns 0 for a partial one too. */
uint32_t IFILE_Write(IFile *f, const void *buf, uint32_t n)
{
	int w;
	if (!f)
		return 0;
	w = trap_FileWrite(f->handle, buf, (int)n);
	if (w <= 0) {
		fileMgr.lastError = trap_FileLastError();
		return 0;
	}
	return (uint32_t)w;
}

int32_t IFILE_Size(IFile *f) { return f ? trap_FileSize(f->handle) : 0; }

/* SUCCESS / EFAILED; _SEEK_CURRENT with pos 0 returns the current position (File_tell 0x2958 in O&E). */
int IFILE_Seek(IFile *f, int seekType, int32_t pos)
{
	int r;
	if (!f)
		return EFAILED;
	r = trap_FileSeek(f->handle, seekType, pos);
	if (r == EFAILED)
		fileMgr.lastError = trap_FileLastError();
	return r;
}

void IFILE_Release(IFile *f)
{
	if (!f)
		return;
	trap_FileClose(f->handle);
	free(f);
}

/* ---------------------------------------------------------------- resources */

typedef struct ResCache {
	int id;
	uint8_t *data;
	size_t size;
} ResCache;

static ResCache *cache;
static int cacheCount, cacheCap;

void Brew_forgetResource(int resId)
{
	for (int i = 0; i < cacheCount; ++i) {
		if (cache[i].id != resId) continue;
		free(cache[i].data);
		cache[i] = cache[--cacheCount];
		return;
	}
}

int ISHELL_LoadResString(int resId, char *buf, int bufSize)
{
	int n;
	if (bufSize <= 0)
		return 0;
	{
        char key[64]; const char *text;
        snprintf(key,sizeof(key),"bar.string.%d",resId); text=Loc_Get(key);
        if(text) { n=(int)strlen(text);if(n>=bufSize)n=bufSize-1;memcpy(buf,text,n);buf[n]=0;return n; }
    }
    n = trap_ResString(resId, buf, bufSize);
	return n < 0 ? 0 : n;
}

/* Decompressed resource bytes, read from the engine once and kept for the run (owned by the cache). */
const uint8_t *Brew_loadResource(int resId, size_t *size)
{
	uint8_t *d;
	int n;
	for (int i = 0; i < cacheCount; i++)
		if (cache[i].id == resId) {
			if (size)
				*size = cache[i].size;
			return cache[i].data;
		}
	n = trap_ResSize(resId);
	if (n < 0)
		return NULL;
	d = malloc((size_t)(n > 0 ? n : 1));
	if (!d)
		return NULL;
	if (trap_ResRead(resId, d, n) != n) {
		free(d);
		return NULL;
	}
	Loc_Resource(resId, &d, &n);
	if (cacheCount == cacheCap) {
		int cap = cacheCap ? cacheCap * 2 : 64;
		ResCache *nc = realloc(cache, (size_t)cap * sizeof(*nc));
		if (!nc) {
			free(d);
			return NULL;
		}
		cache = nc;
		cacheCap = cap;
	}
	cache[cacheCount].id = resId;
	cache[cacheCount].data = d;
	cache[cacheCount].size = (size_t)n;
	cacheCount++;
	if (size)
		*size = (size_t)n;
	return d;
}

/* ---------------------------------------------------------------- misc */

uint32_t GETUPTIMEMS(void) { return Plat_uptimeMs(); }

/* Milliseconds since local midnight. Under the virtual clock (headless runs) the engine follows the uptime clock
 * so runs stay deterministic. */
uint32_t GETTIMEMS(void) { return (uint32_t)trap_TimeOfDayMs(); }

void GETRAND(uint8_t *buf, int n)
{
	/* BREW's GETRAND is a hardware/OS source; any good PRNG is equivalent here.
	 * The oe_seed cvar (developer use; the engine sets it from OE_SEED / OE2_SEED) seeds it with a fixed
	 * value so headless runs are reproducible. */
	static uint64_t s = 0;
	if (!s) {
		char seed[64];
		trap_Cvar_VariableStringBuffer("oe_seed", seed, sizeof(seed));
		if (seed[0])
			s = 0x9E3779B97F4A7C15ull ^ strtoull(seed, NULL, 0);
		else
			s = 0x9E3779B97F4A7C15ull ^ ((uint64_t)Plat_uptimeMs() << 17) ^ (uint64_t)(uintptr_t)&s;
		if (!s)
			s = 0x9E3779B97F4A7C15ull;
	}
	for (int i = 0; i < n; i++) {
		s ^= s << 13;
		s ^= s >> 7;
		s ^= s << 17;
		buf[i] = (uint8_t)(s >> 24);
	}
}

static int quitRequested;
void ISHELL_CloseApplet(void) { quitRequested = 1; }
int Brew_quitRequested(void) { return quitRequested; }

void ISOUND_Vibrate(int ms) { Plat_vibrate(ms); }
void ISOUND_StopVibrate(void) { Plat_vibrate(0); }

/* ---------------------------------------------------------------- lifecycle */

int Brew_init(const char *gameName, int screenW, int screenH)
{
	brewGameName = gameName;
	/* The engine has already checked the .bar and the .mod (size and CRC32 of the supported release). */
	if (ModData_load(&g_mod) != 0) {
		Oe_print("%s: the engine has no .mod for this game\n", brewGameName);
		return -1;
	}
	Brew_initScreen(screenW, screenH);
	return screen ? 0 : -1;
}

void Brew_shutdown(void)
{
	for (int i = 0; i < cacheCount; i++)
		free(cache[i].data);
	free(cache);
	cache = NULL;
	cacheCount = cacheCap = 0;
	ModData_close(&g_mod);
	if (screen) {
		free(screen->px);
		free(screen);
		screen = NULL;
	}
	quitRequested = 0;
	displayDirty = 0;
}

void Brew_decodeBMP(const void *src,unsigned short *dst,const unsigned short *pal,int w,int h,int stride,int pitch,int bpp) {
    oeConvert_t c;memset(&c,0,sizeof(c));c.count=w*h;c.width=w;c.height=h;c.srcPitch=stride;c.dstPitch=pitch;c.bpp=bpp;
    trap_Convert(&c,src,dst,pal);
}
void Brew_expandIndexed(const void *src,unsigned short *dst,const unsigned short *pal,int count,int bpp,int wide) {
    oeConvert_t c;memset(&c,0,sizeof(c));c.mode=wide?4:(bpp==4?2:1);c.count=count;c.bpp=bpp==4?4:8;
    trap_Convert(&c,src,dst,pal);
}
void Brew_gray(unsigned short *pixels,int count) {
    oeConvert_t c;memset(&c,0,sizeof(c));c.mode=3;c.count=count;trap_Convert(&c,NULL,pixels,NULL);
}
