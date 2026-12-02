/**
 * Copyright 2026 ETF2L Contributors, Dave
 *
 * Part of the test plugin: sm_demodata_stocks runs demo-add-stocks.inc on
 * texts with bytes that are not UTF-8 near their end and on a name list with
 * lines too long to read at once, and prints what the stocks made of them
 * for t/e2e.t to compare.
 */

/* The name list sm_demodata_stocks writes and reads, below SourceMod's
 * directory, and the size of the list's names: 15 bytes. */
#define NAME_LIST "data/demo-add-data-test-names.txt"
#define NAME_LIST_BYTES 16

/* The bytes of a hex string, also zeros; the rest of the text is zero. */
void TextOfHex(const char[] hex, char[] text, int maxlength) {
	for (int i = 0; i < maxlength; i++) {
		text[i] = i * 2 < strlen(hex) ? HexByte(hex, i * 2) : 0;
	}
}

/* The first maxlength bytes of a text in hex, also those after its end. */
void HexOfText(const char[] text, int maxlength, char[] hex, int hexLength) {
	hex[0] = '\0';
	for (int i = 0; i < maxlength; i++) {
		Format(hex, hexLength, "%s%02x", hex, text[i] & 0xFF);
	}
}

void PrintUtf8Length(const char[] name, const char[] hex, int maxBytes) {
	char text[16];
	TextOfHex(hex, text, sizeof(text));
	PrintToServer("[demodata] utf8 length %s %d", name, DemoAdd_Utf8Length(text, maxBytes));
}

/* Escapes into a field of 8 bytes filled with dots, so that bytes written
 * after its terminator show. */
void PrintEscape(const char[] name, const char[] hex, int maxlength) {
	char text[16];
	TextOfHex(hex, text, sizeof(text));
	char escaped[8];
	for (int i = 0; i < sizeof(escaped); i++) {
		escaped[i] = '.';
	}
	DemoAdd_Escape(text, escaped, maxlength);
	char shown[sizeof(escaped) * 2 + 1];
	HexOfText(escaped, sizeof(escaped), shown, sizeof(shown));
	PrintToServer("[demodata] escape %s %s", name, shown);
}

void WriteNameList(const char[] path) {
	File list = OpenFile(path, "w");
	list.WriteLine("First");
	char line[300];
	for (int i = 0; i < 265; i++) {
		line[i] = 'x';
	}
	line[265] = '\0';
	list.WriteLine("%s", line);
	list.WriteLine("second // a comment");
	list.WriteLine("   third   ");
	for (int i = 0; i < 280; i++) {
		line[i] = ' ';
	}
	line[280] = '\0';
	list.WriteLine("fourth%s// a comment after a long gap", line);
	list.WriteLine("yyyyyyyyyyyyyyyy");
	list.WriteLine("yyyyyyyyyyyyyyy");
	list.WriteLine("a/b");
	list.WriteLine("first");
	delete list;
}

Action Command_Stocks(int args) {
	PrintUtf8Length("stray", "61bf", 64);
	PrintUtf8Length("truncated", "61e282", 64);
	PrintUtf8Length("cut", "61c3a962", 2);
	PrintUtf8Length("valid", "61c3a9e282acf09f9880", 64);
	PrintEscape("stray", "61bf00585a5a", 8);
	PrintEscape("truncated", "6109f09f98", 8);
	PrintEscape("cut", "c3a9c3a9", 4);

	char path[PLATFORM_MAX_PATH];
	BuildPath(Path_SM, path, sizeof(path), NAME_LIST);
	WriteNameList(path);
	ArrayList names = new ArrayList(ByteCountToCells(NAME_LIST_BYTES));
	bool isLoaded = DemoAdd_LoadNameList(NAME_LIST, names, 10, true);
	DeleteFile(path);
	char joined[256];
	for (int i = 0; i < names.Length; i++) {
		char name[NAME_LIST_BYTES];
		names.GetString(i, name, sizeof(name));
		Format(joined, sizeof(joined), "%s%s%s", joined, i == 0 ? "" : "|", name);
	}
	PrintToServer("[demodata] names loaded %d: %s", isLoaded, joined);
	delete names;
	return Plugin_Handled;
}
