#ifndef OE_DOOM_FLUIDSYNTH_H
#define OE_DOOM_FLUIDSYNTH_H
#include <stddef.h>
typedef struct fluid_settings_t { int unused; } fluid_settings_t;
typedef struct fluid_synth_t { int unused; } fluid_synth_t;
typedef struct fluid_audio_driver_t { int unused; } fluid_audio_driver_t;
typedef struct fluid_player_t { int status, loop; } fluid_player_t;
#define FLUID_PLAYER_STOPPED 0
#define FLUID_PLAYER_PLAYING 1
int fluid_settings_setnum(fluid_settings_t *settings, const char *name, double value);
fluid_player_t *new_fluid_player(fluid_synth_t *synth);
int fluid_player_add_mem(fluid_player_t *player, const void *data, size_t size);
int fluid_player_get_status(fluid_player_t *player);
int fluid_player_stop(fluid_player_t *player);
int fluid_player_seek(fluid_player_t *player, int tick);
int fluid_player_set_loop(fluid_player_t *player, int loop);
int fluid_player_play(fluid_player_t *player);
int delete_fluid_player(fluid_player_t *player);
#endif
