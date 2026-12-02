// Copyright 2026 ETF2L Contributors, Dave
//
// Events and poses: game events and entity poses a plugin puts into the
// recording at a demo tick that has passed. The engine has written that tick
// long ago, so neither can go into the demo while it is recorded; the
// extension keeps them for the recording and puts them in with a rewrite of
// the demo after its stop. A pose is parsed here before the extension keeps
// it. Without SourceMod or the engine.

#ifndef DEMO_ADD_DATA_CORE_EVENTS_H
#define DEMO_ADD_DATA_CORE_EVENTS_H

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "core/demo_format.h"

namespace add {

/* Entity indexes of the engine: [0, kMaxEntities). */
constexpr int kMaxEntities = 2048;
/* The largest origin coordinate the engine's coordinate encoding holds. */
constexpr float kMaxCoordinate = 16384.0f;
/* Angles take less than 2^31 units of 360/65536 degrees: the engine's
 * anglemod converts them to an int, and libtfdemo's splice refuses every
 * pose of a demo when one has a larger angle. */
constexpr float kMaxAngleDegrees = 11796480.0f;

/* A game event as the engine's event manager serializes it: its event id and
 * its fields, the first bit the lowest bit of the first byte. Never empty
 * and never longer than an svc_GameEvent can carry. */
class EventBits {
public:
	static std::optional<EventBits> Parse(std::vector<uint8_t> bytes, size_t bitCount)
	{
		if (bitCount == 0 || bitCount > kMaxEventBits || bytes.size() * 8 < bitCount)
			return std::nullopt;
		bytes.resize((bitCount + 7) / 8);
		return EventBits(std::move(bytes), bitCount);
	}

	const std::vector<uint8_t> &Bytes() const { return bytes_; }
	size_t BitCount() const { return bitCount_; }

private:
	EventBits(std::vector<uint8_t> bytes, size_t bitCount) : bytes_(std::move(bytes)), bitCount_(bitCount) {}

	std::vector<uint8_t> bytes_;
	size_t bitCount_;
};

/* An event and the demo tick it belongs to. */
struct DemoEvent {
	int tick;
	EventBits event;
};

struct Vec3 {
	float x;
	float y;
	float z;
};

enum class PoseError {
	None,
	EntityOutOfRange, /* not in [0, kMaxEntities) */
	OriginOutOfRange, /* a coordinate not finite or beyond kMaxCoordinate */
	AnglesOutOfRange, /* an angle not finite or of magnitude kMaxAngleDegrees or more */
};

/* What is wrong with a pose, for an error message that names the entity
 * index, the origin or the angles right before it. */
const char *DescribePoseError(PoseError error);

/* Where an entity is at a demo tick: its origin, and its angles unless the
 * demo's own are to stay. The entity is in [0, kMaxEntities), every origin
 * coordinate finite and at most kMaxCoordinate, every angle finite and of a
 * magnitude below kMaxAngleDegrees. The tick depends on the recording and is
 * the recorder's to check. */
class DemoPose {
public:
	struct Parsed;

	/* The pose, or what is wrong with it. */
	static Parsed Parse(int entity, int tick, Vec3 origin, std::optional<Vec3> angles);

	int Entity() const { return entity_; }
	int Tick() const { return tick_; }
	const Vec3 &Origin() const { return origin_; }
	const std::optional<Vec3> &Angles() const { return angles_; }

private:
	DemoPose(int entity, int tick, Vec3 origin, std::optional<Vec3> angles)
	    : entity_(entity), tick_(tick), origin_(origin), angles_(angles)
	{
	}

	int entity_;
	int tick_;
	Vec3 origin_;
	std::optional<Vec3> angles_;
};

struct DemoPose::Parsed {
	std::optional<DemoPose> pose;
	PoseError error = PoseError::None;
};

/* The rewrite a stopped recording needs: its demo file, relative to the game
 * directory as the engine names it, its events in the order they were added
 * and its poses, at most one per entity and tick. */
struct DemoRewrite {
	std::string path;
	std::vector<DemoEvent> events;
	std::vector<DemoPose> poses;
};

/* Why a rewrite is dropped when a recording starts on its demo file before
 * the rewrite replaced it: the engine empties the file for the new
 * recording. */
constexpr char kFileReusedReason[] = "a new recording reuses the file";

} // namespace add

#endif // DEMO_ADD_DATA_CORE_EVENTS_H
