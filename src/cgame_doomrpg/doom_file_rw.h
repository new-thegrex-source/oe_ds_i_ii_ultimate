#ifndef OE_DOOM_FILE_RW_H
#define OE_DOOM_FILE_RW_H
#include <SDL.h>
SDL_RWops *DoomPort_RWFromFile(const char *name, const char *mode);
void DoomPort_DeleteSaveFiles(void);
#endif
