/**
 * Copyright 2026 ETF2L Contributors, Dave
 *
 * Demo Add stocks: what the demo-add-* plugins share on top of
 * demo-add-data.inc, so their records follow one set of rules:
 *
 *  - name lists: a config file with one name per line, read the same way by
 *    every plugin;
 *  - text records: fields separated by tabs, with tabs, newlines, carriage
 *    returns and backslashes in a field escaped by a backslash (\t \n \r \\);
 *  - the format version of a text table under the reserved key ".version";
 *  - keys and texts cut only between UTF-8 characters, keys longer than a
 *    demo holds shortened by a hash; a byte that is not part of a valid
 *    UTF-8 character counts as a character of its own.
 */

#if defined _demo_add_stocks_included
#endinput
#endif
#define _demo_add_stocks_included

#include <demo-add-data>

/** The keys a table keyed by user id is declared with: the players of one demo. */
#define DEMOADD_MAX_USERS 1024

/** The key under which a text table carries the version of its format. */
#define DEMOADD_VERSION_KEY ".version"

/**
 * Writes the format version of a text table. Call it in
 * OnDemoRecordingStarted, or once in OnPluginStart for a stateful table.
 */
stock DemoWriteResult DemoAdd_WriteVersion(DemoTable table, int version) {
	char text[12];
	IntToString(version, text, sizeof(text));
	return table.WriteString(DEMOADD_VERSION_KEY, text);
}

/**
 * The bytes of the UTF-8 character that starts at text[at]: 2 to 4 for a
 * lead byte (0xC2 to 0xF4) followed by as many continuation bytes, 1 for any
 * other byte, such as a stray continuation byte or the lead of a character
 * the terminator cuts off. A character never reaches past the terminator.
 */
stock int DemoAdd_CharBytes(const char[] text, int at) {
	int lead = text[at] & 0xFF;
	if (lead < 0xC2 || lead > 0xF4) {
		return 1;
	}
	int bytes = 2;
	if (lead >= 0xF0) {
		bytes = 4;
	} else if (lead >= 0xE0) {
		bytes = 3;
	}
	for (int i = 1; i < bytes; i++) {
		/* The terminator is no continuation byte, so the check stops at it. */
		if ((text[at + i] & 0xC0) != 0x80) {
			return 1;
		}
	}
	return bytes;
}

/**
 * The longest length up to maxBytes at which the text ends between two
 * UTF-8 characters (see DemoAdd_CharBytes for bytes that are not).
 */
stock int DemoAdd_Utf8Length(const char[] text, int maxBytes) {
	int length = 0;
	while (text[length] != '\0') {
		int bytes = DemoAdd_CharBytes(text, length);
		if (length + bytes > maxBytes) {
			break;
		}
		length += bytes;
	}
	return length;
}

/**
 * Copies text as one field of a text record: tabs, newlines, carriage
 * returns and backslashes escaped, cut between characters when it does not
 * fit.
 */
stock void DemoAdd_Escape(const char[] text, char[] escaped, int maxlength) {
	int written = 0;
	for (int read = 0; text[read] != '\0';) {
		int bytes = DemoAdd_CharBytes(text, read);
		char escape = DemoAdd_EscapeOf(text[read]);
		int needed = escape != '\0' ? 2 : bytes;
		if (written + needed >= maxlength) {
			break;
		}
		if (escape != '\0') {
			escaped[written++] = '\\';
			escaped[written++] = escape;
		} else {
			for (int i = 0; i < bytes; i++) {
				escaped[written++] = text[read + i];
			}
		}
		read += bytes;
	}
	escaped[written] = '\0';
}

/** The letter that follows the backslash for a character that is escaped, or '\0'. */
stock char DemoAdd_EscapeOf(char c) {
	switch (c) {
		case '\t': {
			return 't';
		}
		case '\n': {
			return 'n';
		}
		case '\r': {
			return 'r';
		}
		case '\\': {
			return '\\';
		}
	}
	return '\0';
}

/**
 * Copies a key that a demo can hold: a key of up to DEMO_TABLE_MAX_NAME
 * bytes as it is, a longer one cut between characters and ended with "#"
 * and the hash of the whole key in hex (DemoAdd_KeyHash), so that two long
 * keys stay apart. maxlength must be at least DEMO_TABLE_MAX_NAME + 1.
 */
stock void DemoAdd_FitKey(const char[] key, char[] fitted, int maxlength) {
	if (strlen(key) <= DEMO_TABLE_MAX_NAME) {
		strcopy(fitted, maxlength, key);
		return;
	}
	/* "#" and eight hex digits follow the kept part. */
	int kept = DemoAdd_Utf8Length(key, DEMO_TABLE_MAX_NAME - 9);
	strcopy(fitted, kept + 1, key);
	Format(fitted, maxlength, "%s#%08x", fitted, DemoAdd_KeyHash(key));
}

/** The 32-bit FNV-1a hash of the key's bytes with ASCII folded to lower case,
 * as the extension folds keys: keys that are one in the demo hash alike. */
stock int DemoAdd_KeyHash(const char[] key) {
	int hash = 0x811C9DC5;
	for (int i = 0; key[i] != '\0'; i++) {
		int byte = key[i] & 0xFF;
		if (byte >= 'A' && byte <= 'Z') {
			byte += 'a' - 'A';
		}
		hash ^= byte;
		hash *= 0x01000193;
	}
	return hash;
}

/** The 32-bit FNV-1a hash of the text's bytes. */
stock int DemoAdd_Hash(const char[] text) {
	int hash = 0x811C9DC5;
	for (int i = 0; text[i] != '\0'; i++) {
		hash ^= text[i] & 0xFF;
		hash *= 0x01000193;
	}
	return hash;
}

/**
 * Reads a name list below SourceMod's directory, such as
 * "configs/demo-add-inputs.txt": one name per line, "//" starts a comment,
 * blank space around a name and empty lines are left out. Every name is kept
 * once, lower-cased when asked. A name too long for the list's blocks, also
 * on a line of any length, and names beyond maxNames are left out and
 * logged.
 *
 * @param file       The file, relative to SourceMod's directory.
 * @param names      The list, emptied first; its block size limits a name.
 * @param maxNames   The most names kept.
 * @param lowerCase  Lower-cases every name.
 * @return           False, with the list empty and a log line, when the file
 *                   cannot be read.
 */
stock bool DemoAdd_LoadNameList(const char[] file, ArrayList names, int maxNames, bool lowerCase) {
	names.Clear();
	char path[PLATFORM_MAX_PATH];
	BuildPath(Path_SM, path, sizeof(path), "%s", file);
	File list = OpenFile(path, "r");
	if (list == null) {
		LogError("Cannot read %s", path);
		return false;
	}

	int maxBytes = names.BlockSize * 4 - 1;
	char[] name = new char[maxBytes + 1];
	bool isTooLong;
	while (DemoAdd_ReadName(list, name, maxBytes + 1, isTooLong)) {
		if (isTooLong) {
			name[DemoAdd_Utf8Length(name, maxBytes)] = '\0';
			LogError("%s: \"%s...\" is longer than %d bytes and left out", path, name, maxBytes);
			continue;
		}
		if (name[0] == '\0') {
			continue;
		}
		if (lowerCase) {
			DemoAdd_LowerCase(name);
		}
		if (names.FindString(name) != -1) {
			continue;
		}
		if (names.Length == maxNames) {
			LogError("%s lists more than %d names; the rest is left out", path, maxNames);
			break;
		}
		names.PushString(name);
	}
	delete list;
	return true;
}

/** The name DemoAdd_ReadName takes from a line, byte by byte. */
enum struct DemoAddNameReader {
	/** The bytes of the name so far, with the blank space after it. */
	int length;
	/** The bytes up to the last one that is not blank. */
	int nameLength;
	/** A "/" that starts a comment if another one follows it. */
	bool isSlashWaiting;
	bool isComment;
	bool isTooLong;

	/** Takes the bytes of a chunk of the line; true at the line's end. */
	bool Take(const char[] chunk, char[] name, int maxlength) {
		for (int i = 0; chunk[i] != '\0'; i++) {
			if (chunk[i] == '\n') {
				return true;
			}
			this.TakeByte(chunk[i], name, maxlength);
		}
		return false;
	}

	void TakeByte(char c, char[] name, int maxlength) {
		if (this.isComment) {
			return;
		}
		if (c == '/') {
			this.isComment = this.isSlashWaiting;
			this.isSlashWaiting = !this.isSlashWaiting;
			return;
		}
		this.PutWaitingSlash(name, maxlength);
		this.Put(c, name, maxlength);
	}

	void PutWaitingSlash(char[] name, int maxlength) {
		if (!this.isSlashWaiting) {
			return;
		}
		this.isSlashWaiting = false;
		this.Put('/', name, maxlength);
	}

	/** Puts a byte into the name, as far as it has room; leading blank space
	 * is left out. */
	void Put(char c, char[] name, int maxlength) {
		bool isBlank = IsCharSpace(c);
		if (isBlank && this.length == 0) {
			return;
		}
		if (this.length < maxlength - 1) {
			name[this.length] = c;
		}
		this.length++;
		if (isBlank) {
			return;
		}
		this.nameLength = this.length;
		this.isTooLong = this.nameLength > maxlength - 1;
	}

	/** Ends the name at the end of the line. */
	void End(char[] name, int maxlength) {
		this.PutWaitingSlash(name, maxlength);
		name[this.isTooLong ? maxlength - 1 : this.nameLength] = '\0';
	}
}

/**
 * Reads the next line of a name list to its end: its name is the text
 * before "//", without blank space around it, and may be empty.
 *
 * @param list       The file.
 * @param name       The name; the first maxlength - 1 bytes of it when it
 *                   is too long.
 * @param maxlength  The size of name.
 * @param isTooLong  Set when the name has more than maxlength - 1 bytes.
 * @return           False at the end of the file.
 */
stock bool DemoAdd_ReadName(File list, char[] name, int maxlength, bool &isTooLong) {
	DemoAddNameReader reader;
	bool hasLine = false;
	bool isLineEnd = false;
	char chunk[256];
	while (!isLineEnd && list.ReadLine(chunk, sizeof(chunk))) {
		hasLine = true;
		isLineEnd = reader.Take(chunk, name, maxlength);
	}
	reader.End(name, maxlength);
	isTooLong = reader.isTooLong;
	return hasLine;
}

stock void DemoAdd_LowerCase(char[] text) {
	for (int i = 0; text[i] != '\0'; i++) {
		text[i] = CharToLower(text[i]);
	}
}
