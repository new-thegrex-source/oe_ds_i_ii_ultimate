#ifndef OE_GAMEPAD_AXES_H
#define OE_GAMEPAD_AXES_H
/* side right, forward, look right, look down; each normalized to -1..1. */
void IN_GamepadSetAxes(float side,float forward,float yaw,float pitch);
void IN_GamepadGetAxes(float axes[4]);
float IN_GamepadAxis(float value,float deadzone);
qboolean CL_FreePlayActive(void);
#endif
