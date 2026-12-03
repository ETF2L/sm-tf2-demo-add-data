# Shared helpers: demo-add-stocks.inc

`demo-add-stocks.inc` is a set of helper functions for plugins that write text records. When several plugins follow the
same conventions, one reader can decode the tables of all of them. The include builds on `demo-add-data.inc` and
includes it, so one line is enough:

```sourcepawn
#include <demo-add-stocks>
```

The helpers cover four things:

- [Text records with several fields](#text-records-with-several-fields)
- [A format version for each table](#a-format-version-for-each-table)
- [Keys longer than 255 bytes](#keys-longer-than-255-bytes) and cutting text without breaking UTF-8
- [Name lists from config files](#name-lists-from-config-files)

## Text records with several fields

The convention: the fields of a text record are separated by tab characters. Inside a field, four characters are
escaped with a backslash:

| Character       | Written as |
|-----------------|------------|
| tab             | `\t`       |
| newline         | `\n`       |
| carriage return | `\r`       |
| backslash       | `\\`       |

### DemoAdd_Escape

```sourcepawn
void DemoAdd_Escape(const char[] text, char[] escaped, int maxlength)
```

Copies `text` into `escaped` as one field, with the four characters escaped. If the result does not fit into
`maxlength`, it is cut, but never inside a UTF-8 character or inside an escape sequence. Make `escaped` at least
`2 * sizeof(text)` bytes, and nothing is ever cut.

A record with three fields:

```sourcepawn
void WriteVote(int client, const char[] issue, const char[] choice) {
	char escapedIssue[256];
	DemoAdd_Escape(issue, escapedIssue, sizeof(escapedIssue));
	char escapedChoice[256];
	DemoAdd_Escape(choice, escapedChoice, sizeof(escapedChoice));

	char record[600];
	Format(record, sizeof(record), "%d\t%s\t%s", GetClientUserId(client), escapedIssue, escapedChoice);
	g_Votes.WriteString("vote", record);
}
```

A reader splits the record at tabs first, then replaces the escape sequences in each field.

Fields that cannot contain any of the four characters, such as numbers, need no escaping.

## A format version for each table

Record layouts change over time. Readers need to know which layout a demo has. The convention is to write the version
number of the table's format as a text record under the key `.version` (`DEMOADD_VERSION_KEY`).

### DemoAdd_WriteVersion

```sourcepawn
DemoWriteResult DemoAdd_WriteVersion(DemoTable table, int version)
```

Writes `version` as decimal text under the key `.version`.

For a normal table, call it in `OnDemoRecordingStarted`, so every demo starts with it:

```sourcepawn
public void OnDemoRecordingStarted() {
	DemoAdd_WriteVersion(g_Votes, 2);
}
```

For a [stateful table](records.md#stateful-tables), call it once in `OnPluginStart`. The state keeps it, and every demo
starts with it:

```sourcepawn
public void OnPluginStart() {
	g_Settings = DemoTable.Declare("settings/cvars", 64, true);
	DemoAdd_WriteVersion(g_Settings, 1);
}
```

Count the `.version` key when you choose `maxKeys`.

## Keys longer than 255 bytes

A key can be at most 255 bytes (`DEMO_TABLE_MAX_NAME`). Writing a longer key is a native error. When keys come from
outside your plugin, for example cvar names, command names or map names, fit them first.

### DemoAdd_FitKey

```sourcepawn
void DemoAdd_FitKey(const char[] key, char[] fitted, int maxlength)
```

Copies a key of up to 255 bytes unchanged. A longer key is cut to its first 246 bytes or less, never inside a UTF-8
character, and ends in `#` and eight hex digits of a hash of the whole key. So two long keys that start the same stay
different keys.

`maxlength` must be at least `DEMO_TABLE_MAX_NAME + 1`:

```sourcepawn
/* One record per command name, with how often it was used. */
void WriteCommandCount(const char[] command, int count) {
	char key[DEMO_TABLE_MAX_NAME + 1];
	DemoAdd_FitKey(command, key, sizeof(key));
	char text[12];
	IntToString(count, text, sizeof(text));
	g_Commands.WriteString(key, text);
}
```

The hash is `DemoAdd_KeyHash` of the whole key: the 32-bit FNV-1a hash of its bytes with ASCII folded to lower case, as
the extension folds keys. So two long keys that differ only in ASCII case become one key, as two short ones do.

### Cutting text between UTF-8 characters

Two lower-level helpers are useful when you build keys or values yourself:

```sourcepawn
int DemoAdd_Utf8Length(const char[] text, int maxBytes)
int DemoAdd_CharBytes(const char[] text, int at)
```

`DemoAdd_Utf8Length` returns the longest length of up to `maxBytes` bytes at which `text` can be cut without splitting
a UTF-8 character. `DemoAdd_CharBytes` returns the number of bytes of the character that starts at `text[at]`: 2 to 4
for a lead byte (`0xC2` to `0xF4`) followed by enough continuation bytes, 1 for anything else.

A byte that does not start such a sequence counts as a character of its own. These helpers never read past the end of
the text. They do not validate UTF-8: overlong forms and surrogates count as characters here, but the extension refuses
keys that contain them.

To cut a text to 100 bytes:

```sourcepawn
text[DemoAdd_Utf8Length(text, 100)] = '\0';
```

## Name lists from config files

Many plugins let the server owner choose what to record: which cvars, which commands, which events. The convention is
a text file with one name per line.

### DemoAdd_LoadNameList

```sourcepawn
bool DemoAdd_LoadNameList(const char[] file, ArrayList names, int maxNames, bool lowerCase)
```

Reads the file at `file`, relative to SourceMod's directory, into `names`. The list is emptied first. The file format:

```
// Cvars to keep in every demo
mp_timelimit
mp_winlimit        // the rest of a line after // is a comment
tf_tournament_classlimit_scout

sv_gravity
```

- One name per line. Spaces and tabs around a name are removed.
- `//` starts a comment, to the end of the line. Empty lines are skipped.
- Each name is kept once. With `lowerCase`, names are lower-cased before that check (with SourceMod's `CharToLower`,
  byte by byte).
- A name too long for the list's block size is left out and logged. The block size of `names` sets the limit: an
  `ArrayList` made with `ByteCountToCells(64)` holds names of up to 63 bytes.
- After `maxNames` names the rest of the file is left out and logged.

It returns false, and logs the reason, when the file cannot be read. The list is empty then.

```sourcepawn
ArrayList names = new ArrayList(ByteCountToCells(64));
if (!DemoAdd_LoadNameList("configs/settings-in-demos.txt", names, 64, true)) {
	SetFailState("Cannot read configs/settings-in-demos.txt");
}
```

### DemoAdd_ReadName

```sourcepawn
bool DemoAdd_ReadName(File list, char[] name, int maxlength, bool &isTooLong)
```

Reads the next line of an open file the way `DemoAdd_LoadNameList` does: the name is the text before `//`, without
blank space around it, and may be empty. It returns false at the end of the file. A name longer than `maxlength - 1`
bytes sets `isTooLong`, and `name` holds its first `maxlength - 1` bytes.

Use it to read a list with your own rules, for example one that allows duplicates:

```sourcepawn
File file = OpenFile(path, "r");
char name[64];
bool isTooLong;
while (DemoAdd_ReadName(file, name, sizeof(name), isTooLong)) {
	if (name[0] != '\0' && !isTooLong) {
		names.PushString(name);
	}
}
delete file;
```

`DemoAddNameReader`, the enum struct it works with, is internal to `DemoAdd_ReadName`.

## Constants

| Constant              | Value        | Use                                                                                 |
|-----------------------|--------------|-------------------------------------------------------------------------------------|
| `DEMOADD_MAX_USERS`   | 1024         | `maxKeys` for a table keyed by user id: room for everyone who joins during one demo |
| `DEMOADD_VERSION_KEY` | `".version"` | The key of a table's format version                                                 |

## Other helpers in the file

These are building blocks of the functions above. They can be used on their own.

### DemoAdd_Hash

```sourcepawn
int DemoAdd_Hash(const char[] text)
```

The 32-bit FNV-1a hash of the text's bytes. Print it with `%08x` for eight hex digits.

### DemoAdd_KeyHash

```sourcepawn
int DemoAdd_KeyHash(const char[] key)
```

The 32-bit FNV-1a hash of the key's bytes with ASCII `A` to `Z` folded to lower case, as `DemoAdd_FitKey` appends it.
Keys that the extension folds into one key get the same hash. Print it with `%08x` for the same eight hex digits.

### DemoAdd_EscapeOf

```sourcepawn
char DemoAdd_EscapeOf(char c)
```

The letter that follows the backslash when `c` is escaped (`t`, `n`, `r` or `\`), or `'\0'` when `c` is not escaped.

### DemoAdd_LowerCase

```sourcepawn
void DemoAdd_LowerCase(char[] text)
```

Lower-cases the text in place, byte by byte with `CharToLower`.
