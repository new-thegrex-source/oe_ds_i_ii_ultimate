/*
===========================================================================
Copyright (C) 1999-2005 Id Software, Inc.
Copyright (C) 2000-2009 Darklegion Development

This file is part of the Orcs & Elves client, based on Tremulous.

It is free software; you can redistribute it and/or modify it under the
terms of the GNU General Public License as published by the Free Software
Foundation; either version 2 of the License, or (at your option) any later
version.
===========================================================================
*/
// cl_main.c -- client main loop: the renderer, the window and the console.
// The game itself runs in the game module (src/oe/oe_host.c); the client
// only shows the phone screen it produces.

#include "client.h"
#include "../oe/oe_local.h"
#include "../tools/doomedit/ToolsAPI.h"
#include <SDL.h>
#include <SDL_loadso.h>
#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#endif

clientStatic_t	cls;
refexport_t		re;

cvar_t	*cl_noprint;
cvar_t	*cl_consoleKeys;
cvar_t	*cl_screenScale;
cvar_t	*cl_screenFilter;
cvar_t	*con_scale;

#if defined(_WIN64)
static const char *CL_EditorSpriteModel(unsigned texel) {
	return OE_DsSpriteModelOverride(texel);
}
#endif

static void CL_Editor_f(void) {
#if defined(_WIN64)
	wchar_t path[32768];
	DWORD length = GetModuleFileNameW(NULL, path, ARRAY_LEN(path));
	wchar_t *filename;
	HMODULE tools;
	oeToolsEditor_t editor;
	oeToolsHost_t host = {
		OE_TOOLS_API_VERSION, GetActiveWindow(), FS_EditorListFiles, FS_FreeFileList,
		FS_EditorReadFile, FS_FreeFile, Cvar_VariableString("fs_game"),
		OE_EditorReadResource, CL_DsFile, CL_DsEditorImage, CL_EditorSpriteModel,
		OE_EditorBuildNativeBSP, OE_EditorLevelStem
	};
	static qboolean running;

	if (running)
		return;
	filename = length && length < ARRAY_LEN(path) ? wcsrchr(path, L'\\') : NULL;
	if (!filename || ARRAY_LEN(path) - (filename + 1 - path) < ARRAY_LEN(OE_TOOLS_DLL)) {
		Com_Printf("Could not locate the editor SDK beside the client.\n");
		return;
	}
	memcpy(filename + 1, OE_TOOLS_DLL, sizeof(OE_TOOLS_DLL));
	if (GetFileAttributesW(path) == INVALID_FILE_ATTRIBUTES) {
		DWORD error = GetLastError();
		if (error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND)
			Com_Printf("SDK not installed (Toolsx86_64.dll).\n");
		else
			Com_Printf("Could not access Toolsx86_64.dll (Windows error %lu).\n", error);
		return;
	}
	tools = LoadLibraryExW(path, NULL, LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_DEFAULT_DIRS);
	if (!tools) {
		Com_Printf("Could not load Toolsx86_64.dll (Windows error %lu).\n", GetLastError());
		return;
	}
	editor = (oeToolsEditor_t)GetProcAddress(tools, "OE_OpenEditorV1");
	if (!editor) {
		Com_Printf("Incompatible editor SDK (OE_OpenEditorV1 missing).\n");
	} else {
		SDL_bool relativeMouse = SDL_GetRelativeMouseMode();
		const char *previousHint = SDL_GetHint(SDL_HINT_VIDEO_MINIMIZE_ON_FOCUS_LOSS);
		char *minimizeHint = previousHint ? SDL_strdup(previousHint) : NULL;
		running = qtrue;
		SDL_SetHintWithPriority(SDL_HINT_VIDEO_MINIMIZE_ON_FOCUS_LOSS, "0", SDL_HINT_OVERRIDE);
		SDL_SetRelativeMouseMode(SDL_FALSE);
		if (!editor(&host))
			Com_Printf("Could not open the editor.\n");
		SDL_SetRelativeMouseMode(relativeMouse);
		if (minimizeHint)
			SDL_SetHintWithPriority(SDL_HINT_VIDEO_MINIMIZE_ON_FOCUS_LOSS, minimizeHint, SDL_HINT_OVERRIDE);
		else
			SDL_ResetHint(SDL_HINT_VIDEO_MINIMIZE_ON_FOCUS_LOSS);
		SDL_free(minimizeHint);
		running = qfalse;
	}
	FreeLibrary(tools);
#else
	Com_Printf("SDK not installed (Toolsx86_64.dll requires Windows x64).\n");
#endif
}

/*
=======================================================================

RENDERER

The renderer's hunk allocations come from the C heap here, so that
vid_restart can free them: the game module sits on the engine's hunk
and must not move.

=======================================================================
*/

typedef struct refBlock_s {
	struct refBlock_s	*next;
} refBlock_t;

static refBlock_t	*refBlocks;

static void *CL_RefHunkAlloc( int size, ha_pref pref ) {
	refBlock_t *b;
	(void)pref;
	b = calloc( 1, sizeof( refBlock_t ) + 32 + size );
	if ( !b ) {
		Com_Error( ERR_FATAL, "CL_RefHunkAlloc: out of memory (%d bytes)", size );
	}
	b->next = refBlocks;
	refBlocks = b;
	return (byte *)b + 32;	// keep the alignment the hunk gave
}

#ifdef HUNK_DEBUG
static void *CL_RefHunkAllocDebug( int size, ha_pref pref, char *label, char *file, int line ) {
	(void)label; (void)file; (void)line;
	return CL_RefHunkAlloc( size, pref );
}
#endif

static void CL_RefFreeHunk( void ) {
	while ( refBlocks ) {
		refBlock_t *next = refBlocks->next;
		free( refBlocks );
		refBlocks = next;
	}
}

static void QDECL CL_RefPrintf( int print_level, const char *fmt, ... ) {
	va_list		argptr;
	char		msg[MAXPRINTMSG];

	va_start( argptr, fmt );
	Q_vsnprintf( msg, sizeof( msg ), fmt, argptr );
	va_end( argptr );

	if ( print_level == PRINT_ALL ) {
		Com_Printf( "%s", msg );
	} else if ( print_level == PRINT_WARNING ) {
		Com_Printf( S_COLOR_YELLOW "%s", msg );
	} else if ( print_level == PRINT_DEVELOPER ) {
		Com_DPrintf( S_COLOR_RED "%s", msg );
	}
}

static void *CL_RefMalloc( int size ) {
	return Z_TagMalloc( size, TAG_RENDERER );
}

static void CL_NoDebugSurface( void (*drawPoly)(int color, int numPoints, float *points) ) {
	(void)drawPoly;
}

static void CL_NoCinUpload( int handle ) { (void)handle; }
static int CL_NoCinPlay( const char *arg0, int xpos, int ypos, int width, int height, int bits ) {
	(void)arg0; (void)xpos; (void)ypos; (void)width; (void)height; (void)bits;
	return -1;
}
static e_status CL_NoCinRun( int handle ) { (void)handle; return FMV_EOF; }
static void CL_NoAVIFrame( const byte *buffer, int size ) { (void)buffer; (void)size; }

/* Optional out-of-process renderer module; OpenGL remains the default. */
static void *s_rendererDll;
typedef refexport_t *(*GetRefAPI_fn)( int, refimport_t * );

qboolean CL_ReloadRendererWorld( const char *name ) {
	typedef void (*ReloadWorld_fn)( const char * );
	ReloadWorld_fn reloadWorld;
	if ( !s_rendererDll || !Cvar_VariableIntegerValue( "r_dx12RTXActive" ) ) {
		return qfalse;
	}
	reloadWorld = (ReloadWorld_fn)SDL_LoadFunction( s_rendererDll, "DXRT_ReloadWorld" );
	if ( !reloadWorld ) {
		return qfalse;
	}
	reloadWorld( name );
	return qtrue;
}

void CL_InitRef( void ) {
	refimport_t	ri;
	refexport_t	*ret = NULL;
	cvar_t *rendererChoice = Cvar_Get( "r_renderer", "opengl", CVAR_ARCHIVE | CVAR_LATCH );

	Com_Printf( "----- Initializing Renderer ----\n" );

	Com_Memset( &ri, 0, sizeof( ri ) );
	ri.Cmd_AddCommand = Cmd_AddCommand;
	ri.Cmd_RemoveCommand = Cmd_RemoveCommand;
	ri.Cmd_Argc = Cmd_Argc;
	ri.Cmd_Argv = Cmd_Argv;
	ri.Cmd_ExecuteText = Cbuf_ExecuteText;
	ri.Printf = CL_RefPrintf;
	ri.Error = Com_Error;
	ri.Milliseconds = Sys_Milliseconds;
	ri.Malloc = CL_RefMalloc;
	ri.Free = Z_Free;
#ifdef HUNK_DEBUG
	ri.Hunk_AllocDebug = CL_RefHunkAllocDebug;
#else
	ri.Hunk_Alloc = CL_RefHunkAlloc;
#endif
	ri.Hunk_AllocateTempMemory = Hunk_AllocateTempMemory;
	ri.Hunk_FreeTempMemory = Hunk_FreeTempMemory;
	ri.CM_DrawDebugSurface = CL_NoDebugSurface;
	ri.FS_ReadFile = CL_WallReadRenderFile;
	ri.FS_FreeFile = FS_FreeFile;
	ri.FS_WriteFile = FS_WriteFile;
	ri.FS_FreeFileList = FS_FreeFileList;
	ri.FS_ListFiles = FS_ListFiles;
	ri.FS_FileIsInPAK = FS_FileIsInPAK;
	ri.FS_FileExists = FS_FileExists;
	ri.Cvar_Get = Cvar_Get;
	ri.Cvar_Set = Cvar_Set;
	ri.Cvar_CheckRange = Cvar_CheckRange;
	ri.CIN_UploadCinematic = CL_NoCinUpload;
	ri.CIN_PlayCinematic = CL_NoCinPlay;
	ri.CIN_RunCinematic = CL_NoCinRun;
	ri.CL_WriteAVIVideoFrame = CL_NoAVIFrame;
	ri.DsWorldTextureOverride = CL_DsWorldTextureOverride;

	/* A third-party renderer is opt-in. If it fails to load, keep the game usable via GL. */
#ifdef _WIN32
	{
		const char *renderer = rendererChoice->string;
		if ( renderer[0] && Q_stricmp( renderer, "opengl" ) != 0 ) {
			char path[MAX_OSPATH];
			Com_sprintf( path, sizeof(path), "%sx86_64.dll", renderer );
			void *dll = SDL_LoadObject( path );
			if ( dll ) {
				GetRefAPI_fn getRefAPI = (GetRefAPI_fn)SDL_LoadFunction( dll, "GetRefAPI" );
				if ( getRefAPI ) {
					ret = getRefAPI( REF_API_VERSION, &ri );
					/* v8 imports are the prefix of v9. */
					if ( !ret ) ret = getRefAPI( 8, &ri );
				}
				if ( ret ) {
					s_rendererDll = dll;
					Com_Printf( "Loaded renderer module: %s\n", path );
				} else {
					Com_Printf( "Renderer module failed; using built-in OpenGL.\n" );
					SDL_UnloadObject( dll );
				}
			} else {
				Com_Printf( "Could not load %s (%s); using built-in OpenGL.\n", path, SDL_GetError() );
			}
		}
	}
#endif
	if ( !ret ) {
		const char *selected = rendererChoice->string;
		if ( selected[0] && Q_stricmp( selected, "opengl" ) != 0 ) {
			Cvar_Set( "r_oeRTXrenderer", "0" );
			Cvar_Set( "r_renderer", "opengl" );
		}
		ret = GetRefAPI( REF_API_VERSION, &ri );
	}

	Com_Printf( "-------------------------------\n" );

	if ( !ret ) {
		Com_Error( ERR_FATAL, "Couldn't initialize refresh" );
	}

	re = *ret;
	Cvar_Set( "r_dx12RTXActive", s_rendererDll &&
	          !Q_stricmp( rendererChoice->string, "renderer_dx12_RTX" ) ? "1" : "0" );
}

/*
============
CL_ShutdownRef
============
*/
void CL_ShutdownRef( void ) {
	if ( !re.Shutdown ) {
		return;
	}
	re.Shutdown( qtrue );
	Com_Memset( &re, 0, sizeof( re ) );
	CL_RefFreeHunk();
	if ( s_rendererDll ) { SDL_UnloadObject( s_rendererDll ); s_rendererDll = NULL; }
	cls.rendererStarted = qfalse;
}

/*
============
CL_InitRenderer

Opens the window (BeginRegistration) and creates the client's images: the
console font, a white texture for fills, and the phone screen (uploaded by
SCR_UpdateScreen whenever the game draws).
============
*/
static void CL_InitRenderer( void ) {
	re.BeginRegistration( &cls.glconfig );
	/* A standalone renderer may own its window instead of GLimp; initialize SDL input in either case. */
	if ( !IN_IsInitialized() )
		IN_Init();
	CL_HwRendererStarted();
	SCR_Init();
	cls.screenShader = 0;
	cls.screenVersion = -1;
	cls.forceRedraw = qtrue;
	Con_CheckResize();
}

void CL_StartHunkUsers( qboolean rendererOnly ) {
	(void)rendererOnly;
	if ( !cls.rendererStarted ) {
		cls.rendererStarted = qtrue;
		CL_InitRenderer();
	}
}

/*
=================
CL_Vid_Restart_f

Restart the video subsystem (r_mode, r_fullscreen, ... changed)
=================
*/
void CL_Vid_Restart_f( void ) {
	// the menus register their pictures with the renderer: they start again with it
	qboolean ui = CL_UIRunning();
	int wasRTX = Cvar_VariableIntegerValue( "r_dx12RTXActive" );
	CL_UIStop();
	CL_HwVidRestart();
	IN_Shutdown();
	CL_ShutdownRef();
	CL_InitRef();
	if ( wasRTX != Cvar_VariableIntegerValue( "r_dx12RTXActive" ) ) {
		Cvar_Set( "oe_lantern", "0" );
		OE_FilesChanged();
	}
	CL_StartHunkUsers( qtrue );
	OE_VidRestart();
	if ( ui ) {
		CL_UIStart();
	}
	// the window lost its keys
	Key_ClearStates();
}

/*
=======================================================================

GAME STATE

=======================================================================
*/

void CL_WindowSize( int *width, int *height ) {
	*width = cls.rendererStarted ? cls.glconfig.vidWidth : 0;
	*height = cls.rendererStarted ? cls.glconfig.vidHeight : 0;
}

/* a game module runs, or an Orcs & Elves DS map is shown (fs_game oeds has no module) */
static qboolean CL_GamePresent( void ) {
	return OE_GameRunning() || CL_HwDsViewActive();
}

qboolean CL_GameVisible( void ) {
	return cls.state == CA_ACTIVE && CL_GamePresent();
}

/* the game module stopped with an error: show the console and why */
void CL_GameStopped( const char *reason ) {
	Q_strncpyz( cls.stopReason, reason, sizeof( cls.stopReason ) );
	cls.state = CA_DISCONNECTED;
	Key_SetCatcher( KEYCATCH_CONSOLE );
	cls.forceRedraw = qtrue;
}

/*
==================
CL_Frame
==================
*/
void CL_Frame( int msec ) {
	if ( !com_cl_running || !com_cl_running->integer ) {
		return;
	}

	cls.realFrametime = msec;
	cls.frametime = msec;
	cls.realtime += msec;
	CL_NetworkFrame( msec );

	// Streamline needs to wrap the device and swap chain before frame generation can run.
	if ( Cvar_VariableIntegerValue("r_dx12RTXActive") &&
	     Cvar_VariableIntegerValue("r_dlssFrameGenSupported") < 0 &&
	     Cvar_VariableIntegerValue("r_useDLSS") && Cvar_VariableIntegerValue("r_useDLSSFrameGen") ) {
		Cvar_Set("r_dlssFrameGenSupported", "0");
		Cbuf_ExecuteText(EXEC_INSERT, "vid_restart\n");
	}

	if ( Com_IsNetworkMod() ) {
		/* A network connection can be alive without the original phone game. */
		if ( cls.state >= CA_PRIMED )
			CL_ModCgameFrame(CL_NetworkServerTime());
	} else if ( CL_GamePresent() ) {
		cls.state = CA_ACTIVE;
	} else if ( cls.state == CA_ACTIVE ) {
		cls.state = CA_DISCONNECTED;
	}
	// no game: the console, unless the menus are up
	if ( cls.state != CA_ACTIVE && !CL_UIRunning() && !( Key_GetCatcher() & KEYCATCH_CONSOLE ) ) {
		Key_SetCatcher( KEYCATCH_CONSOLE );
	}

	Con_RunConsole();

	if ( SCR_NeedsRedraw() ) {
		SCR_UpdateScreen();
	}
}

/*
=======================================================================

INIT / SHUTDOWN

=======================================================================
*/

void CL_MouseEvent( int dx, int dy, int time ) {
	(void)time;
	if ( Com_IsNetworkMod() && cls.state >= CA_PRIMED ) {
		CL_NetworkMouseEvent(dx, dy);
		return;
	}
	CL_HwFreecamMouse( dx, dy );	// the phone has no pointer: only the free camera uses the mouse
}

void CL_JoystickEvent( int axis, int value, int time ) {
	(void)axis; (void)value; (void)time;
}

static void CL_Clientinfo_f( void ) {
	const oeGameDesc_t *g = OE_CurrentGame();
	Com_Printf( "%s\n", OE_VERSION );
	Com_Printf( "game: %s\n", g ? g->title : "none" );
	Com_Printf( "window: %dx%d\n", cls.glconfig.vidWidth, cls.glconfig.vidHeight );
	if ( cls.stopReason[0] ) {
		Com_Printf( "stopped: %s\n", cls.stopReason );
	}
}

void CL_Init( void ) {
	Com_Printf( "----- Client Initialization -----\n" );

	Con_Init();

	Com_Memset( &cls, 0, sizeof( cls ) );
	cls.state = CA_DISCONNECTED;
	cls.charWidth = SMALLCHAR_WIDTH_BASE;
	cls.charHeight = SMALLCHAR_HEIGHT_BASE;

	cl_noprint = Cvar_Get( "cl_noprint", "0", 0 );
	cl_consoleKeys = Cvar_Get( "cl_consoleKeys", "~ ` 0x7e 0x60", CVAR_ARCHIVE );
	cl_screenScale = Cvar_Get( "cl_screenScale", "0", CVAR_ARCHIVE );
	cl_screenFilter = Cvar_Get( "cl_screenFilter", "0", CVAR_ARCHIVE );
	con_scale = Cvar_Get( "con_scale", "0", CVAR_ARCHIVE );

	// full screen at the desktop resolution (r_width/r_height 0), the game laid
	// out for it (oe_screen, oe_hd); registered here first so that these are
	// the renderer's defaults
	Cvar_Get( "r_mode", "-1", CVAR_ARCHIVE | CVAR_LATCH );
	Cvar_Get( "r_width", "0", CVAR_ARCHIVE | CVAR_LATCH );
	Cvar_Get( "r_height", "0", CVAR_ARCHIVE | CVAR_LATCH );
	Cvar_Get( "r_allowResize", "1", CVAR_ARCHIVE );
	Cvar_Get( "r_swapInterval", "0", CVAR_ARCHIVE );	// a vsync wait must not delay the game's timer
	Cvar_Get( "r_fullscreen", "1", CVAR_ARCHIVE | CVAR_LATCH );
	Cvar_Get( "r_renderer",
		!Q_stricmp(Cvar_VariableString("r_rendererDefault"), "renderer_dx12_RTX") ?
			"renderer_dx12_RTX" : "opengl", CVAR_ARCHIVE | CVAR_LATCH );
	Cvar_Get( "r_dx12RTXActive", "0", CVAR_ROM );
	Cvar_Get( "r_oeRTXrenderer", "0", CVAR_ARCHIVE );
	{
		// configs saved before: the 704x880 phone window was the default then
		cvar_t *version = Cvar_Get( "cl_videoDefaults", "0", CVAR_ARCHIVE );
		if ( version->integer < 1 ) {
			if ( Cvar_VariableIntegerValue( "r_width" ) == 704 && Cvar_VariableIntegerValue( "r_height" ) == 880 ) {
				Cvar_Set( "r_width", "0" );
				Cvar_Set( "r_height", "0" );
				Cvar_Set( "r_fullscreen", "1" );
			}
			Cvar_Set( "cl_videoDefaults", "1" );
		}
	}

	Cmd_AddCommand( "vid_restart", CL_Vid_Restart_f );
	Cmd_AddCommand( "editor", CL_Editor_f );
	Cmd_AddCommand( "clientinfo", CL_Clientinfo_f );
	CL_NetworkInit();
	CL_HwInit();	// before the renderer: it sets renderer limits

	CL_InitRef();
	CL_StartHunkUsers( qfalse );

	CL_LoadConsoleHistory();

	Cvar_Set( "cl_running", "1" );

	Com_Printf( "----- Client Initialization Complete -----\n" );
}

void CL_Shutdown( void ) {
	static qboolean recursive = qfalse;

	if ( !( com_cl_running && com_cl_running->integer ) ) {
		return;
	}

	Com_Printf( "----- CL_Shutdown -----\n" );

	if ( recursive ) {
		Com_Printf( "WARNING: Recursive shutdown\n" );
		return;
	}
	recursive = qtrue;

	CL_ModStop();
	CL_NetworkShutdown();
	CL_UIStop();
	Com_WriteConfiguration();
	CL_ShutdownRef();

	Cmd_RemoveCommand( "vid_restart" );
	Cmd_RemoveCommand( "editor" );
	Cmd_RemoveCommand( "clientinfo" );

	Cvar_Set( "cl_running", "0" );

	recursive = qfalse;

	Com_Memset( &cls, 0, sizeof( cls ) );
	Key_SetCatcher( 0 );

	Com_Printf( "-----------------------\n" );
}
