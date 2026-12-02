// Copyright 2026 ETF2L Contributors, Dave
//
// What the extension adds to one demo recording: the tables it creates at
// the recording's start, their keys, and the records of the current tick,
// encoded as the engine's string table messages and written as frames of
// their own. Without SourceMod or the engine.

#ifndef DEMO_ADD_DATA_CORE_RECORDING_H
#define DEMO_ADD_DATA_CORE_RECORDING_H

#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <vector>

#include "core/bit_writer.h"
#include "core/demo_format.h"
#include "core/names.h"
#include "core/tables.h"

namespace add {

/* The pending records are written out once they exceed this, well below the
 * client's packet buffer of 288000 bytes. */
constexpr size_t kFullFrameBytes = 128 * 1024;

/* Where a recording's frames go: the demo file. A frame is a header with its
 * command and tick, the sequence numbers of a packet and the messages,
 * padded to whole bytes. */
class FrameSink {
public:
	virtual void WriteFrame(uint8_t command, int tick, int sequence, const std::vector<uint8_t> &messages) = 0;

protected:
	~FrameSink() = default;
};

enum class AddResult {
	Added,
	NotInDemo,    /* the table is not one of this recording's */
	NoRoomForKey, /* the table already has its keyLimit keys in this demo */
};

class Recording {
public:
	/* engineTableCount: the string tables the engine writes into the demo.
	 * The tables are numbered after them in the given order; those beyond
	 * kMaxTablesInDemo are left out. */
	Recording(FrameSink &sink, int engineTableCount, const std::vector<const DeclaredTable *> &tables);

	/* The tables that found no room, in the given order. */
	const std::vector<DemoName> &LeftOut() const { return leftOut_; }
	bool HasTable(uint64_t tableId) const { return tableIndexById_.count(tableId) != 0; }
	/* The ids of the tables in the demo, in their order. */
	std::vector<uint64_t> TableIds() const;

	/* Writes the signon frame that creates the tables; nothing without
	 * tables. It belongs right after the engine's first signon frame, before
	 * its string table snapshot: demo parsers number the tables in the
	 * order they meet them. */
	void WriteTables(int tick);

	/* Adds a record to the pending ones, which all share one tick: the
	 * pending records of another tick, or too many of them, are written as
	 * a frame first. */
	AddResult Add(int tick, uint64_t tableId, const DemoName &key, const RecordData &data);

	/* The engine is about to write a frame: the pending records go first.
	 * The engine's packets carry the sequence numbers the extension's
	 * frames repeat. */
	void OnEngineFrame(uint8_t command);

	/* Writes the pending records, if there are any. */
	void Flush();

private:
	/* A table of this recording, with the keys it has in the demo so far
	 * and, by key index, the serial of the last update each key was in. */
	struct Table {
		uint64_t tableId;
		DemoName name;
		int id;
		int indexBits;
		int keyLimit;
		std::map<DemoName, int> indexByKey;
		std::vector<uint64_t> lastUpdateOfKey;
	};

	/* The update message being filled: records of one table, each key once.
	 * Every update has a serial of its own, counted from 1. */
	struct OpenUpdate {
		OpenUpdate(size_t tableIndex, uint64_t serial) : tableIndex(tableIndex), serial(serial) {}

		size_t tableIndex;
		uint64_t serial;
		BitWriter entries;
		int entryCount = 0;
		int lastKeyIndex = -1;
	};

	bool PendingIsFull() const;
	void CloseUpdate();

	FrameSink &sink_;
	std::vector<Table> tables_;
	std::map<uint64_t, size_t> tableIndexById_;
	std::vector<DemoName> leftOut_;
	/* The sequence number of the engine's last packet frame, which the
	 * recorder counts from 1 in every recording. */
	int lastSequence_ = 0;

	std::optional<int> pendingTick_;
	BitWriter messages_;
	std::optional<OpenUpdate> update_;
	uint64_t lastUpdateSerial_ = 0;
};

} // namespace add

#endif // DEMO_ADD_DATA_CORE_RECORDING_H
