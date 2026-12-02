// Copyright 2026 ETF2L Contributors, Dave

#include "core/demo_frames.h"

#include <cstring>

#include "core/demo_format.h"

namespace add {

int32_t ReadInt32(const std::vector<uint8_t> &bytes, size_t offset)
{
	uint32_t value = 0;
	for (int i = 3; i >= 0; --i)
		value = (value << 8) | bytes[offset + i];
	return static_cast<int32_t>(value);
}

void WriteInt32(std::vector<uint8_t> &bytes, size_t offset, int32_t value)
{
	auto raw = static_cast<uint32_t>(value);
	for (int i = 0; i < 4; ++i)
		bytes[offset + i] = static_cast<uint8_t>(raw >> (8 * i));
}

void AppendInt32(std::vector<uint8_t> &bytes, int32_t value)
{
	bytes.resize(bytes.size() + 4);
	WriteInt32(bytes, bytes.size() - 4, value);
}

FrameReader::FrameReader(const std::vector<uint8_t> &demo) : demo_(demo), position_(demo::kHeaderBytes) {}

std::optional<Frame> FrameReader::Next()
{
	if (position_ >= demo_.size())
		return std::nullopt;
	size_t begin = position_;
	uint8_t command = demo_[position_];
	if (command == demo::kStop) {
		/* The engine's stop frame ends the file, with a tick of only three
		 * bytes; whatever follows belongs to it. */
		position_ = demo_.size();
		return Frame{command, 0, begin, position_, std::nullopt};
	}
	if (!Has(demo::kFrameHeaderBytes))
		return Fail("a frame header is cut off at byte " + std::to_string(begin));
	int32_t tick = ReadInt32(demo_, position_ + 1);
	position_ += demo::kFrameHeaderBytes;

	std::optional<size_t> packetInfo;
	switch (command) {
	case demo::kSignon:
	case demo::kPacket:
		packetInfo = position_;
		if (!Skip(demo::kPacketInfoBytes) || !SkipSizedData())
			return std::nullopt;
		break;
	case demo::kSyncTick:
		break;
	case demo::kConsoleCommand:
	case demo::kDataTables:
	case demo::kStringTables:
		if (!SkipSizedData())
			return std::nullopt;
		break;
	case demo::kUserCommand:
		if (!Skip(4) || !SkipSizedData())
			return std::nullopt;
		break;
	default:
		return Fail("unknown demo command " + std::to_string(command) + " at byte " + std::to_string(begin));
	}
	return Frame{command, tick, begin, position_, packetInfo};
}

bool FrameReader::Skip(size_t count)
{
	if (!Has(count)) {
		Fail("a frame is cut off at byte " + std::to_string(position_));
		return false;
	}
	position_ += count;
	return true;
}

bool FrameReader::SkipSizedData()
{
	if (!Has(4)) {
		Fail("a frame's length is cut off at byte " + std::to_string(position_));
		return false;
	}
	int32_t length = ReadInt32(demo_, position_);
	position_ += 4;
	if (length < 0) {
		Fail("a frame has the negative length " + std::to_string(length));
		return false;
	}
	return Skip(static_cast<size_t>(length));
}

std::nullopt_t FrameReader::Fail(const std::string &reason)
{
	error_ = reason;
	position_ = demo_.size();
	return std::nullopt;
}

std::string CheckDemoHeader(const std::vector<uint8_t> &demo)
{
	if (demo.size() < demo::kHeaderBytes)
		return "the file is shorter than a demo header";
	if (std::memcmp(demo.data(), demo::kMagic, sizeof(demo::kMagic)) != 0)
		return "the file is no demo (no HL2DEMO header)";
	int32_t protocol = ReadInt32(demo, demo::kProtocolOffset);
	if (protocol != demo::kDemoProtocol)
		return "demo protocol " + std::to_string(protocol) + " is not " + std::to_string(demo::kDemoProtocol);
	return "";
}

std::string CheckDemo(const std::vector<uint8_t> &demo)
{
	std::string error = CheckDemoHeader(demo);
	if (!error.empty())
		return error;
	FrameReader reader(demo);
	bool sawStop = false;
	while (std::optional<Frame> frame = reader.Next())
		sawStop = frame->command == demo::kStop;
	if (!reader.Error().empty())
		return reader.Error();
	if (!sawStop)
		return "the demo has no stop frame";
	return "";
}

} // namespace add
