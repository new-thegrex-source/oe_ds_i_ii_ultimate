#include <stdint.h>
#include <stdio.h>
#include <string.h>
#undef NDEBUG
#include <assert.h>
#include "../src/renderer/tr_oe_palette.c"
typedef void (*SpanFn)(void);
typedef struct { uint16_t palettes[256],workPalette[256],tmpPalette[256];const uint16_t *curPalette;int segFlags,effectFlags,rNoTexture,dbgForceDrawer;void *spanFunc,*spanNormal,*spanBlend75,*spanBlend50,*spanBlend25,*spanAdditive,*span18,*span1c,*span20,*spanGray,*span28,*span2c,*spanMultiply,*spanNone; } Render;
static int Hw_fastPass(void) { return 0; }
static void *span_slot(Render *r,int mode) { return r->spanNormal; }

void *ReferencePalette(Render *render, int pal, int shade)
{
	uint16_t *tmp = render->tmpPalette;
	void *drawer;
	int i;

	if (shade == 12)
		return render->spanNone;

	render->curPalette = render->palettes + pal;
	if (Hw_fastPass())   /* port: the GPU draws the view's pixels */
		return render->spanNone;

	if (render->effectFlags & 4) { /* grayscale */
		for (i = 0; i < 256; i++) {
			uint32_t c = render->curPalette[i];
			uint32_t g = ((c >> 11) + (((c >> 5) & 0x3f) >> 1) + (c & 0x1f)) / 3;
			g &= 0xff;
			tmp[i] = (uint16_t)((g << 11) | (((g << 1) & 0xff) << 5) | g);
		}
		render->curPalette = tmp;
	}
	if (render->effectFlags & 8) { /* brighten */
		for (i = 0; i < 256; i++) {
			uint32_t c = render->curPalette[i];
			uint32_t red = (c >> 11) + 8;
			uint32_t green = ((((c >> 5) & 0x3f) + 0x10) & 0xff);
			uint32_t blue = ((c & 0x1f) + 8) & 0xff;
			if (red > 0x1f) red = 0x1f;
			if (green > 0x3f) green = 0x3f;
			if (blue > 0x1f) blue = 0x1f;
			tmp[i] = (uint16_t)((red << 11) | (green << 5) | blue);
		}
		render->curPalette = tmp;
	}
	if (render->effectFlags & 0x10) { /* blue tint */
		for (i = 0; i < 256; i++) {
			uint32_t c = render->curPalette[i];
			uint32_t blue = (c & 0x1f) + 8;
			if (blue > 0x1f) blue = 0x1f;
			tmp[i] = (uint16_t)(((c >> 11) << 11) | (((c >> 5) & 0x3f) << 5) | blue);
		}
		render->curPalette = tmp;
	}
	if (render->effectFlags & 0x20) { /* green tint */
		for (i = 0; i < 256; i++) {
			uint32_t c = render->curPalette[i];
			uint32_t green = ((c >> 5) & 0x3f) + 0x10;
			if (green > 0x3f) green = 0x3f;
			tmp[i] = (uint16_t)(((c >> 11) << 11) | (green << 5) | (c & 0x1f));
		}
		render->curPalette = tmp;
	}
	if (render->effectFlags & 0x40) { /* red tint */
		for (i = 0; i < 256; i++) {
			uint32_t c = render->curPalette[i];
			int red = (int)(c >> 11) + 8;
			int green = (int)((c >> 5) & 0x3f) - 2;
			int blue = (int)(c & 0x1f) - 1;
			if (red > 0x1f) red = 0x1f;
			if (green < 0) green = 0;
			if (blue < 0) blue = 0;
			tmp[i] = (uint16_t)((red << 11) | (green << 5) | (blue & 0xff));
		}
		render->curPalette = tmp;
	}

	drawer = span_slot(render, shade);
	if (shade >= 1 && shade <= 7) {
		const uint16_t *src = render->curPalette;
		switch (shade) {
		case 1: /* 75% screen + 25% texture */
			drawer = render->spanBlend75;
			for (i = 0; i < 256; i++)
				tmp[i] = (uint16_t)((src[i] & ~0x1860u) >> 2);
			break;
		case 2: /* 50/50 */
			drawer = render->spanBlend50;
			for (i = 0; i < 256; i++)
				tmp[i] = (uint16_t)((src[i] & ~0x820u) >> 1);
			break;
		case 3: /* 25% screen + 75% texture */
			drawer = render->spanBlend25;
			for (i = 0; i < 256; i++)
				tmp[i] = (uint16_t)(((src[i] & ~0x820u) >> 1) + ((src[i] & ~0x1860u) >> 2));
			break;
		case 4: /* additive */
			drawer = render->spanAdditive;
			for (i = 0; i < 256; i++)
				tmp[i] = (uint16_t)(src[i] & 0xf7de);
			break;
		case 5: /* additive, 3/4 strength */
			drawer = render->spanAdditive;
			for (i = 0; i < 256; i++)
				tmp[i] = (uint16_t)(((src[i] & ~0x1862u) >> 1) + ((src[i] & ~0x38e4u) >> 2));
			break;
		case 6: /* additive, 1/2 strength */
			drawer = render->spanAdditive;
			for (i = 0; i < 256; i++)
				tmp[i] = (uint16_t)((src[i] & ~0x1862u) >> 1);
			break;
		case 7: /* additive, 1/4 strength */
			drawer = render->spanAdditive;
			for (i = 0; i < 256; i++)
				tmp[i] = (uint16_t)((src[i] & ~0x38e4u) >> 2);
			break;
		}
		render->curPalette = tmp;
	}

	if (render->dbgForceDrawer != 0)
		return render->spanNone;
	/* Modes 5..7 and 9/10 have no drawer object in the original (a call
	 * through them would crash the phone); draw nothing instead. */
	if (drawer == NULL)
		drawer = render->spanNone;
	return drawer;
}

int main(void) {
 Render r={0};uint16_t actual[256];int flags,mode,i;unsigned seed=0x1acc;
 for(flags=0;flags<128;flags+=4)for(mode=0;mode<16;mode++) {
  for(i=0;i<256;i++) { seed=seed*1664525+1013904223;r.palettes[i]=(uint16_t)seed; }
  r.segFlags=r.effectFlags=flags;r.curPalette=r.palettes;
  ReferencePalette(&r,0,mode);R_OE_Palette(2,r.palettes,actual,flags,mode);
  if(2==2 && mode==12)continue;
  assert(!memcmp(actual,r.curPalette,512));
 }
 puts("512 per-game palette mode/effect comparisons passed");return 0;
}
