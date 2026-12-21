// Copyright 2026 ETF2L Contributors, Dave
//
// Unit tests of core/. Frames are read back here the way the engine's client
// reads string table messages: keys are compared without regard to the case
// of ASCII letters, and names and keys must be UTF-8 as tf-demo-parser wants
// them. The recorder is driven through the engine's frame sequence of a real
// recording. The rewriter works on files in memory, whose reads can hold its
// worker in the middle of a job; tests that wait for the worker do so with a
// bounded timeout. The files of the system (POSIX or Windows) are tried in a
// temp directory. Run by the builds for every architecture; the process exits
// non-zero when a check fails.

#include <algorithm>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <map>
#include <mutex>
#include <new>
#include <optional>
#include <set>
#include <string>
#include <thread>
#include <utility>
#include <variant>
#include <vector>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <filesystem>
#else
#include <sys/stat.h>
#include <unistd.h>
#endif

#include "core/demo_format.h"
#include "core/demo_frames.h"
#include "core/events.h"
#include "core/names.h"
#ifdef _WIN32
#include "core/windows_demo_files.h"
#else
#include "core/posix_demo_files.h"
#endif
#include "core/record_builder.h"
#include "core/recorder.h"
#include "core/recording.h"
#include "core/rewrite.h"
#include "core/rewrite_collector.h"
#include "core/rewrite_report.h"
#include "core/rewriter.h"
#include "core/tables.h"

using namespace add;

namespace {

int g_failures = 0;
int g_checks = 0;
const char *g_test = "";

#define CHECK(condition)                                                                  \
	do {                                                                                  \
		++g_checks;                                                                       \
		if (!(condition)) {                                                               \
			++g_failures;                                                                 \
			std::printf("FAIL %s (%s:%d): %s\n", g_test, __FILE__, __LINE__, #condition); \
		}                                                                                 \
	} while (0)

struct TestCase {
	const char *name;
	std::function<void()> body;
};

std::vector<TestCase> &Tests()
{
	static std::vector<TestCase> tests;
	return tests;
}

struct Register {
	Register(const char *name, std::function<void()> body) { Tests().push_back({name, std::move(body)}); }
};

#define TEST(name)                          \
	void name();                            \
	Register g_register_##name(#name, name); \
	void name()

/* --------------------------------------------------------------- reading */

class BitReader {
public:
	explicit BitReader(const std::vector<uint8_t> &bytes) : bytes_(bytes) {}

	size_t BitsLeft() const { return bytes_.size() * 8 - position_; }

	uint32_t ReadBits(int count)
	{
		uint32_t value = 0;
		for (int i = 0; i < count; ++i) {
			if ((bytes_[position_ / 8] >> (position_ % 8)) & 1)
				value |= 1u << i;
			++position_;
		}
		return value;
	}

	bool ReadBit() { return ReadBits(1) != 0; }

	std::string ReadString()
	{
		std::string text;
		while (char c = static_cast<char>(ReadBits(8)))
			text.push_back(c);
		return text;
	}

	uint32_t ReadVarInt32()
	{
		uint32_t value = 0;
		for (int shift = 0;; shift += 7) {
			uint32_t byte = ReadBits(8);
			value |= (byte & 0x7F) << shift;
			if (!(byte & 0x80))
				return value;
		}
	}

private:
	const std::vector<uint8_t> &bytes_;
	size_t position_ = 0;
};

std::string Folded(const std::string &text)
{
	std::string folded = text;
	for (char &c : folded) {
		if (c >= 'A' && c <= 'Z')
			c = static_cast<char>(c - 'A' + 'a');
	}
	return folded;
}

struct ReadTable {
	std::string name;
	int keyLimit;
	std::vector<std::string> keys;
	std::set<std::string> foldedKeys;
};

struct ReadRecord {
	int tableId;
	std::string key;
	std::string data;

	bool operator==(const ReadRecord &other) const
	{
		return tableId == other.tableId && key == other.key && data == other.data;
	}
};

/* What a client that already has engineTableCount tables reads from frames. */
struct Client {
	explicit Client(int engineTableCount) : tables(engineTableCount) {}

	std::vector<ReadTable> tables;
	std::vector<ReadRecord> records;
	int updateMessages = 0;
	bool valid = true;

	void Read(const std::vector<uint8_t> &bytes)
	{
		BitReader in(bytes);
		while (valid && in.BitsLeft() >= net::kMessageTypeBits) {
			uint32_t type = in.ReadBits(net::kMessageTypeBits);
			if (type == 0)
				continue;
			if (type == net::kSvcCreateStringTable)
				ReadCreate(in);
			else if (type == net::kSvcUpdateStringTable)
				ReadUpdate(in);
			else
				valid = false;
		}
	}

	void ReadCreate(BitReader &in)
	{
		ReadTable table;
		table.name = in.ReadString();
		table.keyLimit = static_cast<int>(in.ReadBits(16));
		uint32_t entries = in.ReadBits(IndexBits(table.keyLimit) + 1);
		uint32_t lengthBits = in.ReadVarInt32();
		bool fixedSize = in.ReadBit();
		bool compressed = in.ReadBit();
		for (const ReadTable &known : tables) {
			if (Folded(known.name) == Folded(table.name))
				valid = false;
		}
		valid = valid && IsUtf8(table.name) && entries == 0 && lengthBits == 0 && !fixedSize && !compressed;
		tables.push_back(table);
	}

	void ReadUpdate(BitReader &in)
	{
		++updateMessages;
		int tableId = static_cast<int>(in.ReadBits(net::kTableIdBits));
		int entries = in.ReadBit() ? static_cast<int>(in.ReadBits(16)) : 1;
		size_t lengthBits = in.ReadBits(net::kUpdateLengthBits);
		if (tableId >= static_cast<int>(tables.size())) {
			valid = false;
			return;
		}
		ReadTable &table = tables[tableId];
		int indexBits = IndexBits(table.keyLimit);

		size_t bitsBefore = in.BitsLeft();
		int lastIndex = -1;
		for (int i = 0; i < entries && valid; ++i) {
			int index = in.ReadBit() ? lastIndex + 1 : static_cast<int>(in.ReadBits(indexBits));
			lastIndex = index;
			if (in.ReadBit())
				ReadNewKey(in, table, index);
			if (index >= static_cast<int>(table.keys.size())) {
				valid = false;
				return;
			}
			std::string data;
			if (in.ReadBit()) {
				uint32_t length = in.ReadBits(net::kDataLengthBits);
				for (uint32_t byte = 0; byte < length; ++byte)
					data.push_back(static_cast<char>(in.ReadBits(8)));
			}
			records.push_back(ReadRecord{tableId, table.keys[index], data});
		}
		valid = valid && bitsBefore - in.BitsLeft() == lengthBits;
	}

	/* A new key must take the next free slot and differ from the table's
	 * keys in more than the case. */
	void ReadNewKey(BitReader &in, ReadTable &table, int index)
	{
		bool isSuffix = in.ReadBit();
		std::string key = in.ReadString();
		bool isKnown = !table.foldedKeys.insert(Folded(key)).second;
		valid = valid && !isKnown && !isSuffix && IsUtf8(key) && index == static_cast<int>(table.keys.size());
		table.keys.push_back(key);
	}

	static int IndexBits(int keyLimit)
	{
		int bits = 0;
		while ((1 << bits) < keyLimit)
			++bits;
		return bits;
	}
};

/* ---------------------------------------------------------------- engine */

struct WrittenFrame {
	uint8_t command;
	int tick;
	int sequence;
	bool isExtensions;
	std::vector<uint8_t> messages;
};

/* The engine around the recorder and the extension listening to it: a demo
 * file that logs the engine's frames and the extension's in the order they
 * are written, and a log of what the listener was told, in its order. */
struct FakeEngine : DemoEngine, RecorderListener {
	int engineTableCount = 20;
	std::set<std::string> engineTableNames{"userinfo", "downloadables"};
	int tick = 0;
	int packets = 0;
	std::vector<WrittenFrame> frames;
	std::vector<std::string> errors;
	std::vector<DemoRewrite> rewrites;
	/* The paths and reasons of the dropped rewrites. */
	std::vector<std::pair<std::string, std::string>> drops;
	std::function<void()> onStopped;
	/* "starting <path>", "started", "stopped", "rewrite <path>" and
	 * "dropped <path>", as the listener was told. */
	std::vector<std::string> told;
	int started = 0;
	int stopped = 0;
	std::function<void()> onStarted;

	void WriteFrame(uint8_t command, int frameTick, int sequence, const std::vector<uint8_t> &messages) override
	{
		frames.push_back(WrittenFrame{command, frameTick, sequence, true, messages});
	}
	int EngineTableCount() override { return engineTableCount; }
	bool EngineHasTable(const DemoName &name) override { return engineTableNames.count(name.Text()) != 0; }
	int RecordingTick() override { return tick; }
	void RecordingStarting(const std::string &path) override { told.push_back("starting " + path); }
	void RecordingStarted() override
	{
		told.push_back("started");
		++started;
		if (onStarted)
			onStarted();
	}
	void RecordingStopped() override
	{
		told.push_back("stopped");
		++stopped;
		if (onStopped)
			onStopped();
	}
	void RewriteDemo(DemoRewrite rewrite) override
	{
		told.push_back("rewrite " + rewrite.path);
		rewrites.push_back(std::move(rewrite));
	}
	void RewriteDropped(const std::string &path, const std::string &reason) override
	{
		told.push_back("dropped " + path);
		drops.emplace_back(path, reason);
	}
	void LogError(const std::string &message) override { errors.push_back(message); }

	/* The engine writes one frame of SourceTV's demo. */
	void EngineFrame(Recorder &recorder, uint8_t command)
	{
		recorder.OnFrameHeader(command, tick);
		int sequence = command == demo::kPacket ? ++packets : packets;
		frames.push_back(WrittenFrame{command, tick, sequence, false, {}});
		recorder.OnFrameHeaderWritten(command);
	}

	/* CHLTVDemoRecorder::StartRecording: the signon of a real demo, up to
	 * the sync tick (the recorder's first packet is left to the test). */
	void StartRecording(Recorder &recorder, const std::string &path = "demos/test.dem")
	{
		recorder.OnStartRecording(path);
		Signon(recorder);
	}

	/* The signon of StartRecording once the engine has stopped a running
	 * recording. */
	void Signon(Recorder &recorder)
	{
		tick = 0;
		packets = 0;
		for (uint8_t command : {demo::kSignon, demo::kDataTables, demo::kStringTables, demo::kSignon, demo::kSignon,
		                        demo::kSyncTick})
			EngineFrame(recorder, command);
	}

	void Packet(Recorder &recorder, int atTick)
	{
		tick = atTick;
		EngineFrame(recorder, demo::kPacket);
	}

	std::vector<WrittenFrame> ExtensionFrames() const
	{
		std::vector<WrittenFrame> own;
		for (const WrittenFrame &frame : frames) {
			if (frame.isExtensions)
				own.push_back(frame);
		}
		return own;
	}

	/* What a client reads from the extension's frames from `from` up to,
	 * not including, `to`. */
	Client Read(size_t from = 0, size_t to = SIZE_MAX) const
	{
		Client client(engineTableCount);
		for (size_t i = from; i < frames.size() && i < to; ++i) {
			if (frames[i].isExtensions)
				client.Read(frames[i].messages);
		}
		return client;
	}
};

/* --------------------------------------------------------------- helpers */

DemoName Name(const std::string &text)
{
	return *DemoName::ParseKey(text).name;
}

RecordData Data(const std::string &text)
{
	return *RecordData::Parse(std::vector<uint8_t>(text.begin(), text.end()));
}

struct RecordingSink : FrameSink {
	std::vector<WrittenFrame> frames;

	void WriteFrame(uint8_t command, int tick, int sequence, const std::vector<uint8_t> &messages) override
	{
		frames.push_back(WrittenFrame{command, tick, sequence, true, messages});
	}

	Client Read(int engineTableCount) const
	{
		Client client(engineTableCount);
		for (const WrittenFrame &frame : frames)
			client.Read(frame.messages);
		return client;
	}
};

/* Two declared tables, "keys" with 64 keys and "notes" with 2. */
struct TwoTables {
	TableRegistry registry;
	DeclaredTable *keys = registry.Declare(Name("keys"), 64, false);
	DeclaredTable *notes = registry.Declare(Name("notes"), 2, false);
};

AddResult Add(Recording &recording, int tick, const DeclaredTable *table, const std::string &key,
              const std::string &data)
{
	return recording.Add(tick, table->id, Name(key), Data(data));
}

WriteResult Write(Recorder &recorder, DeclaredTable *table, const std::string &key, const std::string &data)
{
	return recorder.Write(*table, Name(key), Data(data));
}

/* ----------------------------------------------------------------- names */

TEST(KeysAreFoldedToLowerCase)
{
	CHECK(Name("Player").Text() == "player");
	CHECK(Name("MiXeD_123:x").Text() == "mixed_123:x");
	CHECK(Name("Ärger").Text() == "Ärger"); /* only ASCII letters, as the engine compares them */
}

TEST(NamesAndKeysMustFitTheDemo)
{
	CHECK(DemoName::ParseKey("").error == NameError::Empty);
	CHECK(DemoName::ParseKey(std::string(255, 'k')).name.has_value());
	CHECK(DemoName::ParseKey(std::string(256, 'k')).error == NameError::TooLong);
	CHECK(DemoName::ParseKey(":key").name.has_value());
	CHECK(DemoName::ParseTableName(":table").error == NameError::LeadingColon);
	CHECK(DemoName::ParseKey("\xC3\x28").error == NameError::NotUtf8);
	CHECK(DemoName::ParseKey(std::string("a\0b", 3)).error == NameError::ContainsZero);
}

TEST(Utf8IsCheckedStrictly)
{
	CHECK(IsUtf8("plain ascii"));
	CHECK(IsUtf8("\xC3\xA4"));             /* ä */
	CHECK(IsUtf8("\xE2\x82\xAC"));         /* € */
	CHECK(IsUtf8("\xF0\x9F\x98\x80"));     /* U+1F600 */
	CHECK(!IsUtf8("\xC3"));                /* cut */
	CHECK(!IsUtf8("\xE2\x82"));            /* cut */
	CHECK(!IsUtf8("\xC0\xAF"));            /* overlong */
	CHECK(!IsUtf8("\xE0\x80\xAF"));        /* overlong */
	CHECK(!IsUtf8("\xED\xA0\x80"));        /* surrogate */
	CHECK(!IsUtf8("\xF4\x90\x80\x80"));    /* beyond U+10FFFF */
	CHECK(!IsUtf8("\x80"));                /* lone continuation */
	CHECK(!IsUtf8("\xE2\x28\xA1"));        /* bad continuation */
}

/* ---------------------------------------------------------------- tables */

TEST(KeyLimitsArePowersOfTwo)
{
	CHECK(RoundKeyLimit(1) == 2);
	CHECK(RoundKeyLimit(2) == 2);
	CHECK(RoundKeyLimit(3) == 4);
	CHECK(RoundKeyLimit(64) == 64);
	CHECK(RoundKeyLimit(65) == 128);
	CHECK(RoundKeyLimit(32768) == 32768);
}

TEST(TableNamesAreTakenOnce)
{
	TableRegistry registry;
	DeclaredTable *first = registry.Declare(Name("Notes"), 8, false);
	CHECK(first && first->name.Text() == "notes");
	CHECK(registry.Declare(Name("NOTES"), 8, false) == nullptr);
	registry.Remove(first);
	DeclaredTable *second = registry.Declare(Name("notes"), 8, false);
	CHECK(second && second->id != 0);
	CHECK(registry.Find(second->id) == second);
}

TEST(TablesKeepTheirDeclarationOrder)
{
	TableRegistry registry;
	registry.Declare(Name("zulu"), 2, false);
	registry.Declare(Name("alpha"), 2, false);
	registry.Declare(Name("mike"), 2, false);
	std::vector<std::string> names;
	for (const DeclaredTable *table : registry.InDeclarationOrder())
		names.push_back(table->name.Text());
	CHECK((names == std::vector<std::string>{"zulu", "alpha", "mike"}));
}

TEST(StateKeepsTheLastRecordPerKey)
{
	TableState state(2);
	CHECK(state.Apply(Name("a"), Data("1")));
	CHECK(state.Apply(Name("a"), Data("2")));
	CHECK(state.Apply(Name("b"), Data("3")));
	CHECK(!state.Apply(Name("c"), Data("4")));
	CHECK(state.Values().size() == 2 && state.Values().at(Name("a")) == Data("2"));
	CHECK(state.Apply(Name("a"), RecordData{}));
	CHECK(state.Values().count(Name("a")) == 0);
	CHECK(state.Apply(Name("c"), Data("4")));
}

TEST(BuilderWritesLittleEndian)
{
	RecordBuilder builder;
	CHECK(builder.PutInt(0x12, 1));
	CHECK(builder.PutInt(0xBEEF, 2));
	CHECK(builder.PutInt(static_cast<uint32_t>(-2), 4));
	CHECK(builder.PutFloat(1.0f));
	CHECK((builder.Data().Bytes() ==
	       std::vector<uint8_t>{0x12, 0xEF, 0xBE, 0xFE, 0xFF, 0xFF, 0xFF, 0x00, 0x00, 0x80, 0x3F}));
	builder.Reset();
	CHECK(builder.Data().Bytes().empty());
}

TEST(BuilderStopsAtTheRecordLimit)
{
	RecordBuilder builder;
	for (size_t i = 0; i < kMaxDataBytes - 1; ++i)
		builder.PutInt(0, 1);
	CHECK(!builder.PutInt(0, 2));
	CHECK(builder.Data().Bytes().size() == kMaxDataBytes - 1);
	CHECK(builder.PutInt(0, 1));
	CHECK(!builder.PutInt(0, 1));
}

/* ------------------------------------------------------------- recording */

TEST(TablesAreCreatedAfterTheEngines)
{
	TwoTables declared;
	RecordingSink sink;
	Recording recording(sink, 17, declared.registry.InDeclarationOrder());
	CHECK(recording.HasTable(declared.keys->id) && recording.HasTable(declared.notes->id));
	recording.WriteTables(0);

	CHECK(sink.frames.size() == 1 && sink.frames[0].command == demo::kSignon);
	Client client = sink.Read(17);
	CHECK(client.valid);
	CHECK(client.tables.size() == 19);
	CHECK(client.tables[17].name == "keys" && client.tables[17].keyLimit == 64);
	CHECK(client.tables[18].name == "notes" && client.tables[18].keyLimit == 2);
}

TEST(NoTablesNoFrames)
{
	TwoTables declared;
	RecordingSink sink;
	Recording recording(sink, 17, {});
	recording.WriteTables(0);
	CHECK(Add(recording, 1, declared.keys, "player1", "a") == AddResult::NotInDemo);
	recording.Flush();
	CHECK(sink.frames.empty());
}

TEST(RecordsOfATickMakeOneFrame)
{
	TwoTables declared;
	RecordingSink sink;
	Recording recording(sink, 17, declared.registry.InDeclarationOrder());
	recording.WriteTables(0);
	CHECK(Add(recording, 100, declared.keys, "player1", "abcd") == AddResult::Added);
	CHECK(Add(recording, 100, declared.keys, "player2", "efgh") == AddResult::Added);
	CHECK(sink.frames.size() == 1);
	recording.Flush();

	CHECK(sink.frames.size() == 2 && sink.frames[1].tick == 100 && sink.frames[1].command == demo::kPacket);
	Client client = sink.Read(17);
	CHECK(client.valid);
	CHECK(client.updateMessages == 1);
	CHECK((client.records == std::vector<ReadRecord>{{17, "player1", "abcd"}, {17, "player2", "efgh"}}));
}

TEST(ARecordOfAnotherTickWritesThePendingOnes)
{
	TwoTables declared;
	RecordingSink sink;
	Recording recording(sink, 17, declared.registry.InDeclarationOrder());
	recording.WriteTables(0);
	Add(recording, 1, declared.keys, "player1", "a");
	Add(recording, 1, declared.keys, "player2", "b");
	Add(recording, 2, declared.keys, "player2", "c");
	Add(recording, 2, declared.keys, "player3", "d");
	recording.Flush();

	CHECK(sink.frames.size() == 3 && sink.frames[1].tick == 1 && sink.frames[2].tick == 2);
	Client client = sink.Read(17);
	CHECK(client.valid);
	CHECK((client.tables[17].keys == std::vector<std::string>{"player1", "player2", "player3"}));
	CHECK((client.records == std::vector<ReadRecord>{
	                             {17, "player1", "a"}, {17, "player2", "b"}, {17, "player2", "c"}, {17, "player3", "d"}}));
}

TEST(SameKeyTwiceInATickKeepsBothRecordsInOrder)
{
	TwoTables declared;
	RecordingSink sink;
	Recording recording(sink, 17, declared.registry.InDeclarationOrder());
	recording.WriteTables(0);
	Add(recording, 5, declared.keys, "player1", "first");
	Add(recording, 5, declared.keys, "player2", "other");
	Add(recording, 5, declared.keys, "player1", "second");
	recording.Flush();

	Client client = sink.Read(17);
	CHECK(client.valid);
	CHECK(client.updateMessages == 2);
	CHECK((client.records == std::vector<ReadRecord>{
	                             {17, "player1", "first"}, {17, "player2", "other"}, {17, "player1", "second"}}));
}

TEST(TablesInterleaveInOneFrame)
{
	TwoTables declared;
	RecordingSink sink;
	Recording recording(sink, 17, declared.registry.InDeclarationOrder());
	recording.WriteTables(0);
	Add(recording, 5, declared.keys, "player1", "a");
	Add(recording, 5, declared.notes, "note", "mid fight");
	Add(recording, 5, declared.keys, "player2", "b");
	recording.Flush();

	Client client = sink.Read(17);
	CHECK(client.valid);
	CHECK((client.records ==
	       std::vector<ReadRecord>{{17, "player1", "a"}, {18, "note", "mid fight"}, {17, "player2", "b"}}));
}

TEST(EmptyAndLargestData)
{
	TwoTables declared;
	RecordingSink sink;
	Recording recording(sink, 0, declared.registry.InDeclarationOrder());
	recording.WriteTables(0);
	std::string largest(kMaxDataBytes, '\xA5');
	Add(recording, 1, declared.keys, "empty", "");
	Add(recording, 1, declared.keys, "largest", largest);
	Add(recording, 1, declared.keys, "binary", std::string("\x00\xFF\x01", 3));
	recording.Flush();

	Client client = sink.Read(0);
	CHECK(client.valid);
	CHECK((client.records ==
	       std::vector<ReadRecord>{{0, "empty", ""}, {0, "largest", largest}, {0, "binary", std::string("\x00\xFF\x01", 3)}}));
}

TEST(KeyLimitIsPerRecording)
{
	TwoTables declared;
	RecordingSink sink;
	Recording recording(sink, 17, declared.registry.InDeclarationOrder());
	CHECK(Add(recording, 1, declared.notes, "one", "1") == AddResult::Added);
	CHECK(Add(recording, 1, declared.notes, "two", "2") == AddResult::Added);
	CHECK(Add(recording, 1, declared.notes, "three", "3") == AddResult::NoRoomForKey);
	CHECK(Add(recording, 1, declared.notes, "one", "again") == AddResult::Added);

	RecordingSink nextSink;
	Recording next(nextSink, 17, declared.registry.InDeclarationOrder());
	CHECK(Add(next, 1, declared.notes, "three", "3") == AddResult::Added);
}

TEST(TheLargestKeyLimitIsUsable)
{
	TableRegistry registry;
	DeclaredTable *table = registry.Declare(Name("many"), kMaxKeyLimit, false);
	RecordingSink sink;
	Recording recording(sink, 17, registry.InDeclarationOrder());
	recording.WriteTables(0);
	int added = 0;
	for (int i = 0; i < kMaxKeyLimit; ++i)
		added += Add(recording, 1, table, "k" + std::to_string(i), "") == AddResult::Added ? 1 : 0;
	CHECK(added == kMaxKeyLimit);
	CHECK(Add(recording, 1, table, "one too many", "") == AddResult::NoRoomForKey);
	CHECK(Add(recording, 2, table, "k32767", "last") == AddResult::Added);
	recording.Flush();

	Client client = sink.Read(17);
	CHECK(client.valid);
	CHECK(client.tables[17].keyLimit == kMaxKeyLimit && client.tables[17].keys.size() == static_cast<size_t>(kMaxKeyLimit));
	CHECK(client.records.back() == (ReadRecord{17, "k32767", "last"}));
}

TEST(TablesBeyondTheClientsLimitAreLeftOutInOrder)
{
	TableRegistry registry;
	DeclaredTable *first = registry.Declare(Name("zulu"), 2, false);
	DeclaredTable *second = registry.Declare(Name("alpha"), 2, false);
	DeclaredTable *third = registry.Declare(Name("mike"), 2, false);
	RecordingSink sink;
	Recording recording(sink, kMaxTablesInDemo - 1, registry.InDeclarationOrder());
	CHECK(recording.HasTable(first->id) && !recording.HasTable(second->id) && !recording.HasTable(third->id));
	CHECK((recording.LeftOut() == std::vector<DemoName>{Name("alpha"), Name("mike")}));

	recording.WriteTables(0);
	Client client = sink.Read(kMaxTablesInDemo - 1);
	CHECK(client.valid && client.tables.size() == static_cast<size_t>(kMaxTablesInDemo));
}

TEST(ManyRecordsFillTheFrame)
{
	TwoTables declared;
	RecordingSink sink;
	Recording recording(sink, 17, declared.registry.InDeclarationOrder());
	recording.WriteTables(0);
	std::string data(kMaxDataBytes, 'x');
	int added = 0;
	while (sink.frames.size() < 2) {
		Add(recording, 9, declared.keys, "player" + std::to_string(added % 40), data);
		++added;
	}
	recording.Flush();

	CHECK(sink.frames[1].tick == 9 && sink.frames[2].tick == 9);
	CHECK(sink.frames[1].messages.size() >= kFullFrameBytes);
	CHECK(sink.frames[1].messages.size() < kFullFrameBytes + 2 * kMaxDataBytes);
	Client client = sink.Read(17);
	CHECK(client.valid);
	CHECK(client.records.size() == static_cast<size_t>(added));
	CHECK(client.updateMessages >= 2);
}

TEST(FramesRepeatTheEnginesSequence)
{
	TwoTables declared;
	RecordingSink sink;
	Recording recording(sink, 17, declared.registry.InDeclarationOrder());
	recording.OnEngineFrame(demo::kPacket);
	recording.OnEngineFrame(demo::kPacket);
	Add(recording, 3, declared.keys, "a", "1");
	recording.OnEngineFrame(demo::kPacket);
	CHECK(sink.frames.size() == 1 && sink.frames[0].sequence == 2);
}

/* -------------------------------------------------------------- recorder */

TEST(ARecordingFollowsTheEnginesFrames)
{
	FakeEngine engine;
	Recorder recorder(engine, engine);
	DeclaredTable *table = recorder.Declare(Name("e2e"), 64, false).table;
	engine.onStarted = [&]() { CHECK(Write(recorder, table, "started", "now") == WriteResult::Written); };

	CHECK(Write(recorder, table, "early", "x") == WriteResult::NotRecording);
	engine.StartRecording(recorder);
	CHECK(engine.started == 1 && recorder.TakesRecords() && recorder.IsInDemo(*table));
	engine.Packet(recorder, 0);
	engine.Packet(recorder, 1);
	CHECK(Write(recorder, table, "first", "1") == WriteResult::Written);
	CHECK(Write(recorder, table, "second", "2") == WriteResult::Written);
	engine.Packet(recorder, 2);

	/* signon, the extension's signon, datatables, stringtables, signon,
	 * signon, synctick, the start record, packet 0, packet 1, records,
	 * packet 2 */
	std::vector<uint8_t> commands;
	std::vector<bool> own;
	for (const WrittenFrame &frame : engine.frames) {
		commands.push_back(frame.command);
		own.push_back(frame.isExtensions);
	}
	CHECK((commands == std::vector<uint8_t>{demo::kSignon, demo::kSignon, demo::kDataTables, demo::kStringTables,
	                                        demo::kSignon, demo::kSignon, demo::kSyncTick, demo::kPacket, demo::kPacket,
	                                        demo::kPacket, demo::kPacket, demo::kPacket}));
	CHECK((own == std::vector<bool>{false, true, false, false, false, false, false, true, false, false, true, false}));
	CHECK(engine.frames[7].tick == 0 && engine.frames[7].sequence == 0);
	CHECK(engine.frames[10].tick == 1 && engine.frames[10].sequence == 2);

	Client client = engine.Read();
	CHECK(client.valid);
	CHECK((client.records ==
	       std::vector<ReadRecord>{{20, "started", "now"}, {20, "first", "1"}, {20, "second", "2"}}));
}

TEST(RecordsBeforeTheSyncTickAreRefused)
{
	FakeEngine engine;
	Recorder recorder(engine, engine);
	DeclaredTable *table = recorder.Declare(Name("e2e"), 64, false).table;
	recorder.OnStartRecording("demos/test.dem");
	recorder.OnFrameHeader(demo::kSignon, 0);
	recorder.OnFrameHeaderWritten(demo::kSignon);
	CHECK(!recorder.TakesRecords());
	CHECK(Write(recorder, table, "key", "x") == WriteResult::NotRecording);
}

TEST(TheStopFrameComesAfterThePendingRecords)
{
	FakeEngine engine;
	Recorder recorder(engine, engine);
	DeclaredTable *table = recorder.Declare(Name("e2e"), 64, false).table;
	engine.StartRecording(recorder);
	engine.tick = 40;
	Write(recorder, table, "last", "bye");
	engine.EngineFrame(recorder, demo::kStop);

	CHECK(engine.frames.size() >= 2);
	const WrittenFrame &records = engine.frames[engine.frames.size() - 2];
	CHECK(records.isExtensions && records.tick == 40);
	CHECK(engine.frames.back().command == demo::kStop && !engine.frames.back().isExtensions);
	CHECK(engine.stopped == 1 && !recorder.TakesRecords());
	CHECK(Write(recorder, table, "after", "x") == WriteResult::NotRecording);
}

TEST(FramesWithoutAStartAreLeftAlone)
{
	FakeEngine engine;
	Recorder recorder(engine, engine);
	DeclaredTable *table = recorder.Declare(Name("e2e"), 64, false).table;
	for (uint8_t command : {demo::kSignon, demo::kSyncTick, demo::kPacket, demo::kStop})
		engine.EngineFrame(recorder, command);
	CHECK(engine.ExtensionFrames().empty() && engine.started == 0 && engine.stopped == 0);
	CHECK(Write(recorder, table, "key", "x") == WriteResult::NotRecording);
}

TEST(ANewRecordingStopsTheRunningOne)
{
	FakeEngine engine;
	Recorder recorder(engine, engine);
	DeclaredTable *table = recorder.Declare(Name("e2e"), 64, false).table;
	engine.StartRecording(recorder);
	engine.Packet(recorder, 5);
	Write(recorder, table, "old", "1");

	/* StartRecording stops the running recording first. */
	recorder.OnStartRecording("demos/test.dem");
	engine.EngineFrame(recorder, demo::kStop);
	CHECK(engine.stopped == 1);
	size_t newStart = engine.frames.size();
	engine.StartRecording(recorder);
	engine.Packet(recorder, 0);
	Write(recorder, table, "new", "2");
	engine.Packet(recorder, 1);

	CHECK(engine.started == 2 && engine.rewrites.empty() && engine.drops.empty());
	Client client = engine.Read(newStart);
	CHECK(client.valid && client.tables.size() == 21);
	CHECK((client.records == std::vector<ReadRecord>{{20, "new", "2"}}));
}

TEST(StatefulTablesStartEveryRecordingWithTheirState)
{
	FakeEngine engine;
	Recorder recorder(engine, engine);
	DeclaredTable *state = recorder.Declare(Name("server"), 8, true).table;
	DeclaredTable *plain = recorder.Declare(Name("plain"), 8, false).table;

	CHECK(Write(recorder, state, "map", "cp_badlands") == WriteResult::NotRecording);
	CHECK(Write(recorder, state, "gone", "soon") == WriteResult::NotRecording);
	CHECK(Write(recorder, plain, "lost", "x") == WriteResult::NotRecording);
	CHECK(Write(recorder, state, "gone", "") == WriteResult::NotRecording);
	engine.StartRecording(recorder);
	engine.Packet(recorder, 0);
	Write(recorder, state, "map", "cp_sunshine");
	engine.EngineFrame(recorder, demo::kStop);

	size_t second = engine.frames.size();
	engine.StartRecording(recorder);
	engine.Packet(recorder, 0);

	Client first = engine.Read(0, second);
	CHECK(first.valid);
	CHECK((first.records[0] == ReadRecord{20, "map", "cp_badlands"}));
	Client next = engine.Read(second);
	CHECK(next.valid);
	CHECK((next.records == std::vector<ReadRecord>{{20, "map", "cp_sunshine"}}));
}

TEST(StatefulTablesHoldNoMoreKeysThanDeclared)
{
	FakeEngine engine;
	Recorder recorder(engine, engine);
	DeclaredTable *table = recorder.Declare(Name("server"), 2, true).table;
	Write(recorder, table, "a", "1");
	Write(recorder, table, "b", "2");
	CHECK(Write(recorder, table, "c", "3") == WriteResult::NoRoomForKey);
	CHECK(Write(recorder, table, "d", "4") == WriteResult::NoRoomForKey);
	CHECK(engine.errors.size() == 1);
}

TEST(AStatefulTableKeepsAKeyTheDemoHasNoRoomFor)
{
	FakeEngine engine;
	Recorder recorder(engine, engine);
	DeclaredTable *table = recorder.Declare(Name("server"), 2, true).table;
	Write(recorder, table, "a", "1");
	Write(recorder, table, "b", "2");
	engine.StartRecording(recorder);
	CHECK(Write(recorder, table, "a", "") == WriteResult::Written);
	CHECK(Write(recorder, table, "c", "3") == WriteResult::StateOnly);
	CHECK(Write(recorder, table, "d", "4") == WriteResult::NoRoomForKey);
	CHECK(engine.errors.size() == 2 &&
	      engine.errors[0] == "The table \"server\" already has its 2 keys in this demo, \"c\" is kept in its state "
	                          "for the next demo (logged once per table and recording)");

	engine.EngineFrame(recorder, demo::kStop);
	size_t next = engine.frames.size();
	engine.StartRecording(recorder);
	engine.Packet(recorder, 0);
	CHECK((engine.Read(next).records == std::vector<ReadRecord>{{20, "b", "2"}, {20, "c", "3"}}));
}

TEST(NoRoomForKeyIsLoggedOncePerTableAndRecording)
{
	FakeEngine engine;
	Recorder recorder(engine, engine);
	DeclaredTable *table = recorder.Declare(Name("small"), 2, false).table;
	engine.StartRecording(recorder);
	Write(recorder, table, "one", "1");
	Write(recorder, table, "two", "2");
	CHECK(Write(recorder, table, "three", "3") == WriteResult::NoRoomForKey);
	CHECK(Write(recorder, table, "four", "4") == WriteResult::NoRoomForKey);
	CHECK(engine.errors.size() == 1);

	engine.EngineFrame(recorder, demo::kStop);
	engine.StartRecording(recorder);
	CHECK(Write(recorder, table, "three", "3") == WriteResult::Written);
}

TEST(TooLongDataIsRefused)
{
	CHECK(RecordData::Parse(std::vector<uint8_t>(kMaxDataBytes)).has_value());
	CHECK(!RecordData::Parse(std::vector<uint8_t>(kMaxDataBytes + 1)));
	RecordData data = Data("abc");
	std::vector<uint8_t> rest(kMaxDataBytes - 2);
	CHECK(!data.Append(rest.data(), rest.size()));
	CHECK(data.Bytes().size() == 3);
	CHECK(data.Append(rest.data(), rest.size() - 1) && data.Bytes().size() == kMaxDataBytes);
}

TEST(DeclaringChecksTheEnginesNames)
{
	FakeEngine engine;
	Recorder recorder(engine, engine);
	CHECK(recorder.Declare(Name("userinfo"), 8, false).result == DeclareResult::EngineHasTable);
	CHECK(recorder.Declare(Name("mine"), 8, false).result == DeclareResult::Declared);
	CHECK(recorder.Declare(Name("MINE"), 8, false).result == DeclareResult::NameTaken);
}

TEST(TablesTheDemoCannotHoldAreLoggedByName)
{
	FakeEngine engine;
	engine.engineTableCount = kMaxTablesInDemo - 1;
	Recorder recorder(engine, engine);
	recorder.Declare(Name("first"), 2, false);
	recorder.Declare(Name("clash"), 2, false);
	recorder.Declare(Name("last"), 2, false);
	engine.engineTableNames.insert("clash"); /* a map that has such a table */
	engine.StartRecording(recorder);

	CHECK(engine.errors.size() == 2);
	CHECK(engine.errors.size() == 2 && engine.errors[0].find("\"clash\"") != std::string::npos);
	CHECK(engine.errors.size() == 2 && engine.errors[1].find("\"last\"") != std::string::npos &&
	      engine.errors[1].find("\"first\"") == std::string::npos);
	Client client = engine.Read();
	CHECK(client.valid && client.tables.size() == static_cast<size_t>(kMaxTablesInDemo) &&
	      client.tables.back().name == "first");
}

TEST(ATableDeclaredAgainDuringARecordingIsNotInThatDemo)
{
	FakeEngine engine;
	Recorder recorder(engine, engine);
	DeclaredTable *table = recorder.Declare(Name("notes"), 2, false).table;
	engine.StartRecording(recorder);
	recorder.Forget(table);
	DeclaredTable *again = recorder.Declare(Name("notes"), 64, false).table;
	CHECK(!recorder.IsInDemo(*again));
	CHECK(Write(recorder, again, "key", "x") == WriteResult::NotInDemo);

	engine.EngineFrame(recorder, demo::kStop);
	engine.StartRecording(recorder);
	CHECK(recorder.IsInDemo(*again));
	CHECK(Write(recorder, again, "key", "x") == WriteResult::Written);
}

/* ---------------------------------------------------------------- events */

/* An event of `bitCount` bits holding `value` from its lowest bit on. */
EventBits Event(uint32_t value, size_t bitCount)
{
	BitWriter bits;
	for (size_t bit = 0; bit < bitCount; ++bit)
		bits.WriteBit(bit < 32 && ((value >> bit) & 1));
	return *EventBits::Parse(bits.Bytes(), bitCount);
}

TEST(EventBitsFitAGameEventMessage)
{
	CHECK(!EventBits::Parse({}, 0));
	CHECK(!EventBits::Parse(std::vector<uint8_t>(256), 2048));
	CHECK(!EventBits::Parse(std::vector<uint8_t>(1), 9));
	std::optional<EventBits> longest = EventBits::Parse(std::vector<uint8_t>(1024), 2047);
	CHECK(longest && longest->Bytes().size() == 256 && longest->BitCount() == 2047);
}

/* A pose at origin (x, 2, 3), without angles unless given. */
DemoPose Pose(int entity, int tick, float x, std::optional<Vec3> angles = std::nullopt)
{
	return *DemoPose::Parse(entity, tick, Vec3{x, 2.0f, 3.0f}, angles).pose;
}

/* ----------------------------------------------------------------- poses */

PoseError PoseErrorOf(int entity, Vec3 origin, std::optional<Vec3> angles = std::nullopt)
{
	DemoPose::Parsed parsed = DemoPose::Parse(entity, 0, origin, angles);
	CHECK(parsed.pose.has_value() == (parsed.error == PoseError::None));
	return parsed.error;
}

TEST(APoseIsOfAnEntityOfTheEngine)
{
	Vec3 origin{0.0f, 0.0f, 0.0f};
	CHECK(PoseErrorOf(0, origin) == PoseError::None);
	CHECK(PoseErrorOf(kMaxEntities - 1, origin) == PoseError::None);
	CHECK(PoseErrorOf(-1, origin) == PoseError::EntityOutOfRange);
	CHECK(PoseErrorOf(kMaxEntities, origin) == PoseError::EntityOutOfRange);
}

TEST(APosesOriginIsFiniteAndWithinTheCoordinateLimit)
{
	float beyond = std::nextafter(kMaxCoordinate, 2 * kMaxCoordinate);
	CHECK(PoseErrorOf(1, Vec3{kMaxCoordinate, -kMaxCoordinate, 0.0f}) == PoseError::None);
	CHECK(PoseErrorOf(1, Vec3{beyond, 0.0f, 0.0f}) == PoseError::OriginOutOfRange);
	CHECK(PoseErrorOf(1, Vec3{0.0f, -beyond, 0.0f}) == PoseError::OriginOutOfRange);
	CHECK(PoseErrorOf(1, Vec3{0.0f, 0.0f, std::nanf("")}) == PoseError::OriginOutOfRange);
	CHECK(PoseErrorOf(1, Vec3{-INFINITY, 0.0f, 0.0f}) == PoseError::OriginOutOfRange);
}

TEST(APosesAnglesAreFiniteAndBelowTheAngleLimit)
{
	Vec3 origin{0.0f, 0.0f, 0.0f};
	float below = std::nextafter(kMaxAngleDegrees, 0.0f);
	CHECK(PoseErrorOf(1, origin, Vec3{below, -below, 0.0f}) == PoseError::None);
	CHECK(PoseErrorOf(1, origin, Vec3{0.0f, kMaxAngleDegrees, 0.0f}) == PoseError::AnglesOutOfRange);
	CHECK(PoseErrorOf(1, origin, Vec3{0.0f, 0.0f, -kMaxAngleDegrees}) == PoseError::AnglesOutOfRange);
	CHECK(PoseErrorOf(1, origin, Vec3{std::nanf(""), 0.0f, 0.0f}) == PoseError::AnglesOutOfRange);
	CHECK(PoseErrorOf(1, origin, Vec3{0.0f, INFINITY, 0.0f}) == PoseError::AnglesOutOfRange);
	/* The entity is checked first, then the origin. */
	CHECK(PoseErrorOf(-1, Vec3{INFINITY, 0.0f, 0.0f}, Vec3{INFINITY, 0.0f, 0.0f}) == PoseError::EntityOutOfRange);
	CHECK(PoseErrorOf(1, Vec3{INFINITY, 0.0f, 0.0f}, Vec3{INFINITY, 0.0f, 0.0f}) == PoseError::OriginOutOfRange);
}

TEST(APoseWithoutAnglesKeepsTheDemosAndAnyTickIsParsed)
{
	DemoPose::Parsed originOnly = DemoPose::Parse(7, -5, Vec3{1.0f, 2.0f, 3.0f}, std::nullopt);
	CHECK(originOnly.pose && originOnly.error == PoseError::None);
	CHECK(originOnly.pose && originOnly.pose->Entity() == 7 && originOnly.pose->Tick() == -5 &&
	      originOnly.pose->Origin().z == 3.0f && !originOnly.pose->Angles());

	DemoPose::Parsed turned = DemoPose::Parse(7, 9, Vec3{1.0f, 2.0f, 3.0f}, Vec3{0.0f, 90.0f, 0.0f});
	CHECK(turned.pose && turned.pose->Angles() && turned.pose->Angles()->y == 90.0f);
}

TEST(PoseErrorsNameTheLimits)
{
	CHECK(std::string(DescribePoseError(PoseError::EntityOutOfRange)) == "is not in [0, 2048)");
	CHECK(std::string(DescribePoseError(PoseError::OriginOutOfRange)).find("16384") != std::string::npos);
	CHECK(std::string(DescribePoseError(PoseError::AnglesOutOfRange)).find("11796480") != std::string::npos);
}

/* ----------------------------------------------------- rewrite collector */

TEST(TheCollectorKeepsEventsInTheirOrder)
{
	RewriteCollector collector("demos/test.dem");
	CHECK(collector.IsEmpty());
	CHECK(collector.AddEvent(DemoEvent{5, Event(1, 9)}) == CollectResult::Kept);
	CHECK(collector.AddEvent(DemoEvent{1, Event(2, 9)}) == CollectResult::Kept);
	CHECK(collector.AddEvent(DemoEvent{3, Event(3, 9)}) == CollectResult::Kept);
	CHECK(!collector.IsEmpty() && collector.EventCount() == 3 && collector.PoseCount() == 0);

	DemoRewrite rewrite = std::move(collector).Take();
	CHECK(rewrite.path == "demos/test.dem" && rewrite.poses.empty());
	CHECK(rewrite.events.size() == 3 && rewrite.events[0].tick == 5 && rewrite.events[1].tick == 1 &&
	      rewrite.events[2].tick == 3 && rewrite.events[2].event.Bytes() == Event(3, 9).Bytes());
}

TEST(TheCollectorReplacesAPoseOfTheSameEntityAndTick)
{
	RewriteCollector collector("demos/test.dem");
	CHECK(collector.SetPose(Pose(4, 10, 1)) == CollectResult::Kept);
	CHECK(collector.SetPose(Pose(5, 10, 2)) == CollectResult::Kept);
	CHECK(collector.SetPose(Pose(4, 9, 3)) == CollectResult::Kept);
	CHECK(collector.SetPose(Pose(4, 10, 7)) == CollectResult::Kept);
	CHECK(collector.PoseCount() == 3 && collector.EventCount() == 0);

	DemoRewrite rewrite = std::move(collector).Take();
	CHECK(rewrite.poses.size() == 3 && rewrite.poses[0].Entity() == 4 && rewrite.poses[0].Tick() == 10 &&
	      rewrite.poses[0].Origin().x == 7.0f);
	CHECK(rewrite.poses[1].Origin().x == 2.0f && rewrite.poses[2].Origin().x == 3.0f);
}

TEST(TheCollectorRefusesEventsBeyondItsCapAndTellsTheFirstRefusal)
{
	RewriteCollector collector("demos/test.dem");
	for (size_t i = 0; i < kMaxEventsPerRecording; ++i)
		collector.AddEvent(DemoEvent{1, Event(1, 9)});
	CHECK(collector.EventCount() == kMaxEventsPerRecording);
	CHECK(collector.AddEvent(DemoEvent{1, Event(1, 9)}) == CollectResult::RefusedForFirstTime);
	CHECK(collector.AddEvent(DemoEvent{1, Event(1, 9)}) == CollectResult::Refused);
	CHECK(collector.EventCount() == kMaxEventsPerRecording);
	/* Poses have a cap and a first refusal of their own. */
	CHECK(collector.SetPose(Pose(1, 1, 0)) == CollectResult::Kept);
}

TEST(TheCollectorRefusesNewPosesBeyondItsCapAndTellsTheFirstRefusal)
{
	RewriteCollector collector("demos/test.dem");
	for (size_t i = 0; i < kMaxPosesPerRecording; ++i)
		collector.SetPose(Pose(static_cast<int>(i % 1024), static_cast<int>(i / 1024), 0));
	CHECK(collector.PoseCount() == kMaxPosesPerRecording);
	CHECK(collector.SetPose(Pose(1500, 0, 0)) == CollectResult::RefusedForFirstTime);
	CHECK(collector.SetPose(Pose(1500, 1, 0)) == CollectResult::Refused);
	CHECK(collector.SetPose(Pose(3, 3, 9)) == CollectResult::Kept);
	CHECK(collector.PoseCount() == kMaxPosesPerRecording);
	CHECK(collector.AddEvent(DemoEvent{1, Event(1, 9)}) == CollectResult::Kept);
}

/* ------------------------------------------------------- recorder events */

TEST(ResultsAreNumberedAsTheIncludes)
{
	CHECK(static_cast<int>(WriteResult::Written) == 0 && static_cast<int>(WriteResult::NotRecording) == 1 &&
	      static_cast<int>(WriteResult::NotInDemo) == 2 && static_cast<int>(WriteResult::NoRoomForKey) == 3 &&
	      static_cast<int>(WriteResult::StateOnly) == 4);
	CHECK(static_cast<int>(AddEventResult::Added) == 0 && static_cast<int>(AddEventResult::NotRecording) == 1 &&
	      static_cast<int>(AddEventResult::TickOutOfRange) == 2 &&
	      static_cast<int>(AddEventResult::TooManyEvents) == 3 && static_cast<int>(AddEventResult::TooLong) == 4);
	CHECK(static_cast<int>(AddPoseResult::Set) == 0 && static_cast<int>(AddPoseResult::NotRecording) == 1 &&
	      static_cast<int>(AddPoseResult::TickOutOfRange) == 2 && static_cast<int>(AddPoseResult::TooManyPoses) == 3);
}

TEST(EventsNeedARunningRecording)
{
	FakeEngine engine;
	Recorder recorder(engine, engine);
	CHECK(recorder.AddEvent(0, Event(1, 9)) == AddEventResult::NotRecording);
	recorder.OnStartRecording("demos/test.dem");
	recorder.OnFrameHeader(demo::kSignon, 0);
	recorder.OnFrameHeaderWritten(demo::kSignon);
	CHECK(recorder.AddEvent(0, Event(1, 9)) == AddEventResult::NotRecording);

	engine.StartRecording(recorder);
	engine.Packet(recorder, 3);
	CHECK(recorder.AddEvent(1, Event(1, 9)) == AddEventResult::Added);
	engine.EngineFrame(recorder, demo::kStop);
	CHECK(recorder.AddEvent(1, Event(1, 9)) == AddEventResult::NotRecording);
	CHECK(engine.rewrites.size() == 1 && engine.rewrites[0].path == "demos/test.dem");
}

TEST(EventsAreTakenUpToTheCurrentTick)
{
	FakeEngine engine;
	Recorder recorder(engine, engine);
	engine.StartRecording(recorder);
	engine.Packet(recorder, 40);
	CHECK(recorder.AddEvent(-1, Event(1, 9)) == AddEventResult::TickOutOfRange);
	CHECK(recorder.AddEvent(41, Event(1, 9)) == AddEventResult::TickOutOfRange);
	CHECK(recorder.AddEvent(40, Event(1, 9)) == AddEventResult::Added);
	CHECK(recorder.AddEvent(0, Event(2, 9)) == AddEventResult::Added);
	CHECK(engine.ExtensionFrames().empty());
}

TEST(TheCurrentTickIsKnownWhileEventsAreTaken)
{
	FakeEngine engine;
	Recorder recorder(engine, engine);
	int tickWhileStopping = 0;
	engine.onStopped = [&]() { tickWhileStopping = recorder.CurrentTick(); };
	CHECK(recorder.CurrentTick() == -1);
	recorder.OnStartRecording("demos/test.dem");
	recorder.OnFrameHeader(demo::kSignon, 0);
	recorder.OnFrameHeaderWritten(demo::kSignon);
	CHECK(recorder.CurrentTick() == -1);

	engine.StartRecording(recorder);
	engine.Packet(recorder, 40);
	CHECK(recorder.CurrentTick() == 40);
	engine.EngineFrame(recorder, demo::kStop);
	CHECK(tickWhileStopping == 40 && recorder.CurrentTick() == -1);
}

TEST(TheDemoPathIsKnownWhileEventsAreTaken)
{
	FakeEngine engine;
	Recorder recorder(engine, engine);
	std::optional<std::string> pathWhileStopping;
	engine.onStopped = [&]() { pathWhileStopping = recorder.CurrentDemoPath(); };
	CHECK(!recorder.CurrentDemoPath());
	recorder.OnStartRecording("demos/match.dem");
	CHECK(!recorder.CurrentDemoPath());

	engine.Signon(recorder);
	CHECK(recorder.CurrentDemoPath() == std::optional<std::string>("demos/match.dem"));
	engine.EngineFrame(recorder, demo::kStop);
	CHECK(pathWhileStopping == std::optional<std::string>("demos/match.dem") && !recorder.CurrentDemoPath());
}

TEST(EventsAddedWhileTheStopIsToldAreRewritten)
{
	FakeEngine engine;
	Recorder recorder(engine, engine);
	engine.onStopped = [&]() { CHECK(recorder.AddEvent(50, Event(7, 12)) == AddEventResult::Added); };
	engine.StartRecording(recorder);
	engine.Packet(recorder, 50);
	CHECK(recorder.AddEvent(10, Event(3, 9)) == AddEventResult::Added);
	engine.EngineFrame(recorder, demo::kStop);

	CHECK(engine.stopped == 1 && engine.rewrites.size() == 1);
	const std::vector<DemoEvent> &events = engine.rewrites[0].events;
	CHECK(events.size() == 2 && events[0].tick == 10 && events[1].tick == 50 && events[1].event.BitCount() == 12);
}

TEST(ARecordingWithoutEventsIsNotRewritten)
{
	FakeEngine engine;
	Recorder recorder(engine, engine);
	engine.StartRecording(recorder);
	engine.Packet(recorder, 5);
	engine.EngineFrame(recorder, demo::kStop);
	CHECK(engine.stopped == 1 && engine.rewrites.empty());
}

TEST(EventsStayWithTheirRecording)
{
	FakeEngine engine;
	Recorder recorder(engine, engine);
	engine.StartRecording(recorder);
	engine.Packet(recorder, 5);
	recorder.AddEvent(5, Event(1, 9));
	recorder.Shutdown();
	CHECK(engine.rewrites.empty());
	CHECK(engine.errors.size() == 1 && engine.errors[0].find("demos/test.dem") != std::string::npos &&
	      engine.errors[0].find(" 1 events and 0 poses are lost") != std::string::npos);

	engine.StartRecording(recorder);
	engine.Packet(recorder, 2);
	recorder.AddEvent(2, Event(2, 9));
	engine.EngineFrame(recorder, demo::kStop);
	CHECK(engine.rewrites.size() == 1 && engine.rewrites[0].events.size() == 1 &&
	      engine.rewrites[0].events[0].tick == 2);
}

TEST(TooManyEventsAreLoggedOncePerRecording)
{
	FakeEngine engine;
	Recorder recorder(engine, engine);
	engine.StartRecording(recorder);
	engine.Packet(recorder, 1);
	for (size_t i = 0; i < kMaxEventsPerRecording; ++i)
		recorder.AddEvent(1, Event(1, 9));
	CHECK(recorder.AddEvent(1, Event(1, 9)) == AddEventResult::TooManyEvents);
	CHECK(recorder.AddEvent(1, Event(1, 9)) == AddEventResult::TooManyEvents);
	CHECK(engine.errors.size() == 1);
	engine.EngineFrame(recorder, demo::kStop);
	CHECK(engine.rewrites.size() == 1 && engine.rewrites[0].events.size() == kMaxEventsPerRecording);
}

TEST(PosesAreTakenAsEventsAre)
{
	FakeEngine engine;
	Recorder recorder(engine, engine);
	CHECK(recorder.AddPose(Pose(1, 0, 0)) == AddPoseResult::NotRecording);
	engine.onStopped = [&]() { CHECK(recorder.AddPose(Pose(1, 30, 0)) == AddPoseResult::Set); };
	engine.StartRecording(recorder);
	engine.Packet(recorder, 30);
	CHECK(recorder.AddPose(Pose(1, -1, 0)) == AddPoseResult::TickOutOfRange);
	CHECK(recorder.AddPose(Pose(1, 31, 0)) == AddPoseResult::TickOutOfRange);
	CHECK(recorder.AddPose(Pose(kMaxEntities - 1, 0, 0)) == AddPoseResult::Set);
	engine.EngineFrame(recorder, demo::kStop);
	CHECK(recorder.AddPose(Pose(1, 30, 0)) == AddPoseResult::NotRecording);
	CHECK(engine.rewrites.size() == 1 && engine.rewrites[0].poses.size() == 2 && engine.rewrites[0].events.empty());
}

TEST(ANewerPoseOfAnEntityAndTickReplacesTheOlder)
{
	FakeEngine engine;
	Recorder recorder(engine, engine);
	engine.StartRecording(recorder);
	engine.Packet(recorder, 10);
	recorder.AddPose(Pose(4, 10, 1));
	recorder.AddPose(Pose(5, 10, 2));
	recorder.AddPose(Pose(4, 9, 3));
	CHECK(recorder.AddPose(Pose(4, 10, 7, Vec3{0.0f, 90.0f, 0.0f})) == AddPoseResult::Set);
	engine.EngineFrame(recorder, demo::kStop);

	const std::vector<DemoPose> &poses = engine.rewrites[0].poses;
	CHECK(poses.size() == 3);
	CHECK(poses[0].Entity() == 4 && poses[0].Tick() == 10 && poses[0].Origin().x == 7.0f && poses[0].Angles() &&
	      poses[0].Angles()->y == 90.0f);
	CHECK(poses[1].Origin().x == 2.0f && poses[2].Origin().x == 3.0f);
}

TEST(TooManyPosesAreLoggedOncePerRecording)
{
	FakeEngine engine;
	Recorder recorder(engine, engine);
	engine.StartRecording(recorder);
	engine.Packet(recorder, 2000);
	for (size_t i = 0; i < kMaxPosesPerRecording; ++i)
		recorder.AddPose(Pose(static_cast<int>(i % 1024), static_cast<int>(i / 1024), 0));
	CHECK(recorder.AddPose(Pose(1500, 0, 0)) == AddPoseResult::TooManyPoses);
	CHECK(recorder.AddPose(Pose(1500, 1, 0)) == AddPoseResult::TooManyPoses);
	CHECK(recorder.AddPose(Pose(3, 3, 9)) == AddPoseResult::Set);
	CHECK(engine.errors.size() == 1);
	engine.EngineFrame(recorder, demo::kStop);
	CHECK(engine.rewrites.size() == 1 && engine.rewrites[0].poses.size() == kMaxPosesPerRecording);

	engine.StartRecording(recorder);
	engine.Packet(recorder, 1);
	CHECK(recorder.AddPose(Pose(1, 1, 0)) == AddPoseResult::Set);
	engine.EngineFrame(recorder, demo::kStop);
	CHECK(engine.rewrites.size() == 2 && engine.rewrites[1].poses.size() == 1);
}

TEST(PosesStayWithTheirRecording)
{
	FakeEngine engine;
	Recorder recorder(engine, engine);
	engine.StartRecording(recorder);
	engine.Packet(recorder, 5);
	recorder.AddPose(Pose(1, 5, 0));
	recorder.Shutdown();
	CHECK(engine.rewrites.empty());
}

TEST(AStoppedRecordingsRewriteKeepsItsFile)
{
	FakeEngine engine;
	Recorder recorder(engine, engine);
	engine.StartRecording(recorder);
	engine.Packet(recorder, 5);
	recorder.AddEvent(5, Event(1, 9));

	/* StartRecording stops the running recording first. */
	recorder.OnStartRecording("demos/second.dem");
	engine.EngineFrame(recorder, demo::kStop);
	CHECK(engine.rewrites.size() == 1 && engine.rewrites[0].path == "demos/test.dem");

	engine.Signon(recorder);
	engine.Packet(recorder, 3);
	recorder.AddEvent(3, Event(2, 9));
	engine.EngineFrame(recorder, demo::kStop);
	CHECK(engine.rewrites.size() == 2 && engine.rewrites[1].path == "demos/second.dem" &&
	      engine.rewrites[1].events.size() == 1 && engine.rewrites[1].events[0].tick == 3);
	CHECK(engine.drops.empty());
}

TEST(ARecordingStartedOnItsOwnFileDropsItsRewrite)
{
	FakeEngine engine;
	Recorder recorder(engine, engine);
	engine.StartRecording(recorder);
	engine.Packet(recorder, 5);
	recorder.AddEvent(5, Event(1, 9));
	recorder.AddPose(Pose(1, 5, 0));

	/* The engine empties the file to record the new demo into it. */
	recorder.OnStartRecording("demos/test.dem");
	engine.EngineFrame(recorder, demo::kStop);
	CHECK(engine.stopped == 1 && engine.rewrites.empty());
	CHECK(engine.drops.size() == 1 && engine.drops[0].first == "demos/test.dem" &&
	      engine.drops[0].second == kFileReusedReason);

	engine.Signon(recorder);
	engine.Packet(recorder, 2);
	recorder.AddEvent(2, Event(2, 9));
	engine.EngineFrame(recorder, demo::kStop);
	CHECK(engine.rewrites.size() == 1 && engine.rewrites[0].events.size() == 1 && engine.rewrites[0].poses.empty());
	CHECK(engine.drops.size() == 1);
}

TEST(TheListenerHearsANewRecordingBeforeTheStopOfTheRunningOne)
{
	FakeEngine engine;
	Recorder recorder(engine, engine);
	engine.StartRecording(recorder);
	engine.Packet(recorder, 5);
	recorder.AddEvent(5, Event(1, 9));
	recorder.OnStartRecording("demos/test.dem");
	engine.EngineFrame(recorder, demo::kStop);
	CHECK((engine.told == std::vector<std::string>{"starting demos/test.dem", "started", "starting demos/test.dem",
	                                               "stopped", "dropped demos/test.dem"}));

	engine.told.clear();
	engine.Signon(recorder);
	engine.Packet(recorder, 2);
	recorder.AddEvent(2, Event(2, 9));
	recorder.OnStartRecording("demos/second.dem");
	engine.EngineFrame(recorder, demo::kStop);
	CHECK((engine.told ==
	       std::vector<std::string>{"started", "starting demos/second.dem", "stopped", "rewrite demos/test.dem"}));
}

/* ------------------------------------------------------- demo rewriting */

/* The engine's stop frame: its command and a tick of three bytes. */
constexpr size_t kStopFrameBytes = 4;

/* A demo file of demo protocol 3, frame by frame. Every signon and packet
 * frame fills its command info with `info` and both sequence numbers with
 * `sequence`, so a copy of them can be recognized. */
struct DemoFile {
	std::vector<uint8_t> bytes;

	explicit DemoFile(int frameCount = 9)
	{
		bytes.assign(demo::kMagic, demo::kMagic + sizeof(demo::kMagic));
		bytes.resize(demo::kHeaderBytes);
		PutAt(demo::kProtocolOffset, demo::kDemoProtocol);
		PutAt(demo::kNetworkProtocolOffset, net::kProtocol);
		PutAt(demo::kFrameCountOffset, frameCount);
	}

	void PutAt(size_t offset, int32_t value)
	{
		for (int i = 0; i < 4; ++i)
			bytes[offset + i] = static_cast<uint8_t>(static_cast<uint32_t>(value) >> (8 * i));
	}
	void Put(int32_t value)
	{
		bytes.resize(bytes.size() + 4);
		PutAt(bytes.size() - 4, value);
	}
	void Header(uint8_t command, int tick)
	{
		bytes.push_back(command);
		Put(tick);
	}
	void Sized(const std::vector<uint8_t> &data)
	{
		Put(static_cast<int32_t>(data.size()));
		bytes.insert(bytes.end(), data.begin(), data.end());
	}
	void PacketLike(uint8_t command, int tick, uint8_t info, int sequence, const std::vector<uint8_t> &data)
	{
		Header(command, tick);
		bytes.insert(bytes.end(), demo::kCommandInfoBytes, info);
		Put(sequence);
		Put(sequence);
		Sized(data);
	}

	/* A recording's signon up to its sync tick, then packets at the ticks,
	 * each with one byte holding its tick, and the stop frame. */
	static DemoFile Recording(const std::vector<int> &packetTicks)
	{
		DemoFile demo;
		demo.PacketLike(demo::kSignon, 0, 0xA0, 0, {0x01});
		demo.Header(demo::kDataTables, 0);
		demo.Sized({0x02, 0x03});
		demo.Header(demo::kStringTables, 0);
		demo.Sized({0x04});
		demo.PacketLike(demo::kSignon, 0, 0xA1, 0, {0x05});
		demo.Header(demo::kSyncTick, 0);
		int sequence = 0;
		for (int tick : packetTicks) {
			demo.PacketLike(demo::kPacket, tick, static_cast<uint8_t>(0xB0 + sequence), sequence + 1,
			                {static_cast<uint8_t>(tick)});
			++sequence;
		}
		int stopTick = packetTicks.empty() ? 0 : packetTicks.back();
		demo.bytes.push_back(demo::kStop);
		for (size_t i = 0; i < kStopFrameBytes - 1; ++i)
			demo.bytes.push_back(static_cast<uint8_t>(stopTick >> (8 * i)));
		return demo;
	}
};

struct ReadFrame {
	uint8_t command;
	int tick;
	uint8_t info;
	int sequence;
	std::vector<uint8_t> data;
};

int32_t IntAt(const std::vector<uint8_t> &bytes, size_t offset)
{
	uint32_t value = 0;
	for (int i = 3; i >= 0; --i)
		value = (value << 8) | bytes[offset + i];
	return static_cast<int32_t>(value);
}

/* The frames of a demo of DemoFile's making, up to its stop frame. */
std::vector<ReadFrame> ReadFrames(const std::vector<uint8_t> &demo)
{
	std::vector<ReadFrame> frames;
	size_t at = demo::kHeaderBytes;
	while (at < demo.size()) {
		if (demo[at] == demo::kStop) {
			frames.push_back(ReadFrame{demo::kStop, 0, 0, 0, {}});
			break;
		}
		ReadFrame frame{demo[at], IntAt(demo, at + 1), 0, 0, {}};
		at += demo::kFrameHeaderBytes;
		if (frame.command == demo::kSignon || frame.command == demo::kPacket) {
			frame.info = demo[at];
			frame.sequence = IntAt(demo, at + demo::kCommandInfoBytes);
			at += demo::kPacketInfoBytes;
		}
		if (frame.command != demo::kSyncTick) {
			size_t length = static_cast<size_t>(IntAt(demo, at));
			frame.data.assign(demo.begin() + at + 4, demo.begin() + at + 4 + length);
			at += 4 + length;
		}
		frames.push_back(frame);
	}
	return frames;
}

TEST(TheFrameReaderReadsEveryFrameUpToTheStop)
{
	DemoFile demo = DemoFile::Recording({1, 2});
	demo.bytes.push_back(0xEE); /* after the stop frame, which takes it */
	FrameReader reader(demo.bytes);
	std::vector<Frame> frames;
	while (std::optional<Frame> frame = reader.Next())
		frames.push_back(*frame);
	CHECK(reader.Error().empty() && !reader.Next());

	std::vector<uint8_t> commands;
	std::vector<int32_t> ticks;
	bool isContiguous = true;
	bool hasPacketInfoBehindItsHeader = true;
	for (size_t i = 0; i < frames.size(); ++i) {
		const Frame &frame = frames[i];
		commands.push_back(frame.command);
		ticks.push_back(frame.tick);
		isContiguous = isContiguous && (i == 0 || frame.begin == frames[i - 1].end);
		bool isPacketLike = frame.command == demo::kSignon || frame.command == demo::kPacket;
		bool isBehindHeader = !frame.packetInfo || *frame.packetInfo == frame.begin + demo::kFrameHeaderBytes;
		hasPacketInfoBehindItsHeader =
			hasPacketInfoBehindItsHeader && isPacketLike == frame.packetInfo.has_value() && isBehindHeader;
	}
	CHECK((commands == std::vector<uint8_t>{demo::kSignon, demo::kDataTables, demo::kStringTables, demo::kSignon,
	                                        demo::kSyncTick, demo::kPacket, demo::kPacket, demo::kStop}));
	CHECK((ticks == std::vector<int32_t>{0, 0, 0, 0, 0, 1, 2, 0}));
	CHECK(isContiguous && hasPacketInfoBehindItsHeader);
	CHECK(frames.front().begin == demo::kHeaderBytes && frames.back().end == demo.bytes.size());
	CHECK(frames[1].end - frames[1].begin == demo::kFrameHeaderBytes + 4 + 2);
	CHECK(frames[6].end - frames[6].begin == demo::kFrameHeaderBytes + demo::kPacketInfoBytes + 4 + 1);
	CHECK(demo.bytes[*frames[6].packetInfo] == 0xB1 &&
	      IntAt(demo.bytes, *frames[6].packetInfo + demo::kCommandInfoBytes) == 2);
}

TEST(TheFrameReaderReportsACutOffFrame)
{
	DemoFile whole = DemoFile::Recording({1, 2});
	/* Without the stop frame and the last byte of the last packet's data. */
	std::vector<uint8_t> cut(whole.bytes.begin(), whole.bytes.end() - kStopFrameBytes - 1);
	FrameReader reader(cut);
	int frames = 0;
	while (reader.Next())
		++frames;
	CHECK(frames == 6);
	CHECK(reader.Error() == "a frame is cut off at byte " + std::to_string(cut.size()));
	CHECK(!reader.Next());
	CHECK(CheckDemo(cut) == reader.Error());
}

TEST(TheFrameReaderReportsANegativeLength)
{
	DemoFile demo;
	demo.Header(demo::kDataTables, 0);
	demo.Put(-1);
	demo.bytes.push_back(demo::kStop);
	FrameReader reader(demo.bytes);
	CHECK(!reader.Next());
	CHECK(reader.Error() == "a frame has the negative length -1");
}

/* The events of a frame's svc_GameEvent messages, as their values. */
std::vector<uint32_t> ReadEvents(const std::vector<uint8_t> &messages, size_t bitCount)
{
	std::vector<uint32_t> events;
	BitReader in(messages);
	while (in.BitsLeft() >= net::kMessageTypeBits + net::kEventLengthBits) {
		uint32_t type = in.ReadBits(net::kMessageTypeBits);
		if (type != net::kSvcGameEvent)
			break;
		uint32_t length = in.ReadBits(net::kEventLengthBits);
		CHECK(length == bitCount);
		events.push_back(in.ReadBits(static_cast<int>(length)));
	}
	return events;
}

std::vector<DemoEvent> Events(const std::vector<std::pair<int, uint32_t>> &ticksAndValues)
{
	std::vector<DemoEvent> events;
	for (const auto &[tick, value] : ticksAndValues)
		events.push_back(DemoEvent{tick, Event(value, 20)});
	return events;
}

TEST(EventsGoBehindTheFramesOfTheirTick)
{
	DemoFile demo = DemoFile::Recording({1, 2, 2, 3});
	RewriteResult result = InsertEvents(demo.bytes, Events({{2, 0x12345}}));
	CHECK(result.Succeeded() && result.framesInserted == 1);

	std::vector<ReadFrame> frames = ReadFrames(result.demo);
	/* signon, datatables, stringtables, signon, synctick, 1, 2, 2, event, 3, stop */
	CHECK(frames.size() == 11);
	CHECK(frames[8].command == demo::kPacket && frames[8].tick == 2);
	CHECK((ReadEvents(frames[8].data, 20) == std::vector<uint32_t>{0x12345}));
	CHECK(frames[9].tick == 3 && frames[9].data == std::vector<uint8_t>{3});
}

TEST(EventsOfATickShareAFrameInTheirOrder)
{
	DemoFile demo = DemoFile::Recording({1, 4});
	RewriteResult result = InsertEvents(demo.bytes, Events({{4, 3}, {2, 1}, {2, 2}, {4, 4}}));
	CHECK(result.Succeeded() && result.framesInserted == 2);

	std::vector<ReadFrame> frames = ReadFrames(result.demo);
	/* ..., synctick, 1, events of 2, 4, events of 4, stop */
	CHECK(frames.size() == 10);
	CHECK(frames[6].tick == 2 && (ReadEvents(frames[6].data, 20) == std::vector<uint32_t>{1, 2}));
	CHECK(frames[7].tick == 4 && !ReadEvents(frames[7].data, 20).size());
	CHECK(frames[8].tick == 4 && (ReadEvents(frames[8].data, 20) == std::vector<uint32_t>{3, 4}));
	CHECK(frames[9].command == demo::kStop);
}

TEST(EventFramesRepeatThePacketBefore)
{
	DemoFile demo = DemoFile::Recording({1, 5, 9});
	RewriteResult result = InsertEvents(demo.bytes, Events({{6, 1}}));
	std::vector<ReadFrame> frames = ReadFrames(result.demo);
	CHECK(frames[7].tick == 6 && frames[7].info == frames[6].info && frames[7].sequence == frames[6].sequence);
	CHECK(frames[6].info == 0xB1 && frames[6].sequence == 2);
}

TEST(EventsBeforeTheFirstPacketGoRightBehindTheSyncTick)
{
	DemoFile demo = DemoFile::Recording({5, 6});
	RewriteResult result = InsertEvents(demo.bytes, Events({{0, 1}}));
	std::vector<ReadFrame> frames = ReadFrames(result.demo);
	CHECK(frames[4].command == demo::kSyncTick);
	CHECK(frames[5].tick == 0 && frames[5].info == 0xA1 && (ReadEvents(frames[5].data, 20) == std::vector<uint32_t>{1}));
	CHECK(frames[6].tick == 5);
}

TEST(EventsOfTheLastTickGoBeforeTheStopAndTheRestIsKept)
{
	DemoFile demo = DemoFile::Recording({1, 2});
	demo.bytes.push_back(0xEE);
	RewriteResult result = InsertEvents(demo.bytes, Events({{2, 1}, {3, 2}}));
	CHECK(result.Succeeded() && result.framesInserted == 2);
	std::vector<ReadFrame> frames = ReadFrames(result.demo);
	CHECK(frames[7].tick == 2 && frames[8].tick == 3 && frames[9].command == demo::kStop);
	CHECK(result.demo.back() == 0xEE);
}

TEST(TheHeaderCountsTheFramesPutIn)
{
	DemoFile demo = DemoFile::Recording({1, 2, 3});
	RewriteResult result = InsertEvents(demo.bytes, Events({{1, 1}, {2, 2}, {2, 3}}));
	CHECK(IntAt(result.demo, demo::kFrameCountOffset) == 9 + 2);
	std::vector<uint8_t> unchanged(result.demo.begin(), result.demo.begin() + demo::kFrameCountOffset);
	CHECK(std::equal(unchanged.begin(), unchanged.end(), demo.bytes.begin()));
}

TEST(WithoutEventsTheDemoStaysTheSame)
{
	DemoFile demo = DemoFile::Recording({1, 2});
	RewriteResult result = InsertEvents(demo.bytes, {});
	CHECK(result.Succeeded() && result.framesInserted == 0 && result.demo == demo.bytes);
}

TEST(BrokenDemosAreRefused)
{
	std::vector<DemoEvent> events = Events({{1, 1}});
	DemoFile whole = DemoFile::Recording({1, 2});

	CHECK(!InsertEvents(std::vector<uint8_t>(100), events).Succeeded());
	DemoFile wrongMagic = whole;
	wrongMagic.bytes[0] = 'X';
	CHECK(!InsertEvents(wrongMagic.bytes, events).Succeeded());
	DemoFile wrongProtocol = whole;
	wrongProtocol.PutAt(demo::kProtocolOffset, 4);
	CHECK(!InsertEvents(wrongProtocol.bytes, events).Succeeded());

	std::vector<uint8_t> cutOff(whole.bytes.begin(), whole.bytes.end() - 10);
	RewriteResult cut = InsertEvents(cutOff, events);
	CHECK(!cut.Succeeded() && cut.demo.empty());

	DemoFile unknown = DemoFile::Recording({1});
	unknown.bytes.insert(unknown.bytes.end() - kStopFrameBytes, {9, 0, 0, 0, 0});
	CHECK(!InsertEvents(unknown.bytes, events).Succeeded());

	DemoFile noStop = DemoFile::Recording({1, 2});
	noStop.bytes.resize(noStop.bytes.size() - kStopFrameBytes);
	CHECK(InsertEvents(noStop.bytes, events).error == "the demo has no stop frame");
}

TEST(WithoutPosesTheRewriteOnlyPutsTheEventsIn)
{
	DemoFile demo = DemoFile::Recording({1, 2, 3});
	DemoRewrite rewrite{"demos/test.dem", Events({{2, 1}}), {}};
	RewriteResult result = RewriteDemo(demo.bytes, rewrite);
	CHECK(result.Succeeded() && !result.splice);
	CHECK(result.demo == InsertEvents(demo.bytes, rewrite.events).demo);
}

TEST(AFailedSpliceStillPutsTheEventsIn)
{
	/* DemoFile's data tables are no send tables: the splice refuses it. */
	DemoFile demo = DemoFile::Recording({1, 2, 3});
	DemoRewrite rewrite{"demos/test.dem", Events({{2, 1}}), {Pose(1, 2, 0)}};
	RewriteResult result = RewriteDemo(demo.bytes, rewrite);
	CHECK(result.Succeeded() && result.framesInserted == 1);
	CHECK(result.splice && !result.splice->error.empty() && result.splice->posesSpliced == 0);
	CHECK(result.demo == InsertEvents(demo.bytes, rewrite.events).demo);
}

/* -------------------------------------------------------------- rewriter */

/* How long a test waits for the rewriter's worker before its check fails. */
constexpr std::chrono::seconds kWorkerTimeout{10};

/* DemoFiles in memory, shared by the rewriter's worker and the test. Every
 * call is logged ("read <path>", "write <path>", "replace <from> <to>",
 * "remove <path>", "sync <path>"), and reads can be held until the test
 * releases them, to catch the worker in the middle of a job. */
class MemoryFiles : public DemoFiles {
public:
	void Put(const std::string &path, std::vector<uint8_t> bytes, FileMode mode = 0644)
	{
		std::lock_guard<std::mutex> lock(mutex_);
		files_[path] = File{std::move(bytes), mode};
	}

	bool Exists(const std::string &path)
	{
		std::lock_guard<std::mutex> lock(mutex_);
		return files_.count(path) != 0;
	}

	/* The file's bytes and mode; empty bytes and mode 0 when there is none. */
	std::pair<std::vector<uint8_t>, FileMode> Get(const std::string &path)
	{
		std::lock_guard<std::mutex> lock(mutex_);
		auto file = files_.find(path);
		if (file == files_.end())
			return {};
		return {file->second.bytes, file->second.mode};
	}

	std::vector<std::string> Calls()
	{
		std::lock_guard<std::mutex> lock(mutex_);
		return calls_;
	}

	/* Holds every read from now on, or those of one path, until
	 * ReleaseReads. */
	void HoldReads(const std::string &onlyPath = "")
	{
		std::lock_guard<std::mutex> lock(mutex_);
		isHoldingReads_ = true;
		heldPath_ = onlyPath;
	}

	/* Makes SyncDirectory throw, as a failed allocation would. */
	void ThrowOnSync()
	{
		std::lock_guard<std::mutex> lock(mutex_);
		isThrowingOnSync_ = true;
	}

	/* Waits until a read is held, up to kWorkerTimeout. */
	bool WaitForHeldRead()
	{
		std::unique_lock<std::mutex> lock(mutex_);
		return changed_.wait_for(lock, kWorkerTimeout, [this]() { return heldReads_ > 0; });
	}

	void ReleaseReads()
	{
		{
			std::lock_guard<std::mutex> lock(mutex_);
			isHoldingReads_ = false;
		}
		changed_.notify_all();
	}

	FileContents Read(const std::string &path) override
	{
		std::unique_lock<std::mutex> lock(mutex_);
		Log("read " + path);
		if (isHoldingReads_ && (heldPath_.empty() || heldPath_ == path)) {
			++heldReads_;
			changed_.notify_all();
			changed_.wait_for(lock, kWorkerTimeout, [this]() { return !isHoldingReads_; });
		}
		auto file = files_.find(path);
		if (file == files_.end())
			return FileContents{"cannot open " + path + ": No such file or directory", {}, 0};
		return FileContents{"", file->second.bytes, file->second.mode};
	}

	std::string WriteSynced(const std::string &path, const std::vector<uint8_t> &bytes, FileMode mode) override
	{
		std::lock_guard<std::mutex> lock(mutex_);
		Log("write " + path);
		files_[path] = File{bytes, mode};
		return "";
	}

	std::string Replace(const std::string &from, const std::string &to) override
	{
		std::lock_guard<std::mutex> lock(mutex_);
		Log("replace " + from + " " + to);
		auto file = files_.find(from);
		if (file == files_.end())
			return "cannot replace " + to + ": No such file or directory";
		files_[to] = std::move(file->second);
		files_.erase(from);
		return "";
	}

	void Remove(const std::string &path) override
	{
		std::lock_guard<std::mutex> lock(mutex_);
		Log("remove " + path);
		files_.erase(path);
	}

	std::string SyncDirectory(const std::string &path) override
	{
		std::lock_guard<std::mutex> lock(mutex_);
		Log("sync " + path);
		if (isThrowingOnSync_)
			throw std::bad_alloc();
		return "";
	}

private:
	struct File {
		std::vector<uint8_t> bytes;
		FileMode mode;
	};

	/* Under mutex_. */
	void Log(std::string call) { calls_.push_back(std::move(call)); }

	std::mutex mutex_;
	std::condition_variable changed_;
	std::map<std::string, File> files_;
	std::vector<std::string> calls_;
	bool isHoldingReads_ = false;
	std::string heldPath_;
	bool isThrowingOnSync_ = false;
	int heldReads_ = 0;
};

/* A started rewriter on files in memory that collects what it reports. It
 * releases held reads and stops at the end of the test, also after a failed
 * check. */
struct RewriterTest {
	MemoryFiles files;
	Rewriter rewriter{files};
	std::vector<RewriteReport> reports;

	RewriterTest()
	{
		rewriter.Start([this](const RewriteReport &report) { reports.push_back(report); });
	}
	~RewriterTest()
	{
		files.ReleaseReads();
		rewriter.Stop();
	}

	/* Runs game frames until `count` reports arrived, up to kWorkerTimeout. */
	bool FramesUntilReports(size_t count)
	{
		auto deadline = std::chrono::steady_clock::now() + kWorkerTimeout;
		for (;;) {
			rewriter.OnGameFrame();
			if (reports.size() >= count)
				return true;
			if (std::chrono::steady_clock::now() > deadline)
				return false;
			std::this_thread::sleep_for(std::chrono::milliseconds(1));
		}
	}
};

/* A rewrite of the demo with one event at tick 2. */
DemoRewrite RewriteOf(const std::string &path)
{
	return DemoRewrite{path, Events({{2, 1}}), {}};
}

const RewriteReport *ReportOf(const std::vector<RewriteReport> &reports, const std::string &path)
{
	for (const RewriteReport &report : reports) {
		if (report.path == path)
			return &report;
	}
	return nullptr;
}

bool IsDroppedFor(const RewriteReport &report, const std::string &reason)
{
	const auto *dropped = std::get_if<RewriteReport::Dropped>(&report.outcome);
	return dropped && dropped->reason == reason;
}

bool IsFailedWith(const RewriteReport &report, const std::string &error)
{
	const auto *failed = std::get_if<RewriteReport::Failed>(&report.outcome);
	return failed && failed->error == error;
}

TEST(AQueuedRewriteRunsOnTheNextGameFrameAndReplacesTheDemo)
{
	RewriterTest test;
	DemoFile demo = DemoFile::Recording({1, 2, 3});
	test.files.Put("/game/demos/test.dem", demo.bytes, 0640);
	DemoRewrite rewrite = RewriteOf("demos/test.dem");
	test.rewriter.Queue(rewrite, "/game/demos/test.dem");
	CHECK(test.rewriter.IsPending("demos/test.dem") && test.files.Calls().empty());

	CHECK(test.FramesUntilReports(1));
	CHECK(test.reports.size() == 1 && test.reports[0].path == "demos/test.dem" && test.reports[0].Succeeded());
	const auto *rewritten =
		test.reports.empty() ? nullptr : std::get_if<RewriteReport::Rewritten>(&test.reports[0].outcome);
	CHECK(rewritten && !rewritten->splice && rewritten->syncError.empty());
	CHECK(!test.rewriter.IsPending("demos/test.dem"));
	CHECK(test.files.Get("/game/demos/test.dem") ==
	      std::make_pair(InsertEvents(demo.bytes, rewrite.events).demo, FileMode{0640}));
	CHECK((test.files.Calls() ==
	       std::vector<std::string>{"read /game/demos/test.dem", "write /game/demos/test.dem.rewrite.tmp",
	                                "replace /game/demos/test.dem.rewrite.tmp /game/demos/test.dem",
	                                "sync /game/demos/test.dem"}));
}

TEST(AnUnreadableOrBrokenDemoStaysAsItWas)
{
	RewriterTest test;
	std::vector<uint8_t> broken{1, 2, 3};
	test.files.Put("/game/demos/broken.dem", broken);
	test.files.Put("/game/demos/broken.dem.rewrite.tmp", {9});
	test.rewriter.Queue(RewriteOf("demos/missing.dem"), "/game/demos/missing.dem");
	test.rewriter.Queue(RewriteOf("demos/broken.dem"), "/game/demos/broken.dem");

	CHECK(test.FramesUntilReports(2));
	const RewriteReport *missing = ReportOf(test.reports, "demos/missing.dem");
	CHECK(missing && IsFailedWith(*missing, "cannot open /game/demos/missing.dem: No such file or directory"));
	const RewriteReport *refused = ReportOf(test.reports, "demos/broken.dem");
	CHECK(refused && std::holds_alternative<RewriteReport::Failed>(refused->outcome) &&
	      !IsFailedWith(*refused, ""));
	CHECK(test.files.Get("/game/demos/broken.dem").first == broken);
	CHECK(!test.files.Exists("/game/demos/broken.dem.rewrite.tmp"));
	CHECK(!test.rewriter.IsPending("demos/missing.dem") && !test.rewriter.IsPending("demos/broken.dem"));
}

TEST(ADroppedRewriteIsReportedOnTheNextGameFrame)
{
	RewriterTest test;
	test.rewriter.Drop("demos/test.dem", kFileReusedReason);
	CHECK(test.rewriter.IsPending("demos/test.dem") && test.reports.empty());
	test.rewriter.OnGameFrame();
	CHECK(test.reports.size() == 1 && test.reports[0].path == "demos/test.dem" &&
	      IsDroppedFor(test.reports[0], kFileReusedReason) && !test.reports[0].Succeeded());
	CHECK(!test.rewriter.IsPending("demos/test.dem") && test.files.Calls().empty());
}

TEST(CancelDropsTheWaitingAndQueuedRewritesOfItsFile)
{
	RewriterTest test;
	DemoFile demo = DemoFile::Recording({1, 2, 3});
	test.files.Put("/game/demos/other.dem", demo.bytes);
	test.files.Put("/game/demos/test.dem", demo.bytes);
	test.files.HoldReads();
	test.rewriter.Queue(RewriteOf("demos/other.dem"), "/game/demos/other.dem");
	test.rewriter.OnGameFrame();
	CHECK(test.files.WaitForHeldRead());

	/* One rewrite of the file is queued behind the held one, one waits for
	 * the next game frame. */
	test.rewriter.Queue(RewriteOf("demos/test.dem"), "/game/demos/test.dem");
	test.rewriter.OnGameFrame();
	test.rewriter.Queue(RewriteOf("demos/test.dem"), "/game/demos/test.dem");
	test.rewriter.Cancel("demos/test.dem");
	test.rewriter.OnGameFrame();
	CHECK(test.reports.size() == 2 && IsDroppedFor(test.reports[0], kFileReusedReason) &&
	      IsDroppedFor(test.reports[1], kFileReusedReason) && test.reports[1].path == "demos/test.dem");
	CHECK(!test.rewriter.IsPending("demos/test.dem") && test.rewriter.IsPending("demos/other.dem"));

	test.files.ReleaseReads();
	CHECK(test.FramesUntilReports(3));
	CHECK(test.reports.size() == 3 && test.reports[2].path == "demos/other.dem" && test.reports[2].Succeeded());
	CHECK(test.files.Get("/game/demos/test.dem").first == demo.bytes);
	std::vector<std::string> calls = test.files.Calls();
	CHECK(std::find(calls.begin(), calls.end(), "read /game/demos/test.dem") == calls.end());
}

TEST(ACancelWhileTheRewriteRunsDropsItOnce)
{
	RewriterTest test;
	DemoFile demo = DemoFile::Recording({1, 2, 3});
	test.files.Put("/game/demos/test.dem", demo.bytes);
	test.files.HoldReads();
	test.rewriter.Queue(RewriteOf("demos/test.dem"), "/game/demos/test.dem");
	test.rewriter.OnGameFrame();
	CHECK(test.files.WaitForHeldRead());

	test.rewriter.Cancel("demos/test.dem");
	test.rewriter.OnGameFrame();
	CHECK(test.reports.size() == 1 && IsDroppedFor(test.reports[0], kFileReusedReason));
	CHECK(!test.rewriter.IsPending("demos/test.dem"));

	/* Stop waits for the job the worker runs. */
	test.files.ReleaseReads();
	CHECK(test.rewriter.Stop().empty());
	CHECK(test.reports.size() == 1);
	CHECK(test.files.Get("/game/demos/test.dem").first == demo.bytes);
	CHECK(!test.files.Exists("/game/demos/test.dem.rewrite.tmp"));
	std::vector<std::string> calls = test.files.Calls();
	CHECK(std::none_of(calls.begin(), calls.end(),
	                   [](const std::string &call) { return call.rfind("replace ", 0) == 0; }));
}

TEST(ACancelDropsARewriteThatIsNotReportedYet)
{
	RewriterTest test;
	DemoFile demo = DemoFile::Recording({1, 2, 3});
	test.files.Put("/game/demos/test.dem", demo.bytes);
	test.files.Put("/game/demos/other.dem", demo.bytes);
	test.files.HoldReads("/game/demos/other.dem");
	test.rewriter.Queue(RewriteOf("demos/test.dem"), "/game/demos/test.dem");
	test.rewriter.Queue(RewriteOf("demos/other.dem"), "/game/demos/other.dem");
	test.rewriter.OnGameFrame();

	/* The worker holds the second job, so the first one waits for its
	 * report. */
	CHECK(test.files.WaitForHeldRead());
	test.rewriter.Cancel("demos/test.dem");
	test.rewriter.OnGameFrame();
	CHECK(test.reports.size() == 1 && test.reports[0].path == "demos/test.dem" &&
	      IsDroppedFor(test.reports[0], kFileReusedReason));
	CHECK(!test.rewriter.IsPending("demos/test.dem"));
}

TEST(AReportOutlivesAnErrorOfTheBookkeeping)
{
	RewriterTest test;
	DemoFile demo = DemoFile::Recording({1, 2, 3});
	test.files.Put("/game/demos/test.dem", demo.bytes);
	test.files.ThrowOnSync();
	test.rewriter.Queue(RewriteOf("demos/test.dem"), "/game/demos/test.dem");

	CHECK(test.FramesUntilReports(1));
	CHECK(test.reports.size() == 1 && test.reports[0].Succeeded());
	CHECK(!test.rewriter.IsPending("demos/test.dem"));
}

TEST(StopReturnsTheReportsNotDelivered)
{
	RewriterTest test;
	DemoFile demo = DemoFile::Recording({1, 2, 3});
	test.files.Put("/game/demos/done.dem", demo.bytes);
	test.files.HoldReads();
	test.rewriter.Queue(RewriteOf("demos/done.dem"), "/game/demos/done.dem");
	test.rewriter.OnGameFrame();
	CHECK(test.files.WaitForHeldRead());
	test.rewriter.Drop("demos/dropped.dem", "a reason");
	test.rewriter.Queue(RewriteOf("demos/waiting.dem"), "/game/demos/waiting.dem");

	/* The worker runs the job to its end; Stop waits for it. */
	test.files.ReleaseReads();
	std::vector<RewriteReport> undelivered = test.rewriter.Stop();
	CHECK(undelivered.size() == 3 && test.reports.empty());
	const RewriteReport *done = ReportOf(undelivered, "demos/done.dem");
	CHECK(done && done->Succeeded());
	const RewriteReport *dropped = ReportOf(undelivered, "demos/dropped.dem");
	CHECK(dropped && IsDroppedFor(*dropped, "a reason"));
	const RewriteReport *waiting = ReportOf(undelivered, "demos/waiting.dem");
	CHECK(waiting && IsFailedWith(*waiting, kUnloadedReason));
	CHECK(!test.rewriter.IsPending("demos/done.dem") && !test.rewriter.IsPending("demos/waiting.dem"));
	CHECK(!test.files.Exists("/game/demos/waiting.dem"));
}

#ifndef _WIN32

TEST(PosixFilesWriteReadReplaceAndRemove)
{
	char pattern[] = "/tmp/demoadddata-tests-XXXXXX";
	const char *made = ::mkdtemp(pattern);
	CHECK(made != nullptr);
	if (!made)
		return;
	std::string directory = made;
	std::string demo = directory + "/test.dem";
	std::string temp = demo + ".rewrite.tmp";
	PosixDemoFiles files;

	CHECK(files.WriteSynced(demo, {9}, 0644).empty());
	CHECK(files.WriteSynced(temp, {1, 2, 3}, 0640).empty());
	FileContents written = files.Read(temp);
	CHECK(written.Succeeded() && (written.bytes == std::vector<uint8_t>{1, 2, 3}) && written.mode == 0640);

	CHECK(files.Replace(temp, demo).empty() && files.SyncDirectory(demo).empty());
	FileContents replaced = files.Read(demo);
	CHECK(replaced.Succeeded() && (replaced.bytes == std::vector<uint8_t>{1, 2, 3}) && replaced.mode == 0640);
	CHECK(files.Read(temp).error.rfind("cannot open " + temp + ": ", 0) == 0);
	CHECK(files.Replace(temp, demo).rfind("cannot replace " + demo + ": ", 0) == 0);

	files.Remove(demo);
	CHECK(!files.Read(demo).Succeeded());
	std::string kept = directory + "/kept";
	CHECK(::mkdir(kept.c_str(), 0755) == 0);
	files.Remove(kept);
	struct stat status;
	CHECK(::stat(kept.c_str(), &status) == 0 && S_ISDIR(status.st_mode));
	::rmdir(kept.c_str());
	CHECK(::rmdir(directory.c_str()) == 0);
}

#else

/* A new, empty directory under the system's temp directory. */
std::string MakeTempDirectory()
{
	std::filesystem::path base = std::filesystem::temp_directory_path();
	for (unsigned attempt = 0;; ++attempt) {
		std::filesystem::path directory =
			base / ("demoadddata-tests-" + std::to_string(::GetCurrentProcessId()) + "-" + std::to_string(attempt));
		if (std::filesystem::create_directory(directory))
			return directory.string();
	}
}

/* Opens the file as a scanner may: shared for reading and writing, but not
 * for deleting, so that it cannot be replaced while it is open. */
HANDLE HoldWithoutDeleteSharing(const std::string &path)
{
	return ::CreateFileA(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING,
	                     FILE_ATTRIBUTE_NORMAL, nullptr);
}

TEST(WindowsFilesWriteReadReplaceAndRemove)
{
	std::string directory = MakeTempDirectory();
	std::string demo = directory + "\\test.dem";
	std::string temp = demo + ".rewrite.tmp";
	WindowsDemoFiles files;

	CHECK(files.WriteSynced(demo, {9}, 0644).empty());
	CHECK(files.WriteSynced(temp, {1, 2, 3}, 0640).empty());
	FileContents written = files.Read(temp);
	CHECK(written.Succeeded() && (written.bytes == std::vector<uint8_t>{1, 2, 3}) && written.mode == 0);

	CHECK(files.Replace(temp, demo).empty() && files.SyncDirectory(demo).empty());
	FileContents replaced = files.Read(demo);
	CHECK(replaced.Succeeded() && (replaced.bytes == std::vector<uint8_t>{1, 2, 3}));
	CHECK(files.Read(temp).error.rfind("cannot open " + temp + ": ", 0) == 0);
	CHECK(files.Replace(temp, demo).rfind("cannot replace " + demo + ": ", 0) == 0);

	files.Remove(demo);
	CHECK(!files.Read(demo).Succeeded());
	std::string kept = directory + "\\kept";
	CHECK(std::filesystem::create_directory(kept));
	files.Remove(kept);
	CHECK(std::filesystem::is_directory(kept));
	std::filesystem::remove(kept);
	CHECK(std::filesystem::remove(directory));
}

TEST(WindowsFilesRetryReplacingAFileInUse)
{
	std::string directory = MakeTempDirectory();
	std::string demo = directory + "\\test.dem";
	std::string temp = demo + ".rewrite.tmp";
	WindowsDemoFiles files(std::chrono::milliseconds(2000));
	CHECK(files.WriteSynced(demo, {9}, 0).empty() && files.WriteSynced(temp, {1, 2}, 0).empty());

	/* Released while Replace retries: the replacement goes through. */
	HANDLE held = HoldWithoutDeleteSharing(demo);
	CHECK(held != INVALID_HANDLE_VALUE);
	std::thread release([held] {
		std::this_thread::sleep_for(std::chrono::milliseconds(300));
		::CloseHandle(held);
	});
	CHECK(files.Replace(temp, demo).empty());
	release.join();
	CHECK(files.Read(demo).bytes == (std::vector<uint8_t>{1, 2}));

	/* Held for longer than it retries: Replace gives up with the reason. */
	WindowsDemoFiles impatient(std::chrono::milliseconds(300));
	CHECK(impatient.WriteSynced(temp, {3}, 0).empty());
	held = HoldWithoutDeleteSharing(demo);
	CHECK(held != INVALID_HANDLE_VALUE);
	auto started = std::chrono::steady_clock::now();
	std::string error = impatient.Replace(temp, demo);
	auto waited = std::chrono::steady_clock::now() - started;
	::CloseHandle(held);
	CHECK(error.rfind("cannot replace " + demo + ": ", 0) == 0 && error.size() > ("cannot replace " + demo + ": ").size());
	CHECK(waited >= std::chrono::milliseconds(300) && waited < std::chrono::milliseconds(2000));
	CHECK(files.Read(demo).bytes == (std::vector<uint8_t>{1, 2}));

	files.Remove(temp);
	files.Remove(demo);
	CHECK(std::filesystem::remove(directory));
}

#endif

TEST(RewriteReportsAreDescribedInTheirLogLines)
{
	auto describe = [](RewriteReport::Outcome outcome) {
		return DescribeRewrite(RewriteReport{"demos/test.dem", std::move(outcome)});
	};
	auto isLine = [](const LogLine &line, LogSeverity severity, const std::string &text) {
		return line.severity == severity && line.text == text;
	};

	std::vector<LogLine> dropped = describe(RewriteReport::Dropped{kFileReusedReason});
	CHECK(dropped.size() == 1 &&
	      isLine(dropped[0], LogSeverity::Error,
	             "The demo demos/test.dem is not rewritten, its events and poses are lost: a new recording reuses "
	             "the file"));
	std::vector<LogLine> failed = describe(RewriteReport::Failed{"cannot open x"});
	CHECK(failed.size() == 1 &&
	      isLine(failed[0], LogSeverity::Error,
	             "The demo demos/test.dem stays as it was, its events and poses are not in it: cannot open x"));
	CHECK(describe(RewriteReport::Rewritten{}).empty());

	SpliceReport refused;
	refused.error = "no send tables";
	std::vector<LogLine> unsynced = describe(RewriteReport::Rewritten{refused, "cannot sync the directory demos"});
	CHECK(unsynced.size() == 2 &&
	      isLine(unsynced[0], LogSeverity::Error,
	             "The demo demos/test.dem is rewritten, but the rewrite may not survive a crash: cannot sync the "
	             "directory demos") &&
	      isLine(unsynced[1], LogSeverity::Error,
	             "The poses are not in the demo demos/test.dem (its events are): no send tables"));

	SpliceReport spliced;
	spliced.posesSpliced = 1;
	spliced.posesSkipped = 2;
	spliced.posesUnplaceable = 3;
	spliced.handbacks = 4;
	std::vector<LogLine> posed = describe(RewriteReport::Rewritten{spliced, ""});
	CHECK(posed.size() == 1 &&
	      isLine(posed[0], LogSeverity::Message,
	             "The demo demos/test.dem has its poses: 1 put in, 2 on ticks without entity frames, 3 of entities "
	             "missing at their tick, 4 hand-backs"));
}

TEST(UnreportedRewritesTellTheyWereNotReported)
{
	std::vector<LogLine> rewritten = DescribeUnreportedRewrite(RewriteReport{"demos/test.dem", RewriteReport::Rewritten{}});
	CHECK(rewritten.size() == 1 && rewritten[0].severity == LogSeverity::Message &&
	      rewritten[0].text == "The demo demos/test.dem is rewritten, but not reported to plugins: the extension unloaded");
	RewriteReport failed{"demos/test.dem", RewriteReport::Failed{kUnloadedReason}};
	std::vector<LogLine> lines = DescribeUnreportedRewrite(failed);
	std::vector<LogLine> expected = DescribeRewrite(failed);
	CHECK(lines.size() == 1 && expected.size() == 1 && lines[0].text == expected[0].text);
}

TEST(ShutdownWritesThePendingRecords)
{
	FakeEngine engine;
	Recorder recorder(engine, engine);
	DeclaredTable *table = recorder.Declare(Name("e2e"), 64, false).table;
	engine.StartRecording(recorder);
	engine.tick = 7;
	Write(recorder, table, "key", "x");
	recorder.Shutdown();
	CHECK(engine.frames.back().isExtensions && engine.frames.back().tick == 7);
	CHECK(!recorder.TakesRecords());
	engine.EngineFrame(recorder, demo::kPacket);
	CHECK(engine.frames.back().isExtensions == false);
}

} // namespace

int main()
{
	for (const TestCase &test : Tests()) {
		g_test = test.name;
		test.body();
	}
	std::printf("%d checks in %zu tests, %d failed\n", g_checks, Tests().size(), g_failures);
	return g_failures == 0 ? 0 : 1;
}
