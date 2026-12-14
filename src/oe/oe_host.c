/*
 * The BREW phone around the game module: what main.c of oe-re / oe2-re did
 * as the shell, shared by both games (the two were the same apart from the
 * tick period, the file names and the QA hooks' prefix, which now come from
 * the game descriptor and the module's OE_GAME_INFO).
 *
 *  - opens the user's .bar and .mod from the game folder (size and CRC32 of
 *    the one supported release) and serves them to the module;
 *  - loads the module (vm/oegame.qvm, or oegame<arch> as a DLL with vm_oegame 0);
 *  - the applet's timer: one tick, then the timer is re-armed TICK_MS after
 *    the tick returned, exactly like ISHELL_SetTimer at the end of the tick.
 *    The screen is presented between ticks and never delays them;
 *  - BREW key repeat (one EVT_KEY on press, then every 100 ms after 1.5 s for
 *    the most recent key); the PC keys reach it through "+phone_*" binds;
 *  - suspend/resume when the window is minimised;
 *  - the developer/QA hooks of the ports, from the same environment variables
 *    (OE_* for O&E, OE2_* for O&E II): _TICKS, _KEYS, _CMDS, _SHOT, _SHOT_AT,
 *    _VCLOCK, _PIPE, _SEED, _KEYLOG.
 */
#include "oe_local.h"
#include "../cgame_common/oe_ds_maps.h"

/* Implemented by the hardware renderer bridge; also used for game-specific
 * converted maps (Doom RPG). */
extern void CL_HwSelectGameBSP( const char *name );
#include "../renderer/tr_oe_raster.h"
#include "../renderer/tr_rpg_map.h"
#include "../qcommon/unzip.h"
#include "../client/keycodes.h"

#include <stdio.h>
#include <stdlib.h>
#include <time.h>
#ifndef _WIN32
#include <fcntl.h>
#include <unistd.h>
#endif

#define KEY_REPEAT_START	1500
#define KEY_REPEAT_RATE		100
#define KB_AUTOREPEAT		0x40	/* dwParam flag on repeated EVT_KEYs */

/* BREW codes (cgame_common/platform.h); the engine only needs these */
#define EVT_APP_SUSPEND		2
#define EVT_APP_RESUME		3
#define EVT_KEY				0x100

#define AVK_FIRST			0xE020
#define AVK_LAST			0xE04F
#define OE_AVK_SELECT		0xE035

#define OE_MAX_SCREEN		8192	/* device pixels per side of the game's screen image */

const oeGameDesc_t oe_games[] = {
	{ "oe", "Orcs & Elves", "orcsandelves.bar", 2099797, 0x063544a5u, "orcsandelves.mod", 198280, 0xac062b45u, "OE", NULL, "oegame", NULL, qfalse },
	{ "oe2", "Orcs & Elves II", "orcsandelves2.bar", 2130702, 0xad370c54u, "orcsandelves2.mod", 292116, 0x1631c7f1u, "OE2", NULL, "oegame", NULL, qfalse },
	{ "oeds", "Orcs & Elves DS", "orcsandelves.bar", 2099797, 0x063544a5u, "orcsandelves.mod", 198280, 0xac062b45u, "OEDS", "rom.nds", "oegame", NULL, qfalse },
	{ "doomrpg", "Doom RPG", NULL, 0, 0, NULL, 0, 0, "DOOMRPG", NULL, "doomgame", "DoomRPG.pk3", qfalse },
	{ "d2rpg", "Doom II RPG", NULL, 0, 0, NULL, 0, 0, "D2RPG", NULL, "d2game", NULL, qfalse, "Payload/Doom2rpg.app/Packages/" },
	{ "wolf", "Wolfenstein RPG", NULL, 0, 0, NULL, 0, 0, "WOLF", NULL, "wolfgame", NULL, qfalse, "Payload/Wolf...RPG.app/Packages/" },
};
const int oe_numGames = sizeof( oe_games ) / sizeof( oe_games[0] );

/* the phone keys that "+phone_<name>" commands press, and the names the QA hooks use */
static const struct {
	const char	*name;
	int			avk;
} phoneKeys[] = {
	{ "up", 0xE031 }, { "down", 0xE032 }, { "left", 0xE033 }, { "right", 0xE034 }, { "select", 0xE035 },
	{ "soft1", 0xE036 }, { "soft2", 0xE037 }, { "clr", 0xE030 }, { "star", 0xE02B }, { "pound", 0xE02C },
	{ "0", 0xE021 }, { "1", 0xE022 }, { "2", 0xE023 }, { "3", 0xE024 }, { "4", 0xE025 },
	{ "5", 0xE026 }, { "6", 0xE027 }, { "7", 0xE028 }, { "8", 0xE029 }, { "9", 0xE02A },
	{ "volup", 0xE047 }, { "voldown", 0xE048 },
	{ "spell", 0xE038 },		/* AVK_SOFT3: Orcs & Elves DS's spell circle (its touch screen) */
};
#define NUM_PHONE_KEYS ( sizeof( phoneKeys ) / sizeof( phoneKeys[0] ) )

/* the ports' keyboard layout (platform_sdl.c map_key), set when a key has no bind yet */
static const struct {
	const char	*key, *phone;
} defaultBinds[] = {
	{ "UPARROW", "up" }, { "w", "up" }, { "DOWNARROW", "down" }, { "s", "down" },
	{ "LEFTARROW", "left" }, { "RIGHTARROW", "right" },
	{ "a", "1" }, { "d", "3" },					/* strafe */
	{ "ENTER", "select" }, { "KP_ENTER", "select" }, { "SPACE", "select" },
	{ "ESCAPE", "soft1" }, { "q", "spell" }, { "e", "soft2" },
	{ "BACKSPACE", "clr" }, { "TAB", "pound" },	/* automap */
	{ "z", "7" }, { "x", "star" }, { "c", "9" },	/* next / previous weapon, pass turn */
	{ "KP_PLUS", "volup" }, { "PGUP", "volup" }, { "KP_MINUS", "voldown" }, { "PGDN", "voldown" },
	{ "KP_STAR", "star" },
	{ "0", "0" }, { "1", "1" }, { "2", "2" }, { "3", "3" }, { "4", "4" },
	{ "5", "5" }, { "6", "6" }, { "7", "7" }, { "8", "8" }, { "9", "9" },
	{ "KP_INS", "0" }, { "KP_END", "1" }, { "KP_DOWNARROW", "2" }, { "KP_PGDN", "3" }, { "KP_LEFTARROW", "4" },
	{ "KP_5", "5" }, { "KP_RIGHTARROW", "6" }, { "KP_HOME", "7" }, { "KP_UPARROW", "8" }, { "KP_PGUP", "9" },
	/* default gamepad (SDL button order: A/B/X/Y/LB/RB/Back/Start/L3/R3 + axes already as arrows) */
	{ "JOY1", "select" }, { "JOY2", "soft1" }, { "JOY3", "soft2" }, { "JOY4", "pound" },
	{ "JOY5", "star" }, { "JOY6", "7" }, { "JOY7", "clr" }, { "JOY8", "soft1" },
	{ "JOY9", "1" }, { "JOY10", "3" },
	{ "JOY21", "spell" }, { "JOY23", "select" }, /* LT / RT */
};

typedef struct {
	int		tick, avk;
} scriptKey_t;

typedef struct {
	int		tick;
	char	cmd[128];
} scriptCmd_t;

typedef struct {
	int resource, size;
	qboolean compiled;
	byte *data;
	char stem[MAX_QPATH];
	char world[MAX_QPATH];
	vec3_t offset;
} oeNamedMap_t;

static int OE_CustomMapMenu(int index, char *name, int capacity);
static char (*oeCustomMaps)[MAX_QPATH];
static int oeCustomMapCount;

static struct {
	const oeGameDesc_t	*game;
	vm_t				*vm;
	bar_t				bar;
	byte				*mod;
	int					modSize;
	unzFile				ipa;
	oeNamedMap_t		namedMap;

	int					tickMs, fastTickMs;
	int					nextTick;
	int					tick, maxTicks;
	qboolean			vclock, pipe;
	int					vnow;
	qboolean			suspended, pauseSound;

	int					keyCount[AVK_LAST - AVK_FIRST + 1];
	int					heldKey, nextRepeat;

	scriptKey_t			*scriptKeys;
	int					numScriptKeys;
	scriptCmd_t			*scriptCmds;	/* _CMDS "tick:command;...": console lines run at those ticks */
	int					numScriptCmds;
	int					*shotTicks;
	int					numShotTicks;
	char				shotDir[MAX_OSPATH];

	FILE				*capture;		/* "ents PATH": PIPE_WRITE output goes to the file */
	int					pointerUntil;	/* OE_TRAP_POINTER want: the cursor is shown until then */

	qboolean			hw;				/* the game describes its 3D view for the GPU (cl_hw.c) */

	/* the phone screen */
	unsigned short		*rgb565;
	int					screenW, screenH, texW, texH;
	int					screenVersion;

	/* SND_LOAD cache */
	int					sndRes[512], sndHandle[512], numSnd;
} oe;

static void OE_RenderStats_f(void);
static cvar_t	*vm_oegame;
static cvar_t	*oe_fast;
static cvar_t	*oe_rtxSyncGame;
static cvar_t	*oe_screen;
static cvar_t	*oe_hd;
static cvar_t	*oe_hudScale;

static qboolean OE_RtxSyncActive(void) {
	return oe.hw && !oe.vclock && oe_rtxSyncGame->integer && oe.game &&
	       !Q_stricmp(oe.game->dir,"oe2") && Cvar_VariableIntegerValue("r_dx12RTXActive");
}

/* ================================================================ games */

const oeGameDesc_t *OE_GameForDir( const char *dir ) {
	int i;
	for ( i = 0; i < oe_numGames; i++ ) {
		if ( !Q_stricmp( dir, oe_games[i].dir ) )
			return &oe_games[i];
	}
	return NULL;
}

const oeGameDesc_t *OE_CurrentGame( void ) {
	return oe.game;
}

qboolean OE_GameRunning( void ) {
	return oe.vm != NULL;
}

/* the game shows a pointer (OE_TRAP_POINTER want): the mouse is not grabbed */
qboolean OE_PointerWanted( void ) {
	return oe.vm && Sys_Milliseconds() - oe.pointerUntil < 0;
}

/* ================================================================ data */

static const char *OE_Env( const char *name ) {
	if ( !oe.game )
		return NULL;
	return getenv( va( "%s_%s", oe.game->envPrefix, name ) );
}

/* Reads one of the user's files from the game folder (or a pk3 in it) into malloc'd memory and checks it is the
 * supported release. */
static byte *OE_LoadUserFile( const char *name, unsigned wantSize, unsigned wantCrc, int *size ) {
	void *buf;
	byte *data;
	int len = FS_ReadFile( name, &buf );
	unsigned crc;

	if ( ( len < 0 || !buf ) && oe.game && oe.game->dsRom ) {
		/* Orcs & Elves DS: the BREW Orcs & Elves files may stay in its folder */
		const char *paths[2];
		int i;
		paths[0] = Cvar_VariableString( "fs_homepath" );
		paths[1] = Cvar_VariableString( "fs_basepath" );
		for ( i = 0; i < 2 && ( len < 0 || !buf ); i++ ) {
			FILE *f = paths[i][0] ? fopen( FS_BuildOSPath( paths[i], "oe", name ), "rb" ) : NULL;
			if ( !f )
				continue;
			fseek( f, 0, SEEK_END );
			len = (int)ftell( f );
			fseek( f, 0, SEEK_SET );
			buf = len > 0 ? Z_Malloc( len ) : NULL;
			if ( !buf || (int)fread( buf, 1, len, f ) != len ) {
				if ( buf )
					Z_Free( buf );
				buf = NULL;
				len = -1;
			}
			fclose( f );
		}
		if ( len >= 0 && buf ) {
			/* (the zone copy is freed below like an FS buffer) */
			crc = OE_Crc32( buf, len );
			if ( (unsigned)len != wantSize || crc != wantCrc ) {
				Com_Printf( S_COLOR_RED "oe/%s: this version is not supported.\n", name );
				Z_Free( buf );
				return NULL;
			}
			data = malloc( len );
			if ( data )
				Com_Memcpy( data, buf, len );
			Z_Free( buf );
			*size = len;
			return data;
		}
	}
	if ( len < 0 || !buf ) {
		Com_Printf( S_COLOR_RED "%s not found.\n", name );
		return NULL;
	}
	crc = OE_Crc32( buf, len );
	if ( (unsigned)len != wantSize || crc != wantCrc ) {
		Com_Printf( S_COLOR_RED "%s: %d bytes, CRC32 %08x; this version is not supported (it needs %u bytes, CRC32 %08x).\n",
			name, len, crc, wantSize, wantCrc );
		FS_FreeFile( buf );
		return NULL;
	}
	data = malloc( len );
	if ( !data ) {
		FS_FreeFile( buf );
		return NULL;
	}
	Com_Memcpy( data, buf, len );
	FS_FreeFile( buf );
	*size = len;
	return data;
}

/*
 * A .bar data resource. A mod may replace one with the file overrides.txt
 * names for it (oe_res.c; not pictures, those keep their size), or a loose
 * file or pk3 entry "bar/<id>" (raw, not gzipped) or "bar/<original name>".
 * The result is malloc'd; *size is set.
 */
#include "oe_dialogpack.inc"

static const char *OE_DlcNativeStem(int mapId) {
	const char *brew = Cvar_VariableIntegerValue("r_dx12RTXActive") ? NULL : FS_DlcBrewMapStem(mapId);
	return brew ? brew : FS_DlcMapStem(mapId);
}

static byte *OE_ResLoad( int resId, int *size ) {
	const barEntry_t *e = Bar_Find( &oe.bar, resId );
	const char *dlcMap = OE_DlcNativeStem(resId - 1999);
	const char *override = dlcMap ? va("maps/%s.bsp", dlcMap) : OE_ResOverride( resId );
	void *buf;
	byte *data;
	int len;

	len = override ? FS_ReadFile( override, &buf ) : -1;
	if (dlcMap) {
		size_t begin, end;
		if (len < 0 || !buf) return NULL;
		if (!ScriptMapSpan(buf, len, 2, &begin, &end) ||
		    (size_t)len - end != 2560u) {
			FS_FreeFile(buf);
			Com_Printf("Invalid integrated DLC map: %s\n", dlcMap);
			return NULL;
		}
	}
	if ( override && len < 0 )
		Com_Printf( S_COLOR_YELLOW "overrides.txt: %s not found, resource %d comes from the .bar\n", override, resId );
	if ( len < 0 )
		len = FS_ReadFile( va( "bar/%d", resId ), &buf );
	if ( len < 0 && e && e->name[0] )
		len = FS_ReadFile( va( "bar/%s", e->name ), &buf );
	if ( len >= 0 && buf ) {
		data = malloc( len ? len : 1 );
		if ( data )
			Com_Memcpy( data, buf, len );
		FS_FreeFile( buf );
		*size = len;
		return data;
	}
	if ( !e )
		return NULL;
	len = Bar_UncompressedSize( &oe.bar, e );
	if ( len < 0 )
		return NULL;
	data = malloc( len ? len : 1 );
	if ( !data || !Bar_Read( &oe.bar, e, data, len ) ) {
		free( data );
		return NULL;
	}
	if (!Q_stricmp(Cvar_VariableString("fs_game"), "oe") && resId >= 6000 && resId <= 6009)
		OE_ReplaceDialogueEvents(va("oe1_%d", resId), 1, &data, &len);
	else if (!Q_stricmp(Cvar_VariableString("fs_game"), "oe2")) {
		if (resId >= 2000 && resId <= 2013)
			OE_ReplaceDialogueEvents(va("oe2_%d", resId), 2, &data, &len);
		else if (resId == 1002)
			OE2_ReplaceDialogueStrings(&data, &len);
	}
	*size = len;
	return data;
}

static int OE_ResSize( int resId ) {
	const barEntry_t *e;
	const char *dlcMap = OE_DlcNativeStem(resId - 1999);
	const char *override = OE_ResOverride( resId );
	int len = override ? FS_ReadFile( override, NULL ) : -1;
	if (dlcMap) return FS_ReadFile(va("maps/%s.bsp", dlcMap), NULL);
	if ( len >= 0 )
		return len;
	len = FS_ReadFile( va( "bar/%d", resId ), NULL );
	if ( len >= 0 )
		return len;
	e = Bar_Find( &oe.bar, resId );
	if ( e && e->name[0] && ( len = FS_ReadFile( va( "bar/%s", e->name ), NULL ) ) >= 0 )
		return len;
	if (e && ((!Q_stricmp(Cvar_VariableString("fs_game"), "oe") && resId >= 6000 && resId <= 6009) ||
	          (!Q_stricmp(Cvar_VariableString("fs_game"), "oe2") && (resId == 1002 || (resId >= 2000 && resId <= 2013))))) {
		byte *contents = OE_ResLoad(resId, &len);
		if (!contents) return -1;
		free(contents);
		return len;
	}
	return e ? Bar_UncompressedSize( &oe.bar, e ) : -1;
}

int OE_EditorReadResource(int id, void *buffer, int capacity) {
	int size = 0;
	byte *data;
	if (!buffer)
		return OE_ResSize(id);
	data = OE_ResLoad(id, &size);
	if (!data)
		return -1;
	if (capacity >= size)
		Com_Memcpy(buffer, data, size);
	free(data);
	return size;
}

static unsigned OE_WavU16( const byte *p ) { return p[0] | (unsigned)p[1] << 8; }
static unsigned OE_WavU32( const byte *p ) { return OE_WavU16( p ) | OE_WavU16( p + 2 ) << 16; }

/* PK3 sound overrides may be ordinary PCM WAV. Convert them to the mixer's
 * 8 kHz mono format; the original BAR CMF path remains unchanged. */
static qboolean OE_WavDecode( const byte *b, int len, short **out, int *outSamples ) {
	unsigned fmt = 0, channels = 0, rate = 0, bits = 0, dataSize = 0;
	const byte *data = NULL;
	int p = 12, frames, samples, i;
	short *pcm;
	if ( len < 12 || memcmp( b, "RIFF", 4 ) || memcmp( b + 8, "WAVE", 4 ) ) return qfalse;
	while ( p <= len - 8 ) {
		unsigned n = OE_WavU32( b + p + 4 );
		if ( n > (unsigned)( len - p - 8 ) ) return qfalse;
		if ( !memcmp( b + p, "fmt ", 4 ) && n >= 16 ) {
			fmt = OE_WavU16( b + p + 8 ); channels = OE_WavU16( b + p + 10 );
			rate = OE_WavU32( b + p + 12 ); bits = OE_WavU16( b + p + 22 );
		} else if ( !memcmp( b + p, "data", 4 ) ) { data = b + p + 8; dataSize = n; }
		p += 8 + n + ( n & 1 );
	}
	if ( fmt != 1 || ( channels != 1 && channels != 2 ) || ( bits != 8 && bits != 16 ) ||
	     rate < 4000 || rate > 192000 || !data || !dataSize ) return qfalse;
	frames = (int)( dataSize / ( channels * ( bits / 8 ) ) );
	samples = (int)( (long long)frames * 8000 / rate );
	if ( frames < 1 || samples < 1 || samples > 8000000 ) return qfalse;
	pcm = malloc( (size_t)samples * sizeof( *pcm ) ); if ( !pcm ) return qfalse;
	for ( i = 0; i < samples; i++ ) {
		unsigned long long pos = (unsigned long long)i * rate * 65536 / 8000;
		int a = (int)( pos >> 16 ), frac = (int)( pos & 65535 ), c, v0 = 0, v1 = 0;
		if ( a >= frames ) a = frames - 1;
		for ( c = 0; c < (int)channels; c++ ) {
			int off0 = ( a * channels + c ) * ( bits / 8 ), off1 = ( ( a + 1 < frames ? a + 1 : a ) * channels + c ) * ( bits / 8 );
			if ( bits == 8 ) { v0 += ((int)data[off0] - 128) << 8; v1 += ((int)data[off1] - 128) << 8; }
			else { v0 += (int16_t)OE_WavU16( data + off0 ); v1 += (int16_t)OE_WavU16( data + off1 ); }
		}
		v0 /= (int)channels; v1 /= (int)channels;
		pcm[i] = (short)( v0 + (int)(((long long)( v1 - v0 ) * frac) >> 16) );
	}
	*out = pcm; *outSamples = samples; return qtrue;
}

static int OE_SndLoad( int resId ) {
	byte *cmf;
	short *pcm;
	int len, samples, i, h;

	for ( i = 0; i < oe.numSnd; i++ ) {
		if ( oe.sndRes[i] == resId )
			return oe.sndHandle[i];
	}
	cmf = OE_ResLoad( resId, &len );
	if ( !cmf )
		return 0;
	if ( !OE_WavDecode( cmf, len, &pcm, &samples ) && !Pmd_Decode( cmf, len, &pcm, &samples ) ) {
		free( cmf );
		return 0;
	}
	free( cmf );
	h = OE_AudioLoad( pcm, samples );
	if ( h && oe.numSnd < (int)ARRAY_LEN( oe.sndRes ) ) {
		oe.sndRes[oe.numSnd] = resId;
		oe.sndHandle[oe.numSnd] = h;
		oe.numSnd++;
	}
	return h;
}

/* ================================================================ the screen */

/* Return true only if the previous packed image is byte-identical. The game
 * still produced a new frame, even when only the hardware scene changed. */
static qboolean OE_ScreenUpdate( const unsigned short *px, int w, int h, int pitch ) {
	int y;

	if ( w <= 0 || h <= 0 || w > OE_MAX_SCREEN || h > OE_MAX_SCREEN || pitch < w )
		return qfalse;
	if ( w != oe.screenW || h != oe.screenH ) {
		free( oe.rgb565 );
		for ( oe.texW = 1; oe.texW < w; oe.texW <<= 1 )
			;
		for ( oe.texH = 1; oe.texH < h; oe.texH <<= 1 )
			;
		oe.rgb565 = calloc( (size_t)w * h, sizeof( unsigned short ) );
		if ( !oe.rgb565 ) {
			oe.screenW = oe.screenH = 0;
			return qfalse;
		}
		oe.screenW = w;
		oe.screenH = h;
	} else if ( oe.hw && pitch == w && !memcmp(oe.rgb565, px, (size_t)w * h * sizeof(*px)) ) {
		oe.screenVersion++;
		return qtrue;
	}
	if ( pitch == w ) {
		Com_Memcpy( oe.rgb565, px, (size_t)w * h * sizeof( unsigned short ) );
	} else {
		for ( y = 0; y < h; y++ )
			Com_Memcpy( oe.rgb565 + (size_t)y * w, px + (size_t)y * pitch, w * sizeof( unsigned short ) );
	}
	oe.screenVersion++;
	return qfalse;
}

/* The last frame: w x h RGB565 pixels (w per row), for a texture of texW x texH */
const unsigned short *OE_ScreenImage( int *w, int *h, int *texW, int *texH, int *version ) {
	*w = oe.screenW;
	*h = oe.screenH;
	*texW = oe.texW;
	*texH = oe.texH;
	*version = oe.screenVersion;
	return oe.rgb565;
}

/* PPM of the phone screen, as the ports' OE_SHOT and "shot PATH" wrote */
static void OE_WritePPM( const char *path ) {
	FILE *f;
	int i;
	if ( !oe.rgb565 )
		return;
	f = fopen( path, "wb" );
	if ( !f ) {
		Com_Printf( "Cannot write %s\n", path );
		return;
	}
	fprintf( f, "P6\n%d %d\n255\n", oe.screenW, oe.screenH );
	for ( i = 0; i < oe.screenW * oe.screenH; i++ ) {
		unsigned c = oe.rgb565[i];
		byte rgb[3];
		rgb[0] = (byte)( ( ( c >> 11 ) & 31 ) * 255 / 31 );
		rgb[1] = (byte)( ( ( c >> 5 ) & 63 ) * 255 / 63 );
		rgb[2] = (byte)( ( c & 31 ) * 255 / 31 );
		fwrite( rgb, 1, 3, f );
	}
	fclose( f );
}

static void OE_WriteShot( int tick ) {
	if ( oe.shotDir[0] )
		OE_WritePPM( va( "%s/tick%05d.ppm", oe.shotDir, tick ) );
}

/* ================================================================ system calls */

static qboolean OE_Range( intptr_t addr, int len ) {
	if ( len < 0 || !VM_ValidRange( addr, len ) ) {
		Com_Error( ERR_DROP, "oegame: bad buffer in a system call" );
		return qfalse;
	}
	return qtrue;
}

static int OE_Clock( void ) {
	return oe.vclock ? oe.vnow : Sys_Milliseconds();
}

static int OE_TimeOfDayMs( void ) {
	time_t t;
	const struct tm *lt;
	if ( oe.vclock )
		return (int)( (unsigned)OE_Clock() % 86400000u );
	t = time( NULL );
	lt = localtime( &t );
	if ( !lt )
		return (int)( (unsigned)OE_Clock() % 86400000u );
	return ( lt->tm_hour * 3600 + lt->tm_min * 60 + lt->tm_sec ) * 1000 + (int)( (unsigned)OE_Clock() % 1000u );
}

static qboolean OE_RpgAssetPathValid( intptr_t address, const char *path ) {
	int i;
	if ( !path || !VM_ValidRange( address, 1 ) || path[0] == '/' || !path[0] )
		return qfalse;
	for ( i = 0; i <= 128; i++ ) {
		char c;
		if ( !VM_ValidRange( address, i + 1 ) )
			return qfalse;
		c = path[i];
		if ( !c )
			return strstr( path, ".." ) ? qfalse : qtrue;
		if ( !( ( c >= 'a' && c <= 'z' ) || ( c >= 'A' && c <= 'Z' ) ||
			( c >= '0' && c <= '9' ) || c == '_' || c == '-' || c == '.' || c == '/' || c == ' ' ) )
			return qfalse;
	}
	return qfalse;
}

#define OE_MAX_RPG_ASSET (64 * 1024 * 1024)

static int OE_IpaLocate( unzFile archive, const oeGameDesc_t *game, const char *path ) {
	char entry[256];
	unz_file_info info;

	Com_sprintf( entry, sizeof( entry ), "%s%s", game->ipaPackages, path );
	if ( unzLocateFile( archive, entry, 2 ) != UNZ_OK ||
		unzGetCurrentFileInfo( archive, &info, NULL, 0, NULL, 0, NULL, 0 ) != UNZ_OK ||
		info.uncompressed_size > OE_MAX_RPG_ASSET || (info.flag & 1) )
		return -1;
	return (int)info.uncompressed_size;
}

static unzFile OE_FindIpa( const oeGameDesc_t *game, qboolean announce ) {
	static const char *roots[] = { "fs_homepath", "fs_basepath" };
	int i;

	for ( i = 0; i < ARRAY_LEN( roots ); i++ ) {
		const char *root = Cvar_VariableString( roots[i] );
		char **files;
		int count, j;
		unzFile selected = NULL;
		const char *selectedName = NULL;

		if ( !root[0] )
			continue;
		files = Sys_ListFiles( FS_BuildOSPath( root, game->dir, "" ), ".ipa", NULL, &count, qfalse );
		for ( j = 0; j < count; j++ ) {
			unzFile archive;
			if ( selectedName && Q_stricmp( files[j], selectedName ) >= 0 )
				continue;
			archive = unzOpen( FS_BuildOSPath( root, game->dir, files[j] ) );
			if ( !archive )
				continue;
			if ( OE_IpaLocate( archive, game, "newMappings.bin" ) <= 0 ||
				OE_IpaLocate( archive, game, "entities.bin" ) <= 0 ) {
				unzClose( archive );
				continue;
			}
			if ( selected )
				unzClose( selected );
			selected = archive;
			selectedName = files[j];
		}
		if ( selected && announce )
			Com_Printf( "%s: using %s\n", game->title, FS_BuildOSPath( root, game->dir, selectedName ) );
		if ( files )
			Sys_FreeFileList( files );
		if ( selected )
			return selected;
	}
	return NULL;
}

static int OE_IpaRead( unzFile archive, const oeGameDesc_t *game, const char *path,
	int offset, void *out, int capacity ) {
	byte discard[4096];
	int length = OE_IpaLocate( archive, game, path );
	int wanted, read = 0;

	if ( offset >= length || capacity <= 0 || unzOpenCurrentFile( archive ) != UNZ_OK )
		return 0;
	wanted = capacity < length - offset ? capacity : length - offset;
	while ( offset > 0 ) {
		int chunk = offset < (int)sizeof( discard ) ? offset : (int)sizeof( discard );
		int n = unzReadCurrentFile( archive, discard, chunk );
		if ( n <= 0 )
			break;
		offset -= n;
	}
	while ( offset == 0 && read < wanted ) {
		int n = unzReadCurrentFile( archive, (byte *)out + read, wanted - read );
		if ( n <= 0 )
			break;
		read += n;
	}
	return unzCloseCurrentFile( archive ) == UNZ_OK && read == wanted ? read : 0;
}

static void OE_RpgMapInfo_f( void ) {
	const oeGameDesc_t *game = OE_GameForDir( Cmd_Argv( 1 ) );
	const char *number = Cmd_Argv( 2 );
	char *end;
	long index = strtol( number, &end, 10 );
	unzFile archive;
	rpgMapInfo_t info;
	char name[32];
	int size;
	byte *data;

	if ( Cmd_Argc() != 3 || !game || !game->ipaPackages || end == number ||
		*end || index < 0 || index > 9999 ) {
		Com_Printf( "Usage: rpg_mapinfo <wolf|d2rpg> <map index, starting at 0>\n" );
		return;
	}
	archive = OE_FindIpa( game, qtrue );
	if ( !archive ) {
		Com_Printf( "%s: no matching IPA found.\n", game->title );
		return;
	}
	Com_sprintf( name, sizeof( name ), "model_%04d.bin", (int)index );
	size = OE_IpaLocate( archive, game, name );
	data = size > 0 ? malloc( size ) : NULL;
	if ( data && OE_IpaRead( archive, game, name, 0, data, size ) == size &&
		R_RpgMapInfo( data, size, !Q_stricmp( game->dir, "d2rpg" ), &info ) ) {
		Com_Printf( "%s: %s, %d BSP nodes, %d leaves, %d polygons, up to %d vertices per polygon.\n",
			game->title, name, info.nodes, info.leaves, info.polygons, info.largestPolygon );
	} else {
		Com_Printf( "%s: %s is missing or has an invalid version 3 geometry section.\n", game->title, name );
	}
	free( data );
	unzClose( archive );
}

static intptr_t OE_SystemCalls( intptr_t *args ) {
	switch ( args[0] ) {
	case OE_TRAP_PRINT:
		Com_Printf( "%s", (const char *)VMA( 1 ) );
		return 0;
	case OE_TRAP_ERROR:
		Com_Error( ERR_DROP, "%s", (const char *)VMA( 1 ) );
		return 0;
	case OE_TRAP_MILLISECONDS:
		return OE_Clock();
	case OE_TRAP_VIRTUAL_CLOCK:
		return oe.vclock;
	case OE_TRAP_TIME_OF_DAY_MS:
		return OE_TimeOfDayMs();

	case OE_TRAP_CVAR_VARIABLE_STRING:
		if ( OE_Range( args[2], (int)args[3] ) )
			Cvar_VariableStringBuffer( VMA( 1 ), VMA( 2 ), (int)args[3] );
		return 0;
	case OE_TRAP_CVAR_SET:
		Cvar_Set( VMA( 1 ), VMA( 2 ) );
		return 0;
	case OE_TRAP_ARGC:
		return Cmd_Argc();
	case OE_TRAP_ARGV:
		if ( OE_Range( args[2], (int)args[3] ) )
			Cmd_ArgvBuffer( (int)args[1], VMA( 2 ), (int)args[3] );
		return 0;

	case OE_TRAP_GAMEDATA_SIZE:
        if (args[1] == OE_DATA_LOCALIZATION) return Cvar_VariableIntegerValue("fs_externalLocalization") ? FS_ReadFile(va("localization/%s.lang", Cvar_VariableString("cl_language")), NULL) : -1;
		return args[1] == OE_DATA_MOD && oe.mod ? oe.modSize : -1;
	case OE_TRAP_GAMEDATA_READ: {
		int ofs = (int)args[2], len = (int)args[4];
        if (args[1] == OE_DATA_LOCALIZATION) {
            void *text = NULL;
            int n;
            if (!Cvar_VariableIntegerValue("fs_externalLocalization") || ofs != 0 || len <= 0 || !OE_Range(args[3], len)) return 0;
            n = FS_ReadFile(va("localization/%s.lang", Cvar_VariableString("cl_language")), &text);
            if (n == len && text) Com_Memcpy(VMA(3), text, len);
            if (text) FS_FreeFile(text);
            return n == len ? len : 0;
        }
		if ( args[1] != OE_DATA_MOD || !oe.mod || ofs < 0 || len <= 0 || ofs >= oe.modSize )
			return 0;
		if ( len > oe.modSize - ofs )
			len = oe.modSize - ofs;
		if ( !OE_Range( args[3], len ) )
			return 0;
		Com_Memcpy( VMA( 3 ), oe.mod + ofs, len );
		return len;
	}

	case OE_TRAP_DOOM_ASSET_SIZE: {
		const char *path = (const char *)VMA( 1 );
		if ( !OE_RpgAssetPathValid( args[1], path ) )
			return -1;
		if ( oe.ipa )
			return OE_IpaLocate( oe.ipa, oe.game, path );
		if ( Q_stricmp( Cvar_VariableString( "fs_game" ), "doomrpg" ) )
			return -1;
		return FS_ReadFile( path, NULL );
	}
	case OE_TRAP_DOOM_ASSET_READ: {
		void *buf = NULL;
		const char *path = (const char *)VMA( 1 );
		int len, offset = (int)args[2], cap = (int)args[4];
		if ( !OE_RpgAssetPathValid( args[1], path ) ||
			offset < 0 || cap < 0 || cap > OE_MAX_RPG_ASSET || !OE_Range( args[3], cap ) )
			return 0;
		if ( oe.ipa )
			return OE_IpaRead( oe.ipa, oe.game, path, offset, VMA( 3 ), cap );
		if ( Q_stricmp( Cvar_VariableString( "fs_game" ), "doomrpg" ) )
			return 0;
		len = FS_ReadFile( path, &buf );
		if ( len < 0 || !buf || offset >= len ) { if ( buf ) FS_FreeFile( buf ); return 0; }
		if ( len - offset > cap ) len = cap; else len -= offset;
		Com_Memcpy( VMA( 3 ), (byte *)buf + offset, len );
		FS_FreeFile( buf );
		return len;
	}
	case OE_TRAP_DOOM_SOUND_LOAD: {
		short *pcm = NULL;
		int samples = 0, size = (int)args[2], handle;
		if ( Q_stricmp( Cvar_VariableString( "fs_game" ), "doomrpg" ) || size < 12 || size > 16 * 1024 * 1024 ||
			!OE_Range( args[1], size ) || !OE_WavDecode( VMA( 1 ), size, &pcm, &samples ) )
			return 0;
		handle = OE_AudioLoad( pcm, samples );
		return handle;
	}
	case OE_TRAP_RES_SIZE:
		if ( oe.namedMap.data && !oe.game->dsRom && args[1] == oe.namedMap.resource )
			return oe.namedMap.size;
		return OE_ResSize( (int)args[1] );
	case OE_TRAP_RES_READ: {
		int len, size = (int)args[3];
		byte *data;
		if ( !OE_Range( args[2], size ) )
			return 0;
		if ( oe.namedMap.data && !oe.game->dsRom && args[1] == oe.namedMap.resource ) {
			len = MIN( size, oe.namedMap.size );
			Com_Memcpy( VMA( 2 ), oe.namedMap.data, len );
			return len;
		}
		if ( !( data = OE_ResLoad( (int)args[1], &len ) ) )
			return 0;
		if ( len > size )
			len = size;
		Com_Memcpy( VMA( 2 ), data, len );
		free( data );
		return len;
	}
	case OE_TRAP_RES_STRING:
		if ( !OE_Range( args[2], (int)args[3] ) || args[3] <= 0 )
			return -1;
		return Bar_LoadString( &oe.bar, (int)args[1], VMA( 2 ), (int)args[3] );

	case OE_TRAP_FILE_OPEN:
		return OE_FileOpen( VMA( 1 ), (int)args[2] );
	case OE_TRAP_FILE_READ:
		if ( !OE_Range( args[2], (int)args[3] ) )
			return 0;
		return OE_FileRead( (int)args[1], VMA( 2 ), (int)args[3] );
	case OE_TRAP_FILE_WRITE:
		if ( !OE_Range( args[2], (int)args[3] ) )
			return 0;
		return OE_FileWrite( (int)args[1], VMA( 2 ), (int)args[3] );
	case OE_TRAP_FILE_SEEK:
		return OE_FileSeek( (int)args[1], (int)args[2], (int)args[3] );
	case OE_TRAP_FILE_SIZE:
		return OE_FileSize( (int)args[1] );
	case OE_TRAP_FILE_CLOSE:
		OE_FileClose( (int)args[1] );
		return 0;
	case OE_TRAP_FILE_REMOVE:
		return OE_FileRemove( VMA( 1 ) );
	case OE_TRAP_FILE_EXISTS:
		return OE_FileExists( VMA( 1 ) );
	case OE_TRAP_FILE_LAST_ERROR:
		return OE_FileLastError();

	case OE_TRAP_SCREEN_UPDATE: {
		/* up to a 4K-and-more device screen in the HD mode */
		int w = (int)args[2], h = (int)args[3], pitch = (int)args[4];
		if ( w <= 0 || h <= 0 || pitch < w || w > OE_MAX_SCREEN || h > OE_MAX_SCREEN || pitch > OE_MAX_SCREEN )
			return 0;
		if ( OE_Range( args[1], ( ( h - 1 ) * pitch + w ) * 2 ) ) {
			CL_HwPrepareSprites(VMA(1),w,h,pitch);
			qboolean unchanged = OE_ScreenUpdate( VMA( 1 ), w, h, pitch );
			if ( oe.hw )
				CL_HwScreen( VMA( 1 ), w, h, pitch, unchanged );
		}
		return 0;
	}

	case OE_TRAP_WINDOW_SIZE: {
		int w, h;
		if ( !OE_Range( args[1], sizeof( int ) ) || !OE_Range( args[2], sizeof( int ) ) )
			return 0;
		CL_WindowSize( &w, &h );
		*(int *)VMA( 1 ) = w;
		*(int *)VMA( 2 ) = h;
		return 0;
	}

	case OE_TRAP_RPG_LEAF: {
		int size = (int)args[2], tiles = (int)args[4], capacity = (int)args[6];
		if ( !oe.hw || !oe.ipa || size <= 0 || size > 65535 || tiles <= 0 || tiles > 512 ||
			capacity < 0 || capacity > OE_HW_MAX_QUADS )
			return -1;
		if ( !OE_Range( args[1], size ) || !OE_Range( args[3], tiles * sizeof( oeRpgTile_t ) ) ||
			!OE_Range( args[5], capacity * sizeof( oeHwQuad_t ) ) )
			return -1;
		return R_RpgLeafQuads( VMA( 1 ), size, VMA( 3 ), tiles,
			oe.game && !Q_stricmp( oe.game->dir, "d2rpg" ), VMA( 5 ), capacity );
	}
	case OE_TRAP_HW_TEXTURE: {
		const oeHwTexture_t *d;
		int n;
		if ( !oe.hw || !OE_Range( args[1], sizeof( oeHwTexture_t ) ) )
			return 0;
		d = VMA( 1 );
		if ( d->width <= 0 || d->height <= 0 || d->width > 1024 || d->height > 1024 )
			return 0;
		n = d->width * d->height;
		if ( !OE_Range( args[2], d->format == OE_HWTEX_RGB565 ? n * 2 : n ) )
			return 0;
		if ( d->format == OE_HWTEX_ROWS8 && !OE_Range( args[3], n ) )
			return 0;
		if ( d->format != OE_HWTEX_RGB565 && !OE_Range( args[4], 256 * 2 ) )
			return 0;
		CL_HwTexture( d, VMA( 2 ), d->format == OE_HWTEX_ROWS8 ? VMA( 3 ) : NULL,
			d->format != OE_HWTEX_RGB565 ? VMA( 4 ) : NULL );
		return 0;
	}
	case OE_TRAP_HW_SCENE: {
		const oeHwScene_t *s;
		if ( !oe.hw || !OE_Range( args[1], sizeof( oeHwScene_t ) ) )
			return 0;
		s = VMA( 1 );
		if ( s->screenPitch == 0 && args[4] == 0 ) {
			CL_HwScene( s, NULL, NULL, NULL );
			return 0;
		}
		if ( s->numQuads < 0 || s->numQuads > OE_HW_MAX_QUADS || s->numLights < 0 || s->numLights > OE_HW_MAX_LIGHTS || s->rect[0] < 0 || s->rect[1] < 0 ||
			s->rect[2] <= 0 || s->rect[3] <= 0 || s->rect[2] > s->screenPitch || s->screenPitch > OE_MAX_SCREEN ||
			s->rect[3] > OE_MAX_SCREEN ) {
			if ( Cvar_VariableIntegerValue( "oe_dsTrace" ) )
				Com_Printf( "OE_TRAP_HW_SCENE: refused (rect %d %d %d %d pitch %d quads %d)\n", s->rect[0], s->rect[1],
					s->rect[2], s->rect[3], s->screenPitch, s->numQuads );
			return 0;
		}
		if ( !OE_Range( args[2], s->numQuads * (int)sizeof( oeHwQuad_t ) ) || !OE_Range( args[3], 2048 * 2 ) ||
			!OE_Range( args[4], ( ( s->rect[3] - 1 ) * s->screenPitch + s->rect[2] ) * 2 ) )
			return 0;
		CL_HwScene( s, VMA( 2 ), VMA( 3 ), VMA( 4 ) );
		return 0;
	}
	case OE_TRAP_HW_FREEVIEW:
		if ( !oe.hw || !OE_Range( args[1], 4 * sizeof( int ) ) )
			return 0;
		return CL_HwFreeView( VMA( 1 ) );
	case OE_TRAP_FREE_POSE: {
		int offset = CL_FreePose( args[1], args[2] );
		return oe.hw ? 0 : offset;
	}
	case OE_TRAP_FREE_MOVE:
		if ( !OE_Range( args[1], sizeof( oeFreeMove_t ) ) )
			return 0;
		return CL_FreeMove( VMA( 1 ) );
    case OE_TRAP_SPAN: {
        const oeSpan_t *c;long long u,end,min,max;unsigned long long bytes;
        if(!OE_Range(args[1],sizeof(oeSpan_t))) return 0;c=VMA(1);
        if(c->game<1 || c->game>2 || c->mode<0 || c->mode>10 || c->count<=0 || c->count>131072 || c->pitch<=0 || c->pitch>131072) return 0;
        bytes=((unsigned long long)(c->count-1)*c->pitch+1)*2;
        if(bytes>0x7fffffff || !OE_Range(args[2],(int)bytes))return 0;
        if(c->mode!=8) {
            u=(long long)(((unsigned long long)(unsigned)c->uHi<<32)|(unsigned)c->uLo);
            end=u+(long long)c->du*(c->count-1);min=u<end?u:end;max=u>end?u:end;
            if(min<0 || c->texCount<=0 || c->texCount>16777216 || (max>>12)>=c->texCount ||
               !OE_Range(args[3],c->texCount) || !OE_Range(args[4],512)) return 0;
        }
        CL_HwSpriteBarrier();R_OE_Span(c,VMA(2),VMA(3),VMA(4));return 0;
    }
    case OE_TRAP_FLAT: {
        const oeFlat_t *c;const unsigned short *tiles[1024];int i,n;unsigned long long bytes;
        if(!OE_Range(args[1],sizeof(oeFlat_t))) return 0;c=VMA(1);
        if(c->pitch<=0 || c->pitch>131072 || c->width<=0 || c->width>c->pitch || c->viewW<=0 || c->viewW>131072 ||
           c->viewH<=0 || c->viewH>131072 || c->y0 < -131072 || c->y1>131072 || c->y1<=c->y0 ||
           c->y1-c->y0>131072 || c->x < -131072 || c->x>131072) return 0;
        bytes=((unsigned long long)(c->y1-c->y0-1)*c->pitch+c->width)*2;
        if(bytes>0x7fffffff || !OE_Range(args[2],(int)bytes))return 0;
        n=c->perTile?1024:1;
        if(!OE_Range(args[3],n*(VM_IsNative(oe.vm)?sizeof(intptr_t):4)))return 0;
        for(i=0;i<n;i++) {
            intptr_t address=VM_IsNative(oe.vm)?((intptr_t *)VMA(3))[i]:((unsigned *)VMA(3))[i];
            if(!OE_Range(address,8192))return 0;
            tiles[i]=VM_ArgPtr(address);
        }
        R_OE_Flat(c,VMA(2),tiles);return 0;
    }
    case OE_TRAP_CONVERT: {
        const oeConvert_t *c;unsigned long long dstBytes,srcBytes;
        if(!OE_Range(args[1],sizeof(oeConvert_t)))return 0;c=VMA(1);
        if(c->mode<0 || c->mode>4 || c->count<=0 || c->count>16777216)return 0;
        dstBytes=(unsigned long long)c->count*2;srcBytes=c->count;
        if(c->mode==0) {
            if(c->width<=0 || c->height<=0 || c->width>8192 || c->height>8192 || c->count!=(long long)c->width*c->height ||
               c->dstPitch<c->width || c->dstPitch>131072 || (c->bpp!=4 && c->bpp!=8) || c->srcPitch<(c->width*c->bpp+7)/8 || c->srcPitch>131072)return 0;
            dstBytes=((unsigned long long)(c->height-1)*c->dstPitch+c->width)*2;
            srcBytes=(unsigned long long)c->height*c->srcPitch;
        } else if(c->mode!=3) {
            if(c->bpp!=4 && c->bpp!=8)return 0;
            srcBytes=c->bpp==4?(c->count+1)/2:c->count;if(c->mode==4)srcBytes*=2;
        }
        if(dstBytes>0x7fffffff || !OE_Range(args[3],(int)dstBytes))return 0;
        if(c->mode!=3 && (srcBytes>0x7fffffff || !OE_Range(args[2],(int)srcBytes) || !OE_Range(args[4],512)))return 0;
        R_OE_Convert(c,VMA(2),VMA(3),VMA(4));return 0;
    }
    case OE_TRAP_PALETTE:
        if((args[1]!=1 && args[1]!=2) || !OE_Range(args[2],512) || !OE_Range(args[3],512))return 0;
        R_OE_Palette((int)args[1],VMA(2),VMA(3),(int)args[4],(int)args[5]);return 0;
    case OE_TRAP_RASTER: {
        const oeRaster_t *c;
        unsigned long long n;
        if(!OE_Range(args[1],sizeof(oeRaster_t))) return 0;
        c=VMA(1);
        if(c->operation<0 || c->operation>OE_RASTER_CLEAR || c->dstW<=0 || c->dstW>8192 || c->dstH<=0 || c->dstH>8192 ||
           c->dstScale<1 || c->dstScale>16 || c->dstPitch<c->dstW*c->dstScale || c->dstPitch>131072 ||
           c->dx < -32768 || c->dx>32768 || c->dy < -32768 || c->dy>32768 || c->w<0 || c->w>32768 || c->h<0 || c->h>32768) return 0;
        n=((unsigned long long)c->dstPitch*(c->dstH*c->dstScale-1)+c->dstW*c->dstScale)*2;
        if(n>0x7fffffff || !OE_Range(args[2],(int)n)) return 0;
        if(c->operation==OE_RASTER_BITMAP || c->operation==OE_RASTER_IMAGE) {
            if(c->srcW<=0 || c->srcW>8192 || c->srcH<=0 || c->srcH>8192 || c->srcScale<1 || c->srcScale>16 ||
               c->srcPitch<c->srcW*c->srcScale || c->srcPitch>131072 || c->sx < -32768 || c->sx>32768 || c->sy < -32768 || c->sy>32768) return 0;
            n=((unsigned long long)c->srcPitch*(c->srcH*c->srcScale-1)+c->srcW*c->srcScale)*2;
            if(n>0x7fffffff || !OE_Range(args[3],(int)n)) return 0;
        }
        if(c->operation==OE_RASTER_IMAGE && c->game!=1 && c->game!=2)return 0;
        if(c->operation>=OE_RASTER_LINE && (c->sx < -65536 || c->sx>65536 || c->sy < -65536 || c->sy>65536 ||
            c->clipX < -65536 || c->clipX>65536 || c->clipY < -65536 || c->clipY>65536 || c->clipW<0 || c->clipW>65536 || c->clipH<0 || c->clipH>65536))return 0;
        if((c->operation==OE_RASTER_FADE || c->operation==OE_RASTER_TINT) && (c->w>c->dstW || c->h>c->dstH || c->dstScale!=1))return 0;
        if(c->operation==OE_RASTER_FADE || c->operation==OE_RASTER_TINT ||
           (c->operation==OE_RASTER_IMAGE && ((c->game==1 && ((c->blend>=4&&c->blend<=10)||c->blend==15)) ||
             (c->game==2 && ((c->blend>=1&&c->blend<=7)||c->blend==11)))))
            CL_HwRasterBarrier(c,VMA(2));
        if(c->operation==OE_RASTER_BITMAP || c->operation==OE_RASTER_IMAGE)
            CL_HwSpriteSourceBarrier(VMA(3),c->srcPitch,c->srcH*c->srcScale);
        R_OE_Raster(c,VMA(2),(c->operation==OE_RASTER_BITMAP || c->operation==OE_RASTER_IMAGE)?VMA(3):NULL);
        return 0;
    }
	case OE_TRAP_POINTER: {
		int *out;
		if ( !OE_Range( args[1], 3 * sizeof( int ) ) )
			return 0;
		out = VMA( 1 );
		if ( args[2] )
			oe.pointerUntil = Sys_Milliseconds() + 250;	/* (the game asks on every tick while it wants it) */
		return CL_GamePointer( &out[0], &out[1], &out[2] );
	}
	case OE_TRAP_DS_UI_IMAGE: {
		int capacity=(int)args[4];
		if(capacity<0 || capacity>1024*1024 || !OE_Range(args[5],3*sizeof(int)) ||
		   (args[3] && !OE_Range(args[3],capacity*2)))return 0;
		return CL_DsUiImage((unsigned)args[1],(int)args[2],args[3]?VMA(3):NULL,capacity,VMA(5));
	}
	case OE_TRAP_HD_SPRITE: {
		const oeHdSprite_t *c;
		if(!OE_Range(args[1],sizeof(*c)))return 0;c=VMA(1);
		if(c->width<1||c->height<1||c->width>8192||c->height>8192||c->pitch<c->width||c->pitch>8192||
		   c->drawW<1||c->drawH<1||c->drawW>16384||c->drawH>16384||
		   c->x < -16384||c->x>16384||c->y < -16384||c->y>16384||
		   !OE_Range(args[2],((c->height-1)*c->pitch+c->width)*2))return 0;
		return OE_HdSprite(c,VMA(2));
	}
	case OE_TRAP_HW_MAP:
		OE_ResSetMapTexels(OE_DlcNativeStem((int)args[1] - 1999));
		CL_BrewDsMap((int)args[1]);
		return 0;
	case OE_TRAP_HW_GAME_MAP: {
		const char *name = (const char *)args[1];
		const char *p;
		if (!oe.game || Q_stricmp(oe.game->dir, "doomrpg") || !name || !name[0] || strlen(name) >= 16) return 0;
		for (p = name; *p; p++) if (!((*p >= 'a' && *p <= 'z') || (*p >= 'A' && *p <= 'Z') ||
			(*p >= '0' && *p <= '9') || *p == '_' || *p == '-')) return 0;
		CL_HwSelectGameBSP(name);
		return 0;
	}
	case OE_TRAP_RES_IMAGE: {
		int *info, maxPixels = (int)args[3];
		if ( !OE_Range( args[4], 3 * sizeof( int ) ) || maxPixels < 0 || ( args[2] && !OE_Range( args[2], maxPixels * 2 ) ) )
			return 0;
		info = VMA( 4 );
		return OE_ResImage( (int)args[1], info[2], args[2] ? VMA( 2 ) : NULL, maxPixels, &info[0], &info[1] );
	}
	case OE_TRAP_EXPORT_FILE: {
		int len = (int)args[3], w = (int)args[4], h = (int)args[5];
		if ( w > 0 && h > 0 ) {
			if ( w > 8192 || h > 8192 )
				return 0;
			len = w * h * 4;
		}
		if ( len < 0 || !OE_Range( args[2], len ) )
			return 0;
		OE_ExportFile( VMA( 1 ), VMA( 2 ), len, w, h );
		return 0;
	}
	case OE_TRAP_DS_FILE: {
		int size = (int)args[3];
		int named;
		if ( !oe.game || !oe.game->dsRom || size < 0 || ( args[2] && !OE_Range( args[2], size ) ) )
			return -1;
		named = OE_ReadNamedDsBSP(VMA(1),args[2] ? VMA(2) : NULL,size);
		if ( named >= 0 ) return named;
		return CL_DsFile( VMA( 1 ), args[2] ? VMA( 2 ) : NULL, args[2] ? size : 0 );
	}
	case OE_TRAP_DS_MAP:
		return oe.game && oe.game->dsRom && oe.hw ? CL_DsModuleMap( VMA( 1 ) ) : 0;
	case OE_TRAP_DS_SPRITES: {
		int n = (int)args[2];
		if ( !oe.game || !oe.game->dsRom || n < 0 || n > OE_DS_MAX_SPRITES || !OE_Range( args[1], n * (int)sizeof( oeDsSprite_t ) ) )
			return 0;
		CL_DsSprites( VMA( 1 ), n );
		return 0;
	}
	case OE_TRAP_EXEC:
		/* ahead of what is queued, run once the module returns (never inside it) */
		Cbuf_ExecuteText( EXEC_INSERT, va( "%s\n", (const char *)VMA( 1 ) ) );
		return 0;
	case OE_TRAP_CUSTOM_MAP: {
		const int index = (int)args[1], capacity = (int)args[3];
		if (index == -1) return OE_CustomMapMenu(index,NULL,0);
		if (index == -2) return oe.namedMap.data != NULL;
		if (index <= -3) {
			if (!oe.namedMap.compiled || !oe.namedMap.data || index < -32771 ||
			    (!oe.game->dsRom && Q_stricmp(oe.game->dir, "oe2"))) return 0;
			if (index == -3)
				return OE_CompiledMapString(oe.namedMap.data,oe.namedMap.size,oe.game->dsRom ? qtrue : qfalse,-1,NULL,0);
			if (capacity <= 0 || capacity > 4096 || !OE_Range(args[2],capacity)) return 0;
			return OE_CompiledMapString(oe.namedMap.data,oe.namedMap.size,oe.game->dsRom ? qtrue : qfalse,-4-index,VMA(2),capacity);
		}
		if (capacity <= 0 || capacity > MAX_QPATH || !OE_Range(args[2],capacity)) return 0;
		return OE_CustomMapMenu(index,VMA(2),capacity);
	}

	case OE_TRAP_SND_LOAD:
		return OE_SndLoad( (int)args[1] );
	case OE_TRAP_SND_PLAY:
		OE_AudioPlay( (int)args[1], (int)args[2], (int)args[3] );
		return 0;
	case OE_TRAP_SND_STOP:
		OE_AudioStop( (int)args[1] );
		return 0;
	case OE_TRAP_SND_IS_PLAYING:
		return OE_AudioIsPlaying( (int)args[1] );
	case OE_TRAP_SND_SET_VOLUME:
		OE_AudioSetVolume( (int)args[1], (int)args[2] );
		return 0;

	case OE_TRAP_VIBRATE:
		return 0;	/* the phone buzzed; nothing to do on a PC */
	case OE_TRAP_SET_WINDOW_TITLE:
		Sys_SetWindowTitle( VMA( 1 ) );
		return 0;
	case OE_TRAP_PIPE_WRITE:
		if ( oe.capture ) {
			fputs( VMA( 1 ), oe.capture );
		} else {
			fputs( VMA( 1 ), stdout );
			fflush( stdout );
		}
		return 0;

	case OE_TRAP_MEMSET:
		if ( OE_Range( args[1], (int)args[3] ) )
			Com_Memset( VMA( 1 ), (int)args[2], (int)args[3] );
		return args[1];
	case OE_TRAP_MEMCPY:
		if ( OE_Range( args[1], (int)args[3] ) && OE_Range( args[2], (int)args[3] ) )
			Com_Memcpy( VMA( 1 ), VMA( 2 ), (int)args[3] );
		return args[1];
	case OE_TRAP_MEMMOVE:
		if ( OE_Range( args[1], (int)args[3] ) && OE_Range( args[2], (int)args[3] ) )
			memmove( VMA( 1 ), VMA( 2 ), (size_t)args[3] );
		return args[1];
	case OE_TRAP_SQRT: {
		floatint_t fi;
		fi.f = (float)sqrt( VMF( 1 ) );
		return fi.i;
	}
	case OE_TRAP_SIN: {
		floatint_t fi;
		fi.f = (float)sin( VMF( 1 ) );
		return fi.i;
	}
	}
	Com_Error( ERR_DROP, "oegame: bad system call %ld", (long)args[0] );
	return 0;
}

/* ================================================================ QA hooks */

static int OE_KeyByName( const char *s ) {
	int i;
	for ( i = 0; i < (int)NUM_PHONE_KEYS; i++ ) {
		if ( !Q_stricmp( s, phoneKeys[i].name ) )
			return phoneKeys[i].avk;
	}
	return (int)strtol( s, NULL, 16 );
}

static void OE_ParseHooks( void ) {
	const char *k = OE_Env( "KEYS" ), *a = OE_Env( "SHOT_AT" ), *s;
	char *buf, *tok;

	oe.maxTicks = OE_Env( "TICKS" ) ? atoi( OE_Env( "TICKS" ) ) : -1;
	oe.pipe = OE_Env( "PIPE" ) != NULL;
	oe.vclock = oe.pipe || OE_Env( "VCLOCK" ) != NULL;
	s = OE_Env( "SHOT" );
	Q_strncpyz( oe.shotDir, s ? s : "", sizeof( oe.shotDir ) );

	if ( k && ( buf = malloc( strlen( k ) + 1 ) ) ) {
		strcpy( buf, k );
		oe.scriptKeys = malloc( sizeof( scriptKey_t ) * ( strlen( k ) / 2 + 1 ) );
		for ( tok = strtok( buf, "," ); tok && oe.scriptKeys; tok = strtok( NULL, "," ) ) {
			char *c = strchr( tok, ':' );
			if ( !c )
				continue;
			*c = 0;
			oe.scriptKeys[oe.numScriptKeys].tick = atoi( tok );
			oe.scriptKeys[oe.numScriptKeys].avk = OE_KeyByName( c + 1 );
			oe.numScriptKeys++;
		}
		free( buf );
	}
	s = OE_Env( "CMDS" );
	if ( s && ( buf = malloc( strlen( s ) + 1 ) ) ) {
		strcpy( buf, s );
		oe.scriptCmds = malloc( sizeof( scriptCmd_t ) * ( strlen( s ) / 2 + 1 ) );
		for ( tok = strtok( buf, ";" ); tok && oe.scriptCmds; tok = strtok( NULL, ";" ) ) {
			char *c = strchr( tok, ':' );
			if ( !c )
				continue;
			*c = 0;
			oe.scriptCmds[oe.numScriptCmds].tick = atoi( tok );
			Q_strncpyz( oe.scriptCmds[oe.numScriptCmds].cmd, c + 1, sizeof( oe.scriptCmds[0].cmd ) );
			oe.numScriptCmds++;
		}
		free( buf );
	}
	if ( a && ( buf = malloc( strlen( a ) + 1 ) ) ) {
		strcpy( buf, a );
		oe.shotTicks = malloc( sizeof( int ) * ( strlen( a ) / 2 + 1 ) );
		for ( tok = strtok( buf, "," ); tok && oe.shotTicks; tok = strtok( NULL, "," ) )
			oe.shotTicks[oe.numShotTicks++] = atoi( tok );
		free( buf );
	}

	/* what the game code read from the environment, for the QVM (its getenv reads cvars) */
	if ( OE_Env( "SEED" ) )
		Cvar_Set( "oe_seed", OE_Env( "SEED" ) );
	if ( OE_Env( "KEYLOG" ) )
		Cvar_Set( va( "%s_KEYLOG", oe.game->envPrefix ), OE_Env( "KEYLOG" ) );
}

static void OE_SendEvent( int evt, int wParam, int dwParam ) {
	if ( oe.vm )
		VM_Call( oe.vm, OE_GAME_EVENT, evt, wParam, dwParam );
}

/* runs a console line as a game command (the developer and QA commands live in the module) */
static qboolean OE_RunGameCommand( const char *line ) {
	Cmd_TokenizeString( line );
	return oe.vm && VM_Call( oe.vm, OE_GAME_CONSOLE_COMMAND );
}

/*
 * OE_PIPE: before every tick, one status line on stdout (the game prints it),
 * then one command line from stdin is run, then the tick runs. Commands:
 * empty = just tick; phone key names separated by spaces; "shot PATH";
 * "ents PATH" (the game's entity list into PATH); "god", "noclip", "tp X Y",
 * "raise C V" (game commands); "quit" or EOF ends the run.
 */
static qboolean OE_PipeTick( int tick ) {
	char line[4096], *tok;

	OE_RunGameCommand( va( "pipestatus %d", tick ) );
#ifndef _WIN32
	{
		/* the tty console made stdin non-blocking; the protocol waits for each line */
		int fl = fcntl( fileno( stdin ), F_GETFL, 0 );
		if ( fl != -1 && ( fl & O_NONBLOCK ) )
			fcntl( fileno( stdin ), F_SETFL, fl & ~O_NONBLOCK );
	}
#endif
	if ( !fgets( line, sizeof( line ), stdin ) )
		return qfalse;
	line[strcspn( line, "\r\n" )] = 0;
	if ( !strcmp( line, "quit" ) )
		return qfalse;
	if ( !strncmp( line, "shot ", 5 ) ) {
		OE_WritePPM( line + 5 );
	} else if ( !strncmp( line, "ents ", 5 ) ) {
		oe.capture = fopen( line + 5, "w" );
		if ( oe.capture ) {
			OE_RunGameCommand( "ents" );
			fclose( oe.capture );
			oe.capture = NULL;
		}
	} else if ( !strcmp( line, "god" ) || !strcmp( line, "noclip" ) || !strncmp( line, "tp ", 3 ) ||
		!strncmp( line, "raise ", 6 ) ) {
		OE_RunGameCommand( line );
	} else {
		for ( tok = strtok( line, " " ); tok; tok = strtok( NULL, " " ) )
			OE_SendEvent( EVT_KEY, OE_KeyByName( tok ), 0 );
	}
	return qtrue;
}

/* ================================================================ keys */

void OE_PhoneKey( int avk, qboolean down ) {
	int *count;
	if ( !oe.vm || avk < AVK_FIRST || avk > AVK_LAST )
		return;
	count = &oe.keyCount[avk - AVK_FIRST];
	if ( down ) {
		if ( ( *count )++ > 0 )
			return;		/* already held through another PC key */
		if ( oe.suspended )
			return;		/* the shell delivered no keys while the applet was suspended */
		OE_SendEvent( EVT_KEY, avk, 0 );
		oe.heldKey = avk;
		oe.nextRepeat = Sys_Milliseconds() + KEY_REPEAT_START;
	} else {
		if ( *count > 0 )
			( *count )--;
		if ( *count == 0 && avk == oe.heldKey )
			oe.heldKey = 0;
	}
}

static int OE_PhoneKeyArg( void ) {
	const char *name = Cmd_Argv( 0 ) + 1;	/* "+phone_up" */
	int i;
	if ( Q_stricmpn( name, "phone_", 6 ) )
		return 0;
	name += 6;
	for ( i = 0; i < (int)NUM_PHONE_KEYS; i++ ) {
		if ( !Q_stricmp( name, phoneKeys[i].name ) )
			return phoneKeys[i].avk;
	}
	return 0;
}

#define DS_MAP_NAME(name, group) name,
static const char *const oeDsMapNames[] = { OE_DS_MAP_TABLE(DS_MAP_NAME) };
#undef DS_MAP_NAME

static qboolean OE_DsLevelId( int resource ) {
	return resource >= 6000 && resource - 6000 < ARRAY_LEN(oeDsMapNames) &&
		Q_stricmp(oeDsMapNames[resource - 6000], "map_menu") != 0;
}

const char *OE_EditorLevelStem(int slot) {
	const char *replacement;
	if (!oe.game || slot<1) return NULL;
	if (oe.game->dsRom)
		return OE_DsLevelId(5999+slot) ? va("oeds_%s",oeDsMapNames[slot-1]) : NULL;
	if (!Q_stricmp(oe.game->dir,"oe2")) {
		replacement=FS_DlcMapStem(slot);
		if (replacement) return replacement;
		return slot<=14 ? va("oe2_%d",1999+slot) : NULL;
	}
	if (!Q_stricmp(oe.game->dir,"oe") && slot<=9) return va("oe1_%d",5999+slot);
	return NULL;
}

const char *OE_NamedMapOverride( int resource ) {
	return oe.namedMap.data && oe.namedMap.resource == resource ? oe.namedMap.stem :
		FS_DlcMapStem(resource - 1999);
}

qboolean OE_CustomMapWorld(const char *stem, char *world, vec3_t offset) {
	if (!oe.namedMap.world[0] || !stem || Q_stricmp(oe.namedMap.stem,stem)) return qfalse;
	Q_strncpyz(world,oe.namedMap.world,MAX_QPATH);
	VectorCopy(oe.namedMap.offset,offset);
	return qtrue;
}

const char *OE_NamedDsMapOverride( const char *name ) {
	return oe.namedMap.data && oe.game && oe.game->dsRom && OE_DsLevelId(oe.namedMap.resource) &&
		!Q_stricmp(name, oeDsMapNames[oe.namedMap.resource - 6000]) ? oe.namedMap.stem : NULL;
}

int OE_ReadNamedDsBSP( const char *path, void *buffer, int capacity ) {
	if ( !oe.namedMap.data || !oe.game || !oe.game->dsRom || !OE_DsLevelId(oe.namedMap.resource) ||
	     Q_stricmp(path, va("maps/%s.bsp", oeDsMapNames[oe.namedMap.resource - 6000])) )
		return -1;
	if ( buffer && capacity >= oe.namedMap.size )
		Com_Memcpy(buffer, oe.namedMap.data, oe.namedMap.size);
	return oe.namedMap.size;
}

static int OE_StockMapResource( const char *name, qboolean oe2, qboolean ds ) {
	int i;
	if (oe2)
		for (i = 1; i <= OE2_DLC_LAST_MAP; ++i) {
			const char *stem = FS_DlcMapStem(i);
			if (stem && !Q_stricmp(name, stem)) return i + 1999;
		}
	if ( ds ) {
		if ( !Q_stricmpn(name, "oeds_", 5) ) name += 5;
		for ( i = 0; i < ARRAY_LEN(oeDsMapNames); ++i )
			if ( OE_DsLevelId(6000+i) && !Q_stricmp(name, oeDsMapNames[i]) ) return 6000+i;
		return 0;
	}
	for ( i = oe2 ? 2000 : 6000; i <= (oe2 ? 2013 : 6008); ++i ) {
		const barEntry_t *entry = Bar_Find(&oe.bar,i);
		if ( !Q_stricmp(name, va(oe2 ? "oe2_%d" : "oe1_%d", i)) ||
		     (entry && !Q_stricmp(va("%s.bsp",name),entry->name)) )
			return i;
	}
	return 0;
}

static byte *OE_ReadStockMap(int resource, qboolean ds, int *length) {
	char path[MAX_QPATH];
	byte *bytes;
	if (!ds) return OE_ResLoad(resource,length);
	if (!OE_DsLevelId(resource)) return NULL;
	Com_sprintf(path,sizeof(path),"maps/%s.bsp",oeDsMapNames[resource-6000]);
	*length=CL_DsFile(path,NULL,0);
	if (*length<=0) return NULL;
	bytes=malloc(*length);
	if (bytes && CL_DsFile(path,bytes,*length)!=*length) {
		free(bytes);
		bytes=NULL;
	}
	return bytes;
}

byte *OE_ReadImportTemplate(const char *name, qboolean oe2, qboolean ds, int *resource, int *size) {
	*resource = name ? OE_StockMapResource(name,oe2,ds) : oe2 ? 2000 : 6000;
	return *resource ? OE_ReadStockMap(*resource,ds,size) : NULL;
}

int OE_EditorBuildNativeBSP(const char *proc, const char *source, void *buffer, int capacity) {
	qboolean oe2, ds;
	if (!oe.game) return -1;
	oe2=!Q_stricmp(oe.game->dir,"oe2");
	ds=oe.game->dsRom!=NULL;
	if (!oe2 && !ds && Q_stricmp(oe.game->dir,"oe")) return -1;
	return OE_CompileMapBSP(proc,source,oe2,ds,buffer,capacity);
}

static unsigned OE_MapU16( const byte *data ) {
	return data[0] | ((unsigned)data[1] << 8);
}

/* Native editor exports keep the original node topology. Identify the
 * campaign slot by its save key and node table, and validate the variable
 * sections before the phone loaders read the replacement. */
static qboolean OE_MatchesMapTemplate( const byte *data, int size, const byte *original, int originalSize,
	qboolean oe2, qboolean ds ) {
	const int header = oe2 || ds ? 25 : 39;
	const int lineSize = oe2 || ds ? 10 : 9;
	unsigned lines, standing, placed, events, commands;
	int pos;
	if ( size < header+2 || originalSize < header+2 || memcmp(data,original,5) )
		return qfalse;
	pos = header+2+10*OE_MapU16(data+header);
	if ( pos+2 > size || pos+2 > originalSize || memcmp(data+header,original+header,pos+2-header) )
		return qfalse;
	lines = OE_MapU16(data+pos);
	pos += 2+lines*lineSize;
	if ( pos+4 > size || pos+4 > originalSize )
		return qfalse;
	standing = OE_MapU16(data+pos);
	placed = OE_MapU16(data+pos+2);
	if ( standing+placed > 700 )
		return qfalse;
	pos += 4+standing*(ds ? 6 : 5)+placed*7;
	if ( ds ) {
		unsigned emitters;
		if ( pos+4 > size ) return qfalse;
		emitters = OE_WavU32(data+pos);
		if ( emitters > (unsigned)(size-pos-4)/8 ) return qfalse;
		pos += 4+emitters*8;
	}
	if ( pos+2 > size ) return qfalse;
	events = OE_MapU16(data+pos);
	pos += 2+events*(oe2 || ds ? 6 : 4);
	if ( events > 1024 || pos+2 > size ) return qfalse;
	commands = OE_MapU16(data+pos);
	return commands <= 4096 && pos+2+commands*9 <= size;
}

static int OE_TemplateResource( const byte *data, int size, qboolean oe2, qboolean ds ) {
	int resource;
	for ( resource = oe2 ? 2000 : 6000; resource <= (oe2 ? 2013 : ds ? 6013 : 6008); ++resource ) {
		int length = 0;
		qboolean match;
		byte *original = OE_ReadStockMap(resource,ds,&length);
		match = original && OE_MatchesMapTemplate(data,size,original,length,oe2,ds);
		free(original);
		if ( match ) return resource;
	}
	return 0;
}

static qboolean OE_LoadGameMap( const char *name, const char *nativeBsp, const char *world,
                               const char *source, qboolean dev ) {
	oeNamedMap_t next = {0}, previous;
	qboolean oe2, ds, fresh, started, compiled=qfalse;
	int resource;
	if ( !oe.vm || !oe.game || (Q_stricmp(oe.game->dir,"oe") && Q_stricmp(oe.game->dir,"oe2") &&
	     Q_stricmp(oe.game->dir,"oeds")) )
		return qfalse;
	oe2 = !Q_stricmp(oe.game->dir,"oe2");
	ds = oe.game->dsRom != NULL;
	resource = OE_StockMapResource(name,oe2,ds);
	if ( nativeBsp ) {
		fileHandle_t file = 0;
		const int size = FS_FOpenFileRead(nativeBsp,&file,qtrue);
		if ( size > 0 && size <= 8*1024*1024 ) {
			next.data = malloc(size);
			if ( next.data && FS_Read(next.data,size,file)==size && next.data[0]==(oe2 ? 10 : 7) ) {
				next.resource=OE_ReadCompiledMap(next.data,size,oe2,ds,next.offset);
				next.compiled=next.resource>0;
				compiled=next.resource!=0;
				if (!compiled) next.resource=OE_TemplateResource(next.data,size,oe2,ds);
			}
		}
		if ( file ) FS_FCloseFile(file);
		if ( next.resource ) {
			Q_strncpyz(next.stem,name,sizeof(next.stem));
			next.size = size;
			resource = next.resource;
		} else {
			free(next.data);
			next.data = NULL;
			Com_Printf("%s: native BSP does not match an editor template for %s\n",nativeBsp,oe.game->dir);
		}
	}
	if (world && !next.data) {
		next.data = OE_ImportMap(world,source,oe2,ds,&resource,&next.size,next.offset);
		if (!next.data) {
			Com_Printf("%s: could not build a playable OE floor grid.\n",world);
			return qfalse;
		}
		next.resource = resource;
		Q_strncpyz(next.stem,name,sizeof(next.stem));
	}
	if (world) Q_strncpyz(next.world,world,sizeof(next.world));
	if ( !resource || (!next.data && !ds && OE_ResSize(resource)<=0) )
		return qfalse;
	previous = oe.namedMap;
	fresh = next.data || previous.data;
	oe.namedMap = next;
	OE_FilesSetMap(next.stem);
	Cmd_SaveCmdContext();
	Cmd_TokenizeString(va("oe_namedmap %d %d %d",oe2 ? resource-1999 : resource,fresh,dev));
	started = VM_Call(oe.vm,OE_GAME_CONSOLE_COMMAND) == 1;
	Cmd_RestoreCmdContext();
	if ( !started ) {
		oe.namedMap = previous;
		OE_FilesSetMap(previous.stem);
		free(next.data);
		Com_Printf("The %s game module could not start %s. Check that its DLL/QVM is current.\n",oe.game->dir,name);
		return qfalse;
	}
	free(previous.data);
	CL_HwLeaveQ3();
	CL_HwSelectGameBSP(NULL);
	Com_Printf("map %s: %s game level %d%s\n",name,oe.game->title,resource,
		compiled ? " (compiled native BSP)" : world ? " (custom world)" : next.data ? " (editor BSP)" : "");
	return qtrue;
}

qboolean OE_LoadNamedMap(const char *name, const char *nativeBsp, qboolean dev) {
	if (strlen(name)>=MAX_QPATH ||
	    (nativeBsp && strspn(name,"abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_-")!=strlen(name)))
		nativeBsp=NULL;
	return OE_LoadGameMap(name,nativeBsp,NULL,NULL,dev);
}

typedef struct {
	char nativeBsp[MAX_QPATH], world[MAX_QPATH], source[MAX_QPATH];
} oeMapPaths_t;

static qboolean OE_ParseCustomStem(const char *name, char *stem) {
	const char *ext = COM_GetExtension(name);
	if (!Q_stricmpn(name,"maps/",5)) name+=5;
	if (!name[0] || name[0]=='/' || strlen(name)>=MAX_QPATH-5 || strstr(name,"..") ||
	    strspn(name,"abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_/-.")!=strlen(name))
		return qfalse;
	if (!Q_stricmp(ext,"bsp") || !Q_stricmp(ext,"proc") || !Q_stricmp(ext,"map"))
		COM_StripExtension(name,stem,MAX_QPATH);
	else
		Q_strncpyz(stem,name,MAX_QPATH);
	return stem[0] && stem[strlen(stem)-1]!='/' && strlen(stem)<MAX_QPATH-16;
}

static qboolean OE_IsNativeBSP(const char *path) {
	fileHandle_t f=0;
	byte version=0;
	const int size=FS_FOpenFileRead(path,&f,qtrue);
	if (f) {
		if (size>=25) FS_Read(&version,1,f);
		FS_FCloseFile(f);
	}
	return version==(!Q_stricmp(oe.game->dir,"oe2") ? 10 : 7);
}

static qboolean OE_ResolveCustomMap(const char *stem, oeMapPaths_t *paths) {
	char bsp[MAX_QPATH], proc[MAX_QPATH], companion[MAX_QPATH];
	Com_Memset(paths,0,sizeof(*paths));
	Com_sprintf(bsp,sizeof(bsp),"maps/%s.bsp",stem);
	Com_sprintf(proc,sizeof(proc),"maps/%s.proc",stem);
	Com_sprintf(companion,sizeof(companion),"maps/%s.native.bsp",stem);
	if (OE_IsNativeBSP(bsp)) Q_strncpyz(paths->nativeBsp,bsp,sizeof(paths->nativeBsp));
	else if (OE_IsNativeBSP(companion)) Q_strncpyz(paths->nativeBsp,companion,sizeof(paths->nativeBsp));
	if (oe.hw) {
		if (Cvar_VariableIntegerValue("r_dx12RTXActive") && FS_ReadFile(proc,NULL)>0) {
			Q_strncpyz(paths->world,proc,sizeof(paths->world));
			Com_sprintf(paths->source,sizeof(paths->source),"maps/%s.map",stem);
		} else if (CL_MapIsQuakeBSP(bsp)) {
			Q_strncpyz(paths->world,bsp,sizeof(paths->world));
		}
	}
	return paths->nativeBsp[0] || paths->world[0];
}

static int OE_MapNameCompare(const void *a, const void *b) {
	return Q_stricmp(a,b);
}

static int OE_CustomMapMenu(int index, char *name, int capacity) {
	if (index == -1) {
		static const char *extensions[]={".bsp",".proc"};
		int i;
		free(oeCustomMaps);
		oeCustomMaps=NULL;
		oeCustomMapCount=0;
		if (!oe.game || (Q_stricmp(oe.game->dir,"oe") && Q_stricmp(oe.game->dir,"oe2") &&
		    Q_stricmp(oe.game->dir,"oeds"))) return 0;
		for (i=0;i<ARRAY_LEN(extensions);++i) {
			int n,j;
			char **files=FS_ListFilesRecursive("maps",extensions[i],&n);
			char (*grown)[MAX_QPATH]=realloc(oeCustomMaps,(oeCustomMapCount+n+1)*sizeof(*grown));
			if (!grown) {
				FS_FreeFileList(files);
				break;
			}
			oeCustomMaps=grown;
			for (j=0;j<n;++j) {
				oeMapPaths_t paths;
				char stem[MAX_QPATH];
				int stockResource;
				if (!OE_ParseCustomStem(files[j],stem)) continue;
				if (!Q_stricmp(COM_GetExtension(stem),"native") && i==0)
					COM_StripExtension(stem,stem,sizeof(stem));
				stockResource = strchr(stem,'/') ? 0 :
					OE_StockMapResource(stem,!Q_stricmp(oe.game->dir,"oe2"),oe.game->dsRom!=NULL);
				if ((stockResource && !FS_DlcMapStem(stockResource - 1999)) ||
				    !OE_ResolveCustomMap(stem,&paths)) continue;
				Q_strncpyz(oeCustomMaps[oeCustomMapCount++],stem,MAX_QPATH);
			}
			FS_FreeFileList(files);
		}
		if (oeCustomMapCount) {
			int unique=1;
			qsort(oeCustomMaps,oeCustomMapCount,sizeof(*oeCustomMaps),OE_MapNameCompare);
			for (i=1;i<oeCustomMapCount;++i)
				if (Q_stricmp(oeCustomMaps[unique-1],oeCustomMaps[i]))
					Q_strncpyz(oeCustomMaps[unique++],oeCustomMaps[i],MAX_QPATH);
			oeCustomMapCount=unique;
		}
		return oeCustomMapCount;
	}
	if (index<0 || index>=oeCustomMapCount || strlen(oeCustomMaps[index])>=capacity) return 0;
	Q_strncpyz(name,oeCustomMaps[index],capacity);
	return 1;
}

static void OE_Oemap_f( void ) {
	const char *arg=Cmd_Argv(1);
	const qboolean dev=!Q_stricmp(Cmd_Argv(0),"devoemap");
	char stem[MAX_QPATH];
	oeMapPaths_t paths;
	qboolean oe2, ds;
	int resource=0;
	if ( !oe.vm ) {
		Com_Printf( "%s: no game is running\n", Cmd_Argv( 0 ) );
		return;
	}
	oe2=!Q_stricmp(oe.game->dir,"oe2");
	ds=oe.game->dsRom!=NULL;
	if (Cmd_Argc()==1) {
		VM_Call(oe.vm,OE_GAME_CONSOLE_COMMAND);
		Com_Printf("Custom maps: %s <name in maps/>\n",Cmd_Argv(0));
		return;
	}
	if (!oe2 && !ds && Q_stricmp(oe.game->dir,"oe")) {
		CL_HwLeaveQ3();
		VM_Call(oe.vm,OE_GAME_CONSOLE_COMMAND);
		return;
	}
	if (Cmd_Argc()!=2 || !OE_ParseCustomStem(arg,stem)) {
		Com_Printf("usage: %s <level number or name in maps/>\n",Cmd_Argv(0));
		return;
	}
	if (!strchr(stem,'/')) {
		if (strspn(stem,"0123456789")==strlen(stem) && strlen(stem)<=4) {
			const int n=atoi(stem);
			if (oe2 && ((n>=1 && n<=14) || FS_DlcMapStem(n))) resource=1999+n;
			else if (!oe2 && n>=1 && n<=(ds ? 14 : 9)) resource=5999+n;
			else if (oe2 && n>=2000 && n<=2013) resource=n;
			else if (!oe2 && n>=6000 && n<=(ds ? 6013 : 6008)) resource=n;
		} else {
			resource=OE_StockMapResource(stem,oe2,ds);
		}
		if (resource) {
			const char *dlcMap = FS_DlcMapStem(resource - 1999);
			if (ds) Com_sprintf(stem,sizeof(stem),"oeds_%s",oeDsMapNames[resource-6000]);
			else if (dlcMap) Q_strncpyz(stem, dlcMap, sizeof(stem));
			else Com_sprintf(stem,sizeof(stem),oe2 ? "oe2_%d" : "oe1_%d",resource);
			if (!OE_LoadNamedMap(stem,NULL,dev)) Com_Printf("%s: level unavailable.\n",stem);
			return;
		}
	}
	if (OE_ResolveCustomMap(stem,&paths)) {
		OE_LoadGameMap(stem,paths.nativeBsp[0] ? paths.nativeBsp : NULL,
			paths.world[0] ? paths.world : NULL,paths.source,dev);
		return;
	}
	Com_Printf("%s: no playable map found in maps/ for the active renderer.\n",stem);
}

static void OE_PhoneKeyDown_f( void ) { OE_PhoneKey( OE_PhoneKeyArg(), qtrue ); }
static void OE_PhoneKeyUp_f( void ) { OE_PhoneKey( OE_PhoneKeyArg(), qfalse ); }

/* "phonekey NAME": one press, as a script would do it */
static void OE_PhoneKeyPress_f( void ) {
	if ( Cmd_Argc() != 2 ) {
		Com_Printf( "usage: phonekey <up|down|left|right|select|soft1|soft2|clr|star|pound|0..9>\n" );
		return;
	}
	OE_SendEvent( EVT_KEY, OE_KeyByName( Cmd_Argv( 1 ) ), 0 );
}

void OE_SetMinimized( qboolean minimized ) {
	if ( !oe.vm || minimized == oe.suspended )
		return;
	/* A minimised window is the PC's version of the phone interrupting the app (a call, the flip closed): the shell
	 * sent EVT_APP_SUSPEND, delivered no keys while suspended, then EVT_APP_RESUME. */
	oe.suspended = minimized;
	oe.heldKey = 0;
	OE_SendEvent( minimized ? EVT_APP_SUSPEND : EVT_APP_RESUME, 0, 0 );
	if ( oe.pauseSound )
		OE_AudioPause( minimized );
}

static void OE_GamepadMenuStart_f(void) {
	/* Migrate the old Start=action default, while retaining custom layouts. */
	{
		int start=Key_StringToKeynum("JOY8");
		const char *binding=start>=0 ? Key_GetBinding(start) : NULL;
		if(start>=0 && (!binding || !binding[0] || !Q_stricmp(binding,"+phone_select")))
			Key_SetBinding(start,"+phone_soft1");
	}
}

static void OE_DefaultBinds( void ) {
	int i;
	OE_GamepadMenuStart_f();
	for ( i = 0; i < (int)ARRAY_LEN( defaultBinds ); i++ ) {
		int key = Key_StringToKeynum( (char *)defaultBinds[i].key );
		const char *b;
		if ( key < 0 )
			continue;
		b = Key_GetBinding( key );
		if ( !b || !b[0] )
			Key_SetBinding( key, va( "+phone_%s", defaultBinds[i].phone ) );
	}
	/* configs from before the spell key: Q was soft1 (Escape still is) */
	if ( Cvar_VariableIntegerValue( "oe_bindsVersion" ) < 1 ) {
		int q = Key_StringToKeynum( "q" );
		const char *b = q >= 0 ? Key_GetBinding( q ) : NULL;
		if ( b && !Q_stricmp( b, "+phone_soft1" ) )
			Key_SetBinding( q, "+phone_spell" );
		Cvar_Set( "oe_bindsVersion", "1" );
	}
}


/* write current JOY* binds to HOMEPATH/base/gamepad_custom.cfg */
static void OE_GamepadSave_f( void ) {
	fileHandle_t f;
	const char *home = Cvar_VariableString( "fs_homepath" );
	char path[MAX_OSPATH];
	FILE *fp;

	/* prefer explicit path under base so it is independent of the current fs_game */
	Com_sprintf( path, sizeof( path ), "%s/base/gamepad_custom.cfg", home );
	fp = fopen( path, "w" );
	if ( fp ) {
		fprintf( fp, "// custom gamepad layout (JOY binds)\n" );
		{
			int i;
			for ( i = K_JOY1 ; i <= K_JOY32 ; i++ ) {
				const char *b = Key_GetBinding( i );
				if ( b && b[0] )
					fprintf( fp, "bind %s \"%s\"\n", Key_KeynumToString( i ), b );
			}
		}
		fclose( fp );
		Com_Printf( "Gamepad layout saved to %s\n", path );
		return;
	}
	/* fallback: engine write path */
	f = FS_FOpenFileWrite( "gamepad_custom.cfg" );
	if ( !f ) {
		Com_Printf( "gamepad_save: cannot write gamepad_custom.cfg\n" );
		return;
	}
	FS_Printf( f, "// custom gamepad layout (JOY binds)\n" );
	Key_WriteGamepadBindings( f );
	FS_FCloseFile( f );
	Com_Printf( "Gamepad layout saved to gamepad_custom.cfg\n" );
}

/*
 * Simple remap entry point (called from Options menu).
 * Shows current JOY bindings and saves the layout. Full interactive
 * assign UI (press a button to bind a chosen action) can be extended;
 * for now rebind via console then gamepad_save, or use the defaults.
 */
static void OE_GamepadRemap_f( void ) {
	int i;
	Com_Printf( "\n=== Gamepad remap ===\n" );
	Com_Printf( "Current JOY bindings:\n" );
	for ( i = K_JOY1 ; i <= K_JOY16 ; i++ ) {
		const char *b = Key_GetBinding( i );
		if ( b && b[0] )
			Com_Printf( "  %s -> %s\n", Key_KeynumToString( i ), b );
	}
	Com_Printf( "To change: bind JOY1 \"+phone_select\"   (then gamepad_save)\n" );
	Com_Printf( "Actions: up down left right select soft1 soft2 clr star pound 0-9\n" );
	Com_Printf( "Layout is saved to HOMEPATH/base/gamepad_custom.cfg\n" );
	Com_Printf( "====================\n" );
	OE_GamepadSave_f();
}

/* ================================================================ lifecycle */

static void OE_Game_f( void );
static void OE_Dlc_f( void );

/* Queued from the title menus; never unload a VM inside its syscall. */
static void OE_Language_f(void) {
    char language[64], previous[64];int external;
    Q_strncpyz(language,Cmd_Argv(1),sizeof(language));
    Q_strncpyz(previous,Cvar_VariableString("cl_language"),sizeof(previous));
    external=Cvar_VariableIntegerValue("fs_externalLocalization");
    if(strcmp(language,"bar") && strcmp(language,"en-US") && strcmp(language,"ru-RU")) return;
    OE_StopGame();
    Cvar_Set("fs_externalLocalization",strcmp(language,"bar") ? "1" : "0");
    Cvar_Set("cl_language",language);
    FS_CheckUsePk3();
    if(strcmp(language,"bar") && FS_ReadFile(va("localization/%s.lang",language),NULL)<=0) {
        Com_Printf(S_COLOR_YELLOW "Language %s is not installed; keeping %s.\n",language,previous);
        Cvar_Set("fs_externalLocalization",external?"1":"0");Cvar_Set("cl_language",previous);FS_CheckUsePk3();
    }
    Com_WriteConfiguration();
    OE_StartOrDie();
}

void OE_Init( void ) {
	int i;
	Cvar_SyncLanguage();
	Cmd_AddCommand("oe_renderStats",OE_RenderStats_f);
	vm_oegame = Cvar_Get( "vm_oegame", "0", CVAR_ARCHIVE );	// 0: the DLL if present, else the QVM; 1/2: the QVM
	oe_fast = Cvar_Get( "oe_fast", "0", CVAR_ARCHIVE );
	oe_rtxSyncGame = Cvar_Get( "oe_rtxSyncGame", "1", CVAR_ARCHIVE );
	oe_screen = Cvar_Get( "oe_screen", "", CVAR_ARCHIVE | CVAR_LATCH );	// "": fit the window, "phone": the game's own, or WxH
	oe_hd = Cvar_Get( "oe_hd", "1", CVAR_ARCHIVE | CVAR_LATCH );	// draw at the window's resolution (DLL module only)
	oe_hudScale = Cvar_Get( "oe_hudScale", "1", CVAR_ARCHIVE );	// window pixels per game pixel, 0: automatic (read at start)
	Cvar_Get( "d2wolf_useTinyGL", "0", CVAR_ARCHIVE );	// 1: original view; 0: renderer path for the RPG games
	Cvar_Get( "oe_softkeyBar", "1", CVAR_ARCHIVE );	// the games' bottom soft-key bar (read when a game lays out its screen)
	Cvar_Get( "oe_seed", "", CVAR_TEMP );
	Cvar_Get( "oe_bindsVersion", "0", CVAR_ARCHIVE );
    Cvar_Get("oeds_hudStyle","0",CVAR_ARCHIVE);
    Cvar_Get("oeds_galleryUnlocked","0",CVAR_ARCHIVE);
    Cvar_Get("oe_useDSmapsOverBREW","0",CVAR_ARCHIVE);
	for ( i = 0; i < (int)NUM_PHONE_KEYS; i++ ) {
		Cmd_AddCommand( va( "+phone_%s", phoneKeys[i].name ), OE_PhoneKeyDown_f );
		Cmd_AddCommand( va( "-phone_%s", phoneKeys[i].name ), OE_PhoneKeyUp_f );
	}
	Cmd_AddCommand("oe_language",OE_Language_f);
	Cmd_AddCommand( "phonekey", OE_PhoneKeyPress_f );
	Cmd_AddCommand( "oe_export", OE_Export_f );
	Cmd_AddCommand( "oemap", OE_Oemap_f );
	Cmd_AddCommand( "rpg_mapinfo", OE_RpgMapInfo_f );
	Cmd_AddCommand( "devoemap", OE_Oemap_f );
	Cmd_AddCommand( "defaultbinds", OE_DefaultBinds );
	Cmd_AddCommand( "gamepad_save", OE_GamepadSave_f );
	Cmd_AddCommand("gamepad_menu_start",OE_GamepadMenuStart_f);
	Cmd_AddCommand( "gamepad_remap", OE_GamepadRemap_f );
	Cmd_AddCommand( "game", OE_Game_f );
	Cmd_AddCommand( "oe_dlc", OE_Dlc_f );
	// 1 only when oe.exe started without fs_game: the base folder's menus (vm/ui.qvm) are up
	Cvar_Get( "vm_use_idtech3_ui", "0", CVAR_ROM );
	OE_AudioInit();
}

void OE_Shutdown( void ) {
    Cmd_RemoveCommand("oe_language");
	OE_StopGame();
	OE_AudioShutdown();
}

/*
 * The game's screen for the window. In: the phone screen the game asks for
 * (176x220). Out: the screen size the game lays out, and the device pixels
 * per game pixel (the HD mode) it draws at.
 *
 * oe_screen "" fits the window: a landscape screen about as tall as the
 * phone's, scaled by a whole number to fill the window exactly (1920x1080:
 * 384x216 times 5). "phone" keeps the game's own screen, "WxH" sets one (the
 * ports' --screen). The game lays out screens from 128x128 to 640x640.
 *
 * The hardware-backed BREW games can also use a high-resolution overlay in
 * a QVM. Limit that overlay to fit alongside world data in the VM heap.
 */
static int OE_ScreenLayout( int *w, int *h ) {
	int winW, winH, scale = 1, sw, sh;

	CL_WindowSize( &winW, &winH );
	if ( !Q_stricmp( oe_screen->string, "phone" ) ) {
		/* the game's own screen */
	} else if ( oe_screen->string[0] ) {
		if ( sscanf( oe_screen->string, "%dx%d", &sw, &sh ) == 2 && sw >= 128 && sh >= 128 && sw <= 640 && sh <= 640 ) {
			*w = sw;
			*h = sh;
		} else {
			Com_Printf( "oe_screen \"%s\" ignored: use \"\", \"phone\" or WxH between 128x128 and 640x640\n",
				oe_screen->string );
		}
	} else if ( winW > 0 && winH > 0 ) {
		if ( oe_hudScale->integer > 0 )
			scale = oe_hudScale->integer;	/* the HUD scale chosen in the options */
		else
			scale = ( winH + *h / 2 ) / *h;	/* nearest whole multiple of the phone's height */
		if ( scale < 1 )
			scale = 1;
		while ( winW / scale > 640 || winH / scale > 640 )
			scale++;
		while ( scale > 1 && ( winW / scale < 128 || winH / scale < 128 ) )
			scale--;
		*w = ( winW / scale ) & ~1;	/* the games keep the width even */
		*h = winH / scale;
		if ( *w < 128 || *h < 128 ) {
			/* a tiny window: the phone screen, magnified */
			*w = VM_Call( oe.vm, OE_GAME_INFO, OE_INFO_SCREEN_WIDTH );
			*h = VM_Call( oe.vm, OE_GAME_INFO, OE_INFO_SCREEN_HEIGHT );
			scale = 1;
		}
	}
	if ( winW <= 0 || winH <= 0 || !oe_hd->integer )
		return 1;
	/* manual sizes: as large as fits */
	if ( scale == 1 ) {
		scale = winW / *w < winH / *h ? winW / *w : winH / *h;
		if ( scale < 1 )
			scale = 1;
	}
	if ( !VM_IsNative( oe.vm ) ) {
		if ( !CL_HwAvailable() || ( Q_stricmp( oe.game->dir, "oe" ) && Q_stricmp( oe.game->dir, "oe2" ) ) )
			return 1;
		while ( scale > 1 && (int64_t)*w * *h * scale * scale > 2560 * 1440 )
			scale--;
	}
	return scale;
}

static qboolean OE_StartModule( void );

qboolean OE_StartGame( void ) {
	const char *dir = Cvar_VariableString( "fs_game" );
	const oeGameDesc_t *game;

	if ( oe.vm )
		return qtrue;
	FS_CheckUsePk3();
	Com_Memset( &oe, 0, sizeof( oe ) );
	game = oe.game = OE_GameForDir( dir );
	if ( !oe.game ) {
		Com_Printf( S_COLOR_RED "fs_game is \"%s\": choose an installed game folder: oe, oe2, oeds, doomrpg, d2rpg or wolf.\n", dir );
		return qfalse;
	}
	if ( game->dsRom && CL_DsFile( "shaders.bin", NULL, 0 ) < 0 ) {
		return qfalse;	/* (no cartridge: CL_DsFile said why) */
	}
	if ( game->assetPack ) {
		int packSize = FS_ReadFile( game->assetPack, NULL );
		if ( packSize <= 0 ) {
			Com_Printf( S_COLOR_RED "%s: required data archive %s was not found in fs_game %s.\n",
				game->title, game->assetPack, game->dir );
			return qfalse;
		}
	}
	if ( game->ipaPackages ) {
		oe.ipa = OE_FindIpa( game, qtrue );
		if ( !oe.ipa ) {
			Com_Printf( S_COLOR_RED "%s: no matching .ipa in %s.\n", game->title, game->dir );
			return qfalse;
		}
	}
	/* (Orcs & Elves DS: +set oe_dsViewer 1 explores the cartridge's maps instead of the game) */
	if ( !( game->dsRom && Cvar_VariableIntegerValue( "oe_dsViewer" ) ) && OE_StartModule() )
		return qtrue;
	if (FS_DlcOwnModules()) return qfalse;
	if ( game->dsRom ) {
		/* without its module (or the Orcs & Elves .bar / .mod it needs): the cartridge's maps */
		OE_StopGame();
		oe.game = game;
		Com_Printf( S_COLOR_YELLOW "%s: the game module did not start; the maps of the cartridge can be explored.\n", game->title );
		Sys_SetWindowTitle( game->title );
		return CL_DsStart();
	}
	return qfalse;
}

/* the module of the current game (oe.game), with the user's .bar and .mod */
static qboolean OE_StartModule( void ) {
	int w, h, r, scale;
	qboolean compatScreen;
	const char *moduleName = FS_DlcModuleName();
	if (!moduleName[0]) moduleName = oe.game->moduleName ? oe.game->moduleName : OE_GAME_MODULE;

	if ( oe.game->barName && oe.game->modName ) {
		int size;
		byte *bar = OE_LoadUserFile( oe.game->barName, oe.game->barSize, oe.game->barCrc, &size );
		if ( !bar || !Bar_Open( &oe.bar, bar, size ) ) {
			OE_StopGame();
			return qfalse;
		}
		oe.mod = OE_LoadUserFile( oe.game->modName, oe.game->modSize, oe.game->modCrc, &oe.modSize );
		if ( !oe.mod ) {
			OE_StopGame();
			return qfalse;
		}
	}

	OE_FilesInit( oe.game->dir );
	OE_ParseHooks();
	OE_DefaultBinds();
	/* custom gamepad layout (written by the remap UI) overrides defaults */
	Cbuf_AddText( "exec gamepad_custom.cfg\ngamepad_menu_start\n" );

	oe.vm = VM_Create( moduleName,
		OE_SystemCalls, oe.game->forceQvm ? VMI_BYTECODE : (vmInterpret_t)vm_oegame->integer );
	if ( !oe.vm ) {
		Com_Printf( S_COLOR_RED "Cannot load the game module (vm/%s.qvm in %s).\n",
			moduleName, oe.game->dir );
		OE_StopGame();
		return qfalse;
	}
	oe.tickMs = VM_Call( oe.vm, OE_GAME_INFO, OE_INFO_TICK_MS );
	oe.fastTickMs = VM_Call( oe.vm, OE_GAME_INFO, OE_INFO_FAST_TICK_MS );
	oe.pauseSound = VM_Call( oe.vm, OE_GAME_INFO, OE_INFO_PAUSE_SOUND_ON_SUSPEND );
	if ( oe.tickMs <= 0 )
		oe.tickMs = 15;
	if ( oe.fastTickMs <= 0 )
		oe.fastTickMs = oe.tickMs;
	OE_ResInit( &oe.bar );	/* a mod's overrides (oe_res.c) */
	w = VM_Call( oe.vm, OE_GAME_INFO, OE_INFO_SCREEN_WIDTH );
	h = VM_Call( oe.vm, OE_GAME_INFO, OE_INFO_SCREEN_HEIGHT );
	compatScreen = oe.game->ipaPackages && VM_Call( oe.vm, OE_GAME_INFO, OE_INFO_RPG_COMPAT_SCREEN ) == 1;
	/* Doom II RPG and Wolf RPG select the viewport route explicitly. Keep the
	 * legacy phone-sized TinyGL frame when requested; otherwise the native
	 * renderer receives the 3D scene captured from the upstream map traversal. */
	if ( oe.game->ipaPackages &&
		( !Q_stricmp( oe.game->dir, "d2rpg" ) || !Q_stricmp( oe.game->dir, "wolf" ) ) ) {
		compatScreen = Cvar_VariableIntegerValue( "d2wolf_useTinyGL" ) ? qtrue : qfalse;
		/* The RPG modules can only omit their software 3D pass when the
		 * client renderer is available. Fall back cleanly on systems without it. */
		if ( !compatScreen && !CL_HwAvailable() ) {
			Com_Printf( S_COLOR_YELLOW "%s: renderer path unavailable; using TinyGL compatibility view.\n", oe.game->title );
			Cvar_Set( "d2wolf_useTinyGL", "1" );
			compatScreen = qtrue;
		}
	}
	scale = compatScreen ? 1 : OE_ScreenLayout( &w, &h );
	/* Doom RPG uses the same logical screen layout as Orcs & Elves. The
	 * oe_hudScale cvar therefore controls its HUD size too; the renderer
	 * scales this 2D overlay to the client window while drawing 3D at full size. */
	/* hardware rendering: the GPU draws the 3D view at the window's resolution, the
	 * game's own drawing (its 2D) stays at the game's (QVM or DLL alike) */
	/* Doom RPG submits its viewport to src/renderer. Its 2D compatibility layer
	 * is composed separately; the CPU raycaster is bypassed while HW is active. */
	oe.hw = !compatScreen && CL_HwAvailable() && ( !oe.game->assetPack || !Q_stricmp( oe.game->dir, "doomrpg" ) );
	CL_HwReset();
	if ( oe.hw && !OE_ResWantsHd() )
		scale = 1;	/* (with a mod's HD pictures the screen stays at the window's size; the
					 * software view then only does its game work, the GPU draws it) */
	Com_DPrintf( "%s: UI %dx%d, overlay %dx%d (%s)\n", oe.game->title, w, h,
		w * scale, h * scale, VM_IsNative( oe.vm ) ? "DLL" : "QVM" );

	Sys_SetWindowTitle( oe.game->title );
	oe.vnow = 1000;
	r = VM_Call( oe.vm, OE_GAME_INIT, OE_GAME_API_VERSION, w, h, scale | ( oe.hw ? OE_SCREEN_HW : 0 ) );
	if ( r < 0 ) {
		Com_Printf( S_COLOR_RED "%s could not start.\n", oe.game->title );
		OE_StopGame();
		return qfalse;
	}
	oe.nextTick = Sys_Milliseconds();
	if ( oe.hw ) {
		int interval = (OE_RtxSyncActive() || oe_fast->integer) ? oe.fastTickMs : oe.tickMs;
		Com_Printf( "%s: %dx%d, 3D view on the GPU, %d ms timer\n", oe.game->title, w, h, interval );
	} else if ( scale > 1 ) {
		Com_Printf( "%s: %dx%d drawn at %dx%d, %d ms timer\n", oe.game->title, w, h, w * scale, h * scale, oe.tickMs );
	} else {
		Com_Printf( "%s: %dx%d, %d ms timer\n", oe.game->title, w, h, oe.tickMs );
	}
	return qtrue;
}

/* The RPG's renderer route is chosen when its native module starts. A video
 * restart can change it without restarting gameplay: the module retains its
 * app/save state, while rebuilding renderer-owned textures on the next frame. */
qboolean OE_RpgHardwareActive( void ) {
	return oe.vm && oe.hw && oe.game && oe.game->ipaPackages &&
		( !Q_stricmp( oe.game->dir, "d2rpg" ) || !Q_stricmp( oe.game->dir, "wolf" ) );
}

void OE_VidRestart( void ) {
	qboolean tinyGL, hardware;
	if ( !oe.vm || !oe.game || !oe.game->ipaPackages ||
		( Q_stricmp( oe.game->dir, "d2rpg" ) && Q_stricmp( oe.game->dir, "wolf" ) ) ) {
		return;
	}
	tinyGL = Cvar_VariableIntegerValue( "d2wolf_useTinyGL" ) ? qtrue : qfalse;
	hardware = !tinyGL && CL_HwAvailable();
	if ( !hardware ) {
		tinyGL = qtrue;
		if ( !Cvar_VariableIntegerValue( "d2wolf_useTinyGL" ) ) {
			Cvar_Set( "d2wolf_useTinyGL", "1" );
			Com_Printf( S_COLOR_YELLOW "%s: renderer path unavailable; keeping TinyGL compatibility view.\n", oe.game->title );
		}
	}
	if ( hardware == oe.hw && tinyGL == ( VM_Call( oe.vm, OE_GAME_INFO, OE_INFO_RPG_COMPAT_SCREEN ) != 0 ) ) {
		/* Even when the mode did not change, a video restart invalidates the
		 * renderer's texture handles; reload them through the module's next frame. */
		if ( hardware ) {
			CL_HwReset();
			VM_Call( oe.vm, OE_GAME_VIDEO_RESTART, tinyGL );
		}
		return;
	}
	CL_HwReset();
	oe.hw = hardware;
	VM_Call( oe.vm, OE_GAME_VIDEO_RESTART, tinyGL );
	Com_Printf( "%s: viewport backend is now %s; gameplay state preserved.\n",
		oe.game->title, hardware ? "id Tech 3 renderer" : "TinyGL compatibility view" );
}

/* also used after a game error (ERR_DROP); the module is then not asked to shut down */
static void OE_FreeGame( qboolean callShutdown ) {
	if ( oe.vm ) {
		if ( callShutdown )
			VM_Call( oe.vm, OE_GAME_SHUTDOWN );
		VM_Free( oe.vm );
		oe.vm = NULL;
	}
	if ( oe.ipa ) {
		unzClose( oe.ipa );
		oe.ipa = NULL;
	}
	OE_AudioFreeAll();
	OE_FilesShutdown();
	free(oe.namedMap.data);
	Com_Memset(&oe.namedMap,0,sizeof(oe.namedMap));
	free(oeCustomMaps);
	oeCustomMaps=NULL;
	oeCustomMapCount=0;
	OE_ResShutdown();
	if ( oe.hw )
		CL_HwReset();
	oe.hw = qfalse;
	Bar_Close( &oe.bar );
	free( oe.mod );
	oe.mod = NULL;
	free( oe.scriptKeys );
	free( oe.scriptCmds );
	free( oe.shotTicks );
	oe.scriptKeys = NULL;
	oe.scriptCmds = NULL;
	oe.shotTicks = NULL;
	oe.numScriptKeys = oe.numScriptCmds = oe.numShotTicks = 0;
	if ( oe.capture )
		fclose( oe.capture );
	oe.capture = NULL;
	oe.numSnd = 0;
}

void OE_StopGame( void ) {
	OE_FreeGame( qtrue );
}

void OE_GameError( void ) {
	OE_FreeGame( qfalse );
}

/* ms until the next tick is due (0: now); the main loop sleeps at most this long */
int OE_MsToNextTick( void ) {
	int d;
	if ( !oe.vm || oe.vclock )
		return 0;
	d = oe.nextTick - Sys_Milliseconds();
	if ( oe.heldKey ) {
		int r = oe.nextRepeat - Sys_Milliseconds();
		if ( r < d )
			d = r;
	}
	return d > 0 ? d : 0;
}

static int renderMetricCount[3],renderMetricMs[3],renderMetricStart;
void OE_RenderMetric(int phase,int milliseconds) {
    if(phase>=0 && phase<3){renderMetricCount[phase]++;renderMetricMs[phase]+=milliseconds;}
}
static void OE_RenderStats_f(void) {
    static const char *names[3]={"game tick (including overlay)","overlay preparation","CPU HD weapon"};int i;
    if(Cmd_Argc()>1 && !Q_stricmp(Cmd_Argv(1),"reset")){
        memset(renderMetricCount,0,sizeof(renderMetricCount));memset(renderMetricMs,0,sizeof(renderMetricMs));renderMetricStart=Sys_Milliseconds();return;
    }
    if(renderMetricStart && Sys_Milliseconds()>renderMetricStart)
        Com_Printf("Profile elapsed: %d ms, %.2f game frames/s\n",Sys_Milliseconds()-renderMetricStart,
            renderMetricCount[1]*1000.0/(Sys_Milliseconds()-renderMetricStart));
    for(i=0;i<3;i++)Com_Printf("%s: %d samples, %.3f ms average\n",names[i],renderMetricCount[i],
        renderMetricCount[i]?(double)renderMetricMs[i]/renderMetricCount[i]:0.0);
}

void OE_Frame( void ) {
	int i, quit,profileStart;

	if ( !oe.vm )
		return;

	if ( oe.heldKey && !( oe.game && !Q_stricmp( oe.game->dir, "doomrpg" ) && oe.heldKey == OE_AVK_SELECT ) &&
		Sys_Milliseconds() - oe.nextRepeat >= 0 ) {
		/* one repeat per due time; after a stall (map load, save) the shell did not send a burst */
		OE_SendEvent( EVT_KEY, oe.heldKey, KB_AUTOREPEAT );
		oe.nextRepeat += KEY_REPEAT_RATE;
		if ( Sys_Milliseconds() - oe.nextRepeat >= 0 )
			oe.nextRepeat = Sys_Milliseconds() + KEY_REPEAT_RATE;
	}
	if ( !oe.vm || ( !oe.vclock && Sys_Milliseconds() - oe.nextTick < 0 ) )
		return;

	if ( oe.vclock )
		oe.vnow = 1000 + oe.tick * oe.tickMs;
	if ( oe.pipe && !OE_PipeTick( oe.tick ) ) {
		Cbuf_AddText( "quit\n" );
		oe.pipe = qfalse;
		oe.maxTicks = oe.tick;
		return;
	}
	for ( i = 0; i < oe.numScriptKeys; i++ ) {
		if ( oe.scriptKeys[i].tick == oe.tick ) {
			OE_SendEvent( EVT_KEY, oe.scriptKeys[i].avk, 0 );
		}
	}
	for ( i = 0; i < oe.numScriptCmds; i++ ) {
		if ( oe.scriptCmds[i].tick == oe.tick )
			Cbuf_AddText( va( "%s\n", oe.scriptCmds[i].cmd ) );
	}
	profileStart=Sys_Milliseconds();
	quit = VM_Call( oe.vm, OE_GAME_TICK );
	OE_RenderMetric(0,Sys_Milliseconds()-profileStart);
	/* the tick re-armed the applet's timer at its end (ISHELL_SetTimer); the deferred screen update happened inside
	 * that period, so presenting must not delay the next tick */
	if ( OE_RtxSyncActive() ) {
		/* Maintain the fast clock across renders. Never run a backlog of game
		 * updates after a slow frame, map load or pause. */
		oe.nextTick += oe.fastTickMs;
		if ( oe.nextTick <= profileStart )
			oe.nextTick = profileStart + oe.fastTickMs;
	} else {
		oe.nextTick = Sys_Milliseconds() + ( oe_fast->integer ? oe.fastTickMs : oe.tickMs );
	}
	for ( i = 0; i < oe.numShotTicks; i++ ) {
		if ( oe.shotTicks[i] == oe.tick )
			OE_WriteShot( oe.tick );
	}
	if ( ++oe.tick == oe.maxTicks ) {
		OE_WriteShot( oe.tick );
		quit = 1;
	}
	if ( quit ) {
		Com_Printf( "oegame: the applet closed itself (tick %d)\n", oe.tick );
		/* the applet closed itself (Exit in the main menu): the program ends with it */
		oe.maxTicks = oe.tick;
		Cbuf_AddText( "quit\n" );
	}
}

qboolean OE_GameCommand( void ) {
	return oe.vm && VM_Call( oe.vm, OE_GAME_CONSOLE_COMMAND );
}

qboolean OE_PipeMode( void ) {
	return oe.pipe;
}

/* ================================================================ choosing the game */

/* why game g did not start, for the user */
static void OE_WhyNotStarted( const oeGameDesc_t *g, const char *dir, char *buf, int size ) {
	if ( g && g->ipaPackages ) {
		Com_sprintf( buf, size, "%s could not start. It requires an IPA in %s and the %s module. See the console for details.",
			g->title, FS_BuildOSPath( Cvar_VariableString( "fs_basepath" ), g->dir, "" ), g->moduleName );
	} else if ( g && g->dsRom ) {
		Com_sprintf( buf, size, "%s could not start.\n\nPut the dump of your Orcs & Elves DS cartridge, named %s, into\n%s\n(see the console log for details).",
			g->title, g->dsRom, FS_BuildOSPath( Cvar_VariableString( "fs_basepath" ), g->dir, "" ) );
	} else if ( g ) {
		if ( g->assetPack ) {
			Com_sprintf( buf, size, "%s could not start.\n\nPut the game data archive %s into\n%s\n(see the console log for details).",
				g->title, g->assetPack, FS_BuildOSPath( Cvar_VariableString( "fs_basepath" ), g->dir, "" ) );
			return;
		}
		Com_sprintf( buf, size, "%s could not start.\n\nPut your copy of the BREW game, %s and %s, into\n%s\n(see the console log for details).",
			g->title, g->barName, g->modName, FS_BuildOSPath( Cvar_VariableString( "fs_basepath" ), g->dir, "" ) );
	} else {
		Com_sprintf( buf, size, "Unknown game folder \"%s\". Choose oe, oe2, oeds, doomrpg, d2rpg or wolf.", dir );
	}
}

/* oe.exe started with fs_game: its game, or a fatal error saying what is missing */
void OE_StartOrDie( void ) {
	char why[MAX_STRING_CHARS];
	const char *dir = Cvar_VariableString( "fs_game" );

	if ( OE_StartGame() ) {
		return;
	}
	OE_WhyNotStarted( OE_GameForDir( dir ), dir, why, sizeof( why ) );
	Com_Error( ERR_FATAL, "%s", why );
}

/* the base folder's menus (vm_use_idtech3_ui 1), or the game question without them */
static void OE_ShowMenus( void ) {
	const char *names[8];
	int i, n, choice;

	Cvar_Set2( "vm_use_idtech3_ui", "1", qtrue );
	if ( CL_UIStart() ) {
		return;
	}
	if ( Cvar_VariableString( "ui_gameError" )[0] ) {
		Com_Error( ERR_FATAL, "%s", Cvar_VariableString( "ui_gameError" ) );
	}
	// no module: ask with a dialog (Sys_ChooseGame)
	n = oe_numGames < 8 ? oe_numGames : 8;
	for ( i = 0; i < n; i++ ) {
		names[i] = oe_games[i].title;
	}
	choice = Sys_ChooseGame( names, n );
	if ( choice < 0 ) {
		Sys_Quit();
	}
	OE_SwitchGame( oe_games[choice < n ? choice : 0].dir );
}

/* oe.exe started without fs_game: the menus of the base folder pick the game */
void OE_StartMenus( void ) {
	Cvar_Get( "ui_gameError", "", CVAR_TEMP );
	OE_ShowMenus();
}

/* the search path and the config for fs_game dir ("": the base folder of the menus) */
static void OE_UseFolder( const char *dir ) {
	Com_WriteConfiguration();
	Cvar_Set2( "fs_game", dir, qtrue );
	FS_SwitchGame();
	Com_ExecuteCfg();
	FS_CheckUsePk3();
}

qboolean OE_SwitchGame( const char *dir ) {
	const oeGameDesc_t *g = OE_GameForDir( dir );
	const qboolean wasDlc = FS_DlcId()[0] != '\0';
	char why[MAX_STRING_CHARS];

	if ( !g ) {
		OE_WhyNotStarted( NULL, dir, why, sizeof( why ) );
		Com_Printf( S_COLOR_YELLOW "%s\n", why );
		Cvar_Set( "ui_gameError", why );
		return qfalse;
	}
	if ( oe.vm && oe.game == g ) {
		return qtrue;
	}
	CL_UIStop();
	OE_StopGame();
	Cvar_Set2( "vm_use_idtech3_ui", "0", qtrue );	// a game: the menus' module is not used
	SV_Shutdown("Starting single-player game");
	OE_UseFolder( g->dir );
	if (wasDlc) {
		CL_DsAssetsChanged();
		CL_Vid_Restart_f();
	}
	Cvar_Set( "ui_gameError", "" );
	Hunk_SetMark();
	if ( OE_StartGame() ) {
		return qtrue;
	}
	// back to the menus, which say why
	OE_WhyNotStarted( g, dir, why, sizeof( why ) );
	OE_StopGame();
	Hunk_ClearToMark();
	OE_UseFolder( "" );
	Cvar_Set( "ui_gameError", why );
	OE_ShowMenus();
	return qfalse;
}

/* Invoked by the game's menu after the active VM has returned to the engine. */
static void OE_Dlc_f(void) {
	long index;
	char *end;
	qboolean starting;
	const oeGameDesc_t *game = oe.game;
	if (!game || (Q_stricmp(game->dir, "oe") && Q_stricmp(game->dir, "oe2") &&
	    Q_stricmp(game->dir, "oeds")) || Cmd_Argc() != 2) return;
	index = strtol(Cmd_Argv(1), &end, 10);
	if (*end || !Cmd_Argv(1)[0] || index < -1 || index > 64 || !FS_ChooseDlc((int)index)) return;
	starting = index >= 0;
	if (!starting && !FS_DlcId()[0]) return;
	OE_StopGame();
	FS_SwitchGame();
	CL_DsAssetsChanged();
	CL_Vid_Restart_f();
	if ((!starting || FS_DlcId()[0]) && OE_StartGame()) return;
	Com_Printf(S_COLOR_RED "Could not start the selected DLC. Restoring %s.\n", game->title);
	OE_StopGame();
	FS_ChooseDlc(-1);
	FS_SwitchGame();
	CL_DsAssetsChanged();
	CL_Vid_Restart_f();
	OE_StartOrDie();
}

/* game <dir>: leaves the menus (or the game) for that game */
static void OE_Game_f( void ) {
	int i;
	if ( Cmd_Argc() < 2 ) {
		const char *cur = Cvar_VariableString( "fs_game" );
		Com_Printf( "usage: game <dir>   (now: %s)\n", cur[0] ? cur : BASEGAME " (the menus)" );
		for ( i = 0; i < oe_numGames; i++ ) {
			Com_Printf( "  %-5s %s\n", oe_games[i].dir, oe_games[i].title );
		}
		return;
	}
	OE_SwitchGame( Cmd_Argv( 1 ) );
}

/* games whose .bar (Orcs & Elves DS: cartridge dump) is present in the game folder of the current search path */
int OE_InstalledGames( const oeGameDesc_t **list, int max ) {
	int i, n = 0;
	for ( i = 0; i < oe_numGames && n < max; i++ ) {
		const char *base = Cvar_VariableString( "fs_basepath" ), *home = Cvar_VariableString( "fs_homepath" );
		const char *file = oe_games[i].dsRom ? oe_games[i].dsRom :
			oe_games[i].assetPack ? oe_games[i].assetPack : oe_games[i].barName;
		FILE *f = NULL;
		if ( oe_games[i].ipaPackages ) {
			char module[MAX_QPATH];
			unzFile ipa;
			Com_sprintf( module, sizeof( module ), "%s" ARCH_STRING DLL_EXT, oe_games[i].moduleName );
			if ( home[0] )
				f = fopen( FS_BuildOSPath( home, oe_games[i].dir, module ), "rb" );
			if ( !f && base[0] )
				f = fopen( FS_BuildOSPath( base, oe_games[i].dir, module ), "rb" );
			if ( f ) {
				fclose( f );
				ipa = OE_FindIpa( &oe_games[i], qfalse );
				if ( ipa ) {
					unzClose( ipa );
					list[n++] = &oe_games[i];
				}
			}
			continue;
		}
		if ( !file )
			continue;
		if ( home[0] )
			f = fopen( FS_BuildOSPath( home, oe_games[i].dir, file ), "rb" );
		if ( !f && base[0] )
			f = fopen( FS_BuildOSPath( base, oe_games[i].dir, file ), "rb" );
		if ( f ) {
			fclose( f );
			list[n++] = &oe_games[i];
		}
	}
	return n;
}
