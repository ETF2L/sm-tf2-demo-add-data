// Copyright 2026 ETF2L Contributors, Dave

#include "core/rewrite_collector.h"

#include <utility>

namespace add {

namespace {

/* The result of refusing one of a kind, which `hasRefused` remembers. */
CollectResult Refuse(bool &hasRefused)
{
	bool isFirstRefusal = !hasRefused;
	hasRefused = true;
	return isFirstRefusal ? CollectResult::RefusedForFirstTime : CollectResult::Refused;
}

uint64_t PoseKey(const DemoPose &pose)
{
	return (static_cast<uint64_t>(static_cast<uint32_t>(pose.Tick())) << 32) | static_cast<uint32_t>(pose.Entity());
}

} // namespace

CollectResult RewriteCollector::AddEvent(DemoEvent event)
{
	if (rewrite_.events.size() >= kMaxEventsPerRecording)
		return Refuse(hasRefusedEvents_);
	rewrite_.events.push_back(std::move(event));
	return CollectResult::Kept;
}

CollectResult RewriteCollector::SetPose(const DemoPose &pose)
{
	uint64_t key = PoseKey(pose);
	auto known = poseIndexes_.find(key);
	if (known != poseIndexes_.end()) {
		rewrite_.poses[known->second] = pose;
		return CollectResult::Kept;
	}
	if (rewrite_.poses.size() >= kMaxPosesPerRecording)
		return Refuse(hasRefusedPoses_);
	poseIndexes_.emplace(key, rewrite_.poses.size());
	rewrite_.poses.push_back(pose);
	return CollectResult::Kept;
}

} // namespace add
