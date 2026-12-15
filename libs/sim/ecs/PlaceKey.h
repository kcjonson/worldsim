#pragma once

// The place key: what remembered places, claims, loose piles, and route verdicts name a thing at a place by
// (docs/technical/world-coordinates.md section 5). One function works it out from a point. Until step 15 it cuts
// the point's 0.1 m cell from its play-frame float, so every key keeps the value it had.

#include "EntityPosition.h"

#include <assets/placement/DecimeterGrid.h>

#include <world/coordinates/WorldPoint.h>

#include <glm/vec2.hpp>

#include <cstdint>

namespace ecs {

	using PlaceKey = std::uint64_t;

	[[nodiscard]] inline PlaceKey placeKey(world::WorldPoint point, std::uint32_t defNameId) {
		const assets::DecimeterCell cell = assets::decimeterCell(playFrameMeters(point));
		const PlaceKey				packed = (static_cast<PlaceKey>(static_cast<std::uint32_t>(cell.x)) << 32) | static_cast<std::uint32_t>(cell.y);
		return packed ^ (static_cast<PlaceKey>(defNameId) * 0x9e3779b97f4a7c15ULL);
	}

	/// The play-frame form, for sight until it adopts points (step 14).
	[[nodiscard]] inline PlaceKey hashWorldEntity(glm::vec2 playFrame, std::uint32_t defNameId) {
		return placeKey(playFramePoint(playFrame), defNameId);
	}

} // namespace ecs
