#include "../qcommon/q_shared.h"
#include "sdl_gamepad.h"
static float gamepadAxes[4];
void IN_GamepadSetAxes(float side,float forward,float yaw,float pitch) {
    gamepadAxes[0]=side;gamepadAxes[1]=forward;gamepadAxes[2]=yaw;gamepadAxes[3]=pitch;
}
void IN_GamepadGetAxes(float axes[4]) {
    int i;for(i=0;i<4;i++)axes[i]=gamepadAxes[i];
}
float IN_GamepadAxis(float value,float deadzone) {
    float magnitude=value<0 ? -value : value;
    if(deadzone<0.05f)deadzone=0.05f;if(deadzone>0.95f)deadzone=0.95f;
    if(magnitude<=deadzone)return 0;
    if(magnitude>1)magnitude=1;
    magnitude=(magnitude-deadzone)/(1-deadzone);
    return value<0 ? -magnitude : magnitude;
}
