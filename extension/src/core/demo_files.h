// Copyright 2026 ETF2L Contributors, Dave
//
// The file system as the rewriter needs it: a demo read whole with its mode,
// a new file written and synced to the disk, one file renamed onto another,
// a file removed and the directory of a file synced. Errors are told as the
// reason, a sentence that names the file. The rewriter calls these on its
// worker thread, while the main thread goes on: an implementation must be
// usable from a thread other than the one that made it.

#ifndef DEMO_ADD_DATA_CORE_DEMO_FILES_H
#define DEMO_ADD_DATA_CORE_DEMO_FILES_H

#include <cstdint>
#include <string>
#include <vector>

namespace add {

/* The permission bits of a file, as chmod takes them. */
using FileMode = uint32_t;

/* A file read whole: its bytes and mode, or why it cannot be read. */
struct FileContents {
	/* Why the file cannot be read; empty on success. */
	std::string error;
	std::vector<uint8_t> bytes;
	FileMode mode = 0;

	bool Succeeded() const { return error.empty(); }
};

class DemoFiles {
public:
	virtual FileContents Read(const std::string &path) = 0;
	/* Writes the bytes to a new file of that name with the mode, replacing
	 * a file there, and syncs them to the disk. The reason when it cannot,
	 * or an empty string. */
	virtual std::string WriteSynced(const std::string &path, const std::vector<uint8_t> &bytes, FileMode mode) = 0;
	/* Renames the file onto the target, which it replaces at once. The
	 * reason when it cannot, or an empty string. */
	virtual std::string Replace(const std::string &from, const std::string &to) = 0;
	/* Removes the file if there is one; a directory of that name is left
	 * alone. */
	virtual void Remove(const std::string &path) = 0;
	/* Syncs the directory of the file, so that a rename into it survives a
	 * crash. The reason when it cannot, or an empty string. */
	virtual std::string SyncDirectory(const std::string &path) = 0;

protected:
	~DemoFiles() = default;
};

} // namespace add

#endif // DEMO_ADD_DATA_CORE_DEMO_FILES_H
