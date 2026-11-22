#ifndef OE_DOOM_SDL_MIXER_H
#define OE_DOOM_SDL_MIXER_H
#include <SDL.h>
typedef struct Mix_Chunk { int handle, volume; } Mix_Chunk;
typedef struct Mix_Music { int unused; } Mix_Music;
#define MIX_MAX_VOLUME 128
int Mix_AllocateChannels(int count);
int Mix_Volume(int channel, int volume);
int Mix_VolumeMusic(int volume);
Mix_Chunk *Mix_LoadWAV_RW(SDL_RWops *src, int freesrc);
Mix_Music *Mix_LoadMUS_RW(SDL_RWops *src, int freesrc);
void Mix_FreeChunk(Mix_Chunk *chunk);
void Mix_FreeMusic(Mix_Music *music);
int Mix_PlayChannel(int channel, Mix_Chunk *chunk, int loops);
int Mix_PlayMusic(Mix_Music *music, int loops);
int Mix_Playing(int channel);
int Mix_PlayingMusic(void);
int Mix_HaltChannel(int channel);
int Mix_HaltMusic(void);
int Mix_VolumeChunk(Mix_Chunk *chunk, int volume);
const char *Mix_GetError(void);
#endif
