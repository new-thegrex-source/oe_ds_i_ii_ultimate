/* 0x00014790 One horizontal run of floor/ceiling. `tex` is the 32x32 tile map
 * of 64x64 RGB565 flats (uint16_t *[1024]); u/v are world 16.16 positions.
 * perTile = 0 means the whole plane uses one flat (tex[0]). */
void Render_drawFlatSpan(Render *render, int x, int y, void *tex, int u, int v, int du, int dv, int count, int perTile)
{
	uint16_t *const *tiles = (uint16_t *const *)tex;
	uint16_t *dst = Render_viewPixel(render, x, y);
	const uint16_t *flat = NULL;

	if (perTile == 0)
		flat = tiles[0];
	while (--count >= 0) {
		if (perTile != 0)
			flat = tiles[(((uint32_t)u & 0x7ffffff) >> 22) + (((uint32_t)v >> 17) & 0x3e0)];
		*dst++ = flat[(((uint32_t)u & 0x3fffff) >> 16) + (((uint32_t)v >> 10) & 0xfc0)];
		u += du;
		v += dv;
	}
}

/* 0x00026510 Perspective-correct floor (row below the horizon) or ceiling
 * row: distance from the row's offset to the horizon and the plane height,
 * then the world step per pixel from the view matrix. */
void Render_drawFlatRow(Render *render, int x, int y, void *tex, int width, int perTile)
{
	int sinA = render->viewMatrix[3];
	int cosA = render->viewMatrix[4];
	int viewW = render->viewW;
	int y2 = y * 2;
	int rows, dz, dist, k, du, dv, center;

	if (y2 < render->viewH) { /* ceiling */
		rows = render->viewH - y2;
		dz = render->ceilZ - render->viewZ;
	} else { /* floor */
		rows = y2 - render->viewH;
		dz = render->viewZ - render->floorZ;
	}
	dist = rmul(rmul(viewW, dz), 8) / (rows + 1);
	k = rshl(dist, 19) / rshl(viewW, 5);
	du = rmul(k >> 8, sinA >> 8);
	dv = rmul(k >> 8, cosA >> 8);
	center = x * 2 - viewW + 1;

	Render_drawFlatSpan(render, (x * 2) >> 1, y2 >> 1, tex,
	                    (rmul(du, center) >> 1) + (rmul(cosA, dist) >> 3) + rshl(render->viewX, 16),
	                    (rmul(dv, center) >> 1) + (rmul(-sinA, dist) >> 3) + rshl(render->viewY, 16),
	                    du, dv, width, perTile);
}

/* 0x0000bf80 Fill the view: ceiling rows down to the horizon, then floor rows.
 * A flat flag (Render.ceilFlat/floorFlat) means one texture for the plane. */
void Render_drawFloorCeiling(Render *render)
{
	int y = render->clipY0;
	int x = render->clipX0;
	int width = render->clipX1 - x;
	int yEnd = render->clipY1 - y;
	uint16_t **ceil = &render->flatTile[0x400];
	uint16_t **floor = &render->flatTile[0];

	for (; y < render->halfH; y++)
		Render_drawFlatRow(render, x, y, ceil, width, render->ceilFlat == 0);
	for (; y < yEnd; y++)
		Render_drawFlatRow(render, x, y, floor, width, render->floorFlat == 0);
}

