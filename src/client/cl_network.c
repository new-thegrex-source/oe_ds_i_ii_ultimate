/*
 * id Tech 3 network connection and snapshot transport for the new Orcs mods.
 * The original single-player game path is kept separate. Gamestate and
 * snapshots are exposed to the network cgame through its standard imports.
 */
#include "client.h"
#include "../game/bg_public.h"
#include "../sdl/sdl_gamepad.h"
#include "../mods/api/cg_public.h"

#define OE_CONNECT_RETRANSMIT 3000
#define OE_CONNECT_TIMEOUT    15000
#define OE_NET_MAX_ENTITIES   256

typedef struct {
	qboolean valid;
	int messageNum, deltaNum, serverTime, snapFlags;
	byte areamask[MAX_MAP_AREA_BYTES];
	playerState_t ps;
	int numEntities;
	entityState_t entities[OE_NET_MAX_ENTITIES];
} oeNetSnapshot_t;

static netadr_t cl_serverAddress;
static netchan_t cl_netchan;
static char cl_serverName[MAX_STRING_CHARS];
static int cl_connectChallenge;
static int cl_connectTime;
static int cl_connectStartTime;
static int cl_connectPacketCount;
static qboolean cl_networkInitialized;
static qboolean cl_gamestateNotice;
static gameState_t cl_netGameState;
static entityState_t cl_netBaselines[MAX_GENTITIES];
static oeNetSnapshot_t cl_netSnapshots[PACKET_BACKUP];
static int cl_serverMessageSequence;
static int cl_serverCommandSequence;
static int cl_reliableAcknowledge;
static int cl_clientNum;
static int cl_serverId;
static int cl_checksumFeed;
static int cl_lastUsercmdTime;
static int cl_lastPacketSendTime;
static float cl_viewAngles[3];
static int cl_clientReliableSequence;
static int cl_clientReliableAcknowledge;
static char cl_clientReliableCommands[MAX_RELIABLE_COMMANDS][MAX_STRING_CHARS];
static char cl_serverCommands[MAX_RELIABLE_COMMANDS][MAX_STRING_CHARS];
static int cl_currentSnapshotMessage;

static void CL_NetworkClear(void) {
	Com_Memset(&cl_serverAddress, 0, sizeof(cl_serverAddress));
	Com_Memset(&cl_netchan, 0, sizeof(cl_netchan));
	cl_serverName[0] = '\0';
	cl_connectChallenge = 0;
	cl_connectTime = 0;
	cl_connectStartTime = 0;
	cl_connectPacketCount = 0;
	cl_gamestateNotice = qfalse;
	Com_Memset(&cl_netGameState, 0, sizeof(cl_netGameState));
	Com_Memset(cl_netBaselines, 0, sizeof(cl_netBaselines));
	Com_Memset(cl_netSnapshots, 0, sizeof(cl_netSnapshots));
	Com_Memset(cl_serverCommands, 0, sizeof(cl_serverCommands));
	Com_Memset(cl_clientReliableCommands, 0, sizeof(cl_clientReliableCommands));
	cl_netGameState.dataCount = 1;
	cl_serverMessageSequence = 0;
	cl_serverCommandSequence = 0;
	cl_reliableAcknowledge = 0;
	cl_clientNum = 0;
	cl_serverId = 0;
	cl_checksumFeed = 0;
	cl_lastUsercmdTime = 0;
	cl_lastPacketSendTime = 0;
	VectorClear(cl_viewAngles);
	cl_clientReliableSequence = 0;
	cl_clientReliableAcknowledge = 0;
	cl_currentSnapshotMessage = -1;
}

static void CL_NetworkSendChallenge(void) {
	NET_OutOfBandPrint(NS_CLIENT, cl_serverAddress, "getchallenge %d", cl_connectChallenge);
	cl_connectTime = Sys_Milliseconds();
	cl_connectPacketCount++;
	Com_DPrintf("connect: sent getchallenge to %s (%d)\n",
		NET_AdrToStringwPort(cl_serverAddress), cl_connectPacketCount);
}

static void CL_NetworkSendConnect(void) {
	char info[MAX_INFO_STRING];
	char packet[MAX_MSGLEN];
	int qport, n;

	qport = Cvar_VariableIntegerValue("net_qport");
	Q_strncpyz(info, Cvar_InfoString(CVAR_USERINFO), sizeof(info));
	Info_SetValueForKey(info, "protocol", va("%d", PROTOCOL_VERSION));
	Info_SetValueForKey(info, "qport", va("%d", qport));
	Info_SetValueForKey(info, "challenge", va("%d", cl_connectChallenge));
	if (!Info_ValueForKey(info, "name")[0])
		Info_SetValueForKey(info, "name", "Player");

	n = Q_snprintf(packet, sizeof(packet), "connect \"%s\"", info);
	if (n < 0 || n >= (int)sizeof(packet)) {
		Com_Printf("connect: userinfo is too large\n");
		CL_NetworkDisconnect("bad userinfo");
		return;
	}
	NET_OutOfBandData(NS_CLIENT, cl_serverAddress, (byte *)packet, n);
	cl_connectTime = Sys_Milliseconds();
	cl_connectPacketCount++;
	Com_DPrintf("connect: sent protocol %d handshake to %s\n",
		PROTOCOL_VERSION, NET_AdrToStringwPort(cl_serverAddress));
}

static void CL_NetworkQueueReliable(const char *command) {
	int sequence;
	if (cl_clientReliableSequence - cl_clientReliableAcknowledge >= MAX_RELIABLE_COMMANDS - 1) {
		Com_Printf("connect: reliable command queue is full\n");
		return;
	}
	sequence = ++cl_clientReliableSequence;
	Q_strncpyz(cl_clientReliableCommands[sequence & (MAX_RELIABLE_COMMANDS - 1)],
		command, sizeof(cl_clientReliableCommands[0]));
}

static void CL_NetworkSendPacket(qboolean includeMove) {
	byte data[MAX_MSGLEN];
	msg_t msg;
	usercmd_t cmd, nullcmd;
	float pad[4];
	float forward, side;
	int i, key;

	if (cls.state < CA_CONNECTED)
		return;
	Com_Memset(&cmd, 0, sizeof(cmd));
	Com_Memset(&nullcmd, 0, sizeof(nullcmd));
	cmd.serverTime = Sys_Milliseconds();
	if (cmd.serverTime <= cl_lastUsercmdTime)
		cmd.serverTime = cl_lastUsercmdTime + 1;
	cl_lastUsercmdTime = cmd.serverTime;
	if (includeMove && !(Key_GetCatcher() & KEYCATCH_CONSOLE)) {
		IN_GamepadGetAxes(pad);
		forward = (float)((Key_IsDown('w') || Key_IsDown(K_UPARROW)) -
			(Key_IsDown('s') || Key_IsDown(K_DOWNARROW))) + pad[1];
		side = (float)((Key_IsDown('d') || Key_IsDown(K_RIGHTARROW)) -
			(Key_IsDown('a') || Key_IsDown(K_LEFTARROW))) + pad[0];
		if (forward > 1) forward = 1; if (forward < -1) forward = -1;
		if (side > 1) side = 1; if (side < -1) side = -1;
		cmd.forwardmove = (signed char)(forward * 127);
		cmd.rightmove = (signed char)(side * 127);
		cmd.upmove = (signed char)((Key_IsDown(K_SPACE) ? 127 : 0) -
			(Key_IsDown(K_CTRL) ? 127 : 0));
		if (Key_IsDown(K_MOUSE1) || Key_IsDown(K_CTRL))
			cmd.buttons |= BUTTON_ATTACK;
		if (Key_IsDown(K_MOUSE2))
			cmd.buttons |= BUTTON_USE_HOLDABLE;
		{
			int angleMsec = Sys_Milliseconds() - cl_lastPacketSendTime;
			if (angleMsec < 0 || angleMsec > 100) angleMsec = 50;
			cl_viewAngles[YAW] -= pad[2] * angleMsec * 0.12f;
			cl_viewAngles[PITCH] += pad[3] * angleMsec * 0.08f;
		}
	}
	cl_viewAngles[YAW] = AngleNormalize360(cl_viewAngles[YAW]);
	if (cl_viewAngles[PITCH] > 89.0f) cl_viewAngles[PITCH] = 89.0f;
	if (cl_viewAngles[PITCH] < -89.0f) cl_viewAngles[PITCH] = -89.0f;
	cmd.angles[PITCH] = (int)(cl_viewAngles[PITCH] * (65536.0f / 360.0f));
	cmd.angles[YAW] = (int)(cl_viewAngles[YAW] * (65536.0f / 360.0f));
	cmd.angles[ROLL] = (int)(cl_viewAngles[ROLL] * (65536.0f / 360.0f));

	MSG_Init(&msg, data, sizeof(data));
	MSG_Bitstream(&msg);
	MSG_WriteLong(&msg, cl_serverId);
	MSG_WriteLong(&msg, cl_serverMessageSequence);
	MSG_WriteLong(&msg, cl_serverCommandSequence);
	for (i = cl_clientReliableAcknowledge + 1; i <= cl_clientReliableSequence; i++) {
		MSG_WriteByte(&msg, clc_clientCommand);
		MSG_WriteLong(&msg, i);
		MSG_WriteString(&msg, cl_clientReliableCommands[i & (MAX_RELIABLE_COMMANDS - 1)]);
	}
	if (includeMove && cls.state >= CA_PRIMED) {
		MSG_WriteByte(&msg, clc_moveNoDelta);
		MSG_WriteByte(&msg, 1);
		key = cl_checksumFeed ^ cl_serverMessageSequence ^
			MSG_HashKey(cl_serverCommands[cl_serverCommandSequence & (MAX_RELIABLE_COMMANDS - 1)], 32);
		MSG_WriteDeltaUsercmdKey(&msg, key, &nullcmd, &cmd);
	} else {
		MSG_WriteByte(&msg, clc_EOF);
	}
	Netchan_Transmit(&cl_netchan, msg.cursize, msg.data);
	cl_lastPacketSendTime = Sys_Milliseconds();
}

void CL_NetworkMouseEvent(int dx, int dy) {
	if (Key_GetCatcher() & KEYCATCH_CONSOLE)
		return;
	cl_viewAngles[YAW] -= dx * 0.022f;
	cl_viewAngles[PITCH] += dy * 0.022f;
}

static void CL_NetworkRequestGameState(void) {
	CL_NetworkSendPacket(qfalse);
}

static void CL_NetworkParseGameState(msg_t *msg) {
	entityState_t nullState;
	int cmd;
	char *s;
	int i, len;

	cl_serverCommandSequence = MSG_ReadLong(msg);
	cl_clientReliableAcknowledge = 0;
	cl_clientReliableSequence = 0;
	cl_netGameState.dataCount = 1;
	cl_netGameState.stringData[0] = '\0';
	Com_Memset(cl_netGameState.stringOffsets, 0, sizeof(cl_netGameState.stringOffsets));
	Com_Memset(cl_netBaselines, 0, sizeof(cl_netBaselines));
	Com_Memset(cl_netSnapshots, 0, sizeof(cl_netSnapshots));

	while (1) {
		cmd = MSG_ReadByte(msg);
		if (cmd == svc_EOF)
			break;
		if (cmd == svc_configstring) {
			i = MSG_ReadShort(msg);
			if (i < 0 || i >= MAX_CONFIGSTRINGS) {
				Com_Printf("connect: bad configstring index %d\n", i);
				return;
			}
			s = MSG_ReadBigString(msg);
			len = (int)strlen(s);
			if (len + 1 + cl_netGameState.dataCount > MAX_GAMESTATE_CHARS) {
				Com_Printf("connect: server gamestate exceeds protocol limit\n");
				return;
			}
			cl_netGameState.stringOffsets[i] = cl_netGameState.dataCount;
			Com_Memcpy(cl_netGameState.stringData + cl_netGameState.dataCount, s, len + 1);
			cl_netGameState.dataCount += len + 1;
		} else if (cmd == svc_baseline) {
			int entityNum = MSG_ReadBits(msg, GENTITYNUM_BITS);
			if (entityNum < 0 || entityNum >= MAX_GENTITIES) {
				Com_Printf("connect: invalid entity baseline %d\n", entityNum);
				return;
			}
			Com_Memset(&nullState, 0, sizeof(nullState));
			MSG_ReadDeltaEntity(msg, &nullState, &cl_netBaselines[entityNum], entityNum);
		} else {
			Com_Printf("connect: unexpected gamestate opcode %d\n", cmd);
			return;
		}
	}
	cl_clientNum = MSG_ReadLong(msg);
	cl_checksumFeed = MSG_ReadLong(msg);
	cl_serverId = atoi(Info_ValueForKey(
		cl_netGameState.stringData + cl_netGameState.stringOffsets[CS_SYSTEMINFO], "sv_serverid"));
	FS_ConditionalRestart(cl_checksumFeed);
	cl_currentSnapshotMessage = -1;
	cls.state = CA_PRIMED;
	Com_Printf("Received gamestate: map %s, client %d, serverId %d.\n",
		Info_ValueForKey(cl_netGameState.stringData + cl_netGameState.stringOffsets[CS_SERVERINFO], "mapname"),
		cl_clientNum, cl_serverId);

	/* Load cgame now so its pk3 is included in the pure-client response. */
	CL_ModCgameStart(cl_clientNum, cl_serverCommandSequence);
	if (atoi(Info_ValueForKey(cl_netGameState.stringData +
		cl_netGameState.stringOffsets[CS_SYSTEMINFO], "sv_pure"))) {
		CL_NetworkQueueReliable(va("cp %d %s", cl_serverId, FS_ReferencedPakPureChecksums()));
	}
	CL_NetworkSendPacket(qtrue);
}

static void CL_NetworkParsePacketEntities(msg_t *msg, oeNetSnapshot_t *oldSnap,
	oeNetSnapshot_t *newSnap) {
	int oldIndex = 0;
	int oldNum = oldSnap && oldSnap->numEntities ? oldSnap->entities[0].number : 99999;
	entityState_t *oldState = oldSnap && oldSnap->numEntities ? &oldSnap->entities[0] : NULL;
	while (1) {
		int newNum = MSG_ReadBits(msg, GENTITYNUM_BITS);
		entityState_t state;
		if (newNum == ENTITYNUM_NONE)
			break;
		if (newNum < 0 || newNum >= MAX_GENTITIES || newSnap->numEntities >= OE_NET_MAX_ENTITIES)
			return;
		while (oldNum < newNum) {
			newSnap->entities[newSnap->numEntities++] = *oldState;
			oldIndex++;
			if (!oldSnap || oldIndex >= oldSnap->numEntities) {
				oldNum = 99999;
				oldState = NULL;
			} else {
				oldState = &oldSnap->entities[oldIndex];
				oldNum = oldState->number;
			}
		}
		if (oldNum == newNum) {
			MSG_ReadDeltaEntity(msg, oldState, &state, newNum);
			oldIndex++;
			if (!oldSnap || oldIndex >= oldSnap->numEntities) {
				oldNum = 99999;
				oldState = NULL;
			} else {
				oldState = &oldSnap->entities[oldIndex];
				oldNum = oldState->number;
			}
		} else {
			MSG_ReadDeltaEntity(msg, &cl_netBaselines[newNum], &state, newNum);
		}
		if (state.number != ENTITYNUM_NONE)
			newSnap->entities[newSnap->numEntities++] = state;
	}
	while (oldNum != 99999 && newSnap->numEntities < OE_NET_MAX_ENTITIES) {
		newSnap->entities[newSnap->numEntities++] = *oldState;
		oldIndex++;
		if (!oldSnap || oldIndex >= oldSnap->numEntities) {
			oldNum = 99999;
			oldState = NULL;
		} else {
			oldState = &oldSnap->entities[oldIndex];
			oldNum = oldState->number;
		}
	}
}

static void CL_NetworkParseSnapshot(msg_t *msg) {
	oeNetSnapshot_t snap, *oldSnap = NULL;
	int delta, areaLen, i;
	Com_Memset(&snap, 0, sizeof(snap));
	snap.messageNum = cl_serverMessageSequence;
	snap.serverTime = MSG_ReadLong(msg);
	delta = MSG_ReadByte(msg);
	snap.deltaNum = delta ? snap.messageNum - delta : -1;
	snap.snapFlags = MSG_ReadByte(msg);
	areaLen = MSG_ReadByte(msg);
	if (areaLen < 0 || areaLen > sizeof(snap.areamask))
		return;
	MSG_ReadData(msg, snap.areamask, areaLen);
	if (snap.deltaNum > 0) {
		oldSnap = &cl_netSnapshots[snap.deltaNum & PACKET_MASK];
		if (!oldSnap->valid || oldSnap->messageNum != snap.deltaNum)
			oldSnap = NULL;
	}
	MSG_ReadDeltaPlayerstate(msg, oldSnap ? &oldSnap->ps : NULL, &snap.ps);
	CL_NetworkParsePacketEntities(msg, oldSnap, &snap);
	if (msg->readcount > msg->cursize)
		return;
	snap.valid = qtrue;
	cl_netSnapshots[snap.messageNum & PACKET_MASK] = snap;
	cl_currentSnapshotMessage = snap.messageNum;
	if (!(snap.snapFlags & SNAPFLAG_NOT_ACTIVE))
		cls.state = CA_ACTIVE;
	else if (cls.state < CA_PRIMED)
		cls.state = CA_PRIMED;
	if (cl_gamestateNotice) {
		Com_Printf("First snapshot: time %d, %d entities, health %d.\n",
			snap.serverTime, snap.numEntities, snap.ps.stats[STAT_HEALTH]);
		cl_gamestateNotice = qfalse;
	}
	for (i = 0; i < snap.numEntities; i++)
		(void)snap.entities[i];
}

int CL_NetworkServerTime(void) {
	oeNetSnapshot_t *snap;
	if (cl_currentSnapshotMessage < 0)
		return cls.realtime;
	snap = &cl_netSnapshots[cl_currentSnapshotMessage & PACKET_MASK];
	return snap->valid && snap->messageNum == cl_currentSnapshotMessage ? snap->serverTime : cls.realtime;
}

void CL_NetworkGetCurrentSnapshotNumber(int *messageNum, int *serverTime) {
	int number = cl_currentSnapshotMessage;
	int time = 0;
	if (number >= 0) {
		oeNetSnapshot_t *snap = &cl_netSnapshots[number & PACKET_MASK];
		if (snap->valid && snap->messageNum == number)
			time = snap->serverTime;
		else
			number = -1;
	}
	if (messageNum) *messageNum = number;
	if (serverTime) *serverTime = time;
}

qboolean CL_NetworkGetSnapshot(int messageNum, void *snapshot, int snapshotSize) {
	oeNetSnapshot_t *source;
	snapshot_t result;
	int i;
	if (!snapshot || snapshotSize < (int)sizeof(result) || messageNum < 0)
		return qfalse;
	source = &cl_netSnapshots[messageNum & PACKET_MASK];
	if (!source->valid || source->messageNum != messageNum)
		return qfalse;
	Com_Memset(&result, 0, sizeof(result));
	result.snapFlags = source->snapFlags;
	result.serverTime = source->serverTime;
	Com_Memcpy(result.areamask, source->areamask, sizeof(result.areamask));
	result.ps = source->ps;
	result.numEntities = source->numEntities;
	for (i = 0; i < source->numEntities; i++)
		result.entities[i] = source->entities[i];
	result.serverCommandSequence = cl_serverCommandSequence;
	Com_Memcpy(snapshot, &result, sizeof(result));
	return qtrue;
}

qboolean CL_NetworkGetGameState(void *gameState, int gameStateSize) {
	if (!gameState || gameStateSize < (int)sizeof(cl_netGameState) || cls.state < CA_PRIMED)
		return qfalse;
	Com_Memcpy(gameState, &cl_netGameState, sizeof(cl_netGameState));
	return qtrue;
}

qboolean CL_NetworkGetServerCommand(int sequence, char *text, int textSize) {
	if (!text || textSize <= 0 || sequence <= 0 || sequence > cl_serverCommandSequence ||
		sequence <= cl_serverCommandSequence - MAX_RELIABLE_COMMANDS)
		return qfalse;
	Q_strncpyz(text, cl_serverCommands[sequence & (MAX_RELIABLE_COMMANDS - 1)], textSize);
	return qtrue;
}

void CL_NetworkSendClientCommand(const char *text) {
	if (text && text[0] && cls.state >= CA_PRIMED)
		CL_NetworkQueueReliable(text);
}

static void CL_NetworkParseServerCommand(msg_t *msg) {
	int sequence = MSG_ReadLong(msg);
	char *s = MSG_ReadString(msg);
	Q_strncpyz(cl_serverCommands[sequence & (MAX_RELIABLE_COMMANDS - 1)], s,
		sizeof(cl_serverCommands[0]));
	if (sequence > cl_serverCommandSequence)
		cl_serverCommandSequence = sequence;
	if (!Q_stricmpn(s, "disconnect", 10)) {
		Com_Printf("Server: %s\n", s + 10);
		CL_NetworkDisconnect("server command disconnect");
	} else if (!Q_stricmpn(s, "print ", 6)) {
		Com_Printf("%s\n", s + 6);
	}
}

static void CL_NetworkParseServerMessage(msg_t *msg) {
	int cmd;
	MSG_Bitstream(msg);
	cl_reliableAcknowledge = MSG_ReadLong(msg);
	if (cl_reliableAcknowledge > cl_clientReliableSequence)
		cl_reliableAcknowledge = cl_clientReliableSequence;
	cl_clientReliableAcknowledge = cl_reliableAcknowledge;
	while (msg->readcount <= msg->cursize) {
		cmd = MSG_ReadByte(msg);
		if (cmd == svc_EOF || cmd < 0)
			break;
		if (cmd == svc_nop)
			continue;
		if (cmd == svc_serverCommand)
			CL_NetworkParseServerCommand(msg);
		else if (cmd == svc_gamestate)
			CL_NetworkParseGameState(msg);
		else if (cmd == svc_snapshot)
			CL_NetworkParseSnapshot(msg);
		else {
			Com_Printf("connect: unsupported server opcode %d\n", cmd);
			break;
		}
	}
}

static void CL_Connect_f(void) {
	char address[MAX_STRING_CHARS];
	int argc, family = NA_UNSPEC, result;

	if (!Com_IsNetworkMod()) {
		Com_Printf("For co-op, start oe, oe2 or oeds with +set oe_coop 1. Competitive play uses oemp.\n");
		return;
	}
	argc = Cmd_Argc();
	if (argc == 2) {
		Q_strncpyz(address, Cmd_Argv(1), sizeof(address));
	} else if (argc == 3 && (!Q_stricmp(Cmd_Argv(1), "-4") || !Q_stricmp(Cmd_Argv(1), "-6"))) {
		family = !Q_stricmp(Cmd_Argv(1), "-4") ? NA_IP : NA_IP6;
		Q_strncpyz(address, Cmd_Argv(2), sizeof(address));
	} else {
		Com_Printf("usage: connect [-4|-6] <address[:port]>\n");
		return;
	}

	CL_NetworkDisconnect("reconnecting");
	result = NET_StringToAdr(address, &cl_serverAddress, (netadrtype_t)family);
	if (!result) {
		Com_Printf("connect: could not resolve %s\n", address);
		return;
	}
	if (!cl_serverAddress.port)
		cl_serverAddress.port = BigShort(PORT_SERVER);

	Q_strncpyz(cl_serverName, address, sizeof(cl_serverName));
	cl_connectChallenge = ((rand() << 16) ^ rand()) ^ Sys_Milliseconds();
	cl_connectTime = -OE_CONNECT_RETRANSMIT;
	cl_connectStartTime = Sys_Milliseconds();
	cl_connectPacketCount = 0;
	cl_gamestateNotice = qfalse;
	cls.state = CA_CONNECTING;
	Cvar_Set("cl_currentServerAddress", address);
	Key_SetCatcher(0);
	Com_Printf("Connecting to %s (%s), protocol %d...\n", address,
		NET_AdrToStringwPort(cl_serverAddress), PROTOCOL_VERSION);
	CL_NetworkSendChallenge();
}

static void CL_Disconnect_f(void) {
	if (cls.state == CA_DISCONNECTED) {
		Com_Printf("Not connected.\n");
		return;
	}
	CL_Disconnect(qtrue);
	Com_Printf("Disconnected.\n");
}

static void CL_NetworkForwardCommand_f(void) {
	char command[MAX_STRING_CHARS];
	if (!Com_IsNetworkMod() || cls.state < CA_CONNECTED) {
		Com_Printf("Not connected to a network game.\n");
		return;
	}
	Q_strncpyz(command, Cmd_ArgsFrom(0), sizeof(command));
	if (command[0])
		CL_NetworkQueueReliable(command);
}

void CL_NetworkInit(void) {
	if (cl_networkInitialized)
		return;
	Cvar_Get("name", "Player", CVAR_ARCHIVE | CVAR_USERINFO);
	Cmd_AddCommand("connect", CL_Connect_f);
	Cmd_AddCommand("disconnect", CL_Disconnect_f);
	Cmd_AddCommand("team", CL_NetworkForwardCommand_f);
	Cmd_AddCommand("build", CL_NetworkForwardCommand_f);
	Cmd_AddCommand("attack", CL_NetworkForwardCommand_f);
	Cmd_AddCommand("say", CL_NetworkForwardCommand_f);
	cl_networkInitialized = qtrue;
}

void CL_NetworkShutdown(void) {
	if (!cl_networkInitialized)
		return;
	CL_NetworkDisconnect("client shutdown");
	Cmd_RemoveCommand("connect");
	Cmd_RemoveCommand("disconnect");
	Cmd_RemoveCommand("team");
	Cmd_RemoveCommand("build");
	Cmd_RemoveCommand("attack");
	Cmd_RemoveCommand("say");
	cl_networkInitialized = qfalse;
}

void CL_NetworkDisconnect(const char *reason) {
	if (cls.state >= CA_CONNECTED && cl_serverName[0]) {
		NET_OutOfBandPrint(NS_CLIENT, cl_serverAddress, "disconnect");
		Com_DPrintf("disconnect: %s (%s)\n", reason ? reason : "", cl_serverName);
	}
	CL_NetworkClear();
	if (cls.state != CA_UNINITIALIZED)
		cls.state = CA_DISCONNECTED;
}

void CL_NetworkFrame(int msec) {
	int now;
	(void)msec;
	if (cls.state >= CA_CONNECTED) {
		now = Sys_Milliseconds();
		if (now - cl_lastPacketSendTime >= (cl_serverAddress.type == NA_LOOPBACK ? 1 : 50))
			CL_NetworkSendPacket(cls.state >= CA_PRIMED);
		return;
	}
	if (cls.state != CA_CONNECTING && cls.state != CA_CHALLENGING)
		return;
	now = Sys_Milliseconds();
	if (now - cl_connectStartTime > OE_CONNECT_TIMEOUT) {
		Com_Printf("connect: timed out waiting for %s\n", cl_serverName);
		CL_NetworkDisconnect("timeout");
		return;
	}
	if (now - cl_connectTime < OE_CONNECT_RETRANSMIT)
		return;
	if (cls.state == CA_CONNECTING)
		CL_NetworkSendChallenge();
	else
		CL_NetworkSendConnect();
}

static qboolean CL_NetworkConnectionless(netadr_t from, msg_t *msg) {
	char *line;
	char lineCopy[MAX_STRING_CHARS];
	char command[MAX_TOKEN_CHARS];
	int argc;

	MSG_BeginReadingOOB(msg);
	MSG_ReadLong(msg);
	line = MSG_ReadStringLine(msg);
	Q_strncpyz(lineCopy, line, sizeof(lineCopy));
	Cmd_TokenizeString(lineCopy);
	argc = Cmd_Argc();
	Q_strncpyz(command, Cmd_Argv(0), sizeof(command));
	if (!argc)
		return qfalse;

	if (!Q_stricmp(command, "challengeResponse")) {
		if (cls.state != CA_CONNECTING || !NET_CompareAdr(from, cl_serverAddress))
			return qtrue;
		cl_connectChallenge = atoi(Cmd_Argv(1));
		cls.state = CA_CHALLENGING;
		cl_connectTime = -OE_CONNECT_RETRANSMIT;
		cl_connectPacketCount = 0;
		Com_Printf("connect: challenge received; sending client info\n");
		CL_NetworkSendConnect();
		return qtrue;
	}
	if (!Q_stricmp(command, "connectResponse")) {
		if (cls.state != CA_CHALLENGING || !NET_CompareAdr(from, cl_serverAddress))
			return qtrue;
		Netchan_Setup(NS_CLIENT, &cl_netchan, from, Cvar_VariableIntegerValue("net_qport"));
		cls.state = CA_CONNECTED;
		cl_connectTime = Sys_Milliseconds();
		CL_NetworkRequestGameState();
		Com_Printf("Connected to %s. Waiting for game-state support in the multiplayer client.\n",
			NET_AdrToStringwPort(from));
		return qtrue;
	}
	if (!Q_stricmp(command, "print")) {
		if (NET_CompareAdr(from, cl_serverAddress))
			Com_Printf("Server: %s\n", Cmd_ArgsFrom(1));
		return qtrue;
	}
	if (!Q_stricmp(command, "disconnect")) {
		if (cls.state >= CA_CONNECTED && NET_CompareAdr(from, cl_serverAddress)) {
			Com_Printf("Server disconnected the client.\n");
			CL_NetworkDisconnect("server disconnected");
		}
		return qtrue;
	}
	return qfalse;
}

qboolean CL_NetworkPacketEvent(netadr_t from, msg_t *msg) {
	if (msg->cursize >= 4 && *(int *)msg->data == -1)
		return CL_NetworkConnectionless(from, msg);
	if (cls.state < CA_CONNECTED || !NET_CompareAdr(from, cl_serverAddress))
		return qfalse;
	if (Netchan_Process(&cl_netchan, msg)) {
		cl_serverMessageSequence = cl_netchan.incomingSequence;
		cl_gamestateNotice = qtrue;
		CL_NetworkParseServerMessage(msg);
	}
	return qtrue;
}
