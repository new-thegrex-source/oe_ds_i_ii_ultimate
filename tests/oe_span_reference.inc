#define SPAN_SETUP(rv)                                              \
	Render *r = (rv);                                               \
	const uint16_t *pal = r->curPalette;                            \
	const uint8_t *texels = r->texels;                              \
	int stride = Render_pitch(r);                                   \
	uint16_t *dst = Render_viewPixel(r, x, y)

#define SPAN_TEXEL() pal[texels[(int32_t)(u >> 12)]]

/* 0x00029834 blend 0: plain copy (unrolled 8x in the original) */
void Span_drawNormal(void *rv, int x, int y, long long u, int du, int n)
{
	SPAN_SETUP(rv);

	while (--n >= 0) {
		*dst = SPAN_TEXEL();
		u += du;
		dst += stride;
	}
}

/* 0x000299e8 blends 7..10: saturating add (palette pre-scaled by 1, 3/4,
 * 1/2, 1/4 and with each channel's low bit cleared). The carries are smeared
 * back down into their channel. */
void Span_drawAdditive(void *rv, int x, int y, long long u, int du, int n)
{
	SPAN_SETUP(rv);

	while (--n >= 0) {
		uint32_t sum = (uint32_t)SPAN_TEXEL() + (*dst & 0xfffff7deu);
		uint32_t carry = sum & 0x10820;
		*dst = (uint16_t)((sum & 0xfffff7deu) | (carry >> 1) | (carry >> 2) | (carry >> 3));
		u += du;
		dst += stride;
	}
}

/* 0x00029a80 blend 3: dst &= colour */
void Span_drawAnd(void *rv, int x, int y, long long u, int du, int n)
{
	SPAN_SETUP(rv);

	while (--n >= 0) {
		*dst = (uint16_t)(SPAN_TEXEL() & *dst);
		u += du;
		dst += stride;
	}
}

/* 0x00029af8 blend 4: 3/4 screen + 1/4 texture (palette pre-scaled to 1/4) */
void Span_drawBlend75(void *rv, int x, int y, long long u, int du, int n)
{
	SPAN_SETUP(rv);

	while (--n >= 0) {
		uint32_t d = *dst;
		*dst = (uint16_t)(SPAN_TEXEL() + ((d >> 1) & 0xfbef) + ((d >> 2) & 0xf9e7));
		u += du;
		dst += stride;
	}
}

/* 0x00029b84 blend 5: 1/2 screen + 1/2 texture (palette pre-scaled to 1/2) */
void Span_drawBlend50(void *rv, int x, int y, long long u, int du, int n)
{
	SPAN_SETUP(rv);

	while (--n >= 0) {
		*dst = (uint16_t)(SPAN_TEXEL() + ((*dst >> 1) & 0xfbef));
		u += du;
		dst += stride;
	}
}

/* 0x00029c04 blend 6: 1/4 screen + 3/4 texture (palette pre-scaled to 3/4) */
void Span_drawBlend25(void *rv, int x, int y, long long u, int du, int n)
{
	SPAN_SETUP(rv);

	while (--n >= 0) {
		*dst = (uint16_t)(SPAN_TEXEL() + ((*dst >> 2) & 0xf9e7));
		u += du;
		dst += stride;
	}
}

/* 0x00029c8c blend 0xf: per-channel multiply */
void Span_drawMultiply(void *rv, int x, int y, long long u, int du, int n)
{
	SPAN_SETUP(rv);

	while (--n >= 0) {
		uint32_t d = *dst;
		uint32_t s = SPAN_TEXEL();
		uint32_t blue = ((s & 0x1f) * (d & 0x1f)) >> 5;
		uint32_t red = ((s >> 11) * (d >> 11) * 0x40) & 0xf800;
		uint32_t green = ((((s & 0x7ff) >> 5) * ((d & 0x7ff) >> 5)) >> 1) & 0x7e0;
		*dst = (uint16_t)(blue | red | green);
		u += du;
		dst += stride;
	}
}

/* 0x00029d38 blend 2: dst |= colour */
void Span_drawOr(void *rv, int x, int y, long long u, int du, int n)
{
	SPAN_SETUP(rv);

	while (--n >= 0) {
		*dst = (uint16_t)(SPAN_TEXEL() | *dst);
		u += du;
		dst += stride;
	}
}

/* 0x00029db0 blend 0xc: desaturate (and darken) what is already on screen;
 * the texture is not read and u is not stepped. */
void Span_drawGray(void *rv, int x, int y, long long u, int du, int n)
{
	SPAN_SETUP(rv);
	(void)pal;
	(void)texels;

	while (--n >= 0) {
		uint32_t c = *dst;
		int g = (int)((c >> 11) * 2 + ((c & 0x7ff) >> 5) + (c & 0x1f) * 2) / 6;
		g = (int8_t)g;
		*dst = (uint16_t)((((uint32_t)g >> 1) << 11) | ((uint32_t)g << 5) | (uint32_t)(g >> 1));
		dst += stride;
	}
}

/* 0x00029e0c blend 0xff and the r_noTexture debug switch: draw nothing */
void Span_drawNone(void *r, int x, int y, long long u, int du, int n)
{
	(void)r; (void)x; (void)y; (void)u; (void)du; (void)n;
}

/* 0x00029e10 blend 0xb: saturating subtract (palette with each channel's low
 * bit cleared). Borrow guard bits 0x10820 are set above each channel; a
 * channel whose guard bit was consumed is cleared. */
void Span_drawSubtract(void *rv, int x, int y, long long u, int du, int n)
{
	SPAN_SETUP(rv);

	while (--n >= 0) {
		int32_t diff = (int32_t)(((uint32_t)*dst | 0x10820) - SPAN_TEXEL());
		int32_t keep = diff | (int32_t)0xfffef7df;
		*dst = (uint16_t)((keep >> 1) & diff & (keep >> 2) & (keep >> 3) & 0xf7de);
		u += du;
		dst += stride;
	}
}

/* 0x00029ea8 blend 1: dst ^= colour */
void Span_drawXor(void *rv, int x, int y, long long u, int du, int n)
{
	SPAN_SETUP(rv);

	while (--n >= 0) {
		*dst = (uint16_t)(SPAN_TEXEL() ^ *dst);
		u += du;
		dst += stride;
	}
}

