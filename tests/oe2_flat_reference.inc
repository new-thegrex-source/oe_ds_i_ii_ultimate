/* 0x0001f00c One horizontal row of floor/ceiling. tex is the 32x32 tile
 * map of 64x64 RGB565 flats (uint16_t *[1024]); u/v are world 16.16.
 * perTile=0 means the whole plane uses one flat (tex[0]). */
void Render_drawFlatSpan(Render *render, int x, int y, void *tex, int u, int v, int du, int dv, int count, int perTile)
{
	uint16_t *const *tiles = (uint16_t *const *)tex;
	uint16_t *dst = render->framebuffer + rmul(render->fbDib->nPitch >> 1, y) + x;
	uint32_t uu = (uint32_t)u, vv = (uint32_t)v;

	if (perTile == 0) {
		const uint16_t *flat = tiles[0];
		while (--count >= 0) {
			*dst++ = flat[((vv >> 10) & 0xfc0) + ((uu & 0x3fffff) >> 16)];
			uu += (uint32_t)du;
			vv += (uint32_t)dv;
		}
	} else {
		while (--count >= 0) {
			const uint16_t *flat = tiles[((vv >> 17) & 0x3e0) + ((uu & 0x7ffffff) >> 22)];
			*dst++ = flat[((vv >> 10) & 0xfc0) + ((uu & 0x3fffff) >> 16)];
			uu += (uint32_t)du;
			vv += (uint32_t)dv;
		}
	}
}

/* 0x0003b79c Perspective-correct floor (y >= height/2) or ceiling row. */
void Render_drawFlatRow(Render *render, int x, int y, void *tex64, int width, int mode)
{
	int vx16 = rshl(render->viewX, 16);
	int vy16 = rshl(render->viewY, 16);
	int y2 = y * 2;
	int x2 = x * 2;
	int viewW = render->width;
	int sinA = render->viewPlane[3];
	int cosA = render->viewPlane[4];
	int dz, rows, dist, k, du, dv, center;

	if (render->height <= y2) { /* floor */
		dz = render->viewZ - render->effFloor;
		rows = y2 - render->height;
	} else { /* ceiling */
		dz = render->effCeil - render->viewZ;
		rows = render->height - y2;
	}
	/* distance to the row on the plane, then per-pixel world step */
	dist = rmul(viewW, rshl(dz, 3)) / (rows + 1);
	k = rshl(dist, 19) / rshl(viewW, 5);
	dv = rmul(k >> 8, cosA >> 8);
	du = rmul(sinA >> 8, k >> 8);
	center = x2 - viewW + 1;

	Render_drawFlatSpan(render, x2 >> 1, y2 >> 1, tex64,
	                    vx16 + (rmul(cosA, dist) >> 3) + (rmul(du, center) >> 1),
	                    vy16 + (rmul(-sinA, dist) >> 3) + (rmul(dv, center) >> 1),
	                    du, dv, width, mode);
}

/* 0x000119c4 Fill the view with ceiling rows (above centerY) then floor rows. */
void Render_drawFloorCeiling(Render *render)
{
	int x = render->clipX1;
	int y = render->clipY1;
	int width = render->clipX2 - x;
	int yEnd = render->clipY2 - y;

	for (; y < render->centerY; y++)
		Render_drawFlatRow(render, x, y, render->ceilTiles, width, render->ceilUniform == 0);
	for (; y < yEnd; y++)
		Render_drawFlatRow(render, x, y, render->floorTiles, width, render->floorUniform == 0);
}

