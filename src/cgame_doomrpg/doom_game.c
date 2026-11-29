#include <SDL.h>
#include <SDL_mixer.h>
#include <fluidsynth.h>
#include <stdio.h>
#include <stdlib.h>
#include "upstream/DoomRPG.h"
#include "upstream/DoomCanvas.h"
#include "upstream/Game.h"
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
void DoomPort_SetMoveMode(int mode);
extern void DoomPort_SetRenderSize(int width, int height);
extern void DoomPort_BeginFrame(void);
extern int DoomPort_OutputWidth(void);
extern int DoomPort_OutputHeight(void);

#include "../cgame_common/oe_rpg_walk.h"

static oeRpgWalk_t walk;
static int lookYaw;
static int timedStep;

int DoomPort_StepCostsTurn(void) { return !timedStep; }

int DoomPort_WalkView(int *x, int *y, unsigned int *angle)
{
	DoomCanvas_t *cv = doomRpg->doomCanvas;
	if (!walk.valid || cv->state != ST_PLAYING || *x != walk.tileX ||
	    *y != walk.tileY || cv->destX != *x || cv->destY != *y)
		return 0;
	*x = (int)walk.x;
	*y = (int)walk.y;
	*angle = lookYaw >> 8;
	return 1;
}

static int DoomWalkStep(void *context, int x, int y)
{
	DoomCanvas_t *cv = context;
	int oldX = cv->destX, oldY = cv->destY;
	DoomCanvas_attemptMove(cv, x, y);
	if (cv->state != ST_PLAYING)
		return -1;
	if (cv->destX == oldX && cv->destY == oldY)
		return 0;
	if (cv->destX != x || cv->destY != y)
		return -1;
	cv->viewX = x;
	cv->viewY = y;
	DoomCanvas_finishMovement(cv);
	return cv->state == ST_PLAYING && cv->destX == x && cv->destY == y ? 1 : -1;
}

static int doomStarted;
static int realtimeTurnDeadline;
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
	char gameStyle[16] = "0";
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
	trap_Cvar_VariableStringBuffer("doom_gameStyle", gameStyle, sizeof(gameStyle));
	doomRpg->enhancedStyle = atoi(gameStyle) != 0;
	if (!doomRpg->enhancedStyle)
		DoomPort_SetMoveMode(OE_MOVE_TURNS);
	doomStarted = 1;
	realtimeTurnDeadline = 0;
	walk.valid = 0;
	DoomPort_Present();
	return 0;
}

void OeGame_shutdown(void) {
	if (doomStarted && doomRpg)
		DoomRPG_FreeAppData(doomRpg);
	doomStarted = 0;
	realtimeTurnDeadline = 0;
	walk.valid = 0;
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
	oeFreeMove_t move;
	int mode;
	DoomCanvas_t *canvas;
	if (!doomStarted || !doomRpg) return;
	canvas = doomRpg->doomCanvas;
	if (canvas && canvas->state == ST_PLAYING && doomRpg->enhancedStyle) {
		mode = trap_FreeMove(&move);
		if (mode > OE_MOVE_TURNS) {
			if (canvas->viewX == canvas->destX && canvas->viewY == canvas->destY &&
			    canvas->viewAngle == canvas->destAngle && !canvas->renderOnly) {
				int angle, facing;
				if (!walk.valid || walk.tileX != canvas->destX || walk.tileY != canvas->destY)
					lookYaw = (canvas->destAngle & 255) << 8;
				lookYaw = (lookYaw + move.yaw) & 65535;
				angle = lookYaw >> 8;
				facing = (angle + 32) & 192;
				canvas->viewAngle = canvas->destAngle = facing;
				canvas->viewSin = doomRpg->render->sinTable[facing];
				canvas->viewCos = doomRpg->render->sinTable[(facing + 64) & 255];
				canvas->viewStepX = canvas->viewCos * 64 >> 16;
				canvas->viewStepY = -canvas->viewSin * 64 >> 16;
				timedStep = mode == OE_MOVE_TIMER;
				if (canvas->numEvents || doomRpg->game->monstersTurn ||
				    doomRpg->game->activeSprites || doomRpg->game->waitTime || canvas->openDoorsCount)
					move.forward = move.side = 0;
				OE_RpgWalk(&walk, &move, canvas->destX, canvas->destY,
				    doomRpg->render->sinTable[angle], doomRpg->render->sinTable[(angle + 64) & 255],
				    15, DoomWalkStep, canvas);
				timedStep = 0;
			} else {
				walk.valid = 0;
			}
			if (mode == OE_MOVE_TIMER && !doomRpg->game->disableAI &&
			    !canvas->numEvents && !doomRpg->game->monstersTurn &&
			    !doomRpg->game->activeSprites && !doomRpg->game->waitTime &&
			    !canvas->openDoorsCount) {
				int delay = move.turnMs >= 100 ? move.turnMs : 500;
				if (!realtimeTurnDeadline)
					realtimeTurnDeadline = canvas->time + delay;
				else if (canvas->time >= realtimeTurnDeadline) {
					Game_touchTile(doomRpg->game, canvas->destX, canvas->destY, false);
					Game_advanceTurn(doomRpg->game);
					realtimeTurnDeadline = canvas->time + delay;
				}
			} else {
				realtimeTurnDeadline = 0;
			}
		} else {
			walk.valid = 0;
			realtimeTurnDeadline = 0;
		}
	} else {
		walk.valid = 0;
		realtimeTurnDeadline = 0;
	}
	DoomPort_BeginFrame();
	DoomRPG_loopGame(doomRpg);
	DoomPort_Present();
}

int OeGame_consoleCommand(void) { return 0; }

int DoomPort_GetMoveMode(void) {
	char value[16];
	int mode;
	trap_Cvar_VariableStringBuffer("oe_moveMode", value, sizeof(value));
	mode = atoi(value);
	return mode >= OE_MOVE_TURNS && mode <= OE_MOVE_TIMER ? mode : OE_MOVE_TURNS;
}

int DoomPort_GetGameStyle(void) {
	char value[16] = "0";
	trap_Cvar_VariableStringBuffer("doom_gameStyle", value, sizeof(value));
	return atoi(value) != 0;
}

void DoomPort_SetMoveMode(int mode) {
	char value[16];
	if (mode < OE_MOVE_TURNS) mode = OE_MOVE_TURNS;
	if (mode > OE_MOVE_TIMER) mode = OE_MOVE_TIMER;
	snprintf(value, sizeof(value), "%d", mode);
	trap_Cvar_Set("oe_moveMode", value);
}
