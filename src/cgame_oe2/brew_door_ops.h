#ifndef OE2_BREW_DOOR_OPS_H
#define OE2_BREW_DOOR_OPS_H

enum {
    OE2_OP_MOVELINE = 0x06,
    OE2_OP_OPENLINE = 0x0f,
    OE2_OP_CLOSELINE = 0x10,
    OE2_OP_MOVELINE2 = 0x11
};

static inline int OE2_IsDoorOpcode(int opcode)
{
    return opcode == OE2_OP_MOVELINE || opcode == OE2_OP_OPENLINE ||
           opcode == OE2_OP_CLOSELINE || opcode == OE2_OP_MOVELINE2;
}

#endif
