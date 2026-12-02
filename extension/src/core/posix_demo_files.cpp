// Copyright 2026 ETF2L Contributors, Dave

#include "core/posix_demo_files.h"

#include <algorithm>
#include <cerrno>
#include <cstdio>
#include <cstring>
#include <utility>

#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

namespace add {

namespace {

std::string SystemError(const char *what, const std::string &path, int code = errno)
{
	return std::string(what) + " " + path + ": " + std::strerror(code);
}

/* An open file, closed when it goes out of scope. */
class FileDescriptor {
public:
	explicit FileDescriptor(int fd) : fd_(fd) {}
	~FileDescriptor()
	{
		if (fd_ >= 0)
			::close(fd_);
	}
	FileDescriptor(const FileDescriptor &) = delete;
	FileDescriptor &operator=(const FileDescriptor &) = delete;

	bool IsOpen() const { return fd_ >= 0; }
	int Get() const { return fd_; }

	/* False, with errno set, when closing fails. */
	bool Close()
	{
		int fd = fd_;
		fd_ = -1;
		return ::close(fd) == 0;
	}

private:
	int fd_;
};

FileContents Unreadable(std::string error)
{
	FileContents contents;
	contents.error = std::move(error);
	return contents;
}

} // namespace

FileContents PosixDemoFiles::Read(const std::string &path)
{
	FileDescriptor file(::open(path.c_str(), O_RDONLY | O_CLOEXEC));
	if (!file.IsOpen())
		return Unreadable(SystemError("cannot open", path));
	struct stat status;
	if (::fstat(file.Get(), &status) != 0)
		return Unreadable(SystemError("cannot stat", path));
	FileContents contents;
	if (static_cast<uint64_t>(status.st_size) > contents.bytes.max_size())
		return Unreadable("the demo " + path + " is too large to be read");
	contents.mode = status.st_mode & 07777;

	contents.bytes.resize(static_cast<size_t>(status.st_size));
	size_t done = 0;
	while (done < contents.bytes.size()) {
		ssize_t count = ::read(file.Get(), contents.bytes.data() + done, contents.bytes.size() - done);
		if (count < 0 && errno == EINTR)
			continue;
		if (count < 0)
			return Unreadable(SystemError("cannot read", path));
		if (count == 0)
			return Unreadable("the demo " + path + " got shorter while it was read");
		done += static_cast<size_t>(count);
	}
	return contents;
}

std::string PosixDemoFiles::WriteSynced(const std::string &path, const std::vector<uint8_t> &bytes, FileMode mode)
{
	FileDescriptor file(::open(path.c_str(), O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0600));
	if (!file.IsOpen())
		return SystemError("cannot create", path);
	if (::fchmod(file.Get(), static_cast<mode_t>(mode)) != 0)
		return SystemError("cannot set the mode of", path);
	size_t done = 0;
	while (done < bytes.size()) {
		ssize_t count = ::write(file.Get(), bytes.data() + done, bytes.size() - done);
		if (count < 0 && errno == EINTR)
			continue;
		if (count <= 0)
			return SystemError("cannot write", path, count < 0 ? errno : EIO);
		done += static_cast<size_t>(count);
	}
	if (::fsync(file.Get()) != 0)
		return SystemError("cannot sync", path);
	if (!file.Close())
		return SystemError("cannot close", path);
	return "";
}

std::string PosixDemoFiles::Replace(const std::string &from, const std::string &to)
{
	if (std::rename(from.c_str(), to.c_str()) != 0)
		return SystemError("cannot replace", to);
	return "";
}

void PosixDemoFiles::Remove(const std::string &path)
{
	::unlink(path.c_str());
}

std::string PosixDemoFiles::SyncDirectory(const std::string &path)
{
	size_t lastSlash = path.find_last_of('/');
	std::string directory = lastSlash == std::string::npos ? "." : path.substr(0, std::max<size_t>(lastSlash, 1));
	FileDescriptor file(::open(directory.c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC));
	if (!file.IsOpen())
		return SystemError("cannot open the directory", directory);
	if (::fsync(file.Get()) != 0)
		return SystemError("cannot sync the directory", directory);
	return "";
}

} // namespace add
