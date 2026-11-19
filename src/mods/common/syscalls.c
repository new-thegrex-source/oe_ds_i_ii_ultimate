#include "module.h"
#ifdef MOD_GAME
#include "../../game/g_public.h"
#endif
#ifdef MOD_CGAME
#include "../api/cg_public.h"
#endif
#ifndef Q3_VM
static intptr_t (*modSyscall)(intptr_t,...);
MOD_EXPORT void dllEntry(intptr_t (*call)(intptr_t,...)) { modSyscall=call; }
void trap_Print(const char *text) { modSyscall(0,text); }
#ifdef MOD_GAME
void trap_Cvar_Set(const char *name,const char *value) { modSyscall(5,name,value); }
void trap_LocateGameData(void *entities,int count,int entitySize,void *players,int playerSize) {
    modSyscall(15,entities,count,entitySize,players,playerSize);
}
void trap_GetUsercmd(int client,usercmd_t *cmd) { modSyscall(35,client,cmd); }
int trap_Argc(void) { return (int)modSyscall(8); }
void trap_Argv(int n,char *buffer,int bufferSize) { modSyscall(9,n,buffer,bufferSize); }
void trap_SendServerCommand(int clientNum,const char *text) { modSyscall(17,clientNum,text); }
void trap_Trace(trace_t *result,const vec3_t start,const vec3_t mins,const vec3_t maxs,
                const vec3_t end,int passEntityNum,int contentmask) {
    modSyscall(25,result,start,mins,maxs,end,passEntityNum,contentmask);
}
void trap_LinkEntity(void *entity) { modSyscall(31,entity); }
#endif
#ifdef MOD_CGAME
void trap_GetGameState(void *gameState) { modSyscall(CG_GETGAMESTATE,gameState); }
void trap_GetCurrentSnapshotNumber(int *messageNum,int *serverTime) {
    modSyscall(CG_GETCURRENTSNAPSHOTNUMBER,messageNum,serverTime);
}
int trap_GetSnapshot(int messageNum,void *snapshot) {
    return (int)modSyscall(CG_GETSNAPSHOT,messageNum,snapshot);
}
void trap_SendClientCommand(const char *text) { modSyscall(CG_SENDCLIENTCOMMAND,text); }
#endif
#endif
