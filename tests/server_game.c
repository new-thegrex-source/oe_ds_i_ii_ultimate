/* Minimal test-only game module for the restored server ABI, not Orcs gameplay. */
#include "../src/qcommon/q_shared.h"
#include "../src/game/g_public.h"
static intptr_t (*syscall)(intptr_t, ...);
static sharedEntity_t entities[16];
static playerState_t players[8];
static int frames;
__declspec(dllexport) void dllEntry(intptr_t (*call)(intptr_t,...)) { syscall=call; }
__declspec(dllexport) intptr_t vmMain(int cmd, int a, int b, int c, int d,
    int e, int f, int g, int h, int i, int j, int k, int l) {
    switch(cmd) {
    case GAME_INIT:
        memset(entities,0,sizeof(entities));memset(players,0,sizeof(players));frames=0;
        syscall(G_PRINT,"server-test: GAME_INIT\n");
        syscall(G_LOCATE_GAME_DATA,entities,16,sizeof(entities[0]),players,sizeof(players[0]));
        syscall(G_CVAR_SET,"gamename","oe-server-test");
        return 0;
    case GAME_CLIENT_CONNECT:
        if(a<0 || a>=8)return (intptr_t)"Test module supports 8 clients";
        entities[a].s.number=a;players[a].clientNum=a;
        syscall(G_PRINT,"server-test: CLIENT_CONNECT\n");return 0;
    case GAME_CLIENT_BEGIN:
        entities[a].r.svFlags=SVF_BROADCAST;
        syscall(G_LINKENTITY,&entities[a]);
        syscall(G_PRINT,"server-test: CLIENT_BEGIN\n");return 0;
    case GAME_CLIENT_THINK: {
        usercmd_t u;syscall(G_GET_USERCMD,a,&u);players[a].commandTime=u.serverTime;
        return 0;
    }
    case GAME_RUN_FRAME:
        if(++frames==5)syscall(G_PRINT,"server-test: GAME_RUN_FRAME\n");return 0;
    case GAME_SHUTDOWN:syscall(G_PRINT,"server-test: GAME_SHUTDOWN\n");return 0;
    }
    return 0;
}
