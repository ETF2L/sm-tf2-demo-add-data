# Reading the data back

This page is for the people who analyze demos: where the extension's data is in a demo file, how it is encoded, and
how to read it with a demo parser.

The short version: every table is a **string table** of the demo, every record is an **update of one entry** of that
table at the record's tick, events are ordinary **game events**, and poses are part of the ordinary **entity updates**.
No custom format is involved, so any demo parser that understands string tables can read the data.

## Tables

Each table a plugin declared is a string table of the demo, with the table's name, such as `hitlog/hits`.

- The tables are created right after the engine's first signon frame, before the engine's own string table snapshot.
  So their ids follow the engine's tables, in the order the plugins declared them.
- Their entries have user data of variable length, without compression.
- The maximum number of entries is the table's `maxKeys`, rounded up to a power of two.

To find the extension's tables in a demo, look for the names you expect. A TF2 demo has these engine tables on most
maps; any other table comes from a plugin:

```
downloadables  modelprecache  genericprecache  soundprecache  decalprecache  instancebaseline  lightstyles
userinfo  DynamicModels  server_query_info  ParticleEffectNames  EffectDispatch  VguiScreen  Materials
InfoPanel  Scenes  ServerMapCycle  ServerPopFiles  ServerMapCycleMvM  GameRulesCreation
```

Table names and keys never contain the ASCII capitals `A` to `Z`, and are always valid UTF-8.

## Records

A record is an update of one entry of its table:

- The entry's **text** is the record's key.
- The entry's **user data** is the record's value: the bytes as the plugin wrote them. Text values have no terminating
  zero byte. An empty value is an update without user data.
- The update's **tick** is the demo tick at which the plugin wrote the record, counted from 0 at the start of the
  recording (`demo_tick` in Games::TF2::Demo), not the server's tick.

The first record of a key adds the entry; later records of the same key change its user data.

### Read the updates, not the final table

A string table only holds the latest value of each entry. If your parser gives you the tables as they are at the end
of the demo, you see one value per key and lose everything before it.

To get every record, handle each string table update as the parser meets it, in the demo's order. Several records of
the same key in the same tick arrive as separate updates, in the order they were written.

### Records keyed by player

Records written with `WriteForClient` or `WriteStringForClient` have the player's user id as the key, as decimal text.
The demo's `userinfo` table has the same user id for each player, with the name and SteamID. Most parsers offer a lookup
by user id.

### Stateful tables

Records of a [stateful table](records.md#stateful-tables) are written at demo tick 0 for every key the table holds when
the recording starts. Later changes follow as normal records. An empty value means the key was removed.

### Text records and format versions

Plugins that follow the [shared helpers' conventions](stocks.md) write text records whose fields are separated by tab
characters. Inside a field, a backslash escapes four characters: `\t` (tab), `\n` (newline), `\r` (carriage return)
and `\\` (backslash). Split a record at tabs first, then unescape each field:

```perl
my @fields = map { s/\\(.)/$1 eq 't' ? "\t" : $1 eq 'n' ? "\n" : $1 eq 'r' ? "\r" : $1/ger } split /\t/, $data, -1;
```

The key `.version` holds the version of the table's format as decimal text. Read it before the other records to know
their layout.

## Events

Events added with `DemoAddEvent` are ordinary game events (`svc_GameEvent`) in packet frames of their own, right after
the engine's frames of their tick. A parser reports them like every other game event.

## Poses

Poses are written into the engine's own entity updates (`svc_PacketEntities`) of the demo. A parser sees the entity's
`m_vecOrigin`, `m_angRotation` and `m_flSimulationTime` with the posed values at those ticks. Nothing tells a reader that
a value came from a pose.

With Games::TF2::Demo, decode entities (`entities => 1`) and read the entity after each step. This works for entities
that can be posed; players split their origin into other properties.

```perl
my $demo = Games::TF2::Demo->new(file => $file, entities => 1);
while ($demo->step($handler)) {
	my $camera = $demo->entity($cameraIndex) or next;
	my $origin = $camera->prop('DT_BaseEntity.m_vecOrigin');
	printf "%.1f %.1f %.1f\n", $origin->x, $origin->y, $origin->z;
}
```

## Example: reading with Perl

The Perl module [Games::TF2::Demo](https://metacpan.org/pod/Games::TF2::Demo) reads demos and reports string table
updates as they happen. The examples below use it; other parsers work the same way in principle.

### A script that prints a table

This script prints every record of one table: the demo tick, the key and the value in hex.

```perl
#!/usr/bin/env perl
# Prints every record of one table: read-records.pl <demo> <table>
use v5.36;
use Object::Pad;
use Games::TF2::Demo;

class RecordPrinter :does(Games::TF2::Demo::Handler) {
	field $demo  :param;
	field $table :param;

	method on_string_table_changed ($change) {
		return unless $change->table eq $table;
		my $entries = $demo->string_table($table);
		my $key     = $entries->text($change->index);
		my $data    = $entries->user_data($change->index) // '';
		printf "%6d  %-20s  %s\n", $change->demo_tick, $key, unpack('H*', $data);
	}
}

my ($file, $table) = @ARGV;
my $demo = Games::TF2::Demo->new(file => $file, entities => 0);
$demo->run(RecordPrinter->new(demo => $demo, table => $table));
```

`on_string_table_changed` is called for every update, in the demo's order. At that moment `string_table` returns the
table as it is right after that update, so `user_data` is the value of exactly this record.

Run on a demo with the [hit log example](examples.md#hit-log-binary-records-per-player)'s table, it prints lines like
these:

```
$ perl read-records.pl match.dem hitlog/hits
  1204  3                     050040005400
  1231  7                     03006c000000
```

The first line is a hit by the player with user id 3 on user id 5 (`0500`), for 64 damage (`4000`), leaving 84 health
(`5400`).

### Decoding binary records

`DemoRecord` writes numbers little-endian. In Perl, `unpack` decodes them with the `<` modifier:

| DemoRecord | `unpack`                       | Bytes |
|------------|--------------------------------|-------|
| `PutU8`    | `C` (unsigned) or `c` (signed) | 1     |
| `PutU16`   | `S<` or `s<`                   | 2     |
| `PutU32`   | `L<` or `l<`                   | 4     |
| `PutF32`   | `f<`                           | 4     |

A hit record of the hit log example is three 16-bit numbers:

```perl
my ($victimUserId, $damage, $healthLeft) = unpack('S< S< S<', $data);
```

### Naming the players of client records

`player_by_user_id` turns the key of a client record into a player:

```perl
class HitPrinter :does(Games::TF2::Demo::Handler) {
	field $demo :param;

	method on_string_table_changed ($change) {
		return unless $change->table eq 'hitlog/hits';
		my $hits     = $demo->string_table('hitlog/hits');
		my $attacker = $demo->player_by_user_id($hits->text($change->index));
		my ($victimUserId, $damage) = unpack('S< S<', $hits->user_data($change->index));
		my $victim = $demo->player_by_user_id($victimUserId);
		printf "%d: %s hit %s for %d\n", $change->demo_tick,
		  $attacker ? $attacker->name : '?', $victim ? $victim->name : '?', $damage;
	}
}
```

### Events

Events arrive in `on_game_event`, at the tick they were added for:

```perl
method on_game_event ($event) {
	return unless $event->name eq 'hltv_chase';
	say $event->demo_tick, ': follow entity ', $event->values->{target1};
}
```

## Other parsers

Any parser that reports string table updates as they happen can read the records:

- [tf-demo-parser](https://github.com/demostf/parser), the Rust parser of demos.tf.
- [libtfdemo](https://github.com/davenonymous/tf-demo-parser-cpp), a C++ port of tf-demo-parser with a C API. The
  extension uses it to write poses.

tf-demo-parser refuses a whole demo if a string table name or key is not valid UTF-8. This is why the extension
refuses such names and keys when a plugin writes them.
