# Examples

Complete plugins for realistic uses of the extension. Each one compiles as it is with SourceMod 1.12 and the include
files of this extension.

- [Hit log: binary records per player](#hit-log-binary-records-per-player)
- [Server settings: a stateful table](#server-settings-a-stateful-table)
- [Delayed director: camera events at the broadcast's tick](#delayed-director-camera-events-at-the-broadcasts-tick)
- [Orbit camera: poses for a camera prop](#orbit-camera-poses-for-a-camera-prop)
- [Match recorder: waiting for the rewrite](#match-recorder-waiting-for-the-rewrite)

## Hit log: binary records per player

**Use case**: a league wants to analyze damage after a match. The plugin writes every hit into the demo, keyed by the
attacker, so an analysis tool can tell who hit whom, when and for how much, without a separate log file.

What it shows:

- binary records built with `DemoRecord`, small enough for thousands of hits per demo,
- `WriteForClient`, which keys records by the attacker's user id,
- a format number written at the start of every demo, so readers know the layout.

```sourcepawn
#include <sourcemod>
#include <demo-add-data>

#pragma semicolon 1
#pragma newdecls required

public Plugin myinfo = {
	name = "Hit log",
	author = "Example",
	description = "Writes every hit into the SourceTV demo",
	version = "1.0.0",
	url = ""
};

/* Bump this when the layout of a hit record changes. */
#define HITLOG_FORMAT 1

DemoTable g_Hits;
DemoTable g_Meta;
DemoRecord g_Record;

public void OnPluginStart() {
	g_Hits = DemoTable.Declare("hitlog/hits", 1024);
	g_Meta = DemoTable.Declare("hitlog/meta", 4);
	g_Record = new DemoRecord();
	HookEvent("player_hurt", Event_PlayerHurt);
}

public void OnDemoRecordingStarted() {
	g_Record.Reset();
	g_Record.PutU8(HITLOG_FORMAT);
	g_Meta.Write("format", g_Record);
}

void Event_PlayerHurt(Event event, const char[] name, bool dontBroadcast) {
	int attacker = GetClientOfUserId(event.GetInt("attacker"));
	if (attacker == 0 || !DemoIsRecording()) {
		return;
	}

	/* One hit: victim user id (u16), damage (u16), victim health left (u16). */
	g_Record.Reset();
	g_Record.PutU16(event.GetInt("userid"));
	g_Record.PutU16(event.GetInt("damageamount"));
	g_Record.PutU16(event.GetInt("health"));
	g_Hits.WriteForClient(attacker, g_Record);
}
```

Each hit is six bytes: the victim's user id, the damage and the victim's health after the hit, as unsigned 16-bit
numbers. The table holds 1024 keys, room for 1024 different attackers in one demo; user ids are not reused, so a
player who reconnects counts again. A reader decodes a hit with
`unpack('S< S< S<', $data)`; see [Reading the data back](reading-demos.md#decoding-binary-records).

## Server settings: a stateful table

**Use case**: a demo should say under which settings it was played: time limit, win limit, class limits. Those values
are usually set once, long before the recording starts. A normal table would miss them.

What it shows:

- a [stateful table](records.md#stateful-tables), which starts every demo with the last value of every key,
- the cvar list read from a config file with `DemoAdd_LoadNameList`,
- the format version under `.version`, written once, because the state keeps it,
- values escaped with `DemoAdd_Escape`, following the [text record convention](stocks.md#text-records-with-several-fields).

```sourcepawn
#include <sourcemod>
#include <demo-add-stocks>

#pragma semicolon 1
#pragma newdecls required

public Plugin myinfo = {
	name = "Settings in demos",
	author = "Example",
	description = "Keeps the values of chosen cvars in every SourceTV demo",
	version = "1.0.0",
	url = ""
};

#define SETTINGS_FORMAT 1
#define SETTINGS_LIST "configs/settings-in-demos.txt"
#define SETTINGS_MAX_CVARS 64

DemoTable g_Settings;

public void OnPluginStart() {
	/* Stateful: every demo starts with the last value of every cvar. */
	g_Settings = DemoTable.Declare("settings/cvars", SETTINGS_MAX_CVARS + 1, true);
	DemoAdd_WriteVersion(g_Settings, SETTINGS_FORMAT);

	ArrayList names = new ArrayList(ByteCountToCells(64));
	DemoAdd_LoadNameList(SETTINGS_LIST, names, SETTINGS_MAX_CVARS, true);
	for (int i = 0; i < names.Length; i++) {
		char name[64];
		names.GetString(i, name, sizeof(name));
		ConVar cvar = FindConVar(name);
		if (cvar == null) {
			LogError("%s names the unknown cvar \"%s\"", SETTINGS_LIST, name);
			continue;
		}
		WriteSetting(cvar);
		cvar.AddChangeHook(OnSettingChanged);
	}
	delete names;
}

void OnSettingChanged(ConVar cvar, const char[] oldValue, const char[] newValue) {
	WriteSetting(cvar);
}

void WriteSetting(ConVar cvar) {
	char name[64];
	cvar.GetName(name, sizeof(name));
	char value[256];
	cvar.GetString(value, sizeof(value));
	char escaped[512];
	DemoAdd_Escape(value, escaped, sizeof(escaped));
	g_Settings.WriteString(name, escaped);
}
```

The list `addons/sourcemod/configs/settings-in-demos.txt` names the cvars:

```
// Cvars every demo starts with
mp_timelimit
mp_winlimit
mp_tournament
tf_tournament_classlimit_scout
```

Every demo then starts with one record per listed cvar at tick 0, and has a new record whenever one of them changes
during the recording. The table is declared with one key more than the list may hold, for `.version`.

## Delayed director: camera events at the broadcast's tick

**Use case**: a caster watches the SourceTV broadcast, which runs `tv_delay` seconds behind the game, and decides whom
the camera follows. The demo should show the same camera work, at the moment the broadcast showed it.

What it shows:

- `DemoAddEvent` with an `hltv_chase` event at a tick in the past,
- converting `tv_delay` into demo ticks with `GetTickInterval()`,
- the event created with `force` and cancelled after adding.

```sourcepawn
#include <sourcemod>
#include <demo-add-data>

#pragma semicolon 1
#pragma newdecls required

public Plugin myinfo = {
	name = "Delayed director",
	author = "Example",
	description = "Puts camera decisions into the demo at the tick the broadcast showed",
	version = "1.0.0",
	url = ""
};

ConVar g_TvDelay;

public void OnPluginStart() {
	g_TvDelay = FindConVar("tv_delay");
	RegAdminCmd("sm_follow", Command_Follow, ADMFLAG_GENERIC, "sm_follow <#userid|name>: follow a player in the demo");
}

/* The demo tick the SourceTV broadcast shows right now: tv_delay seconds ago. */
int BroadcastTick() {
	int now = DemoGetRecordingTick();
	if (now == -1) {
		return -1;
	}
	int delayTicks = RoundToFloor(g_TvDelay.FloatValue / GetTickInterval());
	return now > delayTicks ? now - delayTicks : 0;
}

Action Command_Follow(int client, int args) {
	char pattern[64];
	GetCmdArg(1, pattern, sizeof(pattern));
	int target = FindTarget(client, pattern, false, false);
	if (target == -1) {
		return Plugin_Handled;
	}
	int tick = BroadcastTick();
	if (tick == -1) {
		ReplyToCommand(client, "SourceTV is not recording a demo.");
		return Plugin_Handled;
	}

	Event chase = CreateEvent("hltv_chase", true);
	chase.SetInt("target1", target);
	chase.SetInt("target2", 0);
	chase.SetInt("distance", 96);
	chase.SetInt("theta", 30);
	chase.SetInt("phi", 20);
	chase.SetInt("ineye", 1);
	DemoEventResult result = DemoAddEvent(chase, tick);
	chase.Cancel();

	if (result == DemoEvent_Added) {
		ReplyToCommand(client, "The demo follows %N from tick %d on.", target, tick);
	} else {
		ReplyToCommand(client, "The event was not added (result %d).", result);
	}
	return Plugin_Handled;
}
```

`sm_follow Alice` makes the demo's SourceTV camera follow the player named Alice, from the tick the broadcast was
showing when the command came. Viewers who play the demo with the SourceTV director in charge (`spec_autodirector 1`)
see the camera switch there. See [Game events](events.md) for the rules.

## Orbit camera: poses for a camera prop

**Use case**: after a great play, a director wants a camera to circle the player for the last few seconds, in the
demo. The server cannot move the camera into the past, but the demo can show it.

What it shows:

- `DemoSetEntityPose` for every tick of a path,
- a camera entity that exists before the ticks it gets poses for,
- `DemoGetRecordingTick()` as the newest tick a pose can have.

```sourcepawn
#include <sourcemod>
#include <sdktools>
#include <demo-add-data>

#pragma semicolon 1
#pragma newdecls required

public Plugin myinfo = {
	name = "Orbit camera",
	author = "Example",
	description = "Moves a camera prop around a point in the demo, after the fact",
	version = "1.0.0",
	url = ""
};

#define CAMERA_MODEL "models/items/ammopack_small.mdl"

int g_Camera = INVALID_ENT_REFERENCE;

public void OnPluginStart() {
	RegAdminCmd("sm_orbit", Command_Orbit, ADMFLAG_GENERIC, "sm_orbit <seconds>: circle the camera around you over the last seconds");
}

public void OnMapStart() {
	PrecacheModel(CAMERA_MODEL, true);
	g_Camera = INVALID_ENT_REFERENCE;
}

/* A still prop_dynamic that only the demo moves. It has to exist at the
 * ticks it gets poses for, so it is made when the map starts. */
public void OnConfigsExecuted() {
	int camera = CreateEntityByName("prop_dynamic_override");
	DispatchKeyValue(camera, "model", CAMERA_MODEL);
	DispatchKeyValue(camera, "solid", "0");
	DispatchSpawn(camera);
	g_Camera = EntIndexToEntRef(camera);
}

Action Command_Orbit(int client, int args) {
	int now = DemoGetRecordingTick();
	if (client == 0 || now == -1) {
		ReplyToCommand(client, "Needs a player and a running demo recording.");
		return Plugin_Handled;
	}
	int camera = EntRefToEntIndex(g_Camera);
	if (camera == INVALID_ENT_REFERENCE) {
		ReplyToCommand(client, "The camera is gone.");
		return Plugin_Handled;
	}
	float center[3];
	GetClientAbsOrigin(client, center);

	int ticks = RoundToFloor(GetCmdArgFloat(1) / GetTickInterval());
	int first = now > ticks ? now - ticks : 0;
	float origin[3];
	float angles[3];
	for (int tick = first; tick <= now; tick++) {
		/* One turn every ten seconds, 256 units out, looking at the center. */
		float turn = float(tick) * GetTickInterval() / 10.0 * 2.0 * FLOAT_PI;
		origin[0] = center[0] + 256.0 * Cosine(turn);
		origin[1] = center[1] + 256.0 * Sine(turn);
		origin[2] = center[2] + 64.0;
		angles[0] = 10.0;
		angles[1] = RadToDeg(turn) + 180.0;
		angles[2] = 0.0;
		DemoSetEntityPose(camera, tick, origin, angles);
	}
	ReplyToCommand(client, "Set %d poses of entity %d.", now - first + 1, camera);
	return Plugin_Handled;
}
```

`sm_orbit 5` circles the camera around the spot where the player stands now, over the last five seconds. The camera is a `prop_dynamic`, which
has the properties a pose needs; a player could not be posed. See [Entity poses](poses.md).

## Match recorder: waiting for the rewrite

**Use case**: a match server records each match and hands the finished demo over to an upload job, here by moving it
into `demos/finished/`. When other plugins add events or poses, the demo is only final after the rewrite. Moving it
earlier would break the rewrite.

What it shows:

- remembering the demo's path in the form the extension uses (`demos/<name>.dem`),
- asking `DemoIsRewritePending` one frame after `OnDemoRecordingStopped`,
- waiting for `OnDemoRewritten` when the demo is pending.

```sourcepawn
#include <sourcemod>
#include <demo-add-data>

#pragma semicolon 1
#pragma newdecls required

public Plugin myinfo = {
	name = "Match recorder",
	author = "Example",
	description = "Records matches and moves each finished demo into demos/finished/",
	version = "1.0.0",
	url = ""
};

/* The demo this plugin records, as the extension names it: relative to the
 * game directory, with ".dem". Empty while it records none. */
char g_Recording[PLATFORM_MAX_PATH];
/* A stopped demo that waits for its rewrite. One is enough while matches
 * are recorded one after another. */
char g_Waiting[PLATFORM_MAX_PATH];

public void OnPluginStart() {
	RegAdminCmd("sm_matchrecord", Command_Record, ADMFLAG_GENERIC, "Starts recording a match demo");
	RegAdminCmd("sm_matchstop", Command_Stop, ADMFLAG_GENERIC, "Stops the match demo");
}

Action Command_Record(int client, int args) {
	char name[64];
	FormatTime(name, sizeof(name), "match-%Y%m%d-%H%M%S");
	/* tv_record adds ".dem"; the extension knows the demo by that name. */
	Format(g_Recording, sizeof(g_Recording), "demos/%s.dem", name);
	ServerCommand("tv_record demos/%s", name);
	return Plugin_Handled;
}

Action Command_Stop(int client, int args) {
	ServerCommand("tv_stoprecord");
	return Plugin_Handled;
}

public void OnDemoRecordingStopped() {
	if (g_Recording[0] == '\0') {
		return;
	}
	/* Plugins may still add events and poses here: whether the demo is
	 * rewritten is known from the next frame on. */
	DataPack pack = new DataPack();
	pack.WriteString(g_Recording);
	g_Recording[0] = '\0';
	RequestFrame(Frame_AfterStop, pack);
}

void Frame_AfterStop(DataPack pack) {
	pack.Reset();
	char path[PLATFORM_MAX_PATH];
	pack.ReadString(path, sizeof(path));
	delete pack;

	if (DemoIsRewritePending(path)) {
		strcopy(g_Waiting, sizeof(g_Waiting), path);
		return;
	}
	HandOff(path);
}

public void OnDemoRewritten(const char[] path, bool success) {
	if (!StrEqual(path, g_Waiting)) {
		return;
	}
	g_Waiting[0] = '\0';
	if (!success) {
		LogError("%s was not rewritten; it is handed off without its events and poses", path);
	}
	HandOff(path);
}

void HandOff(const char[] path) {
	char finished[PLATFORM_MAX_PATH];
	strcopy(finished, sizeof(finished), path);
	ReplaceStringEx(finished, sizeof(finished), "demos/", "demos/finished/");
	CreateDirectory("demos/finished", 0o755);
	if (!RenameFile(finished, path)) {
		LogError("Cannot move %s to %s", path, finished);
	}
}
```

The time stamp in the file name gives every recording its own file. That matters: a recording started on the file of a
pending rewrite drops the rewrite, and the file then belongs to the new recording. See
[Rewrites and demo files](rewrites.md).
