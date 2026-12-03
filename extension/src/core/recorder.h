// Copyright 2026 ETF2L Contributors, Dave
//
// Everything the extension does, without SourceMod or the engine: the tables
// plugins declare, the state of the stateful ones, and the recordings, which
// it follows through the engine's events and fills with records. The engine
// is behind DemoEngine; what becomes of the recordings is told to a
// RecorderListener.
//
// A recording begins when the engine starts recording: after the engine's
// first signon frame the extension writes its own that creates the tables.
// Once the engine has written the sync tick, which ends the signon, the
// recording takes records; the stateful tables' records are written first,
// at demo tick 0. Pending records are written before every frame of the
// engine and before its stop frame.
//
// A recording is a session: its demo file, the Recording that writes its
// frames, how far it got (first signon, signon, live) and the
// RewriteCollector that keeps its events and poses. The collector takes them
// while the recording is live and, once the recording has stopped, while the
// stop is told to the plugins; then it is handed to the listener as the
// recording's rewrite. When the stop comes from a new recording on the same
// file, which the engine empties for it, the rewrite is dropped instead, and
// so are the events and poses of a recording the extension leaves at its
// unload; both are reported.
//
// The engine starts a recording before it stops the running one. So the
// listener hears RecordingStarting(path) first, then RecordingStopped of the
// running recording, then its RewriteDemo, or its RewriteDropped when the new
// recording is on the same file; the rewrites of that file the listener had
// before are its own to cancel at RecordingStarting.

#ifndef DEMO_ADD_DATA_CORE_RECORDER_H
#define DEMO_ADD_DATA_CORE_RECORDER_H

#include <cstdint>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "core/events.h"
#include "core/names.h"
#include "core/recording.h"
#include "core/rewrite_collector.h"
#include "core/tables.h"

namespace add {

/* The engine as the recorder sees it: the demo file its frames go into,
 * the engine's string tables and the tick of the running recording. */
class DemoEngine : public FrameSink {
public:
	/* The string tables the engine has and writes into every demo. */
	virtual int EngineTableCount() = 0;
	/* Compares names as the engine does, without regard to case. */
	virtual bool EngineHasTable(const DemoName &name) = 0;
	/* The demo tick of the running recording. */
	virtual int RecordingTick() = 0;

protected:
	~DemoEngine() = default;
};

/* Who is told what becomes of the recordings, in the order recorder.h's
 * header comment gives. */
class RecorderListener {
public:
	/* The engine starts a recording on the demo file, which it is about to
	 * empty and record into; the file name is as the engine got it. */
	virtual void RecordingStarting(const std::string &path) = 0;
	/* The recording takes records, events and poses. */
	virtual void RecordingStarted() = 0;
	/* The recording stopped; events and poses are still taken during the
	 * call. */
	virtual void RecordingStopped() = 0;
	/* The stopped recording had events or poses: its demo is to be rewritten once
	 * the engine has closed it. */
	virtual void RewriteDemo(DemoRewrite rewrite) = 0;
	/* The stopped recording had events or poses, but its demo cannot be
	 * rewritten, for the reason given. */
	virtual void RewriteDropped(const std::string &path, const std::string &reason) = 0;
	virtual void LogError(const std::string &message) = 0;

protected:
	~RecorderListener() = default;
};

enum class DeclareResult {
	Declared,
	NameTaken,
	EngineHasTable,
};

struct Declaration {
	DeclareResult result;
	DeclaredTable *table; /* only when declared */
};

/* The results below are numbered as their enums in
 * scripting/include/demo-add-data.inc, so that the natives return them as
 * they are. */

/* DemoWriteResult of the include. */
enum class WriteResult : int32_t {
	Written = 0,
	NotRecording = 1, /* no recording takes records, or the extension did not see its start */
	NotInDemo = 2,    /* the running recording does not have the table */
	NoRoomForKey = 3, /* the key is new and the table has its keyLimit keys in this demo or its state */
	StateOnly = 4,    /* a stateful table's state took it, the demo has its keyLimit keys */
};

/* DemoEventResult of the include. */
enum class AddEventResult : int32_t {
	Added = 0,
	NotRecording = 1,   /* no recording takes events, nor is one telling its stop */
	TickOutOfRange = 2, /* before demo tick 0 or after the current demo tick */
	TooManyEvents = 3,  /* the recording has kMaxEventsPerRecording events */
	TooLong = 4,        /* longer than kMaxEventBits; told by the native, which serializes the event */
};

/* DemoPoseResult of the include. */
enum class AddPoseResult : int32_t {
	Set = 0,
	NotRecording = 1,   /* no recording takes poses, nor is one telling its stop */
	TickOutOfRange = 2, /* before demo tick 0 or after the current demo tick */
	TooManyPoses = 3,   /* the pose is new and the recording has kMaxPosesPerRecording poses */
};

class Recorder {
public:
	Recorder(DemoEngine &engine, RecorderListener &listener) : engine_(engine), listener_(listener) {}

	Declaration Declare(const DemoName &name, int keyLimit, bool isStateful);
	void Forget(const DeclaredTable *table);

	/* Writes a record at the current tick of the running recording. A
	 * stateful table keeps it also while nothing is recorded. */
	WriteResult Write(DeclaredTable &table, const DemoName &key, const RecordData &data);

	/* Keeps an event for the rewrite of the running recording, from its
	 * start (the sync tick) until the plugins were told its stop. */
	AddEventResult AddEvent(int tick, EventBits event);

	/* Keeps a pose for the rewrite of the running recording, as events are
	 * kept; it replaces an earlier pose of the same entity and tick. Only
	 * the pose's tick is checked here, the rest was by DemoPose::Parse. */
	AddPoseResult AddPose(const DemoPose &pose);

	bool TakesRecords() const { return session_ && session_->stage == Stage::Live; }
	bool TakesEvents() const { return TakesRecords() || stopping_.has_value(); }
	bool IsInDemo(const DeclaredTable &table) const
	{
		return TakesRecords() && session_->recording.HasTable(table.id);
	}
	/* The demo tick of the recording that takes events and poses, the last
	 * tick they may be added at; -1 while none does. */
	int CurrentTick() const { return TakesEvents() ? engine_.RecordingTick() : -1; }
	/* The demo file of the recording that takes events and poses, as the
	 * engine was asked to record it; nothing while none does. */
	std::optional<std::string> CurrentDemoPath() const;

	/* The engine's events: it starts a recording, which the listener is
	 * told right away; it is about to write a frame of the recording, or has
	 * written its header. */
	void OnStartRecording(std::string demoPath);
	void OnFrameHeader(uint8_t command, int tick);
	void OnFrameHeaderWritten(uint8_t command);

	/* Writes what is pending and leaves the recording alone from now on; its
	 * events and poses are dropped and logged as lost, the demo is not
	 * rewritten. */
	void Shutdown();

private:
	enum class Stage {
		FirstSignon, /* the engine writes its first signon frame */
		Signon,      /* the tables are in the demo, the signon goes on */
		Live,        /* the sync tick is written, records are taken */
	};

	/* A recording from its first signon frame on; its demo file is the
	 * collector's. */
	struct Session {
		Session(FrameSink &sink, int engineTableCount, const std::vector<const DeclaredTable *> &tables,
		        std::string demoPath)
		    : recording(sink, engineTableCount, tables), rewrite(std::move(demoPath))
		{
		}

		Recording recording;
		Stage stage = Stage::FirstSignon;
		RewriteCollector rewrite;
	};

	void Begin();
	void End();
	void WriteStates(int tick);
	void ReportNoRoom(const DeclaredTable &table, const DemoName &key);
	/* A stateful table took the record into its state, the demo has no
	 * room for its key. */
	WriteResult KeepForNextDemo(const DeclaredTable &table, const DemoName &key);
	/* The collector that takes events and poses now, or nullptr. */
	RewriteCollector *Collecting();

	DemoEngine &engine_;
	RecorderListener &listener_;
	TableRegistry tables_;

	/* The demo file of a recording the engine has started, whose first
	 * signon frame is to come. */
	std::optional<std::string> requestedPath_;
	std::optional<Session> session_;
	/* The collector of the recording whose stop the plugins are told; they
	 * may still add events and poses. */
	std::optional<RewriteCollector> stopping_;
	/* The tables whose missing room was logged since the last start: with
	 * the record dropped, and with it kept in the state only. */
	std::set<uint64_t> reportedNoRoom_;
	std::set<uint64_t> reportedStateOnly_;
};

} // namespace add

#endif // DEMO_ADD_DATA_CORE_RECORDER_H
