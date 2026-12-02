# tf2-demo-add-data

The `demoadddata` SourceMod extension lets your plugins add their own data to the SourceTV demo the server is
recording. Anyone who reads the demo later finds it there, next to everything the engine recorded. Players and
spectators on the server never see it.

A plugin can add three kinds of data:

- **Records**: a key and a value, stored in a table of your own. The demo keeps the tick each one was written at.
- **Game events**, such as `hltv_chase`, at a tick that has already passed.
- **Entity poses** (position and angles) at ticks that have already passed.

Events and poses are useful when you decide something later than the moment it belongs to. For example, a SourceTV
director plans the broadcast `tv_delay` seconds behind the game, but its camera moves belong at the tick the
spectators saw.

## Interface

```sourcepawn
methodmap DemoTable < Handle {
	public static native DemoTable Declare(const char[] name, int maxKeys = 64, bool stateful = false);
	property bool InDemo { public native get(); }
	public native DemoWriteResult Write(const char[] key, DemoRecord record);
	public native DemoWriteResult WriteString(const char[] key, const char[] value);
	public native DemoWriteResult WriteForClient(int client, DemoRecord record);
	public native DemoWriteResult WriteStringForClient(int client, const char[] value);
}
methodmap DemoRecord < Handle {     // PutU8, PutU16, PutU32, PutF32, Length, Reset
	public native DemoRecord();
}
native bool DemoIsRecording();
native int DemoGetRecordingTick();
native DemoEventResult DemoAddEvent(Event event, int demoTick);
native DemoPoseResult DemoSetEntityPose(int entity, int demoTick, const float origin[3], const float angles[3]);
native DemoPoseResult DemoSetEntityOrigin(int entity, int demoTick, const float origin[3]);
native bool DemoIsRewritePending(const char[] path);
forward void OnDemoRecordingStarted();
forward void OnDemoRecordingStopped();
forward void OnDemoRewritten(const char[] path, bool success);
```

`scripting/include/demo-add-data.inc` documents every native and return value.

## Writing records

Declare your tables in `OnPluginStart`, then write to them whenever something happens:

```sourcepawn
#include <demo-add-data>

DemoTable g_Hits;
DemoRecord g_Record;

public void OnPluginStart() {
	g_Hits = DemoTable.Declare("airshots/hits");
	g_Record = new DemoRecord();
}

void OnAirshot(int client, float damage) {
	g_Record.Reset();
	g_Record.PutF32(damage);
	g_Hits.WriteForClient(client, g_Record);
}
```

Things to know:

- Name your tables `<plugin>/<table>`.
- A table is only in demos whose recording starts after you declared it. A table declared during a recording shows
  up in the next demo.
- A value is up to 16383 bytes: text, or numbers put together with a `DemoRecord`.
- `WriteForClient` uses the client's user id as the key.
- Names and keys are stored in lower case and must be UTF-8.
- A table takes `maxKeys` different keys per demo. Writing a new key beyond that returns `DemoWrite_NoRoomForKey`.
- While nothing is recorded, writes return `DemoWrite_NotRecording` and the record is dropped.
- A **stateful** table remembers the last value of each key, even while nothing is recorded, and writes all of them
  at the start of every demo. Writing an empty value removes a key.

## Adding events and poses

```sourcepawn
Event event = CreateEvent("hltv_chase", true);
event.SetInt("target1", client);
DemoAddEvent(event, demoTick);
event.Cancel();

DemoSetEntityPose(camera, demoTick, origin, angles);
```

- `demoTick` can be any tick from 0 up to `DemoGetRecordingTick()`, which returns -1 while nothing is recorded.
- You can add events and poses until the end of `OnDemoRecordingStopped`.
- They go into the demo after the recording has stopped: the extension rewrites the demo file in the background.
  `OnDemoRewritten` tells you when that is done. Whether a demo gets rewritten is only known after
  `OnDemoRecordingStopped` has returned, because plugins can still add events there. If your plugin uploads, moves or
  deletes demos, check `DemoIsRewritePending` from the next frame on (`RequestFrame`), and while it returns true, wait
  for `OnDemoRewritten`.
- If a demo cannot be rewritten, it stays as it was and SourceMod's error log says why. This includes rewrites still
  pending when the extension unloads or the server quits. A recording running then loses its events and poses, and
  the error log names its demo.
- Starting a recording on a file whose rewrite is pending drops that rewrite: the new recording empties the file, the
  events and poses are lost and `OnDemoRewritten` reports false.
- Poses only work for entities like `prop_dynamic`, which have `m_vecOrigin`, `m_angRotation` and
  `m_flSimulationTime`. Players don't. One pose of an entity without them leaves every pose out of that demo, also
  those of other plugins; the events still go in. A pose only shows on ticks where SourceTV recorded the entity.

## Limits

- A demo holds 32 string tables, and the engine uses about 20, so about 12 tables of your own fit. Tables declared
  last are left out, and the error log names them.
- A recording keeps up to 65536 events and 1048576 poses. An event can be up to 2047 bits long.

## Shared helpers

`scripting/include/demo-add-stocks.inc` has helpers for plugins built on the extension: text records with escaped
fields, a format version under the key `.version`, keys shortened without breaking UTF-8 characters, and name lists
read from config files.
