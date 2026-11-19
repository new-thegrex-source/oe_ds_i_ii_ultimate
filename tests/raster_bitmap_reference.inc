int IBITMAP_FillRect(IBitmap *b, const AEERect *rc, NativeColor c, int rop)
{
	int x = rc->x, y = rc->y, w = rc->dx, h = rc->dy;
	/* FillRect with AEE_RO_TRANSPARENT is BREW's IBitmap_Invalidate: mark dirty, draw nothing. */
	if (rop == AEE_RO_TRANSPARENT)
		return SUCCESS;
	if (!b || !clip_rect(&x, &y, &w, &h, b->width, b->height))
		return SUCCESS;
	for (int j = 0; j < h; j++)
		put_span(b, x, y + j, w, (uint16_t)c);
	return SUCCESS;
}

int IBITMAP_BltIn(IBitmap *dst, int xDst, int yDst, int dx, int dy, IBitmap *src, int xSrc, int ySrc, int rop)
{
	int i, j;
	if (!dst || !src)
		return EFAILED;
	/* clip against the source */
	if (xSrc < 0) { xDst -= xSrc; dx += xSrc; xSrc = 0; }
	if (ySrc < 0) { yDst -= ySrc; dy += ySrc; ySrc = 0; }
	if (xSrc + dx > src->width) dx = src->width - xSrc;
	if (ySrc + dy > src->height) dy = src->height - ySrc;
	/* clip against the destination */
	if (xDst < 0) { xSrc -= xDst; dx += xDst; xDst = 0; }
	if (yDst < 0) { ySrc -= yDst; dy += yDst; yDst = 0; }
	if (xDst + dx > dst->width) dx = dst->width - xDst;
	if (yDst + dy > dst->height) dy = dst->height - yDst;
	if (dx <= 0 || dy <= 0)
		return SUCCESS;
	if (src->scale != 1) {
		/* an HD picture (Brew_hdBitmap): its device pixels sampled at the destination's */
		int s = dst->scale, t = src->scale, r, c;
		uint16_t key = (uint16_t)src->transparent;
		for (r = 0; r < dy * s; r++) {
			const uint16_t *sp = src->px + (ySrc * t + r * t / s) * src->pitch + xSrc * t;
			uint16_t *d = dst->px + (yDst * s + r) * dst->pitch + xDst * s;
			for (c = 0; c < dx * s; c++) {
				uint16_t v = sp[c * t / s];
				if (rop != AEE_RO_TRANSPARENT || v != key)
					d[c] = v;
			}
		}
		return SUCCESS;
	}
	if (dst->scale > 1) {
		/* into the HD screen: every source pixel becomes a scale x scale block */
		int s = dst->scale, r, k;
		for (j = 0; j < dy; j++) {
			const uint16_t *sp = src->px + (ySrc + j) * src->pitch + xSrc;
			uint16_t key = (uint16_t)src->transparent;
			for (r = 0; r < s; r++) {
				uint16_t *d = dst->px + ((yDst + j) * s + r) * dst->pitch + xDst * s;
				for (i = 0; i < dx; i++, d += s) {
					if (rop == AEE_RO_TRANSPARENT && sp[i] == key)
						continue;
					for (k = 0; k < s; k++)
						d[k] = sp[i];
				}
			}
		}
		return SUCCESS;
	}
	for (j = 0; j < dy; j++) {
		const uint16_t *s = src->px + (ySrc + j) * src->pitch + xSrc;
		uint16_t *d = dst->px + (yDst + j) * dst->pitch + xDst;
		if (rop == AEE_RO_TRANSPARENT) {
			uint16_t key = (uint16_t)src->transparent;
			for (i = 0; i < dx; i++)
				if (s[i] != key)
					d[i] = s[i];
		} else {
			memmove(d, s, (size_t)dx * sizeof(uint16_t));
		}
	}
	return SUCCESS;
}

