#ifndef OE_BREW_DYNAMIC_LINES_H
#define OE_BREW_DYNAMIC_LINES_H

/* Keep the game and offline renderer export in agreement about which lines
 * must come from the live scene. */
static inline int OE1_IsDynamicLine(unsigned flags)
{
	return (flags & 0x08080000u) || ((flags & 0x300u) && (flags & 0x18u));
}

static inline int OE1_IsDoorOpcode(int opcode)
{
	return opcode == 0x06 || opcode == 0x0f || opcode == 0x10 || opcode == 0x11;
}

#endif
