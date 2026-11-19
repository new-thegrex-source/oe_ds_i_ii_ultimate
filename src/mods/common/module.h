#include "../../qcommon/q_shared.h"
#if defined(_WIN32) && !defined(Q3_VM)
#define MOD_EXPORT __declspec(dllexport)
#elif defined(__GNUC__) && !defined(Q3_VM)
#define MOD_EXPORT __attribute__((visibility("default")))
#else
#define MOD_EXPORT
#endif
void trap_Print(const char *text);
#ifdef MOD_GAME
void trap_Cvar_Set(const char *name,const char *value);
void trap_LocateGameData(void *entities,int count,int entitySize,void *players,int playerSize);
void trap_GetUsercmd(int client,usercmd_t *cmd);
int trap_Argc(void);
void trap_Argv(int n,char *buffer,int bufferSize);
void trap_SendServerCommand(int clientNum,const char *text);
void trap_Trace(trace_t *result,const vec3_t start,const vec3_t mins,const vec3_t maxs,
                const vec3_t end,int passEntityNum,int contentmask);
void trap_LinkEntity(void *entity);
#endif
#ifdef MOD_CGAME
void trap_GetGameState(void *gameState);
void trap_GetCurrentSnapshotNumber(int *messageNum,int *serverTime);
int trap_GetSnapshot(int messageNum,void *snapshot);
void trap_SendClientCommand(const char *text);
#endif
