#include <SDL.h>
#include <string.h>
#include <ctype.h>

#include "DoomRPG.h"
#include "Z_Zip.h"
#include "../cgame_common/oe_vm.h"


#define DOOM_OVERRIDE_MAX 64
#define DOOM_OVERRIDE_KEY 96
#define DOOM_OVERRIDE_PATH 128
typedef struct { char key[DOOM_OVERRIDE_KEY]; char path[DOOM_OVERRIDE_PATH]; } doomAssetOverride_t;
static doomAssetOverride_t doomOverrides[DOOM_OVERRIDE_MAX];
static int doomOverrideCount;
static int doomOverridesRead;
extern DoomRPG_t *doomRpg;

static int DoomAssetReadRaw(const char *name, unsigned char **dataOut)
{
    int size, got;
    unsigned char *data;
    size = trap_DoomAssetSize(name);
    if (size <= 0 || size > 16 * 1024 * 1024) return -1;
    data = (unsigned char *)SDL_malloc(size + 1);
    if (!data) return -1;
    got = trap_DoomAssetRead(name, 0, data, size);
    if (got != size) { SDL_free(data); return -1; }
    data[size] = 0;
    *dataOut = data;
    return size;
}

static void DoomAssetLoadOverrides(void)
{
    unsigned char *text = NULL;
    char *line, *next;
    int size;
    if (doomOverridesRead) return;
    doomOverridesRead = 1;
    size = DoomAssetReadRaw("textures/overrides.txt", &text);
    if (size < 0) return;
    line = (char *)text;
    while (line && *line && doomOverrideCount < DOOM_OVERRIDE_MAX) {
        char *eq, *end;
        next = strchr(line, '\n');
        if (next) *next++ = 0;
        end = line + strlen(line);
        while (end > line && (end[-1] == '\r' || end[-1] == ' ' || end[-1] == '\t')) *--end = 0;
        while (*line == ' ' || *line == '\t') line++;
        if (*line && *line != '#' && *line != ';') {
            eq = strchr(line, '=');
            if (eq) {
                char *keyEnd, *path;
                *eq = 0; path = eq + 1;
                keyEnd = line + strlen(line);
                while (keyEnd > line && (keyEnd[-1] == ' ' || keyEnd[-1] == '\t')) *--keyEnd = 0;
                while (*path == ' ' || *path == '\t') path++;
                if (*line && *path && strlen(line) < DOOM_OVERRIDE_KEY && strlen(path) < DOOM_OVERRIDE_PATH) {
                    SDL_strlcpy(doomOverrides[doomOverrideCount].key, line, DOOM_OVERRIDE_KEY);
                    SDL_strlcpy(doomOverrides[doomOverrideCount].path, path, DOOM_OVERRIDE_PATH);
                    doomOverrideCount++;
                }
            }
        }
        line = next;
    }
    SDL_free(text);
}

static const char *DoomAssetOverride(const char *name)
{
    int i;
    const char *key = name;
    while (*key == '/') key++;
    if (!doomRpg || !doomRpg->enhancedStyle) return NULL;
    DoomAssetLoadOverrides();
    for (i = 0; i < doomOverrideCount; ++i)
        if (!SDL_strcasecmp(key, doomOverrides[i].key)) return doomOverrides[i].path;
    return NULL;
}

/* The upstream game requests files by their names inside DoomRPG.zip. In the
 * client build those same files live as normal PK3 entries in fs_game doomrpg.
 * This keeps game rules in the QVM and delegates only archive lookup to FS. */
zip_file_t zipFile;

void findAndReadZipDir(zip_file_t *archive, int startoffset)
{
	(void)archive;
	(void)startoffset;
}

void openZipFile(const char *name, zip_file_t *archive)
{
	(void)name;
	SDL_memset(archive, 0, sizeof(*archive));
}

void closeZipFile(zip_file_t *archive)
{
	if (archive && archive->entry) {
		int i;
		for (i = 0; i < archive->entry_count; i++)
			SDL_free(archive->entry[i].name);
		SDL_free(archive->entry);
		archive->entry = NULL;
		archive->entry_count = 0;
	}
}

unsigned char *readZipFileEntry(const char *name, zip_file_t *archive, int *sizep)
{
    int size, got;
    unsigned char *data;
    const char *override;
    (void)archive;
    if (!name || !sizep) return NULL;
    override = DoomAssetOverride(name);
    if (override) {
        size = trap_DoomAssetSize(override);
        if (size > 0 && size <= 16 * 1024 * 1024) {
            data = (unsigned char *)SDL_malloc(size ? size : 1);
            if (data) {
                got = trap_DoomAssetRead(override, 0, data, size);
                if (got == size) { *sizep = size; return data; }
                SDL_free(data);
            }
        }
    }
    size = trap_DoomAssetSize(name);
    if (size < 0 || size > 16 * 1024 * 1024) return NULL;
    data = (unsigned char *)SDL_malloc(size ? size : 1);
    if (!data) return NULL;
    got = trap_DoomAssetRead(name, 0, data, size);
    if (got != size) { SDL_free(data); return NULL; }
    *sizep = size;
    return data;
}
