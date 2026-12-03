# API reference

Everything `demo-add-data.inc` declares, grouped by purpose. The guides explain the concepts: [Records](records.md),
[Game events](events.md), [Entity poses](poses.md), [Rewrites and demo files](rewrites.md). The helpers of
`demo-add-stocks.inc` are described in [Shared helpers](stocks.md).

"Native error" below means the native throws an error that stops the calling plugin's current callback and is logged
by SourceMod.

Contents:

- Tables: [DemoTable.Declare](#demotabledeclare), [DemoTable.InDemo](#demotableindemo)
- Records: [DemoTable.Write](#demotablewrite), [DemoTable.WriteString](#demotablewritestring),
  [DemoTable.WriteForClient](#demotablewriteforclient), [DemoTable.WriteStringForClient](#demotablewritestringforclient),
  [DemoWriteResult](#demowriteresult)
- Building values: [DemoRecord](#demorecord)
- Recording state: [DemoIsRecording](#demoisrecording), [DemoGetRecordingTick](#demogetrecordingtick),
  [DemoGetRecordingPath](#demogetrecordingpath), [OnDemoRecordingStarted](#ondemorecordingstarted), [OnDemoRecordingStopped](#ondemorecordingstopped)
- Events: [DemoAddEvent](#demoaddevent), [DemoEventResult](#demoeventresult)
- Poses: [DemoSetEntityPose](#demosetentitypose), [DemoSetEntityOrigin](#demosetentityorigin),
  [DemoPoseResult](#demoposeresult)
- Rewrites: [DemoIsRewritePending](#demoisrewritepending), [OnDemoRewritten](#ondemorewritten)
- [Constants](#constants)
- [Using the extension optionally](#using-the-extension-optionally)

## Tables

### DemoTable.Declare

```sourcepawn
public static native DemoTable Declare(const char[] name, int maxKeys = 64, bool stateful = false);
```

Declares a table and returns its handle. The name belongs to the calling plugin until the handle is closed (`delete`)
or the plugin unloads. The table stays declared across map changes. The table is in every demo whose recording starts from now on, if the demo has room for it.

| Parameter  | Description                                                                                                                               |
|------------|-------------------------------------------------------------------------------------------------------------------------------------------|
| `name`     | The table's name: 1 to 255 bytes of UTF-8, not starting with a colon, no zero byte. Stored in lower case. Convention: `<plugin>/<table>`. |
| `maxKeys`  | How many different keys the table holds in one demo: 1 to 32768. Rounded up to a power of two, at least 2.                                |
| `stateful` | Keep the last value of every key and write all of them at the start of every demo. An empty value removes a key.                          |

Native error: invalid name, `maxKeys` out of range, a table of that name is already declared, or the engine has a
string table of that name.

```sourcepawn
public void OnPluginStart() {
	g_Hits = DemoTable.Declare("hitlog/hits", 1024);
	g_Settings = DemoTable.Declare("settings/cvars", 64, true);
}
```

See [Records: Tables](records.md#tables).

### DemoTable.InDemo

```sourcepawn
property bool InDemo { public native get(); }
```

True when the demo being recorded has this table, so that writes to it can succeed. False while nothing is recorded,
and for a table declared after the recording started or left out for lack of room.

## Records

### DemoTable.Write

```sourcepawn
public native DemoWriteResult Write(const char[] key, DemoRecord record);
```

Writes a record with the bytes of `record` under `key`, at the current tick. The `DemoRecord` is not changed.

| Parameter | Description                                                        |
|-----------|--------------------------------------------------------------------|
| `key`     | 1 to 255 bytes of UTF-8 without a zero byte. Stored in lower case. |
| `record`  | The value. May be empty.                                           |

Returns a [DemoWriteResult](#demowriteresult). Native error: invalid table handle, invalid `DemoRecord` handle or
invalid key.

### DemoTable.WriteString

```sourcepawn
public native DemoWriteResult WriteString(const char[] key, const char[] value);
```

Writes a record whose value is the text of `value`, without its terminating zero byte. `value` can be up to 16383
bytes and may be empty.

Returns a [DemoWriteResult](#demowriteresult). Native error: as `Write`, or a value longer than 16383 bytes.

```sourcepawn
g_Notes.WriteString("note", "round 3 restarted after a crash");
```

### DemoTable.WriteForClient

```sourcepawn
public native DemoWriteResult WriteForClient(int client, DemoRecord record);
```

Writes a record keyed by the client's user id as decimal text, for example `"17"`. The demo's `userinfo` table has the
same user id for the player.

Returns a [DemoWriteResult](#demowriteresult). Native error: invalid handle, or a client that is not connected.

### DemoTable.WriteStringForClient

```sourcepawn
public native DemoWriteResult WriteStringForClient(int client, const char[] value);
```

Writes a text record keyed by the client's user id.

Returns a [DemoWriteResult](#demowriteresult). Native error: as `WriteForClient`, or a value longer than 16383 bytes.

### DemoWriteResult

What became of a record.

| Value                    | Number | Meaning                                                                                                                                                                   |
|--------------------------|--------|---------------------------------------------------------------------------------------------------------------------------------------------------------------------------|
| `DemoWrite_Written`      | 0      | The record is in the demo being recorded.                                                                                                                                 |
| `DemoWrite_NotRecording` | 1      | SourceTV records no demo, or one whose start the extension did not see because it was loaded during the recording. The record is dropped.                                 |
| `DemoWrite_NotInDemo`    | 2      | The demo being recorded does not have the table: declared after the recording started, or no room in the demo. The record is dropped.                                     |
| `DemoWrite_NoRoomForKey` | 3      | The key is new and the table already has `maxKeys` keys in this demo, or, for a stateful table, in its state. The record is dropped. Logged once per table and recording. |
| `DemoWrite_StateOnly`    | 4      | Only for a stateful table: the state took the record, but the key is new and the table already has `maxKeys` keys in this demo. The record is missing from this demo; the next demo starts with it. Logged once per table and recording. |

For a stateful table, `DemoWrite_NotRecording` and `DemoWrite_NotInDemo` still keep the value in the table's state, as
`DemoWrite_StateOnly` does; `DemoWrite_NoRoomForKey` does not. See [Stateful tables](records.md#stateful-tables).

## Building values

### DemoRecord

```sourcepawn
methodmap DemoRecord < Handle {
	public native DemoRecord();
	public native void Reset();
	public native void PutU8(int value);
	public native void PutU16(int value);
	public native void PutU32(int value);
	public native void PutF32(float value);
	property int Length { public native get(); }
}
```

A byte buffer for one record's value. Numbers are appended little-endian, the lowest byte first.

| Member          | Description                                                                 |
|-----------------|-----------------------------------------------------------------------------|
| `DemoRecord()`  | Creates an empty record. Close it with `delete` when you no longer need it. |
| `Reset()`       | Empties the record.                                                         |
| `PutU8(value)`  | Appends the lowest 8 bits of `value`.                                       |
| `PutU16(value)` | Appends the lowest 16 bits of `value`.                                      |
| `PutU32(value)` | Appends all 32 bits of `value`.                                             |
| `PutF32(value)` | Appends `value` as a 32-bit IEEE 754 float.                                 |
| `Length`        | The number of bytes in the record.                                          |

Negative values are appended as two's complement. Native error: a `Put` that would make the record longer than 16383
bytes, or an invalid handle.

```sourcepawn
g_Record.Reset();
g_Record.PutU8(1);
g_Record.PutU16(-2);
g_Record.PutU32(3);
g_Record.PutF32(0.5);
// g_Record.Length is 11; the bytes are 01 fe ff 03 00 00 00 00 00 00 3f
```

## Recording state

### DemoIsRecording

```sourcepawn
native bool DemoIsRecording();
```

True when SourceTV records a demo that takes records: one whose start the extension saw, from the moment the engine has
written the demo's start (its signon), right before `OnDemoRecordingStarted`. Already false during
`OnDemoRecordingStopped`, where events and poses are still accepted; check `DemoGetRecordingTick() != -1` for those. False while nothing is recorded and for a recording that started before the extension was
loaded.

### DemoGetRecordingTick

```sourcepawn
native int DemoGetRecordingTick();
```

The current demo tick of the recording that takes events and poses: the newest tick `DemoAddEvent`,
`DemoSetEntityPose` and `DemoSetEntityOrigin` accept. Valid from `OnDemoRecordingStarted` to the end of
`OnDemoRecordingStopped`. Returns -1 at all other times.

Demo ticks count from 0 at the start of the recording.

### DemoGetRecordingPath

```sourcepawn
native bool DemoGetRecordingPath(char[] buffer, int maxlength);
```

Copies the demo file of the recording that takes events and poses into `buffer`, in the form `DemoIsRewritePending` and
`OnDemoRewritten` use (see [The demo's path](rewrites.md#the-demos-path)). Valid when `DemoGetRecordingTick` is: from
`OnDemoRecordingStarted` to the end of `OnDemoRecordingStopped`. Returns false, with `buffer` emptied, at all other
times.

### OnDemoRecordingStarted

```sourcepawn
forward void OnDemoRecordingStarted();
```

Called when SourceTV has started recording a demo and records can be written into it. The tables declared before the
start are in the demo, and the stateful ones have written their values. Records written here are at demo tick 0.

The forward runs inside the engine's start of the recording, with `tv_autorecord` even before the map's configs have
run. Do not start or stop a recording from it.

### OnDemoRecordingStopped

```sourcepawn
forward void OnDemoRecordingStopped();
```

Called when the recording stops, after its last records were written. Records written from here on are dropped.
Events and poses are still accepted during this forward; it is the last chance to add them.

Whether the demo will be rewritten is decided after the forward has returned. Check
[DemoIsRewritePending](#demoisrewritepending) from the next frame on.

## Events

### DemoAddEvent

```sourcepawn
native DemoEventResult DemoAddEvent(Event event, int demoTick);
```

Puts a game event into the demo being recorded, at a demo tick that has passed or the current one. It goes in when the
recording has stopped, right after the engine's frames of that tick. Several events of one tick keep the order they
were added in.

| Parameter  | Description                                                                                                                  |
|------------|------------------------------------------------------------------------------------------------------------------------------|
| `event`    | An event of `CreateEvent`. It is copied and stays the plugin's: `Cancel()` it, or `Fire()` it if the game should get it too. |
| `demoTick` | 0 to `DemoGetRecordingTick()`.                                                                                               |

Returns a [DemoEventResult](#demoeventresult). Native error: invalid event handle, or an event the engine cannot
serialize.

```sourcepawn
Event chase = CreateEvent("hltv_chase", true);
chase.SetInt("target1", client);
chase.SetInt("ineye", 1);
DemoAddEvent(chase, demoTick);
chase.Cancel();
```

See [Game events](events.md).

### DemoEventResult

| Value                      | Number | Meaning                                                                                                                                    |
|----------------------------|--------|--------------------------------------------------------------------------------------------------------------------------------------------|
| `DemoEvent_Added`          | 0      | The event goes into the demo when the recording has stopped.                                                                               |
| `DemoEvent_NotRecording`   | 1      | No recording takes events: SourceTV records no demo, the extension did not see the recording's start, or `OnDemoRecordingStopped` is over. |
| `DemoEvent_TickOutOfRange` | 2      | The tick is before 0 or after the recording's current demo tick.                                                                           |
| `DemoEvent_TooMany`        | 3      | The recording already has 65536 events. Logged once per recording.                                                                         |
| `DemoEvent_TooLong`        | 4      | The serialized event is longer than 2047 bits.                                                                                             |

## Poses

### DemoSetEntityPose

```sourcepawn
native DemoPoseResult DemoSetEntityPose(int entity, int demoTick, const float origin[3], const float angles[3]);
```

Puts the entity at `origin` with `angles` at a demo tick that has passed or the current one, with the simulation time
of the entity frame at that tick. It goes in when the recording has stopped. A second pose of the same entity and tick replaces the
first.

The entity's class must have `m_vecOrigin`, `m_angRotation` and `m_flSimulationTime`, as `prop_dynamic` has; players
do not. A pose of an entity without them leaves every pose of the demo out, of all plugins.

| Parameter  | Description                                                                  |
|------------|------------------------------------------------------------------------------|
| `entity`   | The entity index, 0 to 2047.                                                 |
| `demoTick` | 0 to `DemoGetRecordingTick()`.                                               |
| `origin`   | The position. Each coordinate finite and of magnitude at most 16384.         |
| `angles`   | Pitch, yaw and roll in degrees. Each finite and of magnitude below 11796480. |

Returns a [DemoPoseResult](#demoposeresult). Native error: an entity index, origin or angles out of range.

See [Entity poses](poses.md) for which ticks show a pose.

### DemoSetEntityOrigin

```sourcepawn
native DemoPoseResult DemoSetEntityOrigin(int entity, int demoTick, const float origin[3]);
```

As `DemoSetEntityPose`, but only the origin is set; the entity keeps the angles the demo recorded.

### DemoPoseResult

| Value                     | Number | Meaning                                                                                                       |
|---------------------------|--------|---------------------------------------------------------------------------------------------------------------|
| `DemoPose_Set`            | 0      | The pose goes into the demo when the recording has stopped.                                                   |
| `DemoPose_NotRecording`   | 1      | As `DemoEvent_NotRecording`.                                                                                  |
| `DemoPose_TickOutOfRange` | 2      | The tick is before 0 or after the recording's current demo tick.                                              |
| `DemoPose_TooMany`        | 3      | The recording already has 1048576 poses and this one is for a new entity and tick. Logged once per recording. |

## Rewrites

### DemoIsRewritePending

```sourcepawn
native bool DemoIsRewritePending(const char[] path);
```

True while the demo at `path` waits to be rewritten with its events and poses: from the stop of its recording, once
`OnDemoRecordingStopped` has returned, until `OnDemoRewritten` was called for it. A demo of a recording without events
and poses is never pending. During `OnDemoRecordingStopped` it is false, also for a demo that will be rewritten.

`path` is the file name the recording was started with, relative to the game directory. `tv_record` adds `.dem` when
the name has none: `tv_record demos/match` records `demos/match.dem`. The comparison is exact.

See [Rewrites and demo files](rewrites.md#waiting-for-a-demo-to-be-final).

### OnDemoRewritten

```sourcepawn
forward void OnDemoRewritten(const char[] path, bool success);
```

Called on a game frame when the rewrite of a stopped demo is over.

| Parameter | Description                                                                                                        |
|-----------|--------------------------------------------------------------------------------------------------------------------|
| `path`    | The demo, in the form `DemoIsRewritePending` takes.                                                                |
| `success` | True when the demo was rewritten. False when the demo stays as it was, or when a new recording has taken its file. |

Not called for demos that were never pending, and not for rewrites that are still pending when the extension unloads
(a rewrite running at that moment is finished, but not reported; the log names it).

## Constants

| Constant              | Value   | Meaning                                                                                                    |
|-----------------------|---------|------------------------------------------------------------------------------------------------------------|
| `DEMO_TABLE_MAX_DATA` | 16383   | The most bytes one record's value holds.                                                                   |
| `DEMO_TABLE_MAX_NAME` | 255     | The most bytes a table name or key has.                                                                    |
| `DEMO_TABLE_MAX_KEYS` | 32768   | The highest `maxKeys` of a table.                                                                          |
| `DEMO_MAX_EVENTS`     | 65536   | The most events one recording keeps.                                                                       |
| `DEMO_MAX_POSES`      | 1048576 | The most poses one recording keeps; a pose replacing one of the same entity and tick does not count again. |

## Using the extension optionally

By default a plugin that includes `demo-add-data.inc` requires the extension: it fails to load without it. To make the
extension optional, undefine `REQUIRE_EXTENSIONS` before the include, and check whether the extension is there before
calling a native:

```sourcepawn
#undef REQUIRE_EXTENSIONS
#include <demo-add-data>
#define REQUIRE_EXTENSIONS

bool g_HasDemoData;

public void OnAllPluginsLoaded() {
	g_HasDemoData = LibraryExists("demoadddata");
}

public void OnLibraryAdded(const char[] name) {
	if (StrEqual(name, "demoadddata")) {
		g_HasDemoData = true;
	}
}

public void OnLibraryRemoved(const char[] name) {
	if (StrEqual(name, "demoadddata")) {
		g_HasDemoData = false;
	}
}
```

The extension registers the library name `demoadddata`. Calling one of its natives while it is not loaded is a native
error.
