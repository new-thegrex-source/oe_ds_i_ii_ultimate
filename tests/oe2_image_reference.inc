static int blend_saturate(uint32_t sum)
{
	uint32_t carry = sum & 0x10820;
	return (int)((((sum & ~0x821u) | (carry >> 1) | (carry >> 2) | (carry >> 3))) & ~0x10000u);
}
static int blend_add25(int dst, int src, int arg) /* 0x00007f80 mode 7 */
{
	(void)arg;
	return blend_saturate((uint32_t)(dst & ~0x821) + ((uint32_t)(src & ~0x38e4) >> 2));
}
static int blend_add50(int dst, int src, int arg) /* 0x00007fbc mode 6 */
{
	(void)arg;
	return blend_saturate((uint32_t)(dst & ~0x821) + ((uint32_t)(src & ~0x1862) >> 1));
}
static int blend_add75(int dst, int src, int arg) /* 0x00007ff8 mode 5 */
{
	uint32_t sum = (uint32_t)(dst & ~0x821) + ((uint32_t)(src & ~0x1862) >> 1) + ((uint32_t)(src & ~0x38e4) >> 2);
	uint32_t carry = sum & 0x10820;
	(void)arg;
	return (int)(((sum & ~0x821u) | (carry >> 1) | (carry >> 2) | (carry >> 3)) & ~0x30000u);
}
static int blend_add(int dst, int src, int arg) /* 0x00008040 mode 4 */
{
	(void)arg;
	return blend_saturate((uint32_t)(dst & ~0x821) + (uint32_t)(src & ~0x821));
}
static int blend_mix25(int dst, int src, int arg) /* 0x0000807c mode 1: 3/4 dst + 1/4 src */
{
	(void)arg;
	return (int)((((uint32_t)(dst & ~0x820) >> 1) + ((uint32_t)(dst & ~0x1860) >> 2) +
	              ((uint32_t)(src & ~0x1860) >> 2)) & ~0x10000u);
}
static int blend_mix50(int dst, int src, int arg) /* 0x000080a4 mode 2 */
{
	(void)arg;
	return (int)(((uint32_t)(dst & ~0x820) >> 1) + ((uint32_t)(src & ~0x820) >> 1));
}
static int blend_mix75(int dst, int src, int arg) /* 0x000080b8 mode 3: 1/4 dst + 3/4 src */
{
	(void)arg;
	return (int)((((uint32_t)(dst & ~0x1860) >> 2) + ((uint32_t)(src & ~0x820) >> 1) +
	              ((uint32_t)(src & ~0x1860) >> 2)) & ~0x10000u);
}
/* 0x000080e0 mode 10: replace colour pair[0] by pair[1] (Render.blendArg/blendArg2) */
static uint16_t g_replacePair[2];
static int blend_replace(int dst, int src, int arg)
{
	(void)dst; (void)arg;
	return (g_replacePair[0] == (uint16_t)src) ? g_replacePair[1] : src;
}
static int blend_mul(int dst, int src, int arg) /* 0x000080f4 mode 11 */
{
	(void)arg;
	return Color565_mul(dst, src);
}

/* 0x00031d4c Draw part of an image at screen (dx, dy): blend 0/8/9 = plain
 * blit (colour-keyed if the image is transparent), 1..7/10/11 per-pixel
 * blend into the screen, 12 = nothing. */
void Render_drawImage(Render *render, Image *img, int dx, int dy, int sx, int sy, int w, int h, int blend, int arg)
{
	Canvas *canvas = g_app->canvas;
	int (*fn)(int dst, int src, int arg);
	const uint8_t *srcBits;
	int srcPitch, dstPitch, i, j;

	if (dx < 0) {
		w += dx;
		sx -= dx;
		dx = 0;
	} else if (canvas->screenRect[2] < dx) {
		return;
	}
	if (dx + w > canvas->screenRect[2])
		w = canvas->screenRect[2] - dx;
	if (dy < 0) { /* note: the original does not move sy here */
		h += dy;
		dy = 0;
	} else if (canvas->screenRect[3] < dy) {
		return;
	}
	if (dy + h > canvas->screenRect[3])
		h = canvas->screenRect[3] - dy;

	switch (blend) {
	case 1: fn = blend_mix25; break;
	case 2: fn = blend_mix50; break;
	case 3: fn = blend_mix75; break;
	case 4: fn = blend_add; break;
	case 5: fn = blend_add75; break;
	case 6: fn = blend_add50; break;
	case 7: fn = blend_add25; break;
	case 10:
		/* the original passes a pointer to a colour pair; callers pass 0,
		 * which selects Render.blendArg/blendArg2 */
		if (arg != 0)
			OE2_UNIMPLEMENTED("Render_drawImage mode 10 with an explicit colour pair");
		g_replacePair[0] = (uint16_t)render->blendArg;
		g_replacePair[1] = (uint16_t)render->blendArg2;
		fn = blend_replace;
		break;
	case 11: fn = blend_mul; break;
	case 12: return;
	default: { /* 0, 8, 9 and anything else: IBITMAP_BltIn */
		IBitmap *dst = g_app->deviceBitmap ? g_app->deviceBitmap : Brew_screen();
		if (img->bitmap == NULL)
			return; /* the original fell back to the image's IDIB */
		IBITMAP_BltIn(dst, dx, dy, w, h, img->bitmap, sx, sy,
		              img->transparent == 0 ? AEE_RO_COPY : AEE_RO_TRANSPARENT);
		return;
	}
	}

	if (img->bitmap != NULL && img->bitmap->scale != 1 && Brew_screen() != NULL) {
		/* port: a mod's HD picture (Brew_hdBitmap), blended at the screen's resolution */
		IBitmap *scr = Brew_screen();
		int s = scr->scale, r, k;
		for (j = 0; j < h; j++) {
			for (r = 0; r < s; r++) {
				uint16_t *d = scr->px + ((dy + j) * s + r) * scr->pitch + dx * s;
				for (i = 0; i < w; i++) {
					for (k = 0; k < s; k++, d++) {
						uint16_t v = Brew_hdPixel(img->bitmap, sx + i, sy + j, k, r, s);
						if (img->transparent == 0 || v != 0xf81f)
							*d = (uint16_t)fn(*d, v, arg);
					}
				}
			}
		}
		return;
	}
	/* the original reads the source through the image's IDIB */
	if (img->dib != NULL) {
		srcBits = img->dib->pBmp;
		srcPitch = img->dib->nPitch >> 1;
	} else if (img->bitmap != NULL) {
		srcBits = (const uint8_t *)img->bitmap->px;
		srcPitch = img->bitmap->pitch;
	} else {
		return;
	}
	dstPitch = render->fbDib->nPitch >> 1;

	if (Brew_screenScale() > 1) {
		/* HD screen: each source pixel blends into a scale x scale block */
		int s = Brew_screenScale(), r, k;
		for (j = 0; j < h; j++) {
			const uint16_t *src = (const uint16_t *)srcBits + rmul(srcPitch, sy + j) + sx;
			for (r = 0; r < s; r++) {
				uint16_t *d = (uint16_t *)render->fbDib->pBmp + (ptrdiff_t)dstPitch * ((dy + j) * s + r) + dx * s;
				for (i = 0; i < w; i++, d += s) {
					if (img->transparent != 0 && src[i] == 0xf81f)
						continue;
					for (k = 0; k < s; k++)
						d[k] = (uint16_t)fn(d[k], src[i], arg);
				}
			}
		}
		return;
	}

	for (i = 0; i < w; i++) {
		const uint16_t *s = (const uint16_t *)srcBits + rmul(srcPitch, sy) + sx + i;
		uint16_t *d = (uint16_t *)render->fbDib->pBmp + rmul(dstPitch, dy) + dx + i;
		for (j = 0; j < h; j++) {
			if (img->transparent == 0 || *s != 0xf81f)
				*d = (uint16_t)fn(*d, *s, arg);
			d += dstPitch;
			s += srcPitch;
		}
	}
}
