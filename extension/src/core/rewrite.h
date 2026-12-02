// Copyright 2026 ETF2L Contributors, Dave
//
// The rewrite of a stopped demo: its bytes with the events put in. The
// events of a tick become one packet frame of their own with one
// svc_GameEvent message per event, right after the engine's frames of that
// tick, before its first frame of a later tick or its stop frame. The frame
// repeats the command info and sequence numbers of the packet before it, so
// a client plays it like the engine's own. Only the frames after the sync
// tick take events; the header's frame count grows by the frames put in.
//
// The poses go in first, with libtfdemo's entity pose splice, which
// writes them into the engine's own entity messages; poses it cannot place
// (an entity gone or out of the demo at the tick) are skipped and counted.
// When the splice fails, the events still go into the demo as it was.
// Without SourceMod or the engine.

#ifndef DEMO_ADD_DATA_CORE_REWRITE_H
#define DEMO_ADD_DATA_CORE_REWRITE_H

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "core/events.h"

namespace add {

/* What became of the poses: why they are not in the demo (empty when they
 * are), and how many were put in, skipped on a tick without an entity frame,
 * skipped as unplaceable, and how many hand-backs gave entities their own
 * values again. */
struct SpliceReport {
	std::string error;
	int posesSpliced = 0;
	int posesSkipped = 0;
	int posesUnplaceable = 0;
	int handbacks = 0;
};

struct RewriteResult {
	/* Why the demo could not be rewritten with its events; empty on
	 * success. */
	std::string error;
	std::vector<uint8_t> demo;
	int framesInserted = 0;
	/* Only when there were poses. */
	std::optional<SpliceReport> splice;

	bool Succeeded() const { return error.empty(); }
};

/* The demo with the events in it. A demo that is not a whole SourceTV demo
 * of demo protocol 3 is refused with the reason. */
RewriteResult InsertEvents(const std::vector<uint8_t> &demo, const std::vector<DemoEvent> &events);

/* The demo with the rewrite's poses and then its events in it. The result
 * fails only when the events cannot go in; a failed splice is told by its
 * report. */
RewriteResult RewriteDemo(const std::vector<uint8_t> &demo, const DemoRewrite &rewrite);

} // namespace add

#endif // DEMO_ADD_DATA_CORE_REWRITE_H
