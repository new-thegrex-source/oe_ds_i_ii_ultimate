/* Server authority bootstrap. Orcs gameplay will be added here, not in cgame. */
#include "module.h"
#include "../../game/g_public.h"
void trap_Cvar_Set(const char *name,const char *value);
void trap_LocateGameData(void *entities,int count,int entitySize,void *players,int playerSize);
void trap_GetUsercmd(int client,usercmd_t *cmd);
static sharedEntity_t modEntities[8];
static playerState_t modPlayers[8];
static void Mod_Init(void);
MOD_EXPORT intptr_t vmMain(int command,int a,int b,int c,int d,int e,int f,
                          int g,int h,int i,int j,int k,int l) {
    switch(command) {
    case GAME_INIT:Mod_Init();return 0;
    case GAME_SHUTDOWN:trap_Print(MOD_NAME ": game shutdown\n");return 0;
    case GAME_CLIENT_CONNECT:
        if(a<0 || a>=8)return (intptr_t)"Bootstrap supports eight players";
        modEntities[a].s.number=a;modPlayers[a].clientNum=a;return 0;
    case GAME_CLIENT_THINK: {
        usercmd_t cmd;
        if(a<0 || a>=8)return 0;
        trap_GetUsercmd(a,&cmd);modPlayers[a].commandTime=cmd.serverTime;
        /* Decode actions and advance server-owned simulation here. */
        return 0;
    }
    case GAME_RUN_FRAME:
        /* Run authoritative world/AI updates here, independently of drawing. */
        return 0;
    }
    return 0;
}
static void Mod_Init(void) {
    unsigned n;byte *p;
    p=(byte *)modEntities;for(n=0;n<sizeof(modEntities);n++)p[n]=0;
    p=(byte *)modPlayers;for(n=0;n<sizeof(modPlayers);n++)p[n]=0;
    trap_LocateGameData(modEntities,8,sizeof(modEntities[0]),modPlayers,sizeof(modPlayers[0]));
    trap_Cvar_Set("gamename",MOD_NAME);
    trap_Cvar_Set("g_mode",MOD_KIND);
    trap_Cvar_Set("g_sourceGame",MOD_SOURCE_GAME);
    trap_Print(MOD_NAME ": game initialized (architecture bootstrap; gameplay pending)\n");
}
