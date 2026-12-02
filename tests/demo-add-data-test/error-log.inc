/**
 * Copyright 2026 ETF2L Contributors, Dave
 *
 * Part of the test plugin: sm_demodata_errors prints the lines SourceMod's
 * error log got since an offset, for t/e2e.t to check what the extension
 * logs.
 */

/* Prints the lines of today's error log from the offset on, from its start
 * when the offset is beyond its end (a new day's log), then its size, which
 * is the offset of the next call. */
Action Command_Errors(int args) {
	char date[16];
	FormatTime(date, sizeof(date), "%Y%m%d");
	char path[PLATFORM_MAX_PATH];
	BuildPath(Path_SM, path, sizeof(path), "logs/errors_%s.log", date);
	int size = FileExists(path) ? FileSize(path) : 0;
	int offset = args >= 1 ? GetCmdArgInt(1) : size;
	if (offset < size) {
		PrintErrorLines(path, offset);
	} else if (offset > size) {
		PrintErrorLines(path, 0);
	}
	PrintToServer("[demodata] error log at %d", size);
	return Plugin_Handled;
}

void PrintErrorLines(const char[] path, int offset) {
	File log = OpenFile(path, "r");
	if (log == null) {
		return;
	}
	log.Seek(offset, SEEK_SET);
	char line[2048];
	while (log.ReadLine(line, sizeof(line))) {
		TrimString(line);
		PrintToServer("[demodata] logged %s", line);
	}
	delete log;
}
