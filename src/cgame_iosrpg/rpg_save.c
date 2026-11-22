#include "rpg_save.h"
#include "oe_vm.h"

#include <stdio.h>
#include <string.h>

#ifndef SEEK_SET
#define SEEK_SET 0
#define SEEK_CUR 1
#define SEEK_END 2
#endif

#define RPG_SAVE_LIMIT (64 * 1024 * 1024)

struct oeRpgFile_s {
	int handle;
	int error;
};

static oeRpgFile_t files[16];

static const char *RpgSave_Name(const char *path)
{
	if (!path || strncmp(path, "saves/", 6) != 0 || !path[6])
		return NULL;
	return path + 6;
}

oeRpgFile_t *RpgSave_Open(const char *path, const char *mode)
{
	const char *name = RpgSave_Name(path);
	int flags, i;

	if (!name)
		return NULL;
	if (!strcmp(mode, "rb"))
		flags = 1; /* OFM_READ */
	else if (!strcmp(mode, "wb") || !strcmp(mode, "w+b"))
		flags = OE_FILE_TRUNCATE;
	else
		return NULL;
	for (i = 0; i < 16; ++i) {
		if (!files[i].handle) {
			files[i].handle = trap_FileOpen(name, flags);
			files[i].error = 0;
			return files[i].handle ? &files[i] : NULL;
		}
	}
	return NULL;
}

int RpgSave_Close(oeRpgFile_t *file)
{
	if (!file || !file->handle)
		return -1;
	trap_FileClose(file->handle);
	file->handle = 0;
	return 0;
}

int RpgSave_Seek(oeRpgFile_t *file, long offset, int whence)
{
	int origin;
	if (!file || !file->handle || offset < -RPG_SAVE_LIMIT || offset > RPG_SAVE_LIMIT)
		return -1;
	switch (whence) {
	case SEEK_SET: origin = 0; break;
	case SEEK_END: origin = 1; break;
	case SEEK_CUR: origin = 2; break;
	default: return -1;
	}
	if (whence == SEEK_CUR && offset == 0)
		return 0;
	return trap_FileSeek(file->handle, origin, (int)offset) != 0 ? -1 : 0;
}

long RpgSave_Tell(oeRpgFile_t *file)
{
	return file && file->handle ? trap_FileSeek(file->handle, 2, 0) : -1;
}

size_t RpgSave_Read(void *buffer, size_t size, size_t count, oeRpgFile_t *file)
{
	int wanted, before, read;
	if (!file || !file->handle || !size || !count)
		return 0;
	if (count > RPG_SAVE_LIMIT / size) {
		file->error = 1;
		return 0;
	}
	wanted = (int)(size * count);
	before = (int)RpgSave_Tell(file);
	read = trap_FileRead(file->handle, buffer, wanted);
	if (read < wanted && (before < 0 || before + read < trap_FileSize(file->handle)))
		file->error = 1;
	return read > 0 ? (size_t)read / size : 0;
}

size_t RpgSave_Write(const void *buffer, size_t size, size_t count, oeRpgFile_t *file)
{
	int wanted, written;
	if (!file || !file->handle || !size || !count)
		return 0;
	if (count > RPG_SAVE_LIMIT / size) {
		file->error = 1;
		return 0;
	}
	wanted = (int)(size * count);
	written = trap_FileWrite(file->handle, buffer, wanted);
	if (written != wanted)
		file->error = 1;
	return written > 0 ? (size_t)written / size : 0;
}

int RpgSave_Error(const oeRpgFile_t *file) { return file ? file->error : 1; }

int RpgSave_Remove(const char *path)
{
	const char *name = RpgSave_Name(path);
	return name && trap_FileRemove(name) == 0 ? 0 : -1;
}
