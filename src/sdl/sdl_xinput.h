#ifndef OE_XINPUT_H
#define OE_XINPUT_H
qboolean IN_XInputFrame(qboolean enabled, float deadzone, void (*activate)(void));
void IN_XInputShutdown(void);
#endif
