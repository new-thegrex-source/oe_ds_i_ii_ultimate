#include <SDL.h>
#include <SDL_mixer.h>
#include <fluidsynth.h>
#include <math.h>
#include <string.h>
#include <stdlib.h>
#include "upstream/DoomRPG.h"
#include "upstream/SDL_Video.h"
#include "../cgame_common/oe_vm.h"
#include "../cgame_common/brew_shim.h"

/* Submit the completed 3D scene before the 2D screen update is composited. */
extern void Hw_flush(void);

SDLVideo_t sdlVideo;
SDLController_t sdlController;
FluidSynth_t fluidSynth;
SDLVidModes_t sdlVideoModes[14] = {
	{128,128},{128,160},{160,128},{176,208},{176,220},{220,176},{240,320},
	{320,200},{320,240},{352,416},{416,352},{640,360},{640,480},{800,600}
};
static SDL_Surface *doomSurface;
static int requestedVideoW = 320, requestedVideoH = 240;
static int outputVideoW = 320, outputVideoH = 240;
static unsigned short *presentPixels;
static size_t presentCapacity;

void DoomPort_SetRenderSize(int width, int height) {
	if (width >= 128 && height >= 128 && width <= 4096 && height <= 4096) {
		requestedVideoW = width;
		requestedVideoH = height;
	}
	trap_WindowSize(&outputVideoW, &outputVideoH);
	if (outputVideoW < 128 || outputVideoH < 128 || outputVideoW > 4096 || outputVideoH > 4096) {
		outputVideoW = requestedVideoW;
		outputVideoH = requestedVideoH;
	}
}

int DoomPort_OutputWidth(void) { return outputVideoW; }
int DoomPort_OutputHeight(void) { return outputVideoH; }

/* Match SDL's centered, aspect-preserving logical viewport. */
void DoomPort_GetViewportRect(int *x, int *y, int *w, int *h) {
	float sx, sy, scale;
	int vw, vh;
	if (!x || !y || !w || !h) return;
	sx = (float)outputVideoW / (float)requestedVideoW;
	sy = (float)outputVideoH / (float)requestedVideoH;
	scale = sx < sy ? sx : sy;
	if (sdlVideo.integerScaling && scale >= 1.0f)
		scale = (float)(int)scale;
	if (scale <= 0.0f) scale = 1.0f;
	vw = (int)(requestedVideoW * scale + 0.5f);
	vh = (int)(requestedVideoH * scale + 0.5f);
	*x = (outputVideoW - vw) / 2;
	*y = (outputVideoH - vh) / 2;
	*w = vw;
	*h = vh;
}

void DoomPort_BeginFrame(void) {
	IBitmap *screen = Brew_screen();
	int y;
	if (screen && screen->px) {
		for (y = 0; y < screen->height * screen->scale; y++)
			memset(screen->px + y * screen->pitch, 0, (size_t)screen->width * screen->scale * sizeof(*screen->px));
	}
	if (doomSurface) SDL_FillRect(doomSurface, NULL, SDL_MapRGBA(doomSurface->format, 0, 0, 0, 255));
	if (sdlVideo.renderer) {
		SDL_SetRenderDrawColor(sdlVideo.renderer, 0, 0, 0, 255);
		SDL_RenderClear(sdlVideo.renderer);
	}
}

void SDL_InitVideo(void) {
	memset(&sdlVideo, 0, sizeof(sdlVideo));
	memset(&sdlController, 0, sizeof(sdlController));
	sdlVideo.integerScaling = true;
	sdlVideo.displaySoftKeys = false;
	sdlVideo.resolutionIndex = 8;
	sdlVideo.rendererW = requestedVideoW;
	sdlVideo.rendererH = requestedVideoH;
	SDL_SetHint(SDL_HINT_RENDER_SCALE_QUALITY, "1");
	doomSurface = SDL_CreateRGBSurfaceWithFormat(0, outputVideoW, outputVideoH, 32, SDL_PIXELFORMAT_ARGB8888);
	if (doomSurface) {
		sdlVideo.renderer = SDL_CreateSoftwareRenderer(doomSurface);
		if (sdlVideo.renderer) {
			SDL_RenderSetLogicalSize(sdlVideo.renderer, sdlVideo.rendererW, sdlVideo.rendererH);
			SDL_RenderSetIntegerScale(sdlVideo.renderer, sdlVideo.integerScaling ? SDL_TRUE : SDL_FALSE);
		}
	}
}
void SDL_Close(void) {
	if (sdlVideo.renderer) SDL_DestroyRenderer(sdlVideo.renderer);
	if (doomSurface) SDL_FreeSurface(doomSurface);
	if (presentPixels) free(presentPixels);
	presentPixels = NULL;
	presentCapacity = 0;
	memset(&sdlVideo, 0, sizeof(sdlVideo));
	doomSurface = NULL;
}
SDLVideo_t *SDL_GetVideo(void) { return &sdlVideo; }
void SDL_InitAudio(void) {
	static fluid_settings_t settings;
	static fluid_synth_t synth;
	fluidSynth.settings = &settings;
	fluidSynth.synth = &synth;
}
void SDL_CloseAudio(void) { memset(&fluidSynth, 0, sizeof(fluidSynth)); }

void SDL_RenderDrawCircle(SDL_Renderer *renderer, int cx, int cy, int r) {
	int x = r, y = 0, err = 1 - r;
	while (x >= y) {
		SDL_RenderDrawPoint(renderer, cx+x, cy+y); SDL_RenderDrawPoint(renderer, cx+y, cy+x);
		SDL_RenderDrawPoint(renderer, cx-y, cy+x); SDL_RenderDrawPoint(renderer, cx-x, cy+y);
		SDL_RenderDrawPoint(renderer, cx-x, cy-y); SDL_RenderDrawPoint(renderer, cx-y, cy-x);
		SDL_RenderDrawPoint(renderer, cx+y, cy-x); SDL_RenderDrawPoint(renderer, cx+x, cy-y);
		y++;
		if (err < 0) err += 2*y + 1;
		else { x--; err += 2*(y-x) + 1; }
	}
}
void SDL_RenderDrawFillCircle(SDL_Renderer *renderer, int cx, int cy, int r) {
	int y;
	for (y = -r; y <= r; y++) {
		int x = (int)sqrt((double)r*r - (double)y*y);
		SDL_RenderDrawLine(renderer, cx-x, cy+y, cx+x, cy+y);
	}
}
int SDL_GameControllerGetButtonID(void) { return -1; }
int SDL_JoystickGetButtonID(void) { return -1; }
char *SDL_GameControllerGetNameButton(int id) { (void)id; return "Engine gamepad"; }
char *SDL_MouseGetNameButton(int id) {
	switch (id) {
	case 0: return "Mouse Left";
	case 1: return "Mouse Middle";
	case 2: return "Mouse Right";
	default: return "Mouse";
	}
}

/* Transfer the SDL software composition to the engine-owned screen. */
void DoomPort_Present(void) {
	int x, y, width, height;
	size_t required;
	if (!doomSurface || !doomSurface->pixels || !sdlVideo.renderer) return;
	width = doomSurface->w;
	height = doomSurface->h;
	required = (size_t)width * (size_t)height;
	if (required > presentCapacity) {
		unsigned short *newPixels = (unsigned short *)realloc(presentPixels, required * sizeof(*presentPixels));
		if (!newPixels) return;
		presentPixels = newPixels;
		presentCapacity = required;
	}
	SDL_RenderPresent(sdlVideo.renderer);
	if (SDL_MUSTLOCK(doomSurface) && SDL_LockSurface(doomSurface) != 0) return;
	for (y = 0; y < height; y++) {
		const Uint32 *src = (const Uint32 *)((const Uint8 *)doomSurface->pixels + y * doomSurface->pitch);
		for (x = 0; x < width; x++) {
			Uint8 r,g,b;
			SDL_GetRGB(src[x], doomSurface->format, &r, &g, &b);
			presentPixels[(size_t)y * width + x] = (unsigned short)(((r >> 3) << 11) | ((g >> 2) << 5) | (b >> 3));
		}
	}
	if (SDL_MUSTLOCK(doomSurface)) SDL_UnlockSurface(doomSurface);
	{
		IBitmap *screen = Brew_screen();
		if (screen && screen->px && screen->width * screen->scale == width && screen->height * screen->scale == height) {
			for (y = 0; y < height; y++)
				memcpy(screen->px + y * screen->pitch, presentPixels + y * width, (size_t)width * sizeof(*presentPixels));
		}
	}
	Hw_flush();
	trap_ScreenUpdate(presentPixels, width, height, width);
}
