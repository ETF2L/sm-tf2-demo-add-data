// Copyright 2026 ETF2L Contributors, Dave
//
// The events and poses one recording collects for the rewrite of its demo:
// the events in the order they were added, the poses at most one per entity
// and tick, a newer one in the place of the older. Each kind has a cap; the
// collector refuses what goes beyond it and tells when it refuses one of a
// kind for the first time, so that it is logged once per recording. Which
// ticks are allowed and when a recording takes events is the recorder's.
// Without SourceMod or the engine.

#ifndef DEMO_ADD_DATA_CORE_REWRITE_COLLECTOR_H
#define DEMO_ADD_DATA_CORE_REWRITE_COLLECTOR_H

#include <cstddef>
#include <cstdint>
#include <string>
#include <unordered_map>
#include <utility>

#include "core/events.h"

namespace add {

/* The most events one recording keeps. */
constexpr size_t kMaxEventsPerRecording = 65536;
/* The most poses one recording keeps: two entities at 66 ticks a second for
 * about two hours. */
constexpr size_t kMaxPosesPerRecording = 1048576;

/* What became of an event or a pose given to the collector. */
enum class CollectResult {
	Kept,
	Refused,             /* the collector holds the most it keeps of that kind */
	RefusedForFirstTime, /* refused, the first of its kind the collector refuses */
};

class RewriteCollector {
public:
	/* demoPath: the recording's demo file, relative to the game directory as
	 * the engine names it. */
	explicit RewriteCollector(std::string demoPath) { rewrite_.path = std::move(demoPath); }

	const std::string &DemoPath() const { return rewrite_.path; }

	/* Keeps the event after the ones kept before. */
	CollectResult AddEvent(DemoEvent event);
	/* Keeps the pose; it replaces a pose of the same entity and tick, which
	 * is never refused. */
	CollectResult SetPose(const DemoPose &pose);

	bool IsEmpty() const { return rewrite_.events.empty() && rewrite_.poses.empty(); }
	size_t EventCount() const { return rewrite_.events.size(); }
	size_t PoseCount() const { return rewrite_.poses.size(); }

	/* The rewrite of the recording's demo with everything kept. */
	DemoRewrite Take() && { return std::move(rewrite_); }

private:
	DemoRewrite rewrite_;
	/* The index of each pose in rewrite_.poses by its entity and tick. */
	std::unordered_map<uint64_t, size_t> poseIndexes_;
	bool hasRefusedEvents_ = false;
	bool hasRefusedPoses_ = false;
};

} // namespace add

#endif // DEMO_ADD_DATA_CORE_REWRITE_COLLECTOR_H
