/* Initial server-authoritative prototype for the Orcs multiplayer ruleset. */
#include "../../common/module.h"
#include "../../../game/g_public.h"
#include "../../../game/bg_public.h"
#define OEMP_PI 3.14159265358979323846
#ifndef Q3_VM
#include <math.h>
#endif

#define OEMP_MAX_CLIENTS 8
#define OEMP_MAX_ENTITIES 128
#define OEMP_FIRST_BUILDABLE OEMP_MAX_CLIENTS
#define OEMP_TEAM_NONE 0
#define OEMP_TEAM_GNOMES 1
#define OEMP_TEAM_ELVES 2
#define OEMP_SPAWN_HEALTH 250

typedef struct {
    sharedEntity_t shared; /* server ABI requires this at offset zero */
    int inuse;
    int kind;
    int team;
    int health;
} oempEntity_t;

typedef struct {
    playerState_t ps; /* server ABI requires this at offset zero */
    int team;
    int health;
    int alive;
    int respawnTime;
    int lastAttackTime;
    int previousButtons;
    int lastCommandTime;
} oempClient_t;

static oempEntity_t entities[OEMP_MAX_ENTITIES];
static oempClient_t clients[OEMP_MAX_CLIENTS];
static int levelTime;
static int roundOver;

static float OEMP_Sin(float angle) { return (float)sin(angle); }
static float OEMP_Cos(float angle) { return OEMP_Sin((float)(OEMP_PI * 0.5) - angle); }

static int OEMP_Stricmp(const char *a, const char *b) {
    while (*a && *b) {
        int ca = *a++, cb = *b++;
        if (ca >= 'A' && ca <= 'Z') ca += 'a' - 'A';
        if (cb >= 'A' && cb <= 'Z') cb += 'a' - 'A';
        if (ca != cb) return ca - cb;
    }
    return (unsigned char)*a - (unsigned char)*b;
}

static int OEMP_SpawnCount(int team) {
    int i, count = 0;
    for (i = OEMP_FIRST_BUILDABLE; i < OEMP_MAX_ENTITIES; i++)
        if (entities[i].inuse && entities[i].kind == 1 && entities[i].team == team && entities[i].health > 0)
            count++;
    return count;
}

static int OEMP_LivingCount(int team) {
    int i, count = 0;
    for (i = 0; i < OEMP_MAX_CLIENTS; i++)
        if (clients[i].team == team && clients[i].alive)
            count++;
    return count;
}

static void OEMP_CheckWinner(void) {
    int gnomesAlive, elvesAlive, gnomeSpawns, elfSpawns;
    if (roundOver)
        return;
    gnomesAlive = OEMP_LivingCount(OEMP_TEAM_GNOMES);
    elvesAlive = OEMP_LivingCount(OEMP_TEAM_ELVES);
    gnomeSpawns = OEMP_SpawnCount(OEMP_TEAM_GNOMES);
    elfSpawns = OEMP_SpawnCount(OEMP_TEAM_ELVES);
    if (gnomeSpawns == 0 && gnomesAlive == 0) {
        roundOver = OEMP_TEAM_ELVES;
        trap_SendServerCommand(-1, "print \"Elves win! All gnome spawns and players are eliminated.\\n\"");
    } else if (elfSpawns == 0 && elvesAlive == 0) {
        roundOver = OEMP_TEAM_GNOMES;
        trap_SendServerCommand(-1, "print \"Gnomes win! All elf spawns and players are eliminated.\\n\"");
    }
}

static void OEMP_SetTeam(int clientNum, int team) {
    oempClient_t *cl;
    if (clientNum < 0 || clientNum >= OEMP_MAX_CLIENTS ||
        (team != OEMP_TEAM_GNOMES && team != OEMP_TEAM_ELVES) || roundOver)
        return;
    cl = &clients[clientNum];
    cl->team = team;
    cl->alive = qtrue;
    cl->health = 100;
    cl->respawnTime = 0;
    cl->ps.stats[STAT_HEALTH] = cl->health;
    trap_SendServerCommand(-1, team == OEMP_TEAM_GNOMES ?
        "print \"A player joined the Gnomes.\\n\"" : "print \"A player joined the Elves.\\n\"");
}

static void OEMP_SpawnClient(int clientNum) {
    oempClient_t *cl;
    int i;
    vec3_t origin;
    if (clientNum < 0 || clientNum >= OEMP_MAX_CLIENTS)
        return;
    cl = &clients[clientNum];
    if (!cl->team)
        return;
    for (i = OEMP_FIRST_BUILDABLE; i < OEMP_MAX_ENTITIES; i++) {
        if (entities[i].inuse && entities[i].kind == 1 && entities[i].team == cl->team && entities[i].health > 0) {
            VectorCopy(entities[i].shared.r.currentOrigin, origin);
            origin[0] += (float)((clientNum & 1) ? 32 : -32);
            origin[1] += (float)((clientNum / 2) * 24);
            cl->alive = qtrue;
            cl->health = 100;
            cl->respawnTime = 0;
            cl->ps.pm_type = PM_NORMAL;
            cl->ps.stats[STAT_HEALTH] = cl->health;
            cl->ps.viewheight = DEFAULT_VIEWHEIGHT;
            VectorCopy(origin, cl->ps.origin);
            entities[clientNum].inuse = qtrue;
            entities[clientNum].shared.s.number = clientNum;
            entities[clientNum].shared.s.eType = ET_PLAYER;
            entities[clientNum].shared.r.contents = CONTENTS_BODY;
            VectorCopy(origin, entities[clientNum].shared.s.pos.trBase);
            VectorCopy(origin, entities[clientNum].shared.r.currentOrigin);
            trap_LinkEntity(&entities[clientNum].shared);
            return;
        }
    }
    cl->alive = qfalse;
    cl->health = 0;
    cl->ps.stats[STAT_HEALTH] = 0;
}

static void OEMP_CreateSpawn(int team, const vec3_t origin) {
    int i;
    oempEntity_t *ent = NULL;
    for (i = OEMP_FIRST_BUILDABLE; i < OEMP_MAX_ENTITIES; i++) {
        if (!entities[i].inuse) {
            ent = &entities[i];
            break;
        }
    }
    if (!ent)
        return;
    memset(ent, 0, sizeof(*ent));
    ent->inuse = qtrue;
    ent->kind = 1;
    ent->team = team;
    ent->health = OEMP_SPAWN_HEALTH;
    ent->shared.s.number = i;
    ent->shared.s.eType = ET_GENERAL;
    ent->shared.s.modelindex = 1;
    ent->shared.s.pos.trType = TR_STATIONARY;
    VectorCopy(origin, ent->shared.s.pos.trBase);
    VectorCopy(origin, ent->shared.r.currentOrigin);
    VectorSet(ent->shared.r.mins, -20, -20, 0);
    VectorSet(ent->shared.r.maxs, 20, 20, 48);
    ent->shared.r.contents = CONTENTS_SOLID;
    trap_LinkEntity(&ent->shared);
}

static void OEMP_BuildSpawn(int clientNum) {
    oempClient_t *cl;
    vec3_t origin;
    int i;
    if (clientNum < 0 || clientNum >= OEMP_MAX_CLIENTS || roundOver)
        return;
    cl = &clients[clientNum];
    if (!cl->alive || !cl->team)
        return;
    if (OEMP_SpawnCount(cl->team) >= 3) {
        trap_SendServerCommand(clientNum, "print \"Your team already has three spawns.\n\"");
        return;
    }
    for (i = OEMP_FIRST_BUILDABLE; i < OEMP_MAX_ENTITIES; i++)
        if (!entities[i].inuse)
            break;
    if (i == OEMP_MAX_ENTITIES) {
        trap_SendServerCommand(clientNum, "print \"No free entity slots for a spawn.\n\"");
        return;
    }
    VectorCopy(cl->ps.origin, origin);
    origin[0] += 72;
    OEMP_CreateSpawn(cl->team, origin);
    trap_SendServerCommand(clientNum, "print \"Spawn built.\n\"");
}

static void OEMP_DamageTarget(int clientNum, const usercmd_t *cmd) {
    oempClient_t *cl;
    trace_t tr;
    vec3_t start, end, forward;
    float yaw, pitch;
    int target;
    if (clientNum < 0 || clientNum >= OEMP_MAX_CLIENTS)
        return;
    cl = &clients[clientNum];
    if (!cl->alive || levelTime - cl->lastAttackTime < 500)
        return;
    cl->lastAttackTime = levelTime;
    yaw = SHORT2ANGLE(cmd->angles[YAW]) * ((float)OEMP_PI / 180.0f);
    pitch = SHORT2ANGLE(cmd->angles[PITCH]) * ((float)OEMP_PI / 180.0f);
    forward[0] = OEMP_Cos(yaw) * OEMP_Cos(pitch);
    forward[1] = OEMP_Sin(yaw) * OEMP_Cos(pitch);
    forward[2] = -OEMP_Sin(pitch);
    VectorCopy(cl->ps.origin, start);
    start[2] += 26;
    VectorMA(start, 256, forward, end);
    {
        vec3_t zero = { 0, 0, 0 };
        trap_Trace(&tr, start, zero, zero, end, clientNum, MASK_SHOT);
    }
    if (tr.fraction >= 1.0f || tr.entityNum < 0 || tr.entityNum >= OEMP_MAX_ENTITIES)
        return;
    target = tr.entityNum;
    if (target < OEMP_MAX_CLIENTS) {
        if (clients[target].alive && clients[target].team != cl->team) {
            clients[target].health -= 25;
            clients[target].ps.stats[STAT_HEALTH] = clients[target].health;
            if (clients[target].health <= 0) {
                clients[target].alive = qfalse;
                clients[target].ps.pm_type = PM_DEAD;
                clients[target].respawnTime = levelTime + 3000;
                entities[target].shared.r.contents = 0;
                trap_LinkEntity(&entities[target].shared);
            }
        }
    } else if (entities[target].inuse && entities[target].team != cl->team) {
        entities[target].health -= 35;
        if (entities[target].health <= 0) {
            entities[target].health = 0;
            entities[target].inuse = qfalse;
            entities[target].shared.r.contents = 0;
            entities[target].shared.s.eType = ET_GENERAL;
            entities[target].shared.s.modelindex = 0;
            trap_LinkEntity(&entities[target].shared);
        }
    }
    OEMP_CheckWinner();
}

MOD_EXPORT intptr_t vmMain(int command,int a,int b,int c,int d,int e,int f,
                           int g,int h,int i,int j,int k,int l) {
    switch (command) {
    case GAME_INIT:
        memset(entities, 0, sizeof(entities));
        memset(clients, 0, sizeof(clients));
        levelTime = a;
        roundOver = OEMP_TEAM_NONE;
        trap_LocateGameData(entities, OEMP_MAX_ENTITIES, sizeof(entities[0]),
                            &clients[0].ps, sizeof(clients[0]));
        /* Temporary map-independent team starts until maps add named team spawns. */
        {
            vec3_t gnomeStart = { -192, 0, 32 };
            vec3_t elfStart = { 192, 0, 32 };
            OEMP_CreateSpawn(OEMP_TEAM_GNOMES, gnomeStart);
            OEMP_CreateSpawn(OEMP_TEAM_ELVES, elfStart);
        }
        trap_Cvar_Set("gamename", "oemp");
        trap_Cvar_Set("g_mode", "multiplayer");
        trap_Cvar_Set("g_sourceGame", "oe");
        trap_SendServerCommand(-1, "print \"OEMP match ready. Use team gnomes|elves, build spawn, then fight.\\n\"");
        return 0;
    case GAME_SHUTDOWN:
        trap_Print("oemp: game shutdown\n");
        return 0;
    case GAME_CLIENT_CONNECT:
        if (a < 0 || a >= OEMP_MAX_CLIENTS)
            return (intptr_t)"OEMP supports eight players";
        if (b) {
            memset(&clients[a], 0, sizeof(clients[a]));
            memset(&entities[a], 0, sizeof(entities[a]));
            entities[a].inuse = qtrue;
            entities[a].shared.s.number = a;
            entities[a].shared.s.eType = ET_PLAYER;
            entities[a].shared.r.contents = CONTENTS_BODY;
            VectorSet(entities[a].shared.r.mins, -15, -15, -24);
            VectorSet(entities[a].shared.r.maxs, 15, 15, 32);
            clients[a].ps.clientNum = a;
            clients[a].ps.pm_type = PM_NORMAL;
            OEMP_SetTeam(a, (OEMP_LivingCount(OEMP_TEAM_GNOMES) <= OEMP_LivingCount(OEMP_TEAM_ELVES)) ?
                OEMP_TEAM_GNOMES : OEMP_TEAM_ELVES);
        }
        return 0;
    case GAME_CLIENT_BEGIN:
        OEMP_SpawnClient(a);
        return 0;
    case GAME_CLIENT_DISCONNECT:
        if (a >= 0 && a < OEMP_MAX_CLIENTS) {
            clients[a].alive = qfalse;
            clients[a].health = 0;
            entities[a].shared.r.contents = 0;
            trap_LinkEntity(&entities[a].shared);
            OEMP_CheckWinner();
        }
        return 0;
    case GAME_CLIENT_COMMAND: {
        char command[64], arg[64];
        if (a < 0 || a >= OEMP_MAX_CLIENTS)
            return 0;
        trap_Argv(0, command, sizeof(command));
        trap_Argv(1, arg, sizeof(arg));
        if (!OEMP_Stricmp(command, "team")) {
            if (!OEMP_Stricmp(arg, "gnomes") || !OEMP_Stricmp(arg, "gnome"))
                OEMP_SetTeam(a, OEMP_TEAM_GNOMES);
            else if (!OEMP_Stricmp(arg, "elves") || !OEMP_Stricmp(arg, "elf"))
                OEMP_SetTeam(a, OEMP_TEAM_ELVES);
            else
                trap_SendServerCommand(a, "print \"Choose team gnomes or elves.\n\"");
            if (clients[a].alive)
                OEMP_SpawnClient(a);
        } else if (!OEMP_Stricmp(command, "build") && !OEMP_Stricmp(arg, "spawn")) {
            OEMP_BuildSpawn(a);
        }
        return 0;
    }
    case GAME_CLIENT_THINK: {
        usercmd_t cmd;
        oempClient_t *cl;
        vec3_t start, end, mins, maxs;
        trace_t tr;
        float yaw, forward, side, seconds;
        int msec;
        if (a < 0 || a >= OEMP_MAX_CLIENTS)
            return 0;
        cl = &clients[a];
        trap_GetUsercmd(a, &cmd);
        if (!cl->alive || roundOver)
            return 0;
        msec = cmd.serverTime - cl->lastCommandTime;
        if (msec < 0 || msec > 200)
            msec = 50;
        cl->lastCommandTime = cmd.serverTime;
        seconds = msec * 0.001f;
        yaw = SHORT2ANGLE(cmd.angles[YAW]) * ((float)OEMP_PI / 180.0f);
        forward = cmd.forwardmove / 127.0f;
        side = cmd.rightmove / 127.0f;
        VectorCopy(cl->ps.origin, start);
        VectorCopy(start, end);
        end[0] += (OEMP_Cos(yaw) * forward - OEMP_Sin(yaw) * side) * 180.0f * seconds;
        end[1] += (OEMP_Sin(yaw) * forward + OEMP_Cos(yaw) * side) * 180.0f * seconds;
        VectorSet(mins, -15, -15, -24);
        VectorSet(maxs, 15, 15, 32);
        trap_Trace(&tr, start, mins, maxs, end, a, MASK_PLAYERSOLID);
        VectorCopy(tr.endpos, cl->ps.origin);
        VectorCopy(cl->ps.origin, entities[a].shared.s.pos.trBase);
        VectorCopy(cl->ps.origin, entities[a].shared.r.currentOrigin);
        cl->ps.viewangles[PITCH] = SHORT2ANGLE(cmd.angles[PITCH]);
        cl->ps.viewangles[YAW] = SHORT2ANGLE(cmd.angles[YAW]);
        cl->ps.viewangles[ROLL] = SHORT2ANGLE(cmd.angles[ROLL]);
        trap_LinkEntity(&entities[a].shared);
        if ((cmd.buttons & BUTTON_ATTACK) && !(cl->previousButtons & BUTTON_ATTACK))
            OEMP_DamageTarget(a, &cmd);
        cl->previousButtons = cmd.buttons;
        return 0;
    }
    case GAME_RUN_FRAME: {
        int n;
        levelTime = a;
        for (n = 0; n < OEMP_MAX_CLIENTS; n++) {
            if (!clients[n].alive && clients[n].team && clients[n].respawnTime > 0 &&
                levelTime >= clients[n].respawnTime && OEMP_SpawnCount(clients[n].team) > 0)
                OEMP_SpawnClient(n);
        }
        OEMP_CheckWinner();
        return 0;
    }
    case GAME_CONSOLE_COMMAND:
        return qfalse;
    }
    return 0;
}
