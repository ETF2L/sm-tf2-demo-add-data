# Records

Records are the main way to put your plugin's data into a demo. A record is a key and a value, written into a table
your plugin declared, at the tick the plugin writes it. Use records for anything your plugin knows while the game runs:
hits, inputs, settings, round results, votes.

This page covers:

- [Tables](#tables): declaring them, naming them, and when they are in a demo
- [Writing records](#writing-records): text values, keys, and what the result means
- [Binary values with DemoRecord](#binary-values-with-demorecord)
- [Records per player](#records-per-player)
- [Stateful tables](#stateful-tables): values that every demo starts with
- [Timing](#timing): which tick a record gets
- [Limits](#limits)

## Tables

### Declaring a table

A table groups the records of one kind of data. A reader finds them in the demo under the table's name.

```sourcepawn
DemoTable g_Kills;

public void OnPluginStart() {
	g_Kills = DemoTable.Declare("killfeed/kills");
}
```

`DemoTable.Declare(name, maxKeys = 64, stateful = false)` returns a handle to the table. Declare your tables in
`OnPluginStart`. Each table becomes a string table of its own in every demo whose recording starts after the
declaration.

Declaring fails with a native error when:

- the name is invalid (see [Table names](#table-names)),
- `maxKeys` is not between 1 and 32768,
- another table of that name is declared, by your plugin or any other, or
- the engine already has a string table of that name, such as `userinfo`.

### Table names

Name your tables `<plugin>/<table>`, for example `inputs/commands` or `hitlog/hits`. The plugin part keeps names of
different plugins apart.

A table name is 1 to 255 bytes of UTF-8. It must not start with a colon and must not contain a zero byte. The extension
stores names in lower case, because the game client compares table names without regard to case. Only the ASCII letters
`A` to `Z` are folded; other characters are stored as they are.

So `DemoTable.Declare("HitLog/Hits")` declares the table `hitlog/hits`, and a later `DemoTable.Declare("hitlog/hits")`
fails because the name is taken.

### maxKeys: how many keys a table holds

`maxKeys` is the number of different keys the table can hold in one demo. The extension rounds it up to a power of two,
and to at least 2. So `maxKeys = 100` gives a table of 128 keys.

Choose it to fit your data. A smaller limit makes every record a little smaller in the demo, because the key's index is
stored with fewer bits. Once a demo has used up the table's keys, writing a new key returns `DemoWrite_NoRoomForKey` and
the record is dropped. Keys that are already in the demo can still be written as often as you like.

The count starts again with every demo.

### When a table is in a demo

A demo gets the tables that were declared when its recording started, in the order they were declared. This has a few
consequences:

- A table declared during a recording is **not** in that demo. Writing to it returns `DemoWrite_NotInDemo`. It is in the
  next demo.
- A plugin that is reloaded during a recording declares its tables again, so they are new tables. They are not in the
  running demo either, and the records the plugin writes until the next recording are dropped (a stateful table still
  keeps them in its state).
- A declared table stays declared across map changes and goes into every following demo. Declare it once, in
  `OnPluginStart`, not in `OnMapStart`.
- A demo holds at most 32 string tables, and the engine uses about 20 of them. The first plugin tables to be declared
  get the remaining slots; tables declared later are left out of that demo and the error log names them. See
  [Limits](#limits).

`table.InDemo` tells you whether the demo being recorded has the table:

```sourcepawn
if (!g_Kills.InDemo) {
	LogMessage("killfeed/kills is not in this demo; it starts with the next one");
}
```

### Closing a table

Closing the handle (`delete g_Kills;`) or unloading the plugin frees the table's name. The table stays in the demo being
recorded, but nothing can write to it anymore.

## Writing records

### Text values

```sourcepawn
g_Kills.WriteString("last", "scout killed soldier with scattergun");
```

`WriteString(key, value)` writes the text without its terminating zero byte. The value can be up to 16383 bytes. For
values with several fields, the [shared helpers](stocks.md) define a format: fields separated by tabs, with tabs,
newlines, carriage returns and backslashes escaped.

### Keys

A key is 1 to 255 bytes of UTF-8 without a zero byte. Like table names, keys are stored in lower case: `Write("Round", ...)`
and `Write("round", ...)` write the same key.

A key that breaks these rules is a native error. It stops your callback, so check keys that come from players or config
files before you use them, or use [`DemoAdd_FitKey`](stocks.md#keys-longer-than-255-bytes) for long ones.

The same key can be written any number of times. Every record is kept, even several records of the same key in the
same tick, in the order they were written. A reader of the demo sees each of them as an update of that key's entry. See
[Reading the data back](reading-demos.md).

### Empty values

An empty value is a valid record:

```sourcepawn
g_Kills.WriteString("round-start", "");
```

It is in the demo as an entry update without data. In a [stateful table](#stateful-tables) an empty value also removes
the key from the table's state.

### What the result means

Every write returns a `DemoWriteResult`:

| Result                   | Meaning                                                                                                                                              | Record kept? |
|--------------------------|------------------------------------------------------------------------------------------------------------------------------------------------------|--------------|
| `DemoWrite_Written`      | The record is in the demo being recorded.                                                                                                            | Yes          |
| `DemoWrite_NotRecording` | SourceTV is not recording, or the extension was loaded during the running recording and stays out of it.                                             | No           |
| `DemoWrite_NotInDemo`    | The demo being recorded does not have this table: it was declared after the recording started, or the demo had no room for it.                       | No           |
| `DemoWrite_NoRoomForKey` | The key is new, and the table already has `maxKeys` keys in this demo (or, for a stateful table, in its state). Logged once per table and recording. | No           |
| `DemoWrite_StateOnly`    | Stateful tables only: the state took the value, but the key is new and the demo has used up its `maxKeys` keys. Logged once per table and recording. | No           |

A record that is not written is gone. The extension does not keep it for a later demo, except for the state of a
[stateful table](#stateful-tables).

Invalid input is not a result but a native error: an invalid key, a value longer than 16383 bytes, or an invalid table
handle.

To skip work while nothing is recorded, check `DemoIsRecording()` first:

```sourcepawn
public void OnGameFrame() {
	if (!DemoIsRecording()) {
		return;
	}
	// ... collect and write data
}
```

## Binary values with DemoRecord

Text is easy to read but large. For numbers, build the value with a `DemoRecord`:

```sourcepawn
DemoRecord g_Record;

public void OnPluginStart() {
	g_Kills = DemoTable.Declare("killfeed/kills");
	g_Record = new DemoRecord();
}

void WriteKill(int victimUserId, int weaponId, float distance) {
	g_Record.Reset();
	g_Record.PutU16(victimUserId);
	g_Record.PutU8(weaponId);
	g_Record.PutF32(distance);
	g_Kills.Write("kill", g_Record);
}
```

This record is 7 bytes: 2 for the user id, 1 for the weapon, 4 for the distance.

A `DemoRecord` is a byte buffer that you fill in order:

| Method          | Appends                                      | Bytes |
|-----------------|----------------------------------------------|-------|
| `PutU8(value)`  | the lowest 8 bits of `value`                 | 1     |
| `PutU16(value)` | the lowest 16 bits, little-endian            | 2     |
| `PutU32(value)` | all 32 bits, little-endian                   | 4     |
| `PutF32(value)` | a 32-bit IEEE 754 float, little-endian       | 4     |
| `Reset()`       | empties the record                           |       |
| `Length`        | (property) the number of bytes in the record |       |

Negative numbers are stored as two's complement. `PutU16(-2)` appends the bytes `fe ff`, and a reader that decodes them
as a signed 16-bit integer gets -2 back.

Create one `DemoRecord` in `OnPluginStart` and `Reset()` it before every record, rather than creating a new one each
time. `Write` copies the bytes and leaves the `DemoRecord` unchanged, so you can write the same record to several tables.
Appending beyond 16383 bytes is a native error.

Document the layout of your records for the people who read them, and keep a version with it. The
[hit log example](examples.md#hit-log-binary-records-per-player) writes a format number at the start of every demo.

## Records per player

`WriteForClient(client, record)` and `WriteStringForClient(client, value)` use the client's **user id** as the key,
written as a decimal number. The user id is the one the demo's own `userinfo` table has for that player, so a reader can
look up the player's name and SteamID from it.

```sourcepawn
public void OnClientSayCommand_Post(int client, const char[] command, const char[] text) {
	if (client != 0) {
		g_Chat.WriteStringForClient(client, text);
	}
}
```

The client must be connected; otherwise the call is a native error. Bots and SourceTV have user ids too.

User ids are not reused while the server runs, so a player who reconnects gets a new key. Give a table keyed by user id
enough keys for everyone who joins during one demo. The shared helpers define `DEMOADD_MAX_USERS` (1024) for this:

```sourcepawn
#include <demo-add-stocks>

g_Chat = DemoTable.Declare("chatlog/messages", DEMOADD_MAX_USERS);
```

## Stateful tables

Some values hold until they change: the map's settings, a cvar, the score. A normal table only has a value in the demos
that were recording when it was written. A demo that starts later does not know it.

A **stateful** table solves this. It keeps the last value of every key, even while nothing is recorded, and writes all
of them at the start of every demo, at demo tick 0:

```sourcepawn
DemoTable g_Settings;

public void OnPluginStart() {
	g_Settings = DemoTable.Declare("settings/cvars", 64, true);
	ConVar timelimit = FindConVar("mp_timelimit");
	char value[16];
	timelimit.GetString(value, sizeof(value));
	g_Settings.WriteString("mp_timelimit", value);
	timelimit.AddChangeHook(OnTimelimitChanged);
}

void OnTimelimitChanged(ConVar cvar, const char[] oldValue, const char[] newValue) {
	g_Settings.WriteString("mp_timelimit", newValue);
}
```

Every demo now starts with the current `mp_timelimit`, and has an update whenever it changes during the recording.

Things to know about stateful tables:

- A write while nothing is recorded returns `DemoWrite_NotRecording`, but the value is kept in the state. The same
  holds for `DemoWrite_NotInDemo`.
- `DemoWrite_NoRoomForKey` means the state already holds `maxKeys` keys; the value is dropped.
- `DemoWrite_StateOnly` means the state took the value, but the running demo has used up its keys; the value is missing
  from this demo and the next demo starts with it.
- Writing an empty value removes the key from the state. The next demo does not have it. The demo being recorded gets
  the empty value as an update, so a reader sees that the key was removed.
- The state holds at most `maxKeys` keys. Writing a new key to a full state returns `DemoWrite_NoRoomForKey`.
- A removed key still counts against the demo's `maxKeys` until the next demo, because the demo has seen it. With
  `maxKeys` 2 and the state `{a, b}` at the start of a demo, removing `a` and then writing `c` returns
  `DemoWrite_StateOnly`.
- The state belongs to the table handle. Reloading the plugin starts with an empty state.

The [settings example](examples.md#server-settings-a-stateful-table) shows a complete plugin.

## Timing

### Which tick a record gets

A record gets the demo tick at which the plugin writes it. Demo ticks count from 0 at the start of the recording; they
are not the server's tick count. `DemoGetRecordingTick()` returns the current demo tick, or -1 while no recording
takes events and poses (see [DemoGetRecordingTick](api-reference.md#demogetrecordingtick)).

The extension writes pending records into the demo right before the engine writes its next frame. Records of one tick
go into frames of their own, separate from the engine's.

### The start and the stop of a recording

Two forwards tell you when a recording starts and stops:

```sourcepawn
DemoTable g_Meta;   /* declared in OnPluginStart */

public void OnDemoRecordingStarted() {
	g_Meta.WriteString("format", "2");
}

public void OnDemoRecordingStopped() {
	LogMessage("The demo is complete.");
}
```

`OnDemoRecordingStarted` runs once the demo can take records. Records written there are at demo tick 0, after the
records of the stateful tables and before anything the engine records. Use it for data every demo should start with,
such as a format version. Do not start or stop a recording from this forward: it runs inside the engine's start of the
recording, and with `tv_autorecord` before the map's configs have run.

`OnDemoRecordingStopped` runs when the recording stops. Records written from then on are dropped. Game events and poses
are still accepted there; see [Rewrites and demo files](rewrites.md).

### The extension loaded during a recording

If the extension is loaded while SourceTV is already recording, it stays out of that recording: writes return
`DemoWrite_NotRecording`, `DemoIsRecording()` is false and no forward fires for it. The next recording works normally.
This happens when a plugin that needs the extension is loaded for the first time during a recording.

## Limits

| What                | Limit                                                                             |
|---------------------|-----------------------------------------------------------------------------------|
| Value of one record | 16383 bytes (`DEMO_TABLE_MAX_DATA`)                                               |
| Table name and key  | 1 to 255 bytes of UTF-8 (`DEMO_TABLE_MAX_NAME`)                                   |
| `maxKeys`           | 1 to 32768 (`DEMO_TABLE_MAX_KEYS`), rounded up to a power of two, at least 2      |
| Tables in one demo  | 32 string tables in total; the engine uses about 20, leaving about 12 for plugins |

The engine's own string tables differ from map to map, so the number of free slots does too. Tables that do not fit are
left out of the demo, starting with the one declared last, and the error log says which. If your plugins need many
kinds of data, put them into fewer tables and tell them apart by key.
