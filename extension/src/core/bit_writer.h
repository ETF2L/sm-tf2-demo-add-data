// Copyright 2026 ETF2L Contributors, Dave
//
// Writes bits the way the engine's bf_write does: the first bit written is
// the lowest bit of the first byte.

#ifndef DEMO_ADD_DATA_CORE_BIT_WRITER_H
#define DEMO_ADD_DATA_CORE_BIT_WRITER_H

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace add {

class BitWriter {
public:
	size_t BitsWritten() const { return bits_; }

	void WriteBit(bool bit) { WriteBits(bit ? 1 : 0, 1); }

	/* The lowest `count` bits of `value`, count up to 32. */
	void WriteBits(uint32_t value, int count)
	{
		for (int i = 0; i < count; ++i) {
			if (bits_ % 8 == 0)
				bytes_.push_back(0);
			if ((value >> i) & 1)
				bytes_.back() |= static_cast<uint8_t>(1u << (bits_ % 8));
			++bits_;
		}
	}

	/* Whole bytes: copied as they are on a byte boundary, otherwise each
	 * split over the free bits of the last byte and a new one. */
	void WriteBytes(const uint8_t *data, size_t length)
	{
		size_t offset = bits_ % 8;
		bits_ += length * 8;
		if (offset == 0) {
			bytes_.insert(bytes_.end(), data, data + length);
			return;
		}
		bytes_.reserve(bytes_.size() + length);
		for (size_t i = 0; i < length; ++i) {
			bytes_.back() |= static_cast<uint8_t>(data[i] << offset);
			bytes_.push_back(static_cast<uint8_t>(data[i] >> (8 - offset)));
		}
	}

	/* The characters and their terminating zero. */
	void WriteString(const std::string &text)
	{
		WriteBytes(reinterpret_cast<const uint8_t *>(text.c_str()), text.size() + 1);
	}

	/* Seven bits per byte, the lowest first, the top bit set on all but the last byte. */
	void WriteVarInt32(uint32_t value)
	{
		while (value > 0x7F) {
			WriteBits((value & 0x7F) | 0x80, 8);
			value >>= 7;
		}
		WriteBits(value, 8);
	}

	/* Everything another writer wrote, bit for bit. */
	void Append(const BitWriter &other)
	{
		size_t wholeBytes = other.bits_ / 8;
		WriteBytes(other.bytes_.data(), wholeBytes);
		if (other.bits_ % 8 != 0)
			WriteBits(other.bytes_.back(), static_cast<int>(other.bits_ % 8));
	}

	/* The bytes written so far; the unused bits of the last byte are zero. */
	const std::vector<uint8_t> &Bytes() const { return bytes_; }

private:
	std::vector<uint8_t> bytes_;
	size_t bits_ = 0;
};

} // namespace add

#endif // DEMO_ADD_DATA_CORE_BIT_WRITER_H
