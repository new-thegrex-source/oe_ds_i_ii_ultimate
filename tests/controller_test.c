#define SDL_MAIN_HANDLED
#include "../libs/SDL2/include/SDL.h"
#include "../src/client/keycodes.h"
#include <string.h>
#include <stdio.h>
#undef NDEBUG
#include <assert.h>
typedef int qboolean;
enum { qfalse=0,qtrue=1,SE_KEY=1 };
#define ARRAYLEN(x) (sizeof(x)/sizeof((x)[0]))
typedef struct { float value; } testCvar;
static testCvar threshold={0.15f};static testCvar *in_joystickThreshold=&threshold;
static SDL_GameController *controller;static SDL_Joystick *stick;
static int down[256],events;
static void Com_QueueEvent(int t,int type,int key,int value,int length,void *p) { assert(type==SE_KEY);assert(key<256);down[key]=value;events++; }
static int joy_keys[16] = {
	K_LEFTARROW, K_RIGHTARROW,
	K_UPARROW, K_DOWNARROW,
	K_JOY16, K_JOY17,
	K_JOY18, K_JOY19,
	K_JOY20, K_JOY21,
	K_JOY22, K_JOY23,

	K_JOY24, K_JOY25,
	K_JOY26, K_JOY27
};

// translate hat events into keypresses
// the 4 highest buttons are used for the first hat ...
static int hat_keys[16] = {
	K_JOY29, K_JOY30,
	K_JOY31, K_JOY32,
	K_JOY25, K_JOY26,
	K_JOY27, K_JOY28,
	K_JOY21, K_JOY22,
	K_JOY23, K_JOY24,
	K_JOY17, K_JOY18,
	K_JOY19, K_JOY20
};


struct
{
	qboolean buttons[16];  // !!! FIXME: these might be too many.
	unsigned int oldaxes;
	unsigned int oldhats;
} stick_state;


static void IN_CloseJoystick(void) {
    int i;
    for(i=0;i<16;i++) {
        if(stick_state.buttons[i])Com_QueueEvent(0,SE_KEY,K_JOY1+i,qfalse,0,NULL);
        if(stick_state.oldaxes&(1u<<i))Com_QueueEvent(0,SE_KEY,joy_keys[i],qfalse,0,NULL);
        if(((stick_state.oldhats>>(8*(i/4)))&255)&(1u<<(i%4)))
            Com_QueueEvent(0,SE_KEY,hat_keys[i],qfalse,0,NULL);
    }
    if(controller)SDL_GameControllerClose(controller);
    else if(stick)SDL_JoystickClose(stick);
    controller=NULL;stick=NULL;memset(&stick_state,0,sizeof(stick_state));
}
static void IN_ControllerMove(void) {
    static const SDL_GameControllerButton buttons[]={SDL_CONTROLLER_BUTTON_A,SDL_CONTROLLER_BUTTON_B,
        SDL_CONTROLLER_BUTTON_X,SDL_CONTROLLER_BUTTON_Y,SDL_CONTROLLER_BUTTON_LEFTSHOULDER,
        SDL_CONTROLLER_BUTTON_RIGHTSHOULDER,SDL_CONTROLLER_BUTTON_BACK,SDL_CONTROLLER_BUTTON_START,
        SDL_CONTROLLER_BUTTON_LEFTSTICK,SDL_CONTROLLER_BUTTON_RIGHTSTICK,SDL_CONTROLLER_BUTTON_GUIDE};
    static const SDL_GameControllerAxis axes[]={SDL_CONTROLLER_AXIS_LEFTX,SDL_CONTROLLER_AXIS_LEFTY,
        SDL_CONTROLLER_AXIS_RIGHTX,SDL_CONTROLLER_AXIS_RIGHTY,SDL_CONTROLLER_AXIS_TRIGGERLEFT,SDL_CONTROLLER_AXIS_TRIGGERRIGHT};
    unsigned bits=0;int i;float dead=in_joystickThreshold->value;
    if(dead<0.05f)dead=0.05f;if(dead>0.95f)dead=0.95f;
    SDL_GameControllerUpdate();
    for(i=0;i<(int)ARRAYLEN(buttons);i++) {
        qboolean pressed=SDL_GameControllerGetButton(controller,buttons[i])!=0;
        if(pressed!=stick_state.buttons[i])Com_QueueEvent(0,SE_KEY,K_JOY1+i,pressed,0,NULL);
        stick_state.buttons[i]=pressed;
    }
    for(i=0;i<(int)ARRAYLEN(axes);i++) {
        float value=SDL_GameControllerGetAxis(controller,axes[i])/32767.0f;
        if(value < -dead)bits|=1u<<(i*2);else if(value>dead)bits|=1u<<(i*2+1);
    }
    if(SDL_GameControllerGetButton(controller,SDL_CONTROLLER_BUTTON_DPAD_LEFT))bits|=1;
    if(SDL_GameControllerGetButton(controller,SDL_CONTROLLER_BUTTON_DPAD_RIGHT))bits|=2;
    if(SDL_GameControllerGetButton(controller,SDL_CONTROLLER_BUTTON_DPAD_UP))bits|=4;
    if(SDL_GameControllerGetButton(controller,SDL_CONTROLLER_BUTTON_DPAD_DOWN))bits|=8;
    for(i=0;i<16;i++)if((bits^stick_state.oldaxes)&(1u<<i))
        Com_QueueEvent(0,SE_KEY,joy_keys[i],(bits&(1u<<i))!=0,0,NULL);
    stick_state.oldaxes=bits;
}int main(void) {
 int index,count;
 SDL_SetMainReady();SDL_SetHint(SDL_HINT_JOYSTICK_ALLOW_BACKGROUND_EVENTS,"1");assert(SDL_Init(SDL_INIT_GAMECONTROLLER)==0);
 index=SDL_JoystickAttachVirtual(SDL_JOYSTICK_TYPE_GAMECONTROLLER,6,SDL_CONTROLLER_BUTTON_MAX,0);assert(index>=0);
 assert(SDL_IsGameController(index));controller=SDL_GameControllerOpen(index);assert(controller);stick=SDL_GameControllerGetJoystick(controller);
 SDL_JoystickSetVirtualButton(stick,SDL_CONTROLLER_BUTTON_A,1);IN_ControllerMove();assert(down[K_JOY1]);
 SDL_JoystickSetVirtualButton(stick,SDL_CONTROLLER_BUTTON_LEFTSHOULDER,1);IN_ControllerMove();assert(down[K_JOY5]);
 SDL_JoystickSetVirtualAxis(stick,SDL_CONTROLLER_AXIS_LEFTX,-30000);IN_ControllerMove();assert(down[K_LEFTARROW]);
 SDL_JoystickSetVirtualButton(stick,SDL_CONTROLLER_BUTTON_DPAD_LEFT,1);IN_ControllerMove();
 SDL_JoystickSetVirtualAxis(stick,SDL_CONTROLLER_AXIS_LEFTX,0);count=events;IN_ControllerMove();assert(down[K_LEFTARROW] && events==count);
 SDL_JoystickSetVirtualButton(stick,SDL_CONTROLLER_BUTTON_DPAD_LEFT,0);IN_ControllerMove();assert(!down[K_LEFTARROW]);
 IN_CloseJoystick();assert(!down[K_JOY1] && !down[K_JOY5]);
 SDL_JoystickDetachVirtual(index);SDL_Quit();puts("Controller A/LB, stick+D-pad and disconnect releases passed");return 0;
}
