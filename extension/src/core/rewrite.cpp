// Copyright 2026 ETF2L Contributors, Dave

#include "core/rewrite.h"

#include <algorithm>
#include <exception>
#include <optional>
#include <utility>

#include "core/bit_writer.h"
#include "core/demo_format.h"
#include "core/demo_frames.h"
#include "tfdemo/splice.hpp"

namespace add {

namespace {

/* A packet frame at `tick` with one svc_GameEvent per event, repeating the
 * command info and sequence numbers found at packetInfo. */
void AppendEventFrame(std::vector<uint8_t> &out, const std::vector<uint8_t> &demo, size_t packetInfo, int tick,
                      const std::vector<const DemoEvent *> &events)
{
	BitWriter messages;
	for (const DemoEvent *event : events) {
		messages.WriteBits(net::kSvcGameEvent, net::kMessageTypeBits);
		messages.WriteBits(static_cast<uint32_t>(event->event.BitCount()), net::kEventLengthBits);
		const std::vector<uint8_t> &bytes = event->event.Bytes();
		for (size_t bit = 0; bit < event->event.BitCount(); ++bit)
			messages.WriteBit((bytes[bit / 8] >> (bit % 8)) & 1);
	}

	out.push_back(demo::kPacket);
	AppendInt32(out, tick);
	out.insert(out.end(), demo.begin() + packetInfo, demo.begin() + packetInfo + demo::kPacketInfoBytes);
	AppendInt32(out, static_cast<int32_t>(messages.Bytes().size()));
	out.insert(out.end(), messages.Bytes().begin(), messages.Bytes().end());
}

} // namespace

RewriteResult InsertEvents(const std::vector<uint8_t> &demo, const std::vector<DemoEvent> &events)
{
	RewriteResult result;
	result.error = CheckDemoHeader(demo);
	if (!result.Succeeded())
		return result;

	std::vector<const DemoEvent *> pending;
	for (const DemoEvent &event : events)
		pending.push_back(&event);
	std::stable_sort(pending.begin(), pending.end(),
	                 [](const DemoEvent *a, const DemoEvent *b) { return a->tick < b->tick; });
	auto next = pending.begin();

	std::vector<uint8_t> &out = result.demo;
	out.reserve(demo.size() + events.size() * 128);
	out.insert(out.end(), demo.begin(), demo.begin() + demo::kHeaderBytes);

	FrameReader reader(demo);
	bool isAfterSyncTick = false;
	bool sawStop = false;
	std::optional<size_t> lastPacketInfo;
	while (std::optional<Frame> frame = reader.Next()) {
		bool takesEvents = isAfterSyncTick && lastPacketInfo;
		while (takesEvents && next != pending.end() && (frame->command == demo::kStop || (*next)->tick < frame->tick)) {
			int tick = (*next)->tick;
			std::vector<const DemoEvent *> ofTick;
			for (; next != pending.end() && (*next)->tick == tick; ++next)
				ofTick.push_back(*next);
			AppendEventFrame(out, demo, *lastPacketInfo, tick, ofTick);
			++result.framesInserted;
		}

		out.insert(out.end(), demo.begin() + frame->begin, demo.begin() + frame->end);
		if (frame->packetInfo)
			lastPacketInfo = frame->packetInfo;
		if (frame->command == demo::kSyncTick)
			isAfterSyncTick = true;
		if (frame->command == demo::kStop)
			sawStop = true;
	}

	if (!reader.Error().empty()) {
		result.error = reader.Error();
	} else if (!sawStop) {
		result.error = "the demo has no stop frame";
	} else if (next != pending.end()) {
		result.error =
			"the demo has no sync tick, or no signon or packet frame before its stop, to put the events behind";
	}
	if (!result.Succeeded()) {
		result.demo.clear();
		return result;
	}

	WriteInt32(out, demo::kFrameCountOffset, ReadInt32(demo, demo::kFrameCountOffset) + result.framesInserted);
	return result;
}

namespace {

tfdemo::Vector ToSpliceVector(const Vec3 &value)
{
	return tfdemo::Vector{value.x, value.y, value.z};
}

std::vector<tfdemo::EntityPose> ToSplicePoses(const std::vector<DemoPose> &poses)
{
	std::vector<tfdemo::EntityPose> splicePoses;
	splicePoses.reserve(poses.size());
	for (const DemoPose &pose : poses) {
		tfdemo::EntityPose splicePose;
		splicePose.entity = pose.Entity();
		splicePose.tick = pose.Tick();
		splicePose.origin = ToSpliceVector(pose.Origin());
		if (pose.Angles())
			splicePose.angles = ToSpliceVector(*pose.Angles());
		splicePoses.push_back(splicePose);
	}
	return splicePoses;
}

/* The demo with the events in it, when the poses cannot go in. */
RewriteResult WithoutPoses(const std::vector<uint8_t> &demo, const std::vector<DemoEvent> &events,
                           const std::string &spliceError)
{
	RewriteResult result = InsertEvents(demo, events);
	result.splice = SpliceReport{spliceError};
	return result;
}

/* A demo that needs no events as the result, once it is checked to be
 * whole; moved, not copied. */
RewriteResult AsChecked(std::vector<uint8_t> demo)
{
	RewriteResult result;
	result.error = CheckDemo(demo);
	if (result.Succeeded())
		result.demo = std::move(demo);
	return result;
}

} // namespace

RewriteResult RewriteDemo(const std::vector<uint8_t> &demo, const DemoRewrite &rewrite)
{
	if (rewrite.poses.empty())
		return InsertEvents(demo, rewrite.events);

	tfdemo::SpliceOptions options;
	options.skip_unplaceable = true;
	tfdemo::SpliceResult spliced;
	try {
		spliced = tfdemo::splice_entity_poses(demo, ToSplicePoses(rewrite.poses), options);
	} catch (const tfdemo::ParseError &refusal) {
		return WithoutPoses(demo, rewrite.events, refusal.what());
	} catch (const std::exception &failure) {
		/* Such as running out of memory: the splice holds the demo twice. */
		return WithoutPoses(demo, rewrite.events, std::string("the splice failed: ") + failure.what());
	}

	SpliceReport report{"", spliced.poses_spliced, spliced.poses_skipped, spliced.poses_unplaceable, spliced.handbacks};
	RewriteResult result =
		rewrite.events.empty() ? AsChecked(std::move(spliced.demo)) : InsertEvents(spliced.demo, rewrite.events);
	result.splice = report;
	return result;
}

} // namespace add
