// Copyright 2026 ETF2L Contributors, Dave

#include "core/events.h"

#include <cmath>

namespace add {

namespace {

/* An origin coordinate a pose can have: finite and at most kMaxCoordinate. */
bool IsPoseCoordinate(float value)
{
	return std::isfinite(value) && std::fabs(value) <= kMaxCoordinate;
}

/* An angle a pose can have: finite and of a magnitude below
 * kMaxAngleDegrees. */
bool IsPoseAngle(float value)
{
	return std::isfinite(value) && std::fabs(value) < kMaxAngleDegrees;
}

bool AreAllOf(const Vec3 &vector, bool (*isAllowed)(float value))
{
	return isAllowed(vector.x) && isAllowed(vector.y) && isAllowed(vector.z);
}

} // namespace

const char *DescribePoseError(PoseError error)
{
	static_assert(kMaxEntities == 2048 && kMaxCoordinate == 16384.0f && kMaxAngleDegrees == 11796480.0f,
	              "the texts name the limits");
	switch (error) {
	case PoseError::None:
		return "is valid";
	case PoseError::EntityOutOfRange:
		return "is not in [0, 2048)";
	case PoseError::OriginOutOfRange:
		return "has a value that is not finite or beyond 16384";
	case PoseError::AnglesOutOfRange:
		return "has a value that is not finite or of magnitude 11796480 or more";
	}
	return "is invalid";
}

DemoPose::Parsed DemoPose::Parse(int entity, int tick, Vec3 origin, std::optional<Vec3> angles)
{
	if (entity < 0 || entity >= kMaxEntities)
		return Parsed{std::nullopt, PoseError::EntityOutOfRange};
	if (!AreAllOf(origin, IsPoseCoordinate))
		return Parsed{std::nullopt, PoseError::OriginOutOfRange};
	if (angles && !AreAllOf(*angles, IsPoseAngle))
		return Parsed{std::nullopt, PoseError::AnglesOutOfRange};
	return Parsed{DemoPose(entity, tick, origin, angles), PoseError::None};
}

} // namespace add
