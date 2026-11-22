#include <SDL.h>
#include <SDL_mixer.h>
#include <fluidsynth.h>
#include "upstream/DoomRPG.h"
#include "upstream/DoomCanvas.h"
#include "upstream/Menu.h"
#include "upstream/MenuSystem.h"
#include "upstream/SDL_Video.h"
#include "upstream/Sound.h"
#include "upstream/Z_Zone.h"
#include "upstream/Z_Zip.h"
#include "../cgame_common/oe_vm.h"
#include "../cgame_common/brew_shim.h"

extern DoomRPG_t *doomRpg;
extern void DoomPort_Present(void);
extern void DoomPort_SetRenderSize(int width, int height);
extern void DoomPort_BeginFrame(void);
extern int DoomPort_OutputWidth(void);
extern int DoomPort_OutputHeight(void);

static int doomStarted;
#define DOOM_EVT_APP_SUSPEND 2
#define DOOM_EVT_APP_RESUME  3
#define DOOM_EVT_KEY         0x100
#define DOOM_EVT_KEY_PRESS   0x101
#define DOOM_EVT_KEY_RELEASE 0x102

int OeGame_info(int what) {
	switch (what) {
	case OE_INFO_TICK_MS: return 15;
	case OE_INFO_FAST_TICK_MS: return 15;
	case OE_INFO_SCREEN_WIDTH: return 320;
	case OE_INFO_SCREEN_HEIGHT: return 240;
	case OE_INFO_PAUSE_SOUND_ON_SUSPEND: return 1;
	default: return 0;
	}
}

int OeGame_init(int screenW, int screenH) {
	Z_Init();
	DoomPort_SetRenderSize(screenW, screenH);
	Brew_initScreen(DoomPort_OutputWidth(), DoomPort_OutputHeight());
	SDL_InitVideo();
	SDL_InitAudio();
	if (!sdlVideo.renderer) {
		trap_Print("Doom RPG: unable to create its offscreen display buffer.\n");
		return -1;
	}
	openZipFile("DoomRPG.zip", &zipFile);
	if (!DoomRPG_Init()) {
		trap_Print("Doom RPG: initialization failed; check that DoomRPG.pk3 contains the game's resources.\n");
		closeZipFile(&zipFile);
		SDL_CloseAudio();
		SDL_Close();
		return -1;
	}
	doomStarted = 1;
	DoomPort_Present();
	return 0;
}

void OeGame_shutdown(void) {
	if (doomStarted && doomRpg)
		DoomRPG_FreeAppData(doomRpg);
	doomStarted = 0;
	closeZipFile(&zipFile);
	SDL_CloseAudio();
	SDL_Close();
}

int OeGame_event(int evt, int wParam, int dwParam) {
	int keyCode;
	(void)dwParam;
	if (!doomStarted || !doomRpg) return 0;
	if (evt == DOOM_EVT_APP_SUSPEND) {
		Sound_stopSounds(doomRpg->sound);
		return 1;
	}
	if (evt == DOOM_EVT_APP_RESUME) return 1;
	if (evt == DOOM_EVT_KEY || evt == DOOM_EVT_KEY_PRESS) {
		/* The host sends BREW key IDs (for example 0xE035 for Select), but
		 * Doom RPG's AVK enum uses compact internal values (Select is 25). */
		if (wParam >= 0xE021 && wParam <= 0xE02A) {
			keyCode = AVK_0 + (wParam - 0xE021);
		} else {
			switch (wParam) {
			case 0xE02B: keyCode = AVK_STAR; break;
			case 0xE02C: keyCode = AVK_POUND; break;
			case 0xE030: keyCode = AVK_CLR; break;
			case 0xE031: keyCode = AVK_UP | AVK_MENU_UP; break;
			case 0xE032: keyCode = AVK_DOWN | AVK_MENU_DOWN; break;
			case 0xE033: keyCode = AVK_LEFT | AVK_MENU_PAGE_UP; break;
			case 0xE034: keyCode = AVK_RIGHT | AVK_MENU_PAGE_DOWN; break;
			case 0xE035: keyCode = AVK_SELECT | AVK_MENU_SELECT; break;
			case 0xE036: keyCode = AVK_SOFT1 | AVK_MENU_OPEN; break;
			case 0xE037: keyCode = AVK_SOFT2; break;
			default: keyCode = wParam; break;
			}
		}
		/* Confirm a menu selection immediately; gameplay keys stay queued. */
		if (doomRpg->doomCanvas->state == ST_MENU && (keyCode & AVK_MENU_SELECT)) {
			MenuSystem_select(doomRpg->menuSystem);
			return 1;
		}
		DoomCanvas_keyPressed(doomRpg->doomCanvas, keyCode);
		return 1;
	}
	if (evt == DOOM_EVT_KEY_RELEASE) return 1;
	return 0;
}

void OeGame_tick(void) {
	if (!doomStarted || !doomRpg) return;
	DoomPort_BeginFrame();
	DoomRPG_loopGame(doomRpg);
	DoomPort_Present();
}

int OeGame_consoleCommand(void) { return 0; }
