#pragma once

// ResourceStack Component
//
// Per-entity count for a loose ground pile (the wood a felled tree drops beyond the
// armful the colonist carried off, a tool dropped when the hands had to be freed, a
// cancelled site's staged materials). The pile is one world entity whose defName IS
// the item; ResourceStack holds how many units remain. Hauling lifts a weight-limited
// armful and decrements; the entity is removed when the count hits zero.
//
// Unlike Packaged (crafted furniture awaiting placement), a loose pile is spawned
// without Packaged: it is immediately haulable, not a ghost the player must site.

#include "../EntityID.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <utility>
#include <vector>

#include <world/coordinates/Frame.h>
#include <world/coordinates/WorldPoint.h>

#include <glm/vec2.hpp>

namespace ecs {

/// Count of an item in a loose ground pile, which a unique item has to itself.
struct ResourceStack {
	uint32_t quantity = 0;
	EntityID uniqueItem = kInvalidEntity; ///< the item itself, when its definition stacks to 1 (UniqueItem)
};

// Ground-drop spacing. Tuning is deferred; these are the only knobs.
inline constexpr float	  kPileMergeRadius = 1.0F;	   // a same-item pile this close to the drop is topped up
inline constexpr float	  kGroundClearanceGap = 0.1F; // kept between the footprints of two things on the ground
inline constexpr float	  kStackedPileSpacing = 0.3F;  // between centres when a full floor leaves only ground on top of things
inline constexpr uint32_t kWalkableSearchRings = 12;  // rings searched for ground around the origin, then around the fallback

/// Something already on the ground near a drop: the center and radius of its drawn footprint,
/// and, for a pile, what it holds and whether it is the dropped item (only a same-item pile can
/// be topped up; a crate or any other pile only takes up room). A creature's body is the last thing lain on.
struct GroundOccupant {
	world::WorldPoint position;
	float			  radius = 0.0F;
	uint32_t		  quantity = 0;
	bool			  sameDef = false;
	bool			  body = false;
};

/// How far a drop's search goes before it gives up: spots with room for the whole footprint, any spot on the ground, or
/// past those a spot by clearance alone, so that nothing is left unlaid.
enum class DropSearch : uint8_t { Roomy, OnGround, Anywhere };

/// What a drop does to the ground: units added to existing piles (index into the `nearby`
/// list, units added) and new piles to spawn (position, quantity).
struct PileDropPlan {
	std::vector<std::pair<std::size_t, uint32_t>> topUps;
	std::vector<std::pair<world::WorldPoint, uint32_t>> spawns;
};

/// Lays `totalQty` units of one item onto the ground at `origin`, given what is already there.
///
/// Same-item piles within kPileMergeRadius of the origin are topped up to `stackCap` first,
/// nearest first. The rest spawns as new stack-capped piles on the first clear spots of a
/// deterministic spiral (no RNG): the origin, then rings of 6, 12, 18... spots stepped by the
/// dropped item's own footprint, so overflow piles of one item sit side by side. A spot is
/// clear when its distance to every occupant (and every pile this drop already placed) is at
/// least the two footprint radii plus kGroundClearanceGap, so dissimilar items never overlay.
/// When `isGround` is given a spot must also pass it, origin included: the search runs
/// kWalkableSearchRings rings around the origin, then as many around `fallback` (where the
/// goods came from, when it differs from the origin), then rings a quarter as far apart around the
/// fallback (the gaps of a small room fall between the wide ones). It runs first for spots where
/// `hasRoom` holds too (the whole footprint clear of what the ground test sees only a point of), then
/// without it, then for ground on top of what lies there: off every body and kStackedPileSpacing from
/// every centre, then that far from every centre, then any. Only then is the rest laid by clearance
/// alone, spiralling from the fallback, so a drop where no ground is known still lands. A `search`
/// that stops sooner leaves what it found no spot for out of the plan; without `isGround` it is not read.
/// Before ring N (N >= 1) of the origin opens a new pile, same-item piles out to that ring's
/// radius are topped up, nearest first, so repeated drops fill the overflow piles earlier drops left.
/// A pile where `isGround` fails (across a wall, say) is never topped up.
/// A spot where `kept` holds (ground a site will be built on) is never used, on any ring.
///
/// A stackCap of 0 or UINT32_MAX means unbounded: everything lands in one pile. The spiral is laid in a frame anchored at
/// the origin.
[[nodiscard]] inline PileDropPlan resourcePileDrops(
	uint32_t							   stackCap,
	uint32_t							   totalQty,
	world::WorldPoint							   originPoint,
	float										   footprintRadius,
	const std::vector<GroundOccupant>&			   nearby,
	const std::function<bool(world::WorldPoint)>& isGround = {},
	const std::function<bool(world::WorldPoint)>& kept = {},
	std::optional<world::WorldPoint>			   fallback = std::nullopt,
	const std::function<bool(world::WorldPoint)>& hasRoom = {},
	DropSearch									   search = DropSearch::Anywhere
) {
	PileDropPlan plan;
	if (totalQty == 0) {
		return plan;
	}
	const bool unbounded = stackCap == 0 || stackCap == UINT32_MAX;
	uint32_t   remaining = totalQty;

	const world::Frame frame = world::Frame::at(originPoint);
	const glm::vec2	   origin = frame.meters(originPoint);
	// Every occupant's position in the frame, and what this drop has placed after them.
	struct Placed {
		glm::vec2 position;
		float	  radius;
		bool	  body;
	};
	std::vector<Placed> occupied;
	occupied.reserve(nearby.size());
	for (const GroundOccupant& other : nearby) {
		occupied.push_back({frame.meters(other.position), other.radius, other.body});
	}

	auto distSq = [](glm::vec2 a, glm::vec2 b) {
		const float dx = a.x - b.x;
		const float dy = a.y - b.y;
		return dx * dx + dy * dy;
	};

	// Same-item piles nearest the origin first; each is topped up at most once.
	std::vector<std::size_t> sameDefByDistance;
	for (std::size_t i = 0; i < nearby.size(); ++i) {
		if (nearby[i].sameDef) {
			sameDefByDistance.push_back(i);
		}
	}
	std::sort(sameDefByDistance.begin(), sameDefByDistance.end(), [&](std::size_t a, std::size_t b) {
		const float da = distSq(occupied[a].position, origin);
		const float db = distSq(occupied[b].position, origin);
		return da != db ? da < db : a < b;
	});
	std::size_t topUpCursor = 0;
	auto		topUpWithin = [&](float reach) {
		for (; topUpCursor < sameDefByDistance.size() && remaining > 0; ++topUpCursor) {
			const std::size_t i = sameDefByDistance[topUpCursor];
			if (distSq(occupied[i].position, origin) > reach * reach) {
				return;
			}
			const uint32_t room = unbounded ? remaining : (nearby[i].quantity < stackCap ? stackCap - nearby[i].quantity : 0U);
			const uint32_t added = room < remaining ? room : remaining;
			if (added > 0 && (!isGround || isGround(nearby[i].position))) {
				plan.topUps.emplace_back(i, added);
				remaining -= added;
			}
		}
	};
	topUpWithin(kPileMergeRadius);

	constexpr float				kPi = 3.14159265358979323846F;
	constexpr float				kMinStep = 0.05F;		   // a zero-size footprint still steps outward
	constexpr float				kEpsilon = 1e-4F;		   // float slack on a ring whose spacing is exactly the step
	constexpr float				kRingReachEpsilon = 1e-3F; // a pile an earlier drop put on this ring still counts as on it
	const float					step = std::max(2.0F * footprintRadius + kGroundClearanceGap, kMinStep);

	constexpr float				kCloseStepShare = 0.25F;
	constexpr uint32_t			kUnboundedRings = UINT32_MAX;

	enum class Spot : uint8_t { Clear, ClearGround, Roomy, OffBodies, Spaced, AnyGround };
	// How far from an occupant's centre a spot is.
	const auto distanceKept = [&](Spot wanted, const Placed& other) {
		const float whole = footprintRadius + other.radius + kGroundClearanceGap;
		switch (wanted) {
			case Spot::OffBodies:
				return other.body ? whole : kStackedPileSpacing;
			case Spot::Spaced:
				return kStackedPileSpacing;
			case Spot::AnyGround:
				return 0.0F;
			default:
				return whole;
		}
	};
	const auto spiral = [&](glm::vec2 center, uint32_t ringLimit, float ringStep, Spot wanted, bool topUpRings) {
		for (uint32_t ring = 0; remaining > 0 && ring < ringLimit; ++ring) {
			const uint32_t slotsInRing = (ring == 0) ? 1U : 6U * ring;
			const float	   radius = static_cast<float>(ring) * ringStep;
			// Fill the partial piles earlier drops left out to this ring before opening a new one.
			if (topUpRings && ring > 0) {
				topUpWithin(radius + kRingReachEpsilon);
				if (remaining == 0) {
					return;
				}
			}
			// Half-slot angular offset per ring so successive rings don't line up radially.
			const float baseAngle = (ring == 0) ? 0.0F : (kPi / static_cast<float>(slotsInRing));
			for (uint32_t slot = 0; slot < slotsInRing && remaining > 0; ++slot) {
				const float		angle = baseAngle + (2.0F * kPi * static_cast<float>(slot) / static_cast<float>(slotsInRing));
				const glm::vec2 pos{center.x + radius * std::cos(angle), center.y + radius * std::sin(angle)};

				bool clear = true;
				for (const Placed& other : occupied) {
					const float minDist = std::max(distanceKept(wanted, other) - kEpsilon, 0.0F);
					if (distSq(pos, other.position) < minDist * minDist) {
						clear = false;
						break;
					}
				}
				const world::WorldPoint spot = frame.point(pos);
				if (!clear || (kept && kept(spot)) || (wanted != Spot::Clear && !isGround(spot)) || (wanted == Spot::Roomy && !hasRoom(spot))) {
					continue;
				}
				const uint32_t qty = (unbounded || remaining < stackCap) ? remaining : stackCap;
				plan.spawns.emplace_back(spot, qty);
				occupied.push_back({pos, footprintRadius, false});
				remaining -= qty;
			}
		}
	};

	if (!isGround) {
		spiral(origin, kUnboundedRings, step, Spot::Clear, true);
		return plan;
	}
	const glm::vec2 from = fallback.has_value() ? frame.meters(*fallback) : origin;
	const auto		searchGround = [&](Spot wanted, bool topUpRings) {
		 spiral(origin, kWalkableSearchRings, step, wanted, topUpRings);
		 if (from != origin) {
			 spiral(from, kWalkableSearchRings, step, wanted, false);
		 }
		 spiral(from, kWalkableSearchRings, step * kCloseStepShare, wanted, false);
	};
	if (hasRoom) {
		searchGround(Spot::Roomy, true);
	}
	if (search == DropSearch::Roomy) {
		return plan;
	}
	searchGround(Spot::ClearGround, true);
	for (const Spot onTop : {Spot::OffBodies, Spot::Spaced, Spot::AnyGround}) {
		searchGround(onTop, false);
	}
	if (search == DropSearch::Anywhere) {
		spiral(from, kUnboundedRings, step, Spot::Clear, false);
	}
	return plan;
}

} // namespace ecs
