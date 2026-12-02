// Copyright 2026 ETF2L Contributors, Dave
//
// The tables plugins have declared, in the order they declared them, with the
// state of the stateful ones: the last record of each key, which every
// recording gets at its start.

#ifndef DEMO_ADD_DATA_CORE_TABLES_H
#define DEMO_ADD_DATA_CORE_TABLES_H

#include <cstddef>
#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <utility>
#include <vector>

#include "core/names.h"

namespace add {

/* A record's length is written with 14 bits. */
constexpr size_t kMaxDataBytes = 16383;
/* The key limit is written with 16 bits and must be a power of two. */
constexpr int kMinKeyLimit = 2;
constexpr int kMaxKeyLimit = 32768;

/* The smallest allowed key limit that holds `wanted` keys, wanted 1 to
 * kMaxKeyLimit. */
int RoundKeyLimit(int wanted);

/* The bytes of one record, never more than kMaxDataBytes; empty is a record
 * without data. */
class RecordData {
public:
	RecordData() = default;

	/* The bytes as a record, or nothing when they are too many. */
	static std::optional<RecordData> Parse(std::vector<uint8_t> bytes)
	{
		if (bytes.size() > kMaxDataBytes)
			return std::nullopt;
		return RecordData(std::move(bytes));
	}

	/* Appends the bytes; false, and nothing changes, when the record would
	 * grow beyond kMaxDataBytes. */
	bool Append(const uint8_t *data, size_t length)
	{
		if (length > kMaxDataBytes - bytes_.size())
			return false;
		bytes_.insert(bytes_.end(), data, data + length);
		return true;
	}

	void Clear() { bytes_.clear(); }

	const std::vector<uint8_t> &Bytes() const { return bytes_; }
	bool operator==(const RecordData &other) const { return bytes_ == other.bytes_; }

private:
	explicit RecordData(std::vector<uint8_t> bytes) : bytes_(std::move(bytes)) {}

	std::vector<uint8_t> bytes_;
};

/* The last record of each key of a stateful table; an empty record removes
 * its key. Holds at most keyLimit keys. */
class TableState {
public:
	explicit TableState(int keyLimit) : keyLimit_(keyLimit) {}

	/* False, and nothing changes, when the key is new and the state holds
	 * keyLimit keys. */
	bool Apply(const DemoName &key, const RecordData &data);

	const std::map<DemoName, RecordData> &Values() const { return values_; }

private:
	int keyLimit_;
	std::map<DemoName, RecordData> values_;
};

/* A table as a plugin declared it. The key limit is a power of two between
 * kMinKeyLimit and kMaxKeyLimit. The id tells two declarations of one name
 * apart. */
struct DeclaredTable {
	uint64_t id;
	DemoName name;
	int keyLimit;
	std::optional<TableState> state; /* only for a stateful table */
};

class TableRegistry {
public:
	/* The new table, or nullptr when a table of that name is declared. */
	DeclaredTable *Declare(const DemoName &name, int keyLimit, bool isStateful);
	void Remove(const DeclaredTable *table);

	bool IsDeclared(const DemoName &name) const;
	/* The table with this id, or nullptr after it was removed. */
	DeclaredTable *Find(uint64_t id) const;
	std::vector<const DeclaredTable *> InDeclarationOrder() const;

private:
	std::vector<std::unique_ptr<DeclaredTable>> tables_;
	uint64_t nextId_ = 1;
};

} // namespace add

#endif // DEMO_ADD_DATA_CORE_TABLES_H
