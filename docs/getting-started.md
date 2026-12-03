# Getting started

This page takes you from a fresh installation to a demo that holds data of your own plugin. It takes about ten minutes
on a test server.

## 1. Install the extension

Unpack the release archive into the server's `tf/` directory, as the [README](../README.md#installation) describes. The
extension needs its gamedata file `gamedata/demo-add-data.games.txt`; without it, it refuses to load.

## 2. Write a plugin

The plugin below adds a command `sm_note <text>` that writes a note into the demo. Save it as `demo-notes.sp`:

```sourcepawn
#include <sourcemod>
#include <demo-add-data>

#pragma semicolon 1
#pragma newdecls required

public Plugin myinfo = {
	name = "Demo notes",
	author = "You",
	description = "Writes notes into the SourceTV demo",
	version = "1.0.0",
	url = ""
};

DemoTable g_Notes;

public void OnPluginStart() {
	g_Notes = DemoTable.Declare("notes/notes");
	RegAdminCmd("sm_note", Command_Note, ADMFLAG_GENERIC, "sm_note <text>: writes a note into the demo");
}

Action Command_Note(int client, int args) {
	char text[256];
	GetCmdArgString(text, sizeof(text));
	DemoWriteResult result = g_Notes.WriteString("note", text);
	if (result == DemoWrite_Written) {
		ReplyToCommand(client, "The note is in the demo.");
	} else {
		ReplyToCommand(client, "The note is not in the demo (result %d).", result);
	}
	return Plugin_Handled;
}
```

Three things happen here:

- `DemoTable.Declare("notes/notes")` declares a table. Every demo whose recording starts after this call gets a string
  table of that name, if the demo has room for it (see [Records: Limits](records.md#limits)).
- `WriteString("note", text)` writes a record: the key `note` with the text as its value, at the current tick.
- The result tells you whether the record reached the demo. `DemoWrite_NotRecording` means that SourceTV is not
  recording right now, and the record is dropped.

## 3. Compile and load it

Compile the plugin with the include directory of the release archive on the include path:

```sh
cd /path/to/server/tf/addons/sourcemod/scripting
./spcomp demo-notes.sp -o ../plugins/demo-notes.smx
```

`spcomp` finds `demo-add-data.inc` in `scripting/include/`, where the archive put it. Then load the plugin:

```
sm plugins load demo-notes
```

Loading the plugin loads the extension as well. `sm exts list` now lists `Demo Add Data`.

## 4. Record a demo

First make sure SourceTV can record:

- SourceTV is enabled: `tv_enable 1`, which takes effect on the next map change.
- The server is awake. An empty TF2 server hibernates and records nothing; set `tf_allow_server_hibernation 0` while
  testing alone.
- SourceTV is not recording yet. With `tv_autorecord 1` it already is, and `tv_record` refuses; run `tv_stoprecord`
  first.
- The directory `tf/demos/` exists.

The table must be declared before the recording starts, so record after loading the plugin. In the server console:

```
tv_record demos/notes-test
sm_note Hello from the server
sm_note A second note
tv_stoprecord
```

Each `sm_note` replies `The note is in the demo.` The demo is now at `tf/demos/notes-test.dem`.

## 5. Check the result

The data is in the demo as the string table `notes/notes`. Any demo parser that reports string table updates can read
it. With the Perl module `Games::TF2::Demo` (install it with `cpanm Games::TF2::Demo`) and the script from [Reading the data back](reading-demos.md#a-script-that-prints-a-table),
the output looks like this (your ticks will differ):

```
$ perl read-records.pl tf/demos/notes-test.dem notes/notes
    86  note                  48656c6c6f2066726f6d2074686520736572766572
   412  note                  41207365636f6e64206e6f7465
```

The first column is the demo tick (counted from 0 at the start of the recording), the last the value in hex. Both notes are there, each at the tick it was written.

If a note is missing, look into SourceMod's error log (`addons/sourcemod/logs/errors_<date>.log`). The extension's lines
start with `[DEMODATA]`, and [Troubleshooting](troubleshooting.md) explains each of them.

## Where to go next

- [Records](records.md) explains tables, keys and values in depth: binary values, records per player, and stateful
  tables that carry settings into every demo.
- [Game events](events.md) and [Entity poses](poses.md) put data into ticks that have already passed.
- [Examples](examples.md) has complete plugins for realistic use cases.
