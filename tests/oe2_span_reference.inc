/* First destination pixel and the row stride in pixels. */
static inline uint16_t *span_dest(Render *r, int x, int y, int *stride)
{
	*stride = r->fbDib->nPitch >> 1;
	return r->framebuffer + rmul(*stride, y) + x;
}

/* 0x000403c4 */
void Span_drawAdditive(void *drawer, int x, int y, int u, int du, int n)
{
	Render *r = ((SpanDrawer *)drawer)->render;
	const uint8_t *tex = r->curTexels;
	const uint16_t *pal = r->curPalette;
	int stride;
	uint16_t *dst = span_dest(r, x, y, &stride);

	while (--n >= 0) {
		/* drop each channel's low bit, add, then smear the carries back
		 * down into their channel to saturate */
		uint32_t sum = (uint32_t)(*dst & ~0x821u) + pal[tex[u >> 12]];
		uint32_t carry = sum & 0x10820;
		u += du;
		sum = (sum & ~0x821u) | (carry >> 1) | (carry >> 2) | (carry >> 3);
		*dst = (uint16_t)sum;
		dst += stride;
	}
}

/* 0x00040464 */
void Span_drawMultiply(void *drawer, int x, int y, int u, int du, int n)
{
	Render *r = ((SpanDrawer *)drawer)->render;
	const uint8_t *tex = r->curTexels;
	const uint16_t *pal = r->curPalette;
	int stride;
	uint16_t *dst = span_dest(r, x, y, &stride);

	while (--n >= 0) {
		uint32_t d = *dst;
		uint32_t s = pal[tex[u >> 12]];
		uint32_t red = ((s >> 11) * (d >> 11) << 6) & 0xf800;
		uint32_t green = (((s >> 5) & 0x3f) * ((d >> 5) & 0x3f) >> 1) & 0x7e0;
		uint32_t blue = ((s & 0x1f) * (d & 0x1f)) >> 5;
		u += du;
		*dst = (uint16_t)(red | green | blue);
		dst += stride;
	}
}

/* 0x00040524 */
void Span_drawNone(void *drawer, int x, int y, int u, int du, int n)
{
	(void)drawer; (void)x; (void)y; (void)u; (void)du; (void)n;
}

/* 0x00040528 (unrolled 8x in the original) */
void Span_drawNormal(void *drawer, int x, int y, int u, int du, int n)
{
	Render *r = ((SpanDrawer *)drawer)->render;
	const uint8_t *tex = r->curTexels;
	const uint16_t *pal = r->curPalette;
	int stride;
	uint16_t *dst = span_dest(r, x, y, &stride);

	while (--n >= 0) {
		*dst = pal[tex[u >> 12]];
		u += du;
		dst += stride;
	}
}

/* 0x00040668 desaturate (and darken) what is already on screen; the texture
 * is not read and u is not advanced */
void Span_drawGray(void *drawer, int x, int y, int u, int du, int n)
{
	Render *r = ((SpanDrawer *)drawer)->render;
	int stride;
	uint16_t *dst = span_dest(r, x, y, &stride);

	while (--n >= 0) {
		uint32_t c = *dst;
		int gray = (int)(((c >> 5) & 0x3f) + ((c >> 11) << 1) + ((c & 0x1f) << 1)) / 6;
		gray = (int8_t)gray;
		*dst = (uint16_t)(((gray & ~1) << 10) | (gray << 5) | (gray >> 1));
		dst += stride;
	}
}

/* 0x000406f0 dst*3/4 + palette (palette pre-scaled to 1/4) */
void Span_drawBlend75(void *drawer, int x, int y, int u, int du, int n)
{
	Render *r = ((SpanDrawer *)drawer)->render;
	const uint8_t *tex = r->curTexels;
	const uint16_t *pal = r->curPalette;
	int stride;
	uint16_t *dst = span_dest(r, x, y, &stride);

	while (--n >= 0) {
		uint32_t d = *dst;
		uint32_t v = ((d & ~0x820u) >> 1) + ((d & ~0x1860u) >> 2);
		v += pal[tex[u >> 12]];
		u += du;
		*dst = (uint16_t)v;
		dst += stride;
	}
}

/* 0x0004077c dst/2 + palette (palette pre-scaled to 1/2) */
void Span_drawBlend50(void *drawer, int x, int y, int u, int du, int n)
{
	Render *r = ((SpanDrawer *)drawer)->render;
	const uint8_t *tex = r->curTexels;
	const uint16_t *pal = r->curPalette;
	int stride;
	uint16_t *dst = span_dest(r, x, y, &stride);

	while (--n >= 0) {
		uint32_t v = pal[tex[u >> 12]] + ((*dst & ~0x820u) >> 1);
		u += du;
		*dst = (uint16_t)v;
		dst += stride;
	}
}

/* 0x000407f8 dst/4 + palette (palette pre-scaled to 3/4) */
void Span_drawBlend25(void *drawer, int x, int y, int u, int du, int n)
{
	Render *r = ((SpanDrawer *)drawer)->render;
	const uint8_t *tex = r->curTexels;
	const uint16_t *pal = r->curPalette;
	int stride;
	uint16_t *dst = span_dest(r, x, y, &stride);

	while (--n >= 0) {
		uint32_t v = pal[tex[u >> 12]] + ((*dst & ~0x1860u) >> 2);
		u += du;
		*dst = (uint16_t)v;
		dst += stride;
	}
}

