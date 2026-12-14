/*
 * The port's rows in the games' Options menus (shared by the games; each
 * game's menu code shows them after its own rows and hands a selected row
 * back here). They are the engine's settings, kept in its cvars:
 *
 *   HUD scale   oe_hudScale: window pixels per game pixel, Auto or x1..x8;
 *               the game lays its screen out when it starts, so a new
 *               value shows "(next)" until then
 *   Softkey bar oe_softkeyBar: the grey bar of soft-key labels at the
 *               bottom; off, the HUD and the weapon sit at the screen's
 *               edge (also laid out at the start: "(next)")
 *   Resolution  r_width x r_height from r_availableModes, or the desktop's
 *   Monitor     r_display: Auto (where the window is) or 1..r_numDisplays;
 *               the row is there only with more than one monitor
 *   Fullscreen  r_fullscreen
 *   Apply video vid_restart with the three above
 *   Movement    oe_moveMode: Turns (the original), Steps (free movement, a
 *               turn per step), Real time (free movement, timed turns)
 */
#include "oe_vm.h"
#include "moddata.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { OPT_HUD, OPT_SOFTKEYS, OPT_RESOLUTION, OPT_DISPLAY, OPT_FULLSCREEN, OPT_RENDERER, OPT_APPLY, OPT_MOVEMENT, OPT_BOB_CAMERA, OPT_JOYSTICK, OPT_GAMEPAD_REMAP, OPT_REMASTERED_LIGHTING, OPT_VIDEO, OPT_ANTIALIAS, OPT_DLSS_QUALITY, OPT_FRAME_GENERATION, OPT_RTX_LIGHTING, OPT_RTX_QUALITY, OPT_SPRITE_MODELS, OPT_HBAO, OPT_GRASS_DENSITY, OPT_COUNT };
enum { AA_OFF, AA_FXAA, AA_TAA, AA_DLSS };

static int hudAtStart = -1;		/* oe_hudScale when the game laid out its screen */
static int softkeysAtStart = -1;	/* oe_softkeyBar then */
static int rows[OPT_COUNT];		/* the rows shown: OPT_* */
static int numRows;
static int videoPage;
static const char *const rtxQualityLabels[] = { "Low", "Medium", "High", "Ultra" };
static const char *const rtxQualityKeys[] = { "ui.rtx.low", "ui.rtx.medium", "ui.rtx.high", "ui.rtx.ultra" };
void Options_videoPage(int active) { videoPage = active; }

static int isVideoRow(int row)
{
    return row == OPT_HUD || row == OPT_SOFTKEYS ||
           (row >= OPT_RESOLUTION && row <= OPT_APPLY) ||
           row == OPT_REMASTERED_LIGHTING || row == OPT_ANTIALIAS ||
           row == OPT_DLSS_QUALITY || row == OPT_FRAME_GENERATION ||
           row == OPT_RTX_LIGHTING || row == OPT_RTX_QUALITY ||
           row == OPT_SPRITE_MODELS || row == OPT_HBAO || row == OPT_GRASS_DENSITY;
}

static int cvarInt(const char *name)
{
	char buf[32];
	trap_Cvar_VariableStringBuffer(name, buf, sizeof(buf));
	return atoi(buf);
}

static int rtxQuality(void)
{
    int quality = cvarInt("r_oeRTXLightingQuality");
    return quality >= 1 && quality <= 4 ? quality : 3;
}

static int antialiasMode(int dx12)
{
    if (dx12 && cvarInt("r_useDLSS"))
        return AA_DLSS;
    if (dx12 && cvarInt("r_useTAA"))
        return AA_TAA;
    return cvarInt("r_useFXAA") ? AA_FXAA : AA_OFF;
}

static int dlssQuality(void)
{
    const int quality = cvarInt("r_dlssQuality");
    return quality >= 0 && quality <= 2 ? quality : 0;
}

static int wantsDx12(void)
{
	char renderer[48];
	trap_Cvar_VariableStringBuffer("r_renderer", renderer, sizeof(renderer));
	return !strcmp(renderer, "renderer_dx12_RTX");
}

static void cvarSetInt(const char *name, int v)
{
	char buf[16];
	snprintf(buf, sizeof(buf), "%d", v);
	trap_Cvar_Set(name, buf);
}

int Options_softkeyBar(void)
{
	if (softkeysAtStart < 0)
		softkeysAtStart = cvarInt("oe_softkeyBar") != 0;
	return softkeysAtStart;
}

int Options_bobFirstPerson(void)
{
    return cvarInt("oe_bobFirstPerson") != 0;
}

int Options_count(void)
{
	int i;
	char game[32];

	if (hudAtStart < 0)
		hudAtStart = cvarInt("oe_hudScale");
	Options_softkeyBar();
	trap_Cvar_VariableStringBuffer("fs_game", game, sizeof(game));
    const int oe2 = !strcmp(game, "oe2");
    const int oeds = !strcmp(game, "oeds");
    const int hasVideoPage = oe2 || !strcmp(game, "oe") || oeds;
    const int dx12 = hasVideoPage && cvarInt("r_dx12RTXActive");
    numRows = 0;
	for (i = 0; i < OPT_COUNT; i++) {
        if (hasVideoPage && (videoPage ? !isVideoRow(i) : isVideoRow(i)))
            continue;
        if ((!hasVideoPage && (i == OPT_VIDEO || i == OPT_RENDERER)) ||
            (!oe2 && (i == OPT_SPRITE_MODELS || i == OPT_BOB_CAMERA)))
            continue;
        if ((i == OPT_RTX_LIGHTING || i == OPT_RTX_QUALITY) && ((!oe2 && !oeds) || !dx12))
            continue;
        if (i == OPT_HBAO && !dx12)
            continue;
        if (i == OPT_GRASS_DENSITY && (!oe2 || !dx12))
            continue;
        if ((i == OPT_DLSS_QUALITY || i == OPT_FRAME_GENERATION) && antialiasMode(dx12) != AA_DLSS)
            continue;
        if (i == OPT_RTX_QUALITY && !cvarInt("r_oeDarkMode"))
            continue;
        if (i == OPT_DISPLAY && cvarInt("r_numDisplays") < 2)
			continue;
		/* Remastered emitter metadata currently matches OE2's BREW sprites only. */
		if (i == OPT_REMASTERED_LIGHTING && (!oe2 || dx12))
			continue;
		rows[numRows++] = i;
	}
	return numRows;
}

static int rowId(int i)
{
	if (numRows == 0)
		Options_count();
	return i >= 0 && i < numRows ? rows[i] : -1;
}

/* row i: its label and value, bounded by the receiving game menu item. */
void Options_row(int i, char *label, int labelSize, char *value, int valueSize)
{
	int v;

	value[0] = 0;
	switch (rowId(i)) {
	case OPT_HUD:
		snprintf(label, labelSize, "%s", "HUD scale");
		v = cvarInt("oe_hudScale");
		if (v <= 0)
			snprintf(value, valueSize, "%s", "Auto");
		else
			snprintf(value, valueSize, "x%d", v);
		if (v != hudAtStart)
			snprintf(value + strlen(value), valueSize - strlen(value), " (next)");
		break;
	case OPT_SOFTKEYS:
		snprintf(label, labelSize, "%s", "Softkey bar");
		v = cvarInt("oe_softkeyBar") != 0;
		snprintf(value, valueSize, "%s", v ? "On" : "Off");
		if (v != softkeysAtStart)
			snprintf(value + strlen(value), valueSize - strlen(value), " (next)");
		break;
	case OPT_RESOLUTION:
		snprintf(label, labelSize, "%s", "Resolution");
		if (cvarInt("r_width") <= 0 || cvarInt("r_height") <= 0)
			snprintf(value, valueSize, "%s", "Desktop");
		else
			snprintf(value, valueSize, "%dx%d", cvarInt("r_width"), cvarInt("r_height"));
		break;
	case OPT_DISPLAY:
		snprintf(label, labelSize, "%s", "Monitor");
		v = cvarInt("r_display");
		if (v <= 0 || v > cvarInt("r_numDisplays"))
			snprintf(value, valueSize, "%s", "Auto");
		else
			snprintf(value, valueSize, "%d", v);
		break;
	case OPT_FULLSCREEN:
		snprintf(label, labelSize, "%s", "Fullscreen");
		snprintf(value, valueSize, "%s", cvarInt("r_fullscreen") ? "On" : "Off");
		break;
	case OPT_RENDERER:
		snprintf(label, labelSize, "%s", Loc_Label("ui.video.renderer", "Renderer"));
		snprintf(value, valueSize, "%s", wantsDx12() ? "DX12 RTX" : "OpenGL");
		break;
	case OPT_APPLY:
		snprintf(label, labelSize, "%s", "Apply video");
		break;
	case OPT_VIDEO:
        snprintf(label, labelSize, "%s", Loc_Label("ui.video.graphics", "Video and Graphics Settings"));
        break;
    case OPT_SPRITE_MODELS:
        snprintf(label, labelSize, "%s", "Replace sprites with models");
        snprintf(value, valueSize, "%s", cvarInt("oe_replaceSpritesWithModels") ? "On" : "Off");
        break;
    case OPT_HBAO:
        snprintf(label, labelSize, "%s", "HBAO+");
        snprintf(value, valueSize, "%s", cvarInt("r_useHBAOplus") ? Loc_Label("ui.rtx.on", "On") : Loc_Label("ui.rtx.off", "Off"));
        break;
    case OPT_ANTIALIAS:
        if (videoPage) {
            v = antialiasMode(cvarInt("r_dx12RTXActive"));
            snprintf(label, labelSize, "%s", Loc_Label("ui.video.antialiasing", "Anti-aliasing"));
            snprintf(value, valueSize, "%s", v == AA_DLSS ? "DLSS" : v == AA_TAA ? "TAAU" : v == AA_FXAA ? "FXAA" : Loc_Label("ui.rtx.off", "Off"));
        } else {
            snprintf(label, labelSize, "%s", "FXAA");
            snprintf(value, valueSize, "%s", cvarInt("r_useFXAA") ? "On" : "Off");
        }
        break;
    case OPT_DLSS_QUALITY: {
        const char *quality[] = { "Quality", "Balanced", "Performance" };
        const char *keys[] = { "ui.dlss.quality", "ui.dlss.balanced", "ui.dlss.performance" };
        v = dlssQuality();
        snprintf(label, labelSize, "%s", Loc_Label("ui.video.dlss_mode", "DLSS Mode"));
        snprintf(value, valueSize, "%s", Loc_Label(keys[v], quality[v]));
        break;
    }
    case OPT_FRAME_GENERATION:
        snprintf(label, labelSize, "%s", Loc_Label("ui.video.frame_generation", "Frame Generation"));
        snprintf(value, valueSize, "%s", !cvarInt("r_dlssFrameGenSupported")
            ? Loc_Label("ui.video.unavailable", "Unavailable")
            : cvarInt("r_useDLSSFrameGen") ? "2x" : Loc_Label("ui.rtx.off", "Off"));
        break;
    case OPT_RTX_LIGHTING:
        snprintf(label, labelSize, "%s", Loc_Label("ui.rtx.lighting", "Remastered RTX Lighting"));
        snprintf(value, valueSize, "%s", cvarInt("r_oeDarkMode") ? Loc_Label("ui.rtx.on", "On") : Loc_Label("ui.rtx.off", "Off"));
        break;
    case OPT_GRASS_DENSITY:
        v = cvarInt("r_oeGrassDensity");
        if (v < 0 || v > 4) v = 3;
        snprintf(label, labelSize, "%s", Loc_Label("ui.rtx.grass", "Grass density"));
        snprintf(value, valueSize, "%s", v ? Loc_Label(rtxQualityKeys[v-1], rtxQualityLabels[v-1]) : Loc_Label("ui.rtx.off", "Off"));
        break;
    case OPT_RTX_QUALITY:
        v = rtxQuality() - 1;
        snprintf(label, labelSize, "%s", Loc_Label("ui.rtx.quality", " RTX Lighting Quality"));
        snprintf(value, valueSize, "%s", Loc_Label(rtxQualityKeys[v], rtxQualityLabels[v]));
        break;
    case OPT_BOB_CAMERA:
        snprintf(label, labelSize, "%s", Loc_Label("ui.bob.camera", "Bob camera"));
        snprintf(value, valueSize, "%s", Options_bobFirstPerson() ?
                 Loc_Label("ui.bob.first", "First person") : Loc_Label("ui.bob.third", "Third person"));
        break;
    case OPT_MOVEMENT:
		snprintf(label, labelSize, "%s", "Movement");
		v = cvarInt("oe_moveMode");
		snprintf(value, valueSize, "%s", v == OE_MOVE_STEPS ? "Steps" : v == OE_MOVE_TIMER ? "Real time" : "Turns");
		break;
	case OPT_JOYSTICK:
		snprintf(label, labelSize, "%s", "Gamepad");
		snprintf(value, valueSize, "%s", cvarInt("in_joystick") ? "On" : "Off");
		break;
	case OPT_GAMEPAD_REMAP:
		snprintf(label, labelSize, "%s", "Remap gamepad");
		snprintf(value, valueSize, "%s", "");
		break;
	case OPT_REMASTERED_LIGHTING:
		snprintf(label, labelSize, "%s", "Remastered lighting");
		snprintf(value, valueSize, "%s", cvarInt("r_oe_remasteredlighting") ? "On" : "Off");
		break;
	default:
		label[0] = 0;
		break;
	}
}

/* the next of the window sizes the display offers after the current one ("Desktop" first) */
static void nextResolution(void)
{
	char modes[1024], *p, *x;
	int w = cvarInt("r_width"), h = cvarInt("r_height");
	int takeNext = w <= 0 || h <= 0, mw, mh;

	trap_Cvar_VariableStringBuffer("r_availableModes", modes, sizeof(modes));
	for (p = modes; *p; ) {
		while (*p == ' ')
			p++;
		x = strchr(p, 'x');
		if (!*p || !x)
			break;
		mw = atoi(p);
		mh = atoi(x + 1);	/* "WxH WxH ..." */
		if (takeNext && mw > 0 && mh > 0) {
			cvarSetInt("r_width", mw);
			cvarSetInt("r_height", mh);
			return;
		}
		if (mw == w && mh == h)
			takeNext = 1;
		while (*p && *p != ' ')
			p++;
	}
	/* past the last one: the desktop's own */
	trap_Cvar_Set("r_width", "0");
	trap_Cvar_Set("r_height", "0");
}

/* row i selected: changes its setting; returns 1 when the rows should be shown again */
int Options_select(int i)
{
	int v;

	switch (rowId(i)) {
	case OPT_HUD:
		v = cvarInt("oe_hudScale") + 1;
		cvarSetInt("oe_hudScale", v > 8 ? 0 : v);
		return 1;
    case OPT_BOB_CAMERA:
        cvarSetInt("oe_bobFirstPerson", !Options_bobFirstPerson());
        return 1;
	case OPT_SOFTKEYS:
		cvarSetInt("oe_softkeyBar", !cvarInt("oe_softkeyBar"));
		return 1;
	case OPT_RESOLUTION:
		nextResolution();
		return 1;
	case OPT_DISPLAY:
		v = cvarInt("r_display") + 1;
		cvarSetInt("r_display", v > cvarInt("r_numDisplays") ? 0 : v);
		/* the sizes listed are the old monitor's: its desktop size until Apply lists the new one's */
		trap_Cvar_Set("r_width", "0");
		trap_Cvar_Set("r_height", "0");
		return 1;
	case OPT_FULLSCREEN:
		cvarSetInt("r_fullscreen", !cvarInt("r_fullscreen"));
		return 1;
	case OPT_RENDERER:
		trap_Cvar_Set("r_renderer", wantsDx12() ? "opengl" : "renderer_dx12_RTX");
		return 1;
	case OPT_VIDEO:
        return 2;
    case OPT_SPRITE_MODELS:
        cvarSetInt("oe_replaceSpritesWithModels", !cvarInt("oe_replaceSpritesWithModels"));
        return 1;
    case OPT_RTX_LIGHTING:
        v = !cvarInt("r_oeDarkMode");
        cvarSetInt("r_oeDarkMode", v);
        if (!v) cvarSetInt("oe_lantern", 0);
        return 3; /* the quality row appears or disappears */
    case OPT_GRASS_DENSITY:
        v = cvarInt("r_oeGrassDensity");
        cvarSetInt("r_oeGrassDensity", v >= 0 && v < 4 ? v + 1 : 0);
        return 1;
    case OPT_RTX_QUALITY:
        cvarSetInt("r_oeRTXLightingQuality", rtxQuality() % 4 + 1);
        return 1;
    case OPT_HBAO:
        cvarSetInt("r_useHBAOplus", !cvarInt("r_useHBAOplus"));
        return 1;
    case OPT_ANTIALIAS:
        if (videoPage) {
            const int dx12 = cvarInt("r_dx12RTXActive");
            v = antialiasMode(dx12) + 1;
            if (v > (dx12 ? AA_DLSS : AA_FXAA))
                v = AA_OFF;
            cvarSetInt("r_useFXAA", v == AA_FXAA);
            cvarSetInt("r_useTAA", v == AA_TAA);
            cvarSetInt("r_useDLSS", v == AA_DLSS);
            return 3;
        } else {
            cvarSetInt("r_useFXAA", !cvarInt("r_useFXAA"));
        }
        return 1;
    case OPT_DLSS_QUALITY:
        cvarSetInt("r_dlssQuality", (dlssQuality() + 1) % 3);
        return 1;
    case OPT_FRAME_GENERATION:
        if (cvarInt("r_dlssFrameGenSupported"))
            cvarSetInt("r_useDLSSFrameGen", !cvarInt("r_useDLSSFrameGen"));
        return 1;
    case OPT_APPLY:
        trap_Exec("vid_restart");
		return 0;
	case OPT_MOVEMENT:
		v = cvarInt("oe_moveMode") + 1;
		cvarSetInt("oe_moveMode", v > OE_MOVE_TIMER ? OE_MOVE_TURNS : v);
		return 1;
	case OPT_JOYSTICK:
		cvarSetInt("in_joystick", !cvarInt("in_joystick"));
		trap_Exec("in_restart");
		return 1;
	case OPT_GAMEPAD_REMAP:
		/* open the remap UI (engine side); layout is saved to base/gamepad_custom.cfg */
		trap_Exec("gamepad_remap");
		return 0;
	case OPT_REMASTERED_LIGHTING:
		cvarSetInt("r_oe_remasteredlighting", !cvarInt("r_oe_remasteredlighting"));
		return 1;
	}
	return 0;
}
