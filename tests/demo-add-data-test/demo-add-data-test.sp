/**
 * Copyright 2026 ETF2L Contributors, Dave
 *
 * Test plugin of the demoadddata extension: server commands that declare
 * tables, write records, add events and poses and run the shared stocks, for
 * the test server and its end-to-end test, which also reads SourceMod's
 * error log through it.
 */

#include <sourcemod>
#include <sdktools>
#include <demo-add-stocks>

#pragma semicolon 1
#pragma newdecls required

#include "stocks-checks.inc"
#include "error-log.inc"

public Plugin myinfo = {
	name = "Demo Add Data test",
	author = "ETF2L Contributors, Dave",
	description = "Commands that write records into the SourceTV demo",
	version = "2.1.0",
	url = "https://github.com/etf2l/tf2-demo-add-data"
};

StringMap g_Tables;
DemoRecord g_Record;

/* The series being written: one record every g_SeriesInterval ticks. */
DemoTable g_SeriesTable;
int g_SeriesLeft;
int g_SeriesInterval;
int g_SeriesNextTick;

static const char RESULT_NAMES[][] = {"written", "not recording", "not in the demo", "no room for the key",
                                      "kept in the state only"};
static const char EVENT_RESULT_NAMES[][] = {"added", "not recording", "tick out of range", "too many", "too long"};
static const char POSE_RESULT_NAMES[][] = {"set", "not recording", "tick out of range", "too many"};

#define POSE_MODEL "models/items/ammopack_small.mdl"
/* The circle the poses draw: one turn a second around a center, 64 units
 * above it. t/e2e.t computes the same. */
#define POSE_TICKS_PER_TURN 66
#define POSE_HEIGHT 64.0

/* The entity the poses are for, standing still on the server. */
int g_PoseEntity = INVALID_ENT_REFERENCE;

/* The event OnDemoRecordingStopped adds, when g_StopEventTick is not -1. */
int g_StopEventTick = -1;
int g_StopEventTarget;

/* What OnDemoRewritten was told since sm_demodata_rewrites last printed it:
 * it runs on a game frame, outside any command's reply. */
ArrayList g_Rewrites;

public void OnPluginStart() {
	g_Tables = new StringMap();
	g_Record = new DemoRecord();
	g_Rewrites = new ArrayList(ByteCountToCells(PLATFORM_MAX_PATH + 16));
	Declare("e2e", 64, false);
	Declare("small", 2, false);
	Declare("state", 8, true);

	RegServerCmd("sm_demodata_declare", Command_Declare, "sm_demodata_declare <table> [maxKeys] [stateful 0|1]");
	RegServerCmd("sm_demodata_close", Command_Close, "sm_demodata_close <table>");
	RegServerCmd("sm_demodata_write", Command_Write, "sm_demodata_write <table> <key> <text>");
	RegServerCmd("sm_demodata_hex", Command_Hex, "sm_demodata_hex <table> <key> <hex bytes>");
	RegServerCmd("sm_demodata_numbers", Command_Numbers,
	             "sm_demodata_numbers <table> <key>: a record of PutU8 1, PutU16 -2, PutU32 3, PutF32 0.5");
	RegServerCmd("sm_demodata_burst", Command_Burst, "sm_demodata_burst <table> <count>: records of one tick");
	RegServerCmd("sm_demodata_series", Command_Series,
	             "sm_demodata_series <table> <count> <interval>: the server tick every <interval> ticks");
	RegServerCmd("sm_demodata_status", Command_Status, "sm_demodata_status <table>: recording and InDemo");
	RegServerCmd("sm_demodata_tick", Command_Tick,
	             "sm_demodata_tick: DemoGetRecordingTick and the records the series has left");
	RegServerCmd("sm_demodata_path", Command_Path, "sm_demodata_path: DemoGetRecordingPath");
	RegServerCmd("sm_demodata_badkey", Command_BadKey, "sm_demodata_badkey <table>: a key that is not UTF-8");
	RegServerCmd("sm_demodata_event", Command_Event,
	             "sm_demodata_event <demo tick> <target>: an hltv_chase on the target at the demo tick");
	RegServerCmd("sm_demodata_event_at_stop", Command_EventAtStop,
	             "sm_demodata_event_at_stop <demo tick> <target>: the same, added when the recording stops");
	RegServerCmd("sm_demodata_pending", Command_Pending, "sm_demodata_pending <demo>: whether its rewrite is pending");
	RegServerCmd("sm_demodata_rewrites", Command_Rewrites,
	             "sm_demodata_rewrites: the rewrites reported since the last call");
	RegServerCmd("sm_demodata_pose_entity", Command_PoseEntity,
	             "sm_demodata_pose_entity <x> <y> <z>: a still entity there for the poses");
	RegServerCmd("sm_demodata_poses", Command_Poses,
	             "sm_demodata_poses <first tick> <last tick> <radius> <x> <y> <z>: a circle of poses around x y z");
	RegServerCmd("sm_demodata_pose_origin", Command_PoseOrigin,
	             "sm_demodata_pose_origin <tick> <x> <y> <z>: an origin without angles");
	RegServerCmd("sm_demodata_pose_yaw", Command_PoseYaw,
	             "sm_demodata_pose_yaw <tick> <yaw>: a pose at the origin turned by yaw degrees");
	RegServerCmd("sm_demodata_client", Command_Client,
	             "sm_demodata_client <table> <text>: a string and a record keyed by SourceTV's user id");
	RegServerCmd("sm_demodata_long_event", Command_LongEvent,
	             "sm_demodata_long_event <demo tick> <bytes>: an hltv_message with a text of that many bytes");
	RegServerCmd("sm_demodata_stocks", Command_Stocks,
	             "sm_demodata_stocks: demo-add-stocks.inc on texts that are not UTF-8 and on a name list");
	RegServerCmd("sm_demodata_errors", Command_Errors,
	             "sm_demodata_errors [offset]: the lines of today's error log from the offset, and its size");
}

public void OnMapStart() {
	PrecacheModel(POSE_MODEL, true);
	g_PoseEntity = INVALID_ENT_REFERENCE;
}

void ReadVectorArgs(int first, float vector[3]) {
	for (int i = 0; i < 3; i++) {
		vector[i] = GetCmdArgFloat(first + i);
	}
}

Action Command_PoseEntity(int args) {
	if (args < 3) {
		PrintToServer("[demodata] too few arguments");
		return Plugin_Handled;
	}
	int old = EntRefToEntIndex(g_PoseEntity);
	if (old != INVALID_ENT_REFERENCE) {
		RemoveEntity(old);
	}
	float position[3];
	ReadVectorArgs(1, position);
	int entity = CreateEntityByName("prop_dynamic_override");
	DispatchKeyValue(entity, "model", POSE_MODEL);
	DispatchKeyValue(entity, "solid", "0");
	DispatchKeyValue(entity, "disableshadows", "1");
	DispatchSpawn(entity);
	TeleportEntity(entity, position, NULL_VECTOR, NULL_VECTOR);
	g_PoseEntity = EntIndexToEntRef(entity);
	PrintToServer("[demodata] pose entity %d", entity);
	return Plugin_Handled;
}

/* The pose entity's index, or -1 with a message. */
int PoseEntity() {
	int entity = EntRefToEntIndex(g_PoseEntity);
	if (entity == INVALID_ENT_REFERENCE) {
		PrintToServer("[demodata] no pose entity");
		return -1;
	}
	return entity;
}

Action Command_Poses(int args) {
	int entity = PoseEntity();
	if (args < 6 || entity == -1) {
		PrintToServer("[demodata] too few arguments or no entity");
		return Plugin_Handled;
	}
	int first = GetCmdArgInt(1);
	int last = GetCmdArgInt(2);
	float radius = GetCmdArgFloat(3);
	float center[3];
	ReadVectorArgs(4, center);

	int counts[sizeof(POSE_RESULT_NAMES)];
	for (int tick = first; tick <= last; tick++) {
		float turn = float(tick % POSE_TICKS_PER_TURN) / float(POSE_TICKS_PER_TURN) * 2.0 * FLOAT_PI;
		float origin[3];
		origin[0] = center[0] + radius * Cosine(turn);
		origin[1] = center[1] + radius * Sine(turn);
		origin[2] = center[2] + POSE_HEIGHT;
		float angles[3];
		angles[1] = RadToDeg(turn);
		counts[DemoSetEntityPose(entity, tick, origin, angles)]++;
	}
	PrintToServer("[demodata] poses %d set, %d not recording, %d tick out of range, %d too many", counts[0],
	              counts[1], counts[2], counts[3]);
	return Plugin_Handled;
}

Action Command_PoseOrigin(int args) {
	int entity = PoseEntity();
	if (args < 4 || entity == -1) {
		PrintToServer("[demodata] too few arguments or no entity");
		return Plugin_Handled;
	}
	float origin[3];
	ReadVectorArgs(2, origin);
	PrintToServer("[demodata] pose origin %s", POSE_RESULT_NAMES[DemoSetEntityOrigin(entity, GetCmdArgInt(1), origin)]);
	return Plugin_Handled;
}

Action Command_PoseYaw(int args) {
	int entity = PoseEntity();
	if (args < 2 || entity == -1) {
		PrintToServer("[demodata] too few arguments or no entity");
		return Plugin_Handled;
	}
	float angles[3];
	angles[1] = GetCmdArgFloat(2);
	float origin[3];
	PrintToServer("[demodata] pose yaw %s",
	              POSE_RESULT_NAMES[DemoSetEntityPose(entity, GetCmdArgInt(1), origin, angles)]);
	return Plugin_Handled;
}

public void OnDemoRecordingStarted() {
	DemoTable table;
	g_Tables.GetValue("e2e", table);
	char text[16];
	IntToString(GetGameTickCount(), text, sizeof(text));
	table.WriteString("started", text);
	PrintToServer("[demodata] recording started");
}

public void OnDemoRecordingStopped() {
	DemoTable table;
	g_Tables.GetValue("e2e", table);
	PrintToServer("[demodata] recording stopped, a record now is %s", RESULT_NAMES[table.WriteString("stopped", "x")]);
	if (g_StopEventTick != -1) {
		PrintToServer("[demodata] event at stop %s", EVENT_RESULT_NAMES[AddChase(g_StopEventTick, g_StopEventTarget)]);
		g_StopEventTick = -1;
	}
}

public void OnDemoRewritten(const char[] path, bool success) {
	char report[PLATFORM_MAX_PATH + 16];
	Format(report, sizeof(report), "%s %s", path, success ? "success" : "failure");
	g_Rewrites.PushString(report);
}

Action Command_Rewrites(int args) {
	for (int i = 0; i < g_Rewrites.Length; i++) {
		char report[PLATFORM_MAX_PATH + 16];
		g_Rewrites.GetString(i, report, sizeof(report));
		PrintToServer("[demodata] rewritten %s", report);
	}
	g_Rewrites.Clear();
	return Plugin_Handled;
}

/* An hltv_chase as SourceTV Manager's forced chase shot fills it. */
DemoEventResult AddChase(int demoTick, int target) {
	Event event = CreateEvent("hltv_chase", true);
	event.SetInt("target1", target);
	event.SetInt("target2", 0);
	event.SetInt("distance", 96);
	event.SetInt("theta", 30);
	event.SetInt("phi", 20);
	event.SetInt("ineye", 1);
	DemoEventResult result = DemoAddEvent(event, demoTick);
	event.Cancel();
	return result;
}

Action Command_Event(int args) {
	if (args < 2) {
		PrintToServer("[demodata] too few arguments");
		return Plugin_Handled;
	}
	PrintToServer("[demodata] event %s", EVENT_RESULT_NAMES[AddChase(GetCmdArgInt(1), GetCmdArgInt(2))]);
	return Plugin_Handled;
}

Action Command_LongEvent(int args) {
	if (args < 2) {
		PrintToServer("[demodata] too few arguments");
		return Plugin_Handled;
	}
	Event event = CreateEvent("hltv_message", true);
	if (event == null) {
		PrintToServer("[demodata] the game has no hltv_message");
		return Plugin_Handled;
	}
	int length = GetCmdArgInt(2);
	char[] text = new char[length + 1];
	for (int i = 0; i < length; i++) {
		text[i] = 'x';
	}
	event.SetString("text", text);
	DemoEventResult result = DemoAddEvent(event, GetCmdArgInt(1));
	event.Cancel();
	PrintToServer("[demodata] long event %s", EVENT_RESULT_NAMES[result]);
	return Plugin_Handled;
}

Action Command_EventAtStop(int args) {
	if (args < 2) {
		PrintToServer("[demodata] too few arguments");
		return Plugin_Handled;
	}
	g_StopEventTick = GetCmdArgInt(1);
	g_StopEventTarget = GetCmdArgInt(2);
	PrintToServer("[demodata] event at stop planned");
	return Plugin_Handled;
}

Action Command_Pending(int args) {
	char path[PLATFORM_MAX_PATH];
	GetCmdArg(1, path, sizeof(path));
	PrintToServer("[demodata] pending %d", DemoIsRewritePending(path));
	return Plugin_Handled;
}

void Declare(const char[] name, int maxKeys, bool stateful) {
	g_Tables.SetValue(name, DemoTable.Declare(name, maxKeys, stateful));
}

bool TableArgument(int args, int needed, DemoTable &table) {
	if (args < needed) {
		PrintToServer("[demodata] too few arguments");
		return false;
	}
	char name[64];
	GetCmdArg(1, name, sizeof(name));
	if (!g_Tables.GetValue(name, table)) {
		PrintToServer("[demodata] no table \"%s\"", name);
		return false;
	}
	return true;
}

void ReplyResult(DemoWriteResult result) {
	PrintToServer("[demodata] %s at server tick %d", RESULT_NAMES[result], GetGameTickCount());
}

Action Command_Declare(int args) {
	if (args < 1) {
		PrintToServer("[demodata] too few arguments");
		return Plugin_Handled;
	}
	char name[64];
	GetCmdArg(1, name, sizeof(name));
	Declare(name, args >= 2 ? GetCmdArgInt(2) : 64, args >= 3 && GetCmdArgInt(3) != 0);
	PrintToServer("[demodata] declared \"%s\"", name);
	return Plugin_Handled;
}

Action Command_Close(int args) {
	DemoTable table;
	if (!TableArgument(args, 1, table)) {
		return Plugin_Handled;
	}
	char name[64];
	GetCmdArg(1, name, sizeof(name));
	g_Tables.Remove(name);
	delete table;
	PrintToServer("[demodata] closed \"%s\"", name);
	return Plugin_Handled;
}

Action Command_Write(int args) {
	DemoTable table;
	if (!TableArgument(args, 3, table)) {
		return Plugin_Handled;
	}
	char key[300];
	GetCmdArg(2, key, sizeof(key));
	char text[256];
	GetCmdArg(3, text, sizeof(text));
	ReplyResult(table.WriteString(key, text));
	return Plugin_Handled;
}

/* The byte the two hex digits at hex[at] give. */
int HexByte(const char[] hex, int at) {
	char digits[3];
	strcopy(digits, sizeof(digits), hex[at]);
	return StringToInt(digits, 16);
}

Action Command_Hex(int args) {
	DemoTable table;
	if (!TableArgument(args, 3, table)) {
		return Plugin_Handled;
	}
	char key[64];
	GetCmdArg(2, key, sizeof(key));
	char hex[512];
	GetCmdArg(3, hex, sizeof(hex));
	g_Record.Reset();
	int length = strlen(hex) / 2;
	for (int i = 0; i < length; i++) {
		g_Record.PutU8(HexByte(hex, i * 2));
	}
	ReplyResult(table.Write(key, g_Record));
	return Plugin_Handled;
}

Action Command_Numbers(int args) {
	DemoTable table;
	if (!TableArgument(args, 2, table)) {
		return Plugin_Handled;
	}
	char key[64];
	GetCmdArg(2, key, sizeof(key));
	g_Record.Reset();
	g_Record.PutU8(1);
	g_Record.PutU16(-2);
	g_Record.PutU32(3);
	g_Record.PutF32(0.5);
	PrintToServer("[demodata] record of %d bytes", g_Record.Length);
	ReplyResult(table.Write(key, g_Record));
	return Plugin_Handled;
}

/* The SourceTV bot's client index, or -1. */
int SourceTVClient() {
	for (int client = 1; client <= MaxClients; client++) {
		if (IsClientConnected(client) && IsClientSourceTV(client)) {
			return client;
		}
	}
	return -1;
}

Action Command_Client(int args) {
	DemoTable table;
	if (!TableArgument(args, 2, table)) {
		return Plugin_Handled;
	}
	int client = SourceTVClient();
	if (client == -1) {
		PrintToServer("[demodata] no SourceTV client");
		return Plugin_Handled;
	}
	char text[256];
	GetCmdArg(2, text, sizeof(text));
	DemoWriteResult stringResult = table.WriteStringForClient(client, text);
	g_Record.Reset();
	g_Record.PutU32(GetClientUserId(client));
	DemoWriteResult recordResult = table.WriteForClient(client, g_Record);
	PrintToServer("[demodata] user id %d: string %s, record %s", GetClientUserId(client), RESULT_NAMES[stringResult],
	              RESULT_NAMES[recordResult]);
	return Plugin_Handled;
}

Action Command_Burst(int args) {
	DemoTable table;
	if (!TableArgument(args, 2, table)) {
		return Plugin_Handled;
	}
	int count = GetCmdArgInt(2);
	DemoWriteResult result = DemoWrite_Written;
	for (int i = 0; i < count; i++) {
		char key[16];
		Format(key, sizeof(key), "burst%d", i % 3);
		char text[32];
		Format(text, sizeof(text), "burst record %d", i);
		DemoWriteResult written = table.WriteString(key, text);
		if (written != DemoWrite_Written) {
			result = written;
		}
	}
	ReplyResult(result);
	return Plugin_Handled;
}

Action Command_Series(int args) {
	DemoTable table;
	if (!TableArgument(args, 3, table)) {
		return Plugin_Handled;
	}
	g_SeriesTable = table;
	g_SeriesLeft = GetCmdArgInt(2);
	g_SeriesInterval = GetCmdArgInt(3);
	g_SeriesNextTick = GetGameTickCount();
	PrintToServer("[demodata] series started");
	return Plugin_Handled;
}

Action Command_Status(int args) {
	DemoTable table;
	if (!TableArgument(args, 1, table)) {
		return Plugin_Handled;
	}
	PrintToServer("[demodata] recording %d, in demo %d", DemoIsRecording(), table.InDemo);
	return Plugin_Handled;
}

Action Command_Tick(int args) {
	PrintToServer("[demodata] demo tick %d, series left %d", DemoGetRecordingTick(), g_SeriesLeft);
	return Plugin_Handled;
}

Action Command_Path(int args) {
	char path[PLATFORM_MAX_PATH];
	bool isKnown = DemoGetRecordingPath(path, sizeof(path));
	PrintToServer("[demodata] path %d \"%s\"", isKnown, path);
	return Plugin_Handled;
}

Action Command_BadKey(int args) {
	DemoTable table;
	if (!TableArgument(args, 1, table)) {
		return Plugin_Handled;
	}
	char key[3];
	key[0] = 0xC3;
	key[1] = 0x28;
	ReplyResult(table.WriteString(key, "never written"));
	return Plugin_Handled;
}

public void OnGameFrame() {
	if (g_SeriesLeft <= 0 || GetGameTickCount() < g_SeriesNextTick) {
		return;
	}
	char text[16];
	IntToString(GetGameTickCount(), text, sizeof(text));
	g_SeriesTable.WriteString("servertick", text);
	g_SeriesNextTick = GetGameTickCount() + g_SeriesInterval;
	if (--g_SeriesLeft == 0) {
		PrintToServer("[demodata] series done");
	}
}
