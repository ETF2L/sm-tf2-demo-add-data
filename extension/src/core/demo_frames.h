// Copyright 2026 ETF2L Contributors, Dave
//
// A demo file of demo protocol 3 read frame by frame: where each frame
// begins and ends, its command and tick, and where a signon or packet frame
// keeps its command info and sequence numbers. Also the checks that a demo
// is whole, and the little-endian integers of the format. Without SourceMod
// or the engine.

#ifndef DEMO_ADD_DATA_CORE_DEMO_FRAMES_H
#define DEMO_ADD_DATA_CORE_DEMO_FRAMES_H

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace add {

/* The little-endian int32 at `offset`, which must hold four bytes. */
int32_t ReadInt32(const std::vector<uint8_t> &bytes, size_t offset);
/* Overwrites the four bytes at `offset` with `value`, little-endian. */
void WriteInt32(std::vector<uint8_t> &bytes, size_t offset, int32_t value);
/* Appends `value`, little-endian. */
void AppendInt32(std::vector<uint8_t> &bytes, int32_t value);

/* One frame of a demo: [begin, end) of its bytes. A signon or packet frame
 * has its command info and sequence numbers at packetInfo. The stop frame
 * reaches to the end of the file, with tick 0: the engine writes only three
 * bytes of its tick. */
struct Frame {
	uint8_t command;
	int32_t tick;
	size_t begin;
	size_t end;
	std::optional<size_t> packetInfo;
};

/* Reads the frames of a demo one after the other, from the end of its
 * header on; fails with the reason when a frame is cut off, has a negative
 * length or a command demo protocol 3 does not know. The demo must outlive
 * the reader. */
class FrameReader {
public:
	explicit FrameReader(const std::vector<uint8_t> &demo);
	explicit FrameReader(const std::vector<uint8_t> &&demo) = delete;

	/* Why the reading stopped before the end of the demo; empty while it
	 * did not. */
	const std::string &Error() const { return error_; }

	/* The next frame, or nothing at the end of the demo or on an error. */
	std::optional<Frame> Next();

private:
	bool Has(size_t count) const { return demo_.size() - position_ >= count; }
	bool Skip(size_t count);
	bool SkipSizedData();
	std::nullopt_t Fail(const std::string &reason);

	const std::vector<uint8_t> &demo_;
	size_t position_;
	std::string error_;
};

/* Why the demo's header is not one of demo protocol 3; empty when it is
 * one. */
std::string CheckDemoHeader(const std::vector<uint8_t> &demo);

/* Why the demo is not a whole SourceTV demo of demo protocol 3 up to its
 * stop frame; empty when it is one. */
std::string CheckDemo(const std::vector<uint8_t> &demo);

} // namespace add

#endif // DEMO_ADD_DATA_CORE_DEMO_FRAMES_H
