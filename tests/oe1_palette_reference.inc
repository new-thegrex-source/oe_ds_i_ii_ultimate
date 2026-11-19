void *Render_setPalette(Render *render, int pal, int mode)
{
	uint16_t *work = render->workPalette;
	const uint16_t *src;
	SpanFn span = Span_drawNormal;
	int i;

	if (Hw_fastPass()) {   /* port: the GPU draws the view's pixels */
		render->curPalette = render->palettes + pal;
		render->spanFunc = (void *)Span_drawNone;
		return render->spanFunc;
	}

	render->curPalette = render->palettes + pal;

	if (render->segFlags & 4) { /* grey */
		for (i = 0; i < 256; i++) {
			uint32_t c = render->curPalette[i];
			uint32_t g = (((c & 0x7ff) >> 6) + (c >> 11) + (c & 0x1f)) / 3;
			work[i] = (uint16_t)((g & 0xff) | ((g & 0x7f) << 6) | ((g & 0xff) << 11));
		}
		render->curPalette = work;
	}
	if (render->segFlags & 8) { /* brighten */
		for (i = 0; i < 256; i++) {
			uint32_t c = render->curPalette[i];
			uint32_t red = (c >> 11) + 8;
			uint32_t green = ((c & 0x7ff) >> 5) + 0x10;
			uint32_t blue = (c & 0x1f) + 8;
			if (red > 0x1f) red = 0x1f;
			if (green > 0x3f) green = 0x3f;
			if (blue > 0x1f) blue = 0x1f;
			work[i] = (uint16_t)((red << 11) | (green << 5) | blue);
		}
		render->curPalette = work;
	}

	src = render->curPalette;
	switch (mode) {
	case 1: span = Span_drawXor; break;
	case 2: span = Span_drawOr; break;
	case 3: span = Span_drawAnd; break;
	case 4: /* 1/4 texture over 3/4 screen */
		span = Span_drawBlend75;
		for (i = 0; i < 256; i++)
			work[i] = (uint16_t)((src[i] >> 2) & 0xf9e7);
		render->curPalette = work;
		break;
	case 5: /* half and half */
		span = Span_drawBlend50;
		for (i = 0; i < 256; i++)
			work[i] = (uint16_t)((src[i] >> 1) & 0xfbef);
		render->curPalette = work;
		break;
	case 6: /* 3/4 texture over 1/4 screen */
		span = Span_drawBlend25;
		for (i = 0; i < 256; i++)
			work[i] = (uint16_t)(((src[i] >> 1) & 0xfbef) + ((src[i] >> 2) & 0xf9e7));
		render->curPalette = work;
		break;
	case 7: /* additive */
	case 0xb: /* subtractive */
		span = (mode == 7) ? Span_drawAdditive : Span_drawSubtract;
		for (i = 0; i < 256; i++)
			work[i] = (uint16_t)(src[i] & 0xf7de);
		render->curPalette = work;
		break;
	case 8: /* additive, 3/4 strength */
		span = Span_drawAdditive;
		for (i = 0; i < 256; i++)
			work[i] = (uint16_t)(((src[i] >> 1) & 0xf3ce) + ((src[i] >> 2) & 0xf1c6));
		render->curPalette = work;
		break;
	case 9: /* additive, 1/2 strength */
		span = Span_drawAdditive;
		for (i = 0; i < 256; i++)
			work[i] = (uint16_t)((src[i] >> 1) & 0xf3ce);
		render->curPalette = work;
		break;
	case 10: /* additive, 1/4 strength */
		span = Span_drawAdditive;
		for (i = 0; i < 256; i++)
			work[i] = (uint16_t)((src[i] >> 2) & 0xf1c6);
		render->curPalette = work;
		break;
	case 0xc: span = Span_drawGray; break;
	case 0xf: span = Span_drawMultiply; break;
	case 0xff: span = Span_drawNone; break;
	default: break; /* 0 and anything else: normal */
	}

	if (render->rNoTexture)
		span = Span_drawNone;
	render->spanFunc = (void *)span;
	return render->spanFunc;
}
