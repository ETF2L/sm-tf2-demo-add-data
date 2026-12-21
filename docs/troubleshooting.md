# Troubleshooting

This page lists the messages of the extension, what they mean and what to do. Search it for the text you see.

- [Where to look](#where-to-look)
- [The extension does not load](#the-extension-does-not-load)
- [Native errors](#native-errors)
- [Error log messages during a recording](#error-log-messages-during-a-recording)
- [Rewrite messages](#rewrite-messages)
- [Common problems](#common-problems)

In the messages below, `DEMO` stands for a demo's path, `x` and `k` for names, `n` and `m` for numbers, and `(x, y, z)`
for a vector.

## Where to look

- **Native errors** stop the plugin's callback. SourceMod writes them to its error log with the plugin's name and a
  stack trace.
- **Log messages** of the extension go to SourceMod's error log, `addons/sourcemod/logs/errors_<date>.log`, and start
  with `[DEMODATA]`. One message, about the poses of a rewritten demo, is informational and goes to the normal log,
  `addons/sourcemod/logs/L<date>.log`.
- **Return values** of the natives tell you about records, events and poses that were not taken, without logging most
  of them. Check them in your plugin.

## The extension does not load

`sm exts list` shows the extension with an error, or plugins that need it fail with a missing extension.

### gamedata demo-add-data.games: ...

The gamedata file `addons/sourcemod/gamedata/demo-add-data.games.txt` is missing or cannot be read. Install it from the
release archive.

### CHLTVDemoRecorder::GetDemoFile not found (gamedata demo-add-data.games)

Also with `CHLTVDemoRecorder::GetRecordingTick`, `CDemoFile::WriteCmdInfo`, `CDemoFile::WriteSequenceInfo` or
`CDemoFile::WriteRawData`. The extension found no engine function of that name. Either the server is not a TF2
server, or a game update changed the engine. On Windows, where the gamedata finds functions by their bytes, updates
break it more often than on Linux. Check for a newer release of the extension, or for a newer
`demo-add-data.games.txt` in the repository.

### cannot detour CHLTVDemoRecorder::StartRecording (gamedata demo-add-data.games)

Also with `CDemoFile::WriteCmdHeader`. As above: the engine function was not found, or could not be hooked.

### Could not find interface: ...

Metamod:Source could not find an engine interface the extension needs (the string table container or the game event
manager). The server's engine does not match; check that this is a TF2 server and that Metamod:Source is current.

### SourceMod's GameEvent handle type is missing

The SourceMod installation is incomplete or too old. Use SourceMod 1.12.

### cannot create the DemoTable handle type (error n)

Also with `DemoRecord`. SourceMod refused to create the extension's handle types. This should not happen on a working
SourceMod; restart the server.

## Native errors

These stop the plugin's callback. They point to a bug in the calling plugin.

### The table name "x" is empty

Also: `is longer than 255 bytes`, `is not valid UTF-8`, `contains a zero byte`, `starts with a colon`. The name passed
to `DemoTable.Declare` breaks the [naming rules](records.md#table-names).

### The key "x" is empty

Also: `is longer than 255 bytes`, `is not valid UTF-8`, `contains a zero byte`. The key passed to `Write` or
`WriteString` breaks the [key rules](records.md#keys). Keys built from player input or config files need checking;
[`DemoAdd_FitKey`](stocks.md#keys-longer-than-255-bytes) shortens long ones.

### maxKeys must be 1 to 32768, not n

`DemoTable.Declare` got a `maxKeys` outside the allowed range.

### The table "x" is already declared

Another table of that name exists, declared by this or another plugin. Names are compared in lower case, so `Hits` and
`hits` collide. A plugin that declares its tables outside `OnPluginStart` may declare them twice; close the old handle
first, or declare once.

### The engine has a string table "x"

The name is taken by one of the engine's string tables, such as `userinfo`. Use the `<plugin>/<table>` naming
convention.

### Client n is not connected

`WriteForClient` or `WriteStringForClient` got a client index that is not connected. Check `IsClientConnected` first.

### A record holds at most 16383 bytes, not n

`WriteString` or `WriteStringForClient` got a value longer than 16383 bytes. Split the value, or cut it with
[`DemoAdd_Utf8Length`](stocks.md#cutting-text-between-utf-8-characters).

### A record holds at most 16383 bytes

A `PutU8`, `PutU16`, `PutU32` or `PutF32` would make the `DemoRecord` longer than 16383 bytes. Usually a missing
`Reset()` before building the next record.

### Could not create a handle for the table "x"

Also `Could not create a handle for a record`. SourceMod refused a new handle, usually because the plugin leaks handles
and has reached SourceMod's limit. Create tables and `DemoRecord`s once, not per write.

### Invalid DemoTable handle ...

Also `Invalid DemoRecord handle` and `Invalid Event handle`. The handle is closed, was never created, or belongs to
another type.

### The event "x" cannot be serialized

The engine could not serialize the event for `DemoAddEvent`. Make sure the event was created with `CreateEvent` and
that the game knows it.

### Entity index n is not in [0, 2048)

`DemoSetEntityPose` or `DemoSetEntityOrigin` got an entity index outside the range of edict indexes. Pass an entity
index, not an entity reference: convert references with `EntRefToEntIndex`.

### The origin (x, y, z) has a value that is not finite or beyond 16384

An origin coordinate is NaN, infinite, or outside the map's coordinate range.

### The angles (x, y, z) has a value that is not finite or of magnitude 11796480 or more

An angle is NaN, infinite or extremely large. Keep angles in the usual range of -360 to 360 degrees.

## Error log messages during a recording

### The engine has string tables of these names on this map, they are not in this demo: "x", ...

A declared table has the same name as a string table the engine has on the current map. The table is left out of this
demo. Rename the table.

### A demo holds 32 string tables and the engine has n; these tables, declared last, are not in this demo: "x", ...

There was no room for these tables in the demo, because they were declared last. Writes to them return
`DemoWrite_NotInDemo`. Combine the data of several tables into one and tell it apart by key; see
[Records: Limits](records.md#limits).

### The table "x" already has its n keys, no room for "k" (logged once per table and recording)

A write used a new key, and the table has used all its keys in this demo, or in its state for a stateful table. The
record is dropped and the write returns `DemoWrite_NoRoomForKey`. Declare the table with a larger `maxKeys`, or use
fewer different keys.

### The table "x" already has its n keys in this demo, "k" is kept in its state for the next demo (logged once per table and recording)

A write to a stateful table used a new key. The table's state took the value, but the demo being recorded has used all
its keys, also those of keys removed from the state since its start. The write returns `DemoWrite_StateOnly`; the value
is missing from this demo and in the next one. Declare the table with a larger `maxKeys`.

### The recording already has 65536 events, further ones are dropped (logged once per recording)

The recording reached the event limit. `DemoAddEvent` returns `DemoEvent_TooMany` from now on.

### The recording already has 1048576 poses, further ones are dropped (logged once per recording)

The recording reached the pose limit. `DemoSetEntityPose` returns `DemoPose_TooMany` for new entity and tick
combinations from now on.

### The demo DEMO is not rewritten, its n events and m poses are lost: the extension unloaded during its recording

The extension was unloaded, or the server shut down, while the demo was being recorded. The demo itself is complete,
without the events and poses.

## Rewrite messages

### The demo DEMO stays as it was, its events and poses are not in it: ...

The rewrite failed. The text after the colon says why. The demo is unchanged and complete, but without the events and
poses. `OnDemoRewritten` reports false. Common reasons:

| Reason                                                                                                            | Cause                                                                                                                                          |
|-------------------------------------------------------------------------------------------------------------------|------------------------------------------------------------------------------------------------------------------------------------------------|
| `cannot open <path>: ...`                                                                                         | The demo was moved or deleted before the rewrite. Wait for `OnDemoRewritten`; see [Rewrites](rewrites.md#waiting-for-a-demo-to-be-final).      |
| `cannot create <path>.rewrite.tmp: ...`                                                                           | The server may not write into the demo's directory.                                                                                            |
| `cannot write ...`, `cannot sync ...`, `cannot close ...`                                                         | The disk is full or failing.                                                                                                                   |
| `cannot stat ...`, `cannot set the mode of ...`                                                                   | The file system refused access to the demo or the temp file.                                                                                   |
| `the demo ... is too large to be read`                                                                            | The demo does not fit into memory on this architecture.                                                                                        |
| `cannot replace <path>: ...`                                                                                      | The rename onto the demo failed. On Windows also: another program held a file open for over 5 seconds.                                         |
| `the demo ... got shorter while it was read`                                                                      | Something changed the file during the rewrite.                                                                                                 |
| `the rewrite failed: ...`                                                                                         | An unexpected error, such as running out of memory for a very long demo (`the rewrite failed: an unknown error` when there is no description). |
| `cannot read ...`                                                                                                 | Reading the demo failed.                                                                                                                       |
| `the extension unloaded before its rewrite`                                                                       | The extension unloaded, or the server shut down, while the rewrite was waiting. `OnDemoRewritten` is not called.                               |
| `the demo has no stop frame`, `a frame ... is cut off at byte n`, `unknown demo command n at byte n`, and similar | The demo file is not a complete SourceTV demo, for example because it was cut off.                                                             |
| `the demo has no sync tick, or no signon or packet frame before its stop, to put the events behind`               | The demo ended before any frame that events could follow.                                                                                      |

### The demo DEMO is not rewritten, its events and poses are lost: a new recording reuses the file

A recording was started on the same file before the rewrite was done. The new recording emptied the file, so the old
demo is gone. `OnDemoRewritten` reports false, and the file now holds the new recording. Give every recording its own
file name.

### The poses are not in the demo DEMO (its events are): ...

The events went in, but the poses could not be written. `OnDemoRewritten` reports true.

The most common reason is a pose
for an entity whose class lacks `m_vecOrigin`, `m_angRotation` or `m_flSimulationTime`, such as a player. One such pose
leaves out all poses of the demo. See [Which entities can be posed](poses.md#which-entities-can-be-posed).

### The demo DEMO is rewritten, but not reported to plugins: the extension unloaded

The extension unloaded, or the server shut down, while the demo was being rewritten. The rewrite was finished, the demo
has its events and poses, but `OnDemoRewritten` was not called for it. Lines on its poses or its sync may follow.

### The demo DEMO is rewritten, but the rewrite may not survive a crash: ...

The demo was rewritten, but flushing its directory to disk failed (`cannot open the directory ...` or
`cannot sync the directory ...`). The demo is fine unless the machine crashes soon. Only on Linux: on Windows the rename
itself is written through to the disk.

### The demo DEMO has its poses: n put in, n on ticks without entity frames, n of entities missing at their tick, n hand-backs

Informational, in the normal SourceMod log. It counts what became of the poses:

- **put in**: poses that are in the demo.
- **on ticks without entity frames**: poses at ticks at which SourceTV wrote no entity frame, skipped. Normal when
  `tv_snapshotrate` is below the tick rate.
- **of entities missing at their tick**: the entity did not exist at that tick. See [Which ticks show a pose](poses.md#which-ticks-show-a-pose).
- **hand-backs**: entity frames after a pose that give the entity its recorded values back.

## Common problems

### My table is not in the demo

- Was it declared before the recording started? Tables declared during a recording appear in the next demo. Check
  `table.InDemo`.
- Was the plugin reloaded during the recording? Its tables are new then, and not in the running demo.
- Is there room? Look for "A demo holds 32 string tables" in the error log.
- Was the extension loaded during the recording? Then it stays out of that recording entirely.

### My writes return DemoWrite_NotRecording although SourceTV records

The extension was loaded after the recording started, typically because the first plugin that uses it was loaded
then. It takes part from the next recording on. Load your plugins at server start, before recording.

Also check that the server is not hibernating: an empty TF2 server records nothing while it sleeps
(`tf_allow_server_hibernation 0` prevents that).

### My events or poses are not in the demo

- Did the rewrite succeed? Look for `OnDemoRewritten` with `success` true, or for a rewrite message in the error log.
- Did you look at the demo before the rewrite was done? Wait for `OnDemoRewritten`.
- Did another plugin upload or move the demo before the rewrite? See [Rewrites and demo files](rewrites.md).
- Camera events only change the view for viewers with `spec_autodirector 1`.

### Only some of my poses show

Poses only show on ticks with entity frames, and only while the entity exists. See the counts in the log line
"The demo ... has its poses" and [Which ticks show a pose](poses.md#which-ticks-show-a-pose).

### The demo parser shows only one value per key

The parser shows the table as it is at the end. Every record is an update of the entry; handle each update as it comes.
See [Reading the data back](reading-demos.md#read-the-updates-not-the-final-table).

### OnDemoRewritten is never called

It is only called for demos that had events or poses. Check `DemoIsRewritePending` one frame after
`OnDemoRecordingStopped`; if it is false, the demo is final already.
