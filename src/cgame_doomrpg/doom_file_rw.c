#include <stdlib.h>
#include <string.h>
#include <SDL.h>
#include <stdio.h>
#include "doom_file_rw.h"
#include "../cgame_common/oe_vm.h"
#include "upstream/DoomRPG.h"

extern DoomRPG_t *doomRpg;

static const char *DoomPort_SavePath(const char *name, char *buffer, size_t size, int writing) {
	const char *style = (doomRpg && doomRpg->enhancedStyle) ? "Enhanced_" : "Vanilla_";
	snprintf(buffer, size, "%s%s", style, name);
	/* Keep existing vanilla progress readable; new writes use its own namespace. */
	if (!writing && (!doomRpg || !doomRpg->enhancedStyle) && !trap_FileExists(buffer) && trap_FileExists(name))
		return name;
	return buffer;
}

typedef struct { int handle; } doomRWFile_t;

static Sint64 SDLCALL doomRWSize(SDL_RWops *ctx) {
	doomRWFile_t *f = (doomRWFile_t *)ctx->hidden.unknown.data1;
	return f ? trap_FileSize(f->handle) : -1;
}
static Sint64 SDLCALL doomRWSeek(SDL_RWops *ctx, Sint64 offset, int whence) {
	doomRWFile_t *f = (doomRWFile_t *)ctx->hidden.unknown.data1;
	int type = whence == RW_SEEK_SET ? 0 : whence == RW_SEEK_END ? 1 : 2;
	if (!f || offset < -2147483647LL || offset > 2147483647LL) return -1;
	if (trap_FileSeek(f->handle, type, (int)offset) != 0) return -1;
	return trap_FileSeek(f->handle, 2, 0);
}
static size_t SDLCALL doomRWRead(SDL_RWops *ctx, void *ptr, size_t size, size_t maxnum) {
	doomRWFile_t *f = (doomRWFile_t *)ctx->hidden.unknown.data1;
	int bytes;
	if (!f || !size || maxnum > 0x7fffffff / size) return 0;
	bytes = trap_FileRead(f->handle, ptr, (int)(size * maxnum));
	return bytes > 0 ? (size_t)bytes / size : 0;
}
static size_t SDLCALL doomRWWrite(SDL_RWops *ctx, const void *ptr, size_t size, size_t num) {
	doomRWFile_t *f = (doomRWFile_t *)ctx->hidden.unknown.data1;
	int bytes;
	if (!f || !size || num > 0x7fffffff / size) return 0;
	bytes = trap_FileWrite(f->handle, ptr, (int)(size * num));
	return bytes > 0 ? (size_t)bytes / size : 0;
}
static int SDLCALL doomRWClose(SDL_RWops *ctx) {
	doomRWFile_t *f;
	if (!ctx) return 0;
	f = (doomRWFile_t *)ctx->hidden.unknown.data1;
	if (f) { trap_FileClose(f->handle); free(f); }
	SDL_FreeRW(ctx);
	return 0;
}

SDL_RWops *DoomPort_RWFromFile(const char *name, const char *mode) {
	SDL_RWops *rw;
	doomRWFile_t *f;
	char savePath[256];
	const char *path;
	int ofm = 1, handle;
	if (!name || !mode || !name[0]) return NULL;
	path = DoomPort_SavePath(name, savePath, sizeof(savePath), mode[0] == 'w' || mode[0] == 'a');
	if (mode[0] == 'w') {
		/* Game saves are rewritten atomically at the game's own logical level. */
		trap_FileRemove(path);
		ofm = 4;
	} else if (strchr(mode, '+') || mode[0] == 'a') {
		ofm = 2 | (mode[0] == 'a' ? 8 : 0);
	}
	handle = trap_FileOpen(path, ofm);
	if (handle <= 0) return NULL;
	rw = SDL_AllocRW();
	f = (doomRWFile_t *)calloc(1, sizeof(*f));
	if (!rw || !f) {
		if (rw) SDL_FreeRW(rw);
		free(f);
		trap_FileClose(handle);
		return NULL;
	}
	f->handle = handle;
	rw->size = doomRWSize;
	rw->seek = doomRWSeek;
	rw->read = doomRWRead;
	rw->write = doomRWWrite;
	rw->close = doomRWClose;
	rw->type = SDL_RWOPS_UNKNOWN;
	rw->hidden.unknown.data1 = f;
	rw->hidden.unknown.data2 = NULL;
	return rw;
}

void DoomPort_DeleteSaveFiles(void) {
	static const char *files[] = { "Config", "Player", "Player2", "World" };
	char path[256];
	int i;
	for (i = 0; i < (int)(sizeof(files) / sizeof(files[0])); ++i) {
		DoomPort_SavePath(files[i], path, sizeof(path), 1);
		trap_FileRemove(path);
		if (!doomRpg || !doomRpg->enhancedStyle)
			trap_FileRemove(files[i]);
	}
}
