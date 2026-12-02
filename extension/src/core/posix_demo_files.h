// Copyright 2026 ETF2L Contributors, Dave
//
// DemoFiles on a POSIX file system, with open, read, write, fsync, rename and
// unlink. Keeps no state, so the worker may use it while the main thread
// does.

#ifndef DEMO_ADD_DATA_CORE_POSIX_DEMO_FILES_H
#define DEMO_ADD_DATA_CORE_POSIX_DEMO_FILES_H

#include <string>
#include <vector>

#include "core/demo_files.h"

namespace add {

class PosixDemoFiles : public DemoFiles {
public:
	FileContents Read(const std::string &path) override;
	std::string WriteSynced(const std::string &path, const std::vector<uint8_t> &bytes, FileMode mode) override;
	std::string Replace(const std::string &from, const std::string &to) override;
	/* unlink, unlike std::remove, leaves a directory of that name alone. */
	void Remove(const std::string &path) override;
	std::string SyncDirectory(const std::string &path) override;
};

} // namespace add

#endif // DEMO_ADD_DATA_CORE_POSIX_DEMO_FILES_H
