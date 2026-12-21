# tf2-demo-add-data

A SourceMod extension for Team Fortress 2 servers that lets your plugins write their own data into the SourceTV demo
the server is recording.

A SourceTV demo holds what the engine sends to spectators: entities, game events, chat, string tables. It does not hold
what your plugins know: which shots were airshots, what the server's settings were, which player a caster wanted to
follow. With this extension that data goes into the demo itself, at the tick it belongs to (a demo counts its ticks
from 0 at the start of the recording). Anyone who analyzes or plays the demo later finds it there, and no separate log file
has to travel with the demo.

Players and spectators on the server never receive the data. It only exists in the demo file.

## What a plugin can add

| Kind                          | What it is                                                              | Typical use                                            |
|-------------------------------|-------------------------------------------------------------------------|--------------------------------------------------------|
| [Records](docs/records.md)    | A key and a value in a table your plugin declares, at the current tick  | Stats, settings, inputs, anything your plugin measures |
| [Game events](docs/events.md) | A game event such as `hltv_chase`, at a tick that has already passed    | Camera decisions of a delayed SourceTV director        |
| [Entity poses](docs/poses.md) | The position and angles of an entity, at ticks that have already passed | A camera path planned after the fact                   |

Records go into the demo while it is being recorded. Events and poses belong to ticks the engine has already written, so
the extension puts them in by [rewriting the demo file](docs/rewrites.md) right after the recording stops.

## A first look

This plugin stores the damage of every hit in the demo, keyed by the attacker:

```sourcepawn
#include <sourcemod>
#include <demo-add-data>

DemoTable g_Damage;
DemoRecord g_Record;

public void OnPluginStart() {
	/* One key per attacker; room for 1024 different players in one demo. */
	g_Damage = DemoTable.Declare("damage/hits", 1024);
	g_Record = new DemoRecord();
	HookEvent("player_hurt", Event_PlayerHurt);
}

void Event_PlayerHurt(Event event, const char[] name, bool dontBroadcast) {
	int attacker = GetClientOfUserId(event.GetInt("attacker"));
	if (attacker == 0) {
		return;
	}
	g_Record.Reset();
	g_Record.PutU16(event.GetInt("damageamount"));
	g_Damage.WriteForClient(attacker, g_Record);
}
```

Every demo recorded from then on has a string table `damage/hits`. Each hit is an update of the attacker's entry, at the
tick of the hit, with the damage as two bytes. [Reading the data back](docs/reading-demos.md) shows how to get it out of
the demo again.

## Requirements

- A Team Fortress 2 dedicated server on Linux or Windows, 32-bit or 64-bit.
- SourceMod 1.12 and Metamod:Source.
- SourceTV enabled (`tv_enable 1`) and recording demos, by `tv_record`, `tv_autorecord` or another plugin.
- On Linux, glibc 2.35 or newer.

## Installation

1. Download the archive for your server's system from the
   [releases page](https://github.com/etf2l/tf2-demo-add-data/releases): `tf2-demo-add-data-<tag>-linux.tar.gz` or
   `tf2-demo-add-data-<tag>-windows.zip`, for example `tf2-demo-add-data-v1.0.0-linux.tar.gz`.
2. Unpack it into the server's `tf/` directory. The archive is laid out like a game folder:

   ```sh
   tar -xzf tf2-demo-add-data-v1.0.0-linux.tar.gz -C /path/to/server/tf
   ```

   On Windows, extract the zip into the `tf` folder with Explorer or `tar -xf`, which Windows 10 and later have.

   This installs the extension for both architectures, its gamedata, the two include files and the license texts
   (`.dll` instead of `.so` on Windows):

   ```
   addons/sourcemod/extensions/demoadddata.ext.2.tf2.so
   addons/sourcemod/extensions/x64/demoadddata.ext.2.tf2.so
   addons/sourcemod/gamedata/demo-add-data.games.txt
   addons/sourcemod/scripting/include/demo-add-data.inc
   addons/sourcemod/scripting/include/demo-add-stocks.inc
   addons/sourcemod/licenses/tf2-demo-add-data/
   ```

3. Restart the server.

You do not need to load the extension yourself: SourceMod loads it as soon as a plugin compiled with `demo-add-data.inc` is
loaded. [Getting started](docs/getting-started.md) walks through a first plugin and how to check that its data
reached the demo.

## Documentation

- [Getting started](docs/getting-started.md): install, write a first plugin, check the result.
- [Records](docs/records.md): tables, keys, text and binary values, client records, stateful tables.
- [Game events](docs/events.md): putting events into ticks that have passed.
- [Entity poses](docs/poses.md): moving entities in ticks that have passed.
- [Rewrites and demo files](docs/rewrites.md): when a demo is final and safe to upload, move or delete.
- [Shared helpers](docs/stocks.md): `demo-add-stocks.inc`, for text records, versions, long keys and name lists.
- [Reading the data back](docs/reading-demos.md): where the data is in a demo and how to read it.
- [Examples](docs/examples.md): complete plugins for realistic use cases.
- [API reference](docs/api-reference.md): every native, forward, enum value and constant.
- [Troubleshooting](docs/troubleshooting.md): every error message, what it means and what to do.

The include file `demo-add-data.inc` documents every native in its comments as well.

## Contributing

[CONTRIBUTING.md](CONTRIBUTING.md) explains how to build the extension, run its tests and make a release.

## License

GNU General Public License, version 3, with the same special exceptions SourceMod grants. Plugins built on the include
files may also be licensed under the GPL version 2 or later. See [LICENSE.txt](LICENSE.txt) for the full terms and the
licenses of the third-party code the extension contains.
