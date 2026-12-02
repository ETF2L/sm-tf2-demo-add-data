// Copyright 2026 ETF2L Contributors, Dave
//
// The bytes of one record as a plugin puts them together: little-endian
// numbers, never more than a record holds.

#ifndef DEMO_ADD_DATA_CORE_RECORD_BUILDER_H
#define DEMO_ADD_DATA_CORE_RECORD_BUILDER_H

#include <cstdint>
#include <cstring>

#include "core/tables.h"

namespace add {

class RecordBuilder {
public:
	/* Appends the lowest `bytes` bytes of value, the lowest first. False, and
	 * nothing changes, when the record would grow beyond kMaxDataBytes. */
	bool PutInt(uint32_t value, int bytes)
	{
		uint8_t littleEndian[4];
		for (int i = 0; i < bytes; ++i)
			littleEndian[i] = static_cast<uint8_t>(value >> (8 * i));
		return data_.Append(littleEndian, static_cast<size_t>(bytes));
	}

	bool PutFloat(float value)
	{
		uint32_t bits;
		std::memcpy(&bits, &value, sizeof(bits));
		return PutInt(bits, 4);
	}

	void Reset() { data_.Clear(); }

	const RecordData &Data() const { return data_; }

private:
	RecordData data_;
};

} // namespace add

#endif // DEMO_ADD_DATA_CORE_RECORD_BUILDER_H
