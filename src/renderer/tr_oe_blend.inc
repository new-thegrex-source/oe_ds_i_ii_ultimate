/* Original per-game RGB565 blend formulas, renderer-only. */
static int addSaturate(uint32_t dst, uint32_t addend)
{
	uint32_t sum = (dst & 0xfffff7deu) + addend;
	uint32_t carry = sum & 0x10820;
	return (int)(uint16_t)((sum & 0xfffff7deu) | (carry >> 1) | (carry >> 2) | (carry >> 3));
}

/* 0x00005b60 blit mode 10: dst + src/4 */
static int Pixel_addQuarter(int dst, int src)
{
	return addSaturate((uint32_t)dst, ((uint32_t)src >> 2) & 0xfffff1c6u);
}

/* 0x00005b94 blit mode 9: dst + src/2 */
static int Pixel_addHalf(int dst, int src)
{
	return addSaturate((uint32_t)dst, ((uint32_t)src >> 1) & 0xfffff3ceu);
}

/* 0x00005bc8 blit mode 8: dst + src*3/4 */
static int Pixel_addThreeQuarter(int dst, int src)
{
	uint32_t s = (uint32_t)src;
	uint32_t sum = ((uint32_t)dst & 0xfffff7deu) + ((s >> 1) & 0xfffff3ceu) + ((s >> 2) & 0xfffff1c6u);
	uint32_t carry = sum & 0x10820;
	return (int)(uint16_t)((sum & 0xfffff7deu) | (carry >> 1) | (carry >> 2) | (carry >> 3));
}

/* 0x00005c0c blit mode 7: dst + src */
static int Pixel_add(int dst, int src)
{
	return addSaturate((uint32_t)dst, (uint32_t)src & 0xfffff7deu);
}

/* 0x00005c38 blit mode 4: 3/4 dst + 1/4 src */
static int Pixel_blend25(int dst, int src)
{
	uint32_t d = (uint32_t)dst, s = (uint32_t)src;
	return (int)(uint16_t)(((d >> 1) & ~0x410u) + ((d >> 2) & ~0x618u) + ((s >> 2) & ~0x618u));
}

/* 0x00005c58 blit mode 5: dst/2 + src/2 (not truncated to 16 bits) */
static int Pixel_blend50(int dst, int src)
{
	uint32_t d = (uint32_t)dst, s = (uint32_t)src;
	return (int)(((d >> 1) & ~0x410u) + ((s >> 1) & ~0x410u));
}

/* 0x00005c68 blit mode 6: 1/4 dst + 3/4 src */
static int Pixel_blend75(int dst, int src)
{
	uint32_t d = (uint32_t)dst, s = (uint32_t)src;
	return (int)(uint16_t)(((d >> 2) & ~0x618u) + ((s >> 1) & ~0x410u) + ((s >> 2) & ~0x618u));
}

/* 0x00005c8c blit mode 0xe: key[0] -> key[1] colour replacement, else src */
static int Pixel_replaceColor(int dst, int src, short *key)
{
	if ((uint16_t)key[0] == (uint32_t)src)
		return (uint16_t)key[1];
	return src;
}

/* 0x00005c98 blit mode 0xf: per-channel multiply, rounded up */
static int Pixel_multiply(int dst, int src)
{
	uint32_t d = (uint32_t)dst, s = (uint32_t)src;
	uint32_t red = (((s >> 11) * (d >> 11) + 0x1f) << 6) & 0xf800;
	uint32_t green = ((((d << 21) >> 26) * ((s << 21) >> 26) + 0x3f) >> 1) & 0x7e0;
	uint32_t blue = (((d << 27) >> 27) * ((s << 27) >> 27) + 0x1f) >> 5;
	return (int)(red | green | blue);
}


static int Color565_mul(int a, int b)
{
	uint32_t ua = (uint32_t)a, ub = (uint32_t)b;
	return (int)((((ub >> 11) * (ua >> 11) + 0x1f) * 0x40 & 0xf800) |
		     ((((ub & 0x7ff) >> 5) * ((ua & 0x7ff) >> 5) + 0x3f) >> 1 & 0x7e0) |
		     ((ub & 0x1f) * (ua & 0x1f) + 0x1f) >> 5);
}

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
static int blend_mul(int dst, int src, int arg) /* 0x000080f4 mode 11 */
{
	(void)arg;
	return Color565_mul(dst, src);
}


static unsigned short oeImageBlend(int game,int mode,unsigned short dst,unsigned short src,int from,int to) {
    short key[2];key[0]=(short)from;key[1]=(short)to;
    if(game==1) {
        switch(mode) {
        case 4:return (unsigned short)Pixel_blend25(dst,src);
        case 5:return (unsigned short)Pixel_blend50(dst,src);
        case 6:return (unsigned short)Pixel_blend75(dst,src);
        case 7:return (unsigned short)Pixel_add(dst,src);
        case 8:return (unsigned short)Pixel_addThreeQuarter(dst,src);
        case 9:return (unsigned short)Pixel_addHalf(dst,src);
        case 10:return (unsigned short)Pixel_addQuarter(dst,src);
        case 14:return (unsigned short)Pixel_replaceColor(dst,src,key);
        case 15:return (unsigned short)Pixel_multiply(dst,src);
        }
    } else {
        switch(mode) {
        case 1:return (unsigned short)blend_mix25(dst,src,0);
        case 2:return (unsigned short)blend_mix50(dst,src,0);
        case 3:return (unsigned short)blend_mix75(dst,src,0);
        case 4:return (unsigned short)blend_add(dst,src,0);
        case 5:return (unsigned short)blend_add75(dst,src,0);
        case 6:return (unsigned short)blend_add50(dst,src,0);
        case 7:return (unsigned short)blend_add25(dst,src,0);
        case 10:return src==(unsigned short)from?(unsigned short)to:src;
        case 11:return (unsigned short)blend_mul(dst,src,0);
        }
    }
    return src;
}
