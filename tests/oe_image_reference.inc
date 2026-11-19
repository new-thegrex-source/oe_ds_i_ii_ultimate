static int addSaturate(uint32_t dst, uint32_t addend)
{
	uint32_t sum = (dst & 0xfffff7deu) + addend;
	uint32_t carry = sum & 0x10820;
	return (int)(uint16_t)((sum & 0xfffff7deu) | (carry >> 1) | (carry >> 2) | (carry >> 3));
}

/* 0x00005b60 blit mode 10: dst + src/4 */
int Pixel_addQuarter(int dst, int src)
{
	return addSaturate((uint32_t)dst, ((uint32_t)src >> 2) & 0xfffff1c6u);
}

/* 0x00005b94 blit mode 9: dst + src/2 */
int Pixel_addHalf(int dst, int src)
{
	return addSaturate((uint32_t)dst, ((uint32_t)src >> 1) & 0xfffff3ceu);
}

/* 0x00005bc8 blit mode 8: dst + src*3/4 */
int Pixel_addThreeQuarter(int dst, int src)
{
	uint32_t s = (uint32_t)src;
	uint32_t sum = ((uint32_t)dst & 0xfffff7deu) + ((s >> 1) & 0xfffff3ceu) + ((s >> 2) & 0xfffff1c6u);
	uint32_t carry = sum & 0x10820;
	return (int)(uint16_t)((sum & 0xfffff7deu) | (carry >> 1) | (carry >> 2) | (carry >> 3));
}

/* 0x00005c0c blit mode 7: dst + src */
int Pixel_add(int dst, int src)
{
	return addSaturate((uint32_t)dst, (uint32_t)src & 0xfffff7deu);
}

/* 0x00005c38 blit mode 4: 3/4 dst + 1/4 src */
int Pixel_blend25(int dst, int src)
{
	uint32_t d = (uint32_t)dst, s = (uint32_t)src;
	return (int)(uint16_t)(((d >> 1) & ~0x410u) + ((d >> 2) & ~0x618u) + ((s >> 2) & ~0x618u));
}

/* 0x00005c58 blit mode 5: dst/2 + src/2 (not truncated to 16 bits) */
int Pixel_blend50(int dst, int src)
{
	uint32_t d = (uint32_t)dst, s = (uint32_t)src;
	return (int)(((d >> 1) & ~0x410u) + ((s >> 1) & ~0x410u));
}

/* 0x00005c68 blit mode 6: 1/4 dst + 3/4 src */
int Pixel_blend75(int dst, int src)
{
	uint32_t d = (uint32_t)dst, s = (uint32_t)src;
	return (int)(uint16_t)(((d >> 2) & ~0x618u) + ((s >> 1) & ~0x410u) + ((s >> 2) & ~0x618u));
}

/* 0x00005c8c blit mode 0xe: key[0] -> key[1] colour replacement, else src */
int Pixel_replaceColor(int dst, int src, short *key)
{
	if ((uint16_t)key[0] == (uint32_t)src)
		return (uint16_t)key[1];
	return src;
}

/* 0x00005c98 blit mode 0xf: per-channel multiply, rounded up */
int Pixel_multiply(int dst, int src)
{
	uint32_t d = (uint32_t)dst, s = (uint32_t)src;
	uint32_t red = (((s >> 11) * (d >> 11) + 0x1f) << 6) & 0xf800;
	uint32_t green = ((((d << 21) >> 26) * ((s << 21) >> 26) + 0x3f) >> 1) & 0x7e0;
	uint32_t blue = (((d << 27) >> 27) * ((s << 27) >> 27) + 0x1f) >> 5;
	return (int)(red | green | blue);
}

/* ======================================================================
 * 2D blits and screen effects
 * ==================================================================== */

typedef int (*PixelOp)(int dst, int src, void *arg);

/* The blend ops take (dst, src); Pixel_replaceColor also takes its key. */
static int op_addQuarter(int d, int s, void *a) { (void)a; return Pixel_addQuarter(d, s); }
static int op_addHalf(int d, int s, void *a) { (void)a; return Pixel_addHalf(d, s); }
static int op_addThreeQuarter(int d, int s, void *a) { (void)a; return Pixel_addThreeQuarter(d, s); }
static int op_add(int d, int s, void *a) { (void)a; return Pixel_add(d, s); }
static int op_blend25(int d, int s, void *a) { (void)a; return Pixel_blend25(d, s); }
static int op_blend50(int d, int s, void *a) { (void)a; return Pixel_blend50(d, s); }
static int op_blend75(int d, int s, void *a) { (void)a; return Pixel_blend75(d, s); }
static int op_replaceColor(int d, int s, void *a) { return Pixel_replaceColor(d, s, (short *)a); }
static int op_multiply(int d, int s, void *a) { (void)a; return Pixel_multiply(d, s); }

/* 0x000202d4 Blit (sx, sy, w, h) of an Image to (dx, dy) on the screen,
 * clipped to the canvas screen size. Blend modes 4..10, 0xe and 0xf go pixel
 * by pixel (magenta 0xf81f skipped on transparent images); 0xff draws
 * nothing; anything else is an IBITMAP_BltIn (transparent or copy). `arg`
 * is the colour key pair for mode 0xe (default Render.blendColors).
 * Note: clipping at the top does not advance sy (as in the original). */
void Render_drawImage(Render *render, void *imgp, int dx, int dy, int sx, int sy, int w, int h, int blend, intptr_t arg)
{
	Image *img = imgp;
	Canvas *canvas = render->canvas;
	int screenW = canvas->screenW;
	PixelOp op;
	void *opArg = NULL;
	const uint16_t *srcPx;
	int srcStride, dstStride, i;

	if (dx < 0) {
		w += dx;
		sx -= dx;
		dx = 0;
	} else if (dx > screenW) {
		return;
	}
	if (dx + w > screenW)
		w = screenW - dx;
	if (dy < 0) {
		h += dy;
		dy = 0;
	} else if (dy > canvas->screenH) {
		return;
	}
	if (dy + h > canvas->screenH)
		h = canvas->screenH - dy;

	switch (blend) {
	case 4: op = op_blend25; break;
	case 5: op = op_blend50; break;
	case 6: op = op_blend75; break;
	case 7: op = op_add; break;
	case 8: op = op_addThreeQuarter; break;
	case 9: op = op_addHalf; break;
	case 10: op = op_addQuarter; break;
	case 0xe:
		op = op_replaceColor;
		/* arg is a pointer to a {from, to} colour pair in the original */
		opArg = arg != 0 ? (void *)arg : (void *)render->blendColors;
		break;
	case 0xf: op = op_multiply; break;
	case 0xff:
		return;
	default: {
		IBitmap *dst = render->app->deviceBitmap ? render->app->deviceBitmap : Brew_screen();
		if (img->bitmap != NULL)
			IBITMAP_BltIn(dst, dx, dy, w, h, img->bitmap, sx, sy,
			              img->transparent ? AEE_RO_TRANSPARENT : AEE_RO_COPY);
		return;
	}
	}

	if (img->bitmap != NULL && img->bitmap->scale != 1 && Brew_screen() != NULL) {
		/* port: a mod's HD picture (Brew_hdBitmap), blended at the screen's resolution */
		Brew_blendHd(Brew_screen(), dx, dy, w, h, img->bitmap, sx, sy, img->transparent != 0, op, opArg);
		return;
	}
	/* the original reads the source through its IDIB (Image.dib) */
	if (img->dib != NULL && img->dib->pBmp != NULL) {
		srcPx = (const uint16_t *)img->dib->pBmp;
		srcStride = img->dib->nPitch >> 1;
	} else if (img->bitmap != NULL) {
		srcPx = img->bitmap->px;
		srcStride = img->bitmap->pitch;
	} else {
		return;
	}
	dstStride = Render_pitch(render);
	if (Brew_screenScale() > 1) {
		/* HD screen: each source pixel blends into a scale x scale block */
		int s = Brew_screenScale(), j, r, k;
		for (j = 0; j < h; j++) {
			const uint16_t *src = srcPx + rmul(srcStride, sy + j) + sx;
			for (r = 0; r < s; r++) {
				uint16_t *dst = (uint16_t *)render->dib->pBmp + (ptrdiff_t)dstStride * ((dy + j) * s + r) + dx * s;
				for (i = 0; i < w; i++, dst += s) {
					if (img->transparent != 0 && src[i] == 0xf81f)
						continue;
					for (k = 0; k < s; k++)
						dst[k] = (uint16_t)op(dst[k], src[i], opArg);
				}
			}
		}
		return;
	}
	for (i = 0; i < w; i++) {
		const uint16_t *src = srcPx + rmul(srcStride, sy) + sx + i;
		uint16_t *dst = (uint16_t *)render->dib->pBmp + i + dx + rmul(dstStride, dy);
		int j;

		for (j = 0; j < h; j++) {
			if (img->transparent == 0 || *src != 0xf81f)
				*dst = (uint16_t)op(*dst, *src, opArg);
			dst += dstStride;
			src += srcStride;
		}
	}
}
