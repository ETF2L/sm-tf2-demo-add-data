// Copyright 2026 ETF2L Contributors, Dave

#include "core/windows_demo_files.h"

#include <algorithm>
#include <thread>
#include <utility>

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

namespace add {

namespace {

/* The largest piece one ReadFile or WriteFile call moves. */
constexpr DWORD kMaxTransfer = 1u << 30;

std::wstring Wide(const std::string &text)
{
	if (text.empty())
		return std::wstring();
	int length = ::MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), nullptr, 0);
	std::wstring wide(static_cast<size_t>(length), L'\0');
	::MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), wide.data(), length);
	return wide;
}

std::string Utf8(const wchar_t *text, size_t length)
{
	if (length == 0)
		return std::string();
	int size = ::WideCharToMultiByte(CP_UTF8, 0, text, static_cast<int>(length), nullptr, 0, nullptr, nullptr);
	std::string narrow(static_cast<size_t>(size), '\0');
	::WideCharToMultiByte(CP_UTF8, 0, text, static_cast<int>(length), narrow.data(), size, nullptr, nullptr);
	return narrow;
}

/* Windows' text of the error in English, without the line break and the
 * full stop it ends in, like strerror's; the number when there is none. */
std::string ErrorText(DWORD code)
{
	wchar_t *buffer = nullptr;
	DWORD length = ::FormatMessageW(
		FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS, nullptr, code,
		MAKELANGID(LANG_ENGLISH, SUBLANG_ENGLISH_US), reinterpret_cast<wchar_t *>(&buffer), 0, nullptr);
	if (length == 0) {
		length = ::FormatMessageW(
			FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS, nullptr,
			code, 0, reinterpret_cast<wchar_t *>(&buffer), 0, nullptr);
	}
	if (length == 0)
		return "Windows error " + std::to_string(code);
	std::string text = Utf8(buffer, length);
	::LocalFree(buffer);
	while (!text.empty() && (text.back() == '\r' || text.back() == '\n' || text.back() == ' ' || text.back() == '.'))
		text.pop_back();
	return text;
}

std::string SystemError(const char *what, const std::string &path, DWORD code = ::GetLastError())
{
	return std::string(what) + " " + path + ": " + ErrorText(code);
}

/* An open file, closed when it goes out of scope. */
class FileHandle {
public:
	explicit FileHandle(HANDLE handle) : handle_(handle) {}
	~FileHandle()
	{
		if (IsOpen())
			::CloseHandle(handle_);
	}
	FileHandle(const FileHandle &) = delete;
	FileHandle &operator=(const FileHandle &) = delete;

	bool IsOpen() const { return handle_ != INVALID_HANDLE_VALUE; }
	HANDLE Get() const { return handle_; }

	/* False, with the last error set, when closing fails. */
	bool Close()
	{
		HANDLE handle = handle_;
		handle_ = INVALID_HANDLE_VALUE;
		return ::CloseHandle(handle) != 0;
	}

private:
	HANDLE handle_;
};

FileContents Unreadable(std::string error)
{
	FileContents contents;
	contents.error = std::move(error);
	return contents;
}

/* The errors of a file that another program holds open for now. */
bool IsInUse(DWORD code)
{
	return code == ERROR_SHARING_VIOLATION || code == ERROR_LOCK_VIOLATION || code == ERROR_ACCESS_DENIED;
}

} // namespace

FileContents WindowsDemoFiles::Read(const std::string &path)
{
	FileHandle file(::CreateFileW(Wide(path).c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
	                              nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr));
	if (!file.IsOpen())
		return Unreadable(SystemError("cannot open", path));
	LARGE_INTEGER size;
	if (!::GetFileSizeEx(file.Get(), &size))
		return Unreadable(SystemError("cannot stat", path));
	FileContents contents;
	if (static_cast<uint64_t>(size.QuadPart) > contents.bytes.max_size())
		return Unreadable("the demo " + path + " is too large to be read");

	contents.bytes.resize(static_cast<size_t>(size.QuadPart));
	size_t done = 0;
	while (done < contents.bytes.size()) {
		DWORD wanted = static_cast<DWORD>(std::min<size_t>(contents.bytes.size() - done, kMaxTransfer));
		DWORD count = 0;
		if (!::ReadFile(file.Get(), contents.bytes.data() + done, wanted, &count, nullptr))
			return Unreadable(SystemError("cannot read", path));
		if (count == 0)
			return Unreadable("the demo " + path + " got shorter while it was read");
		done += count;
	}
	return contents;
}

std::string WindowsDemoFiles::WriteSynced(const std::string &path, const std::vector<uint8_t> &bytes, FileMode)
{
	FileHandle file(::CreateFileW(Wide(path).c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL,
	                              nullptr));
	if (!file.IsOpen())
		return SystemError("cannot create", path);
	size_t done = 0;
	while (done < bytes.size()) {
		DWORD wanted = static_cast<DWORD>(std::min<size_t>(bytes.size() - done, kMaxTransfer));
		DWORD count = 0;
		if (!::WriteFile(file.Get(), bytes.data() + done, wanted, &count, nullptr))
			return SystemError("cannot write", path);
		if (count == 0)
			return SystemError("cannot write", path, ERROR_WRITE_FAULT);
		done += count;
	}
	if (!::FlushFileBuffers(file.Get()))
		return SystemError("cannot sync", path);
	if (!file.Close())
		return SystemError("cannot close", path);
	return "";
}

std::string WindowsDemoFiles::Replace(const std::string &from, const std::string &to)
{
	std::wstring source = Wide(from);
	std::wstring target = Wide(to);
	auto giveUp = std::chrono::steady_clock::now() + replaceRetryTime_;
	for (;;) {
		if (::MoveFileExW(source.c_str(), target.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH))
			return "";
		DWORD code = ::GetLastError();
		if (!IsInUse(code) || std::chrono::steady_clock::now() >= giveUp)
			return SystemError("cannot replace", to, code);
		std::this_thread::sleep_for(kReplaceRetryInterval);
	}
}

void WindowsDemoFiles::Remove(const std::string &path)
{
	::DeleteFileW(Wide(path).c_str());
}

std::string WindowsDemoFiles::SyncDirectory(const std::string &)
{
	return "";
}

} // namespace add
