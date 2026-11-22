#include <stdlib.h>
#include "SDL_mixer.h"
#include "fluidsynth.h"
#include "../cgame_common/oe_vm.h"

int Mix_AllocateChannels(int count) { return count; }
int Mix_Volume(int channel, int volume) {
	int i;
	if (channel >= 0) trap_SndSetVolume(channel, volume * 100 / MIX_MAX_VOLUME);
	else for (i = 0; i < OE_SND_CHANNELS; i++) trap_SndSetVolume(i, volume * 100 / MIX_MAX_VOLUME);
	return volume;
}
int Mix_VolumeMusic(int volume) { return volume; }
Mix_Chunk *Mix_LoadWAV_RW(SDL_RWops *src, int freesrc) {
	Mix_Chunk *chunk = NULL;
	Sint64 size;
	void *data = NULL;
	if (!src || (size = SDL_RWsize(src)) <= 0 || size > 16 * 1024 * 1024) goto done;
	data = malloc((size_t)size);
	if (!data) goto done;
	SDL_RWseek(src, 0, RW_SEEK_SET);
	if (SDL_RWread(src, data, 1, (size_t)size) != (size_t)size) goto done;
	chunk = (Mix_Chunk *)calloc(1, sizeof(*chunk));
	if (chunk) {
		chunk->handle = trap_DoomSoundLoad(data, (int)size);
		chunk->volume = MIX_MAX_VOLUME;
		if (!chunk->handle) { free(chunk); chunk = NULL; }
	}
done:
	free(data);
	if (freesrc && src) SDL_RWclose(src);
	return chunk;
}
Mix_Music *Mix_LoadMUS_RW(SDL_RWops *src, int freesrc) {
	Mix_Music *music = (Mix_Music *)calloc(1, sizeof(*music));
	if (freesrc && src) SDL_RWclose(src);
	return music;
}
void Mix_FreeChunk(Mix_Chunk *chunk) { free(chunk); }
void Mix_FreeMusic(Mix_Music *music) { free(music); }
int Mix_PlayChannel(int channel, Mix_Chunk *chunk, int loops) {
	if (!chunk) return -1;
	if (channel < 0) channel = 0;
	trap_SndSetVolume(channel, chunk->volume * 100 / MIX_MAX_VOLUME);
	trap_SndPlay(channel, chunk->handle, loops);
	return channel;
}
int Mix_PlayMusic(Mix_Music *music, int loops) { (void)music; (void)loops; return -1; }
int Mix_Playing(int channel) { return trap_SndIsPlaying(channel); }
int Mix_PlayingMusic(void) { return 0; }
int Mix_HaltChannel(int channel) { trap_SndStop(channel); return 0; }
int Mix_HaltMusic(void) { return 0; }
int Mix_VolumeChunk(Mix_Chunk *chunk, int volume) { if (chunk) chunk->volume = volume; return volume; }
const char *Mix_GetError(void) { return "Doom RPG mixer compatibility layer has no output device"; }

int fluid_settings_setnum(fluid_settings_t *settings, const char *name, double value) {
	(void)settings; (void)name; (void)value; return 1;
}
fluid_player_t *new_fluid_player(fluid_synth_t *synth) {
	(void)synth; return (fluid_player_t *)calloc(1, sizeof(fluid_player_t));
}
int fluid_player_add_mem(fluid_player_t *player, const void *data, size_t size) {
	(void)data; (void)size; return player ? 0 : -1;
}
int fluid_player_get_status(fluid_player_t *player) { return player ? player->status : FLUID_PLAYER_STOPPED; }
int fluid_player_stop(fluid_player_t *player) { if (player) player->status = FLUID_PLAYER_STOPPED; return 0; }
int fluid_player_seek(fluid_player_t *player, int tick) { (void)player; (void)tick; return 0; }
int fluid_player_set_loop(fluid_player_t *player, int loop) { if (player) player->loop = loop; return 0; }
int fluid_player_play(fluid_player_t *player) { if (player) player->status = FLUID_PLAYER_PLAYING; return 0; }
int delete_fluid_player(fluid_player_t *player) { free(player); return 0; }
