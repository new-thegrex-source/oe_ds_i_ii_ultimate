#ifndef OE_RPG_WALK_H
#define OE_RPG_WALK_H

#include "oe_public.h"

typedef struct {
	double x, y;
	int tileX, tileY;
	int valid;
} oeRpgWalk_t;

typedef int (*oeRpgStep_t)(void *, int, int);

/* Keep sub-tile camera coordinates separate from the game's tile centers. */
static void OE_RpgWalk(oeRpgWalk_t *walk, const oeFreeMove_t *input,
	int x, int y, int sine, int cosine, int ms, oeRpgStep_t step, void *canvas)
{
	double distance, delta[2];
	int axis;
	if (!walk->valid || walk->tileX != x || walk->tileY != y) {
		walk->x = walk->tileX = x;
		walk->y = walk->tileY = y;
		walk->valid = 1;
	}
	distance = (input->speed > 512 ? 512 : input->speed) * (ms > 50 ? 50 : ms) / 1000.0;
	delta[0] = distance * (input->forward * (double)cosine + input->side * (double)sine) / 16777216.0;
	delta[1] = distance * (-input->forward * (double)sine + input->side * (double)cosine) / 16777216.0;
	if (input->forward && input->side) {
		delta[0] *= 0.70710678;
		delta[1] *= 0.70710678;
	}
	for (axis = 0; axis < 2; ++axis) {
		double *position = axis ? &walk->y : &walk->x;
		int *center = axis ? &walk->tileY : &walk->tileX;
		double next = *position + delta[axis];
		int direction = next >= *center + 32 ? 1 : next < *center - 32 ? -1 : 0;
		if (direction) {
			int target = *center + direction * 64;
			int result = step(canvas, axis ? walk->tileX : target, axis ? target : walk->tileY);
			if (result < 0) {
				walk->valid = 0;
				return;
			}
			if (!result)
				next = *center + direction * 31;
			else
				*center = target;
		}
		*position = next;
	}
}

#endif
