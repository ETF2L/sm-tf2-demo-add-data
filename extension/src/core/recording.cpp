// Copyright 2026 ETF2L Contributors, Dave

#include "core/recording.h"

#include <utility>

namespace add {

namespace {

static_assert(kMaxDataBytes < (1u << net::kDataLengthBits), "a record's length fits its field");

/* An update message is closed before its entries outgrow the 20 bit length
 * (in bits). */
constexpr size_t kFullUpdateBits = 512 * 1024;
static_assert(kMaxKeyLimit <= 65535, "an update holds each key once, so its entry count fits the 16 bit field");

int Log2(int powerOfTwo)
{
	int bits = 0;
	while ((1 << bits) < powerOfTwo)
		++bits;
	return bits;
}

/* An empty table with variable-length, uncompressed data. */
void WriteCreateTable(BitWriter &out, const DemoName &name, int keyLimit)
{
	out.WriteBits(net::kSvcCreateStringTable, net::kMessageTypeBits);
	out.WriteString(name.Text());
	out.WriteBits(static_cast<uint32_t>(keyLimit), 16);
	out.WriteBits(0, Log2(keyLimit) + 1); /* entries */
	out.WriteVarInt32(0);                 /* length of the entries in bits */
	out.WriteBit(false);                  /* fixed data size */
	out.WriteBit(false);                  /* compressed */
}

} // namespace

Recording::Recording(FrameSink &sink, int engineTableCount, const std::vector<const DeclaredTable *> &tables)
    : sink_(sink)
{
	for (const DeclaredTable *declared : tables) {
		int id = engineTableCount + static_cast<int>(tables_.size());
		if (id >= kMaxTablesInDemo) {
			leftOut_.push_back(declared->name);
			continue;
		}
		tables_.push_back(
			Table{declared->id, declared->name, id, Log2(declared->keyLimit), declared->keyLimit, {}, {}});
		tableIndexById_.emplace(declared->id, tables_.size() - 1);
	}
}

std::vector<uint64_t> Recording::TableIds() const
{
	std::vector<uint64_t> ids;
	for (const Table &table : tables_)
		ids.push_back(table.tableId);
	return ids;
}

void Recording::WriteTables(int tick)
{
	if (tables_.empty())
		return;
	BitWriter messages;
	for (const Table &table : tables_)
		WriteCreateTable(messages, table.name, table.keyLimit);
	sink_.WriteFrame(demo::kSignon, tick, lastSequence_, messages.Bytes());
}

AddResult Recording::Add(int tick, uint64_t tableId, const DemoName &key, const RecordData &data)
{
	auto knownTable = tableIndexById_.find(tableId);
	if (knownTable == tableIndexById_.end())
		return AddResult::NotInDemo;
	size_t tableIndex = knownTable->second;
	Table &table = tables_[tableIndex];

	auto known = table.indexByKey.find(key);
	bool isNewKey = known == table.indexByKey.end();
	if (isNewKey && static_cast<int>(table.indexByKey.size()) >= table.keyLimit)
		return AddResult::NoRoomForKey;

	if (pendingTick_ && (*pendingTick_ != tick || PendingIsFull()))
		Flush();

	int keyIndex = isNewKey ? static_cast<int>(table.indexByKey.size()) : known->second;
	if (isNewKey) {
		table.indexByKey.emplace(key, keyIndex);
		table.lastUpdateOfKey.push_back(0);
	}

	bool fitsOpenUpdate = update_ && update_->tableIndex == tableIndex &&
	                      table.lastUpdateOfKey[keyIndex] != update_->serial &&
	                      update_->entries.BitsWritten() < kFullUpdateBits;
	if (!fitsOpenUpdate) {
		CloseUpdate();
		update_.emplace(tableIndex, ++lastUpdateSerial_);
	}

	BitWriter &entries = update_->entries;
	bool followsLastKey = keyIndex == update_->lastKeyIndex + 1;
	entries.WriteBit(followsLastKey);
	if (!followsLastKey)
		entries.WriteBits(static_cast<uint32_t>(keyIndex), table.indexBits);
	entries.WriteBit(isNewKey);
	if (isNewKey) {
		entries.WriteBit(false); /* not a suffix of an earlier key */
		entries.WriteString(key.Text());
	}
	const std::vector<uint8_t> &bytes = data.Bytes();
	entries.WriteBit(!bytes.empty());
	if (!bytes.empty()) {
		entries.WriteBits(static_cast<uint32_t>(bytes.size()), net::kDataLengthBits);
		entries.WriteBytes(bytes.data(), bytes.size());
	}
	update_->entryCount++;
	update_->lastKeyIndex = keyIndex;
	table.lastUpdateOfKey[keyIndex] = update_->serial;

	pendingTick_ = tick;
	return AddResult::Added;
}

void Recording::OnEngineFrame(uint8_t command)
{
	Flush();
	if (command == demo::kPacket)
		++lastSequence_;
}

void Recording::Flush()
{
	if (!pendingTick_)
		return;
	CloseUpdate();
	sink_.WriteFrame(demo::kPacket, *pendingTick_, lastSequence_, messages_.Bytes());
	pendingTick_.reset();
	messages_ = BitWriter();
}

bool Recording::PendingIsFull() const
{
	size_t bits = messages_.BitsWritten() + (update_ ? update_->entries.BitsWritten() : 0);
	return bits / 8 >= kFullFrameBytes;
}

void Recording::CloseUpdate()
{
	if (!update_)
		return;
	messages_.WriteBits(net::kSvcUpdateStringTable, net::kMessageTypeBits);
	messages_.WriteBits(static_cast<uint32_t>(tables_[update_->tableIndex].id), net::kTableIdBits);
	messages_.WriteBit(update_->entryCount != 1);
	if (update_->entryCount != 1)
		messages_.WriteBits(static_cast<uint32_t>(update_->entryCount), 16);
	messages_.WriteBits(static_cast<uint32_t>(update_->entries.BitsWritten()), net::kUpdateLengthBits);
	messages_.Append(update_->entries);
	update_.reset();
}

} // namespace add
