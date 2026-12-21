// Copyright 2026 ETF2L Contributors, Dave
//
// DemoFiles on a Windows file system, with CreateFileW, ReadFile, WriteFile,
// FlushFileBuffers, MoveFileExW and DeleteFileW; paths are UTF-8 and handed
// to Windows as UTF-16. Windows has no permission bits: the mode is reported
// as 0 and not applied. A file cannot be replaced while another program has
// it open without delete sharing, as a virus scanner may do for a moment, so
// Replace retries for a while before it gives up. Keeps no state, so the
// worker may use it while the main thread does.

#ifndef DEMO_ADD_DATA_CORE_WINDOWS_DEMO_FILES_H
#define DEMO_ADD_DATA_CORE_WINDOWS_DEMO_FILES_H

#include <chrono>
#include <string>
#include <vector>

#include "core/demo_files.h"

namespace add {

class WindowsDemoFiles : public DemoFiles {
public:
	/* How long Replace retries while the target or the source is in use. */
	static constexpr std::chrono::milliseconds kReplaceRetryTime{5000};
	static constexpr std::chrono::milliseconds kReplaceRetryInterval{100};

	explicit WindowsDemoFiles(std::chrono::milliseconds replaceRetryTime = kReplaceRetryTime)
		: replaceRetryTime_(replaceRetryTime)
	{
	}

	FileContents Read(const std::string &path) override;
	std::string WriteSynced(const std::string &path, const std::vector<uint8_t> &bytes, FileMode mode) override;
	/* MoveFileExW with write-through, so that the rename is on the disk when
	 * it returns; retried while a file is in use. */
	std::string Replace(const std::string &from, const std::string &to) override;
	/* DeleteFileW leaves a directory of that name alone. */
	void Remove(const std::string &path) override;
	/* Nothing to do: Windows cannot flush a directory, and Replace's
	 * write-through has made the rename durable already. */
	std::string SyncDirectory(const std::string &path) override;

private:
	std::chrono::milliseconds replaceRetryTime_;
};

} // namespace add

#endif // DEMO_ADD_DATA_CORE_WINDOWS_DEMO_FILES_H
