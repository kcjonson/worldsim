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

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <limits>
#include <optional>
#include <utility>
#include <vector>

#include <world/coordinates/Frame.h>
#include <world/coordinates/WorldPoint.h>

#include <glm/vec2.hpp>

namespace ecs {

/// Count of an item in a loose ground pile.
struct ResourceStack {
	uint32_t quantity = 0;
};

// Ground-drop spacing. Tuning is deferred; these are the only knobs.
inline constexpr float	  kPileMergeRadius = 1.0F;	   // a same-item pile this close to the drop is topped up
inline constexpr float	  kGroundClearanceGap = 0.1F; // kept between the ground of two things on it
inline constexpr float	  kStackedPileSpacing = 0.3F;  // between centres when a full floor leaves only ground on top of things
inline constexpr uint32_t kWalkableSearchRings = 12;  // rings searched for ground around the origin, then around the fallback
inline constexpr float	  kCloseRingStep = 0.1F;	   // the close search, for the room the wide rings step over
inline constexpr uint32_t kCloseSearchRings = 30;

/// The rectangle of ground a thing covers, as it is drawn: its middle from the thing's point, half its size, and the way
/// its length runs.
struct GroundBox {
	glm::vec2 center{0.0F, 0.0F};
	glm::vec2 half{0.0F, 0.0F};
	glm::vec2 along{1.0F, 0.0F};
};

/// How far `first` about `firstPoint` is into `second` about `secondPoint`: the least either would move, along one of their
/// sides, to be off the other. Below 0 it is how far apart they are along the side that parts them most.
[[nodiscard]] inline float groundBoxOverlap(glm::vec2 firstPoint, const GroundBox& first, glm::vec2 secondPoint, const GroundBox& second) {
	const glm::vec2 between = secondPoint + second.center - firstPoint - first.center;
	const auto		reach = [](const GroundBox& box, glm::vec2 axis) {
		 return box.half.x * std::abs(glm::dot(box.along, axis)) + box.half.y * std::abs(glm::dot(glm::vec2{-box.along.y, box.along.x}, axis));
	};
	float overlap = std::numeric_limits<float>::max();
	for (const glm::vec2 along : {first.along, second.along}) {
		for (const glm::vec2 axis : {along, glm::vec2{-along.y, along.x}}) {
			overlap = std::min(overlap, reach(first, axis) + reach(second, axis) - std::abs(glm::dot(between, axis)));
		}
	}
	return overlap;
}

/// Whether the two are nearer than `gap`.
[[nodiscard]] inline bool
groundBoxesMeet(glm::vec2 firstPoint, const GroundBox& first, glm::vec2 secondPoint, const GroundBox& second, float gap) {
	constexpr float kTouching = 1e-4F; // float slack for two set exactly that far apart
	return groundBoxOverlap(firstPoint, first, secondPoint, second) > kTouching - gap;
}

/// Something already on the ground near a drop: the ground it covers now and at its fullest (a pile grows by top-ups),
/// and, for a pile, what it holds and whether it is the dropped item (only a same-item pile can
/// be topped up; a crate or any other pile only takes up room). A creature's body is the last thing lain on.
struct GroundOccupant {
	world::WorldPoint position;
	GroundBox		  drawn;
	GroundBox		  fullest;
	uint32_t		  quantity = 0;
	bool			  sameDef = false;
	bool			  body = false;
};

/// The ground one pile of the dropped item covers, by what it holds; a full stack's for `fullest`.
struct DroppedGround {
	std::function<GroundBox(uint32_t quantity)> drawn;
	GroundBox									fullest;
};

/// What a drop asks of a spot, each unset when it holds everywhere. `isGround` and `kept` (ground a site will be built on)
/// read the spot's point; `offWalls` and `offThings` (what is installed or planned) the whole of the ground covered there.
struct DropGround {
	using AtPoint = std::function<bool(world::WorldPoint)>;
	using AtBox = std::function<bool(world::WorldPoint, const GroundBox&)>;
	AtPoint isGround;
	AtPoint kept;
	AtBox	offWalls;
	AtBox	offThings;
};

/// How far a drop's search goes before it gives up: spots clear of everything, or any off walls and bodies, or
/// anywhere at all, so that nothing is left unlaid.
enum class DropSearch : uint8_t { Clear, OffBodies, Anywhere };

/// What a drop does to the ground: units added to existing piles (index into the `nearby`
/// list, units added) and new piles to spawn (position, quantity).
struct PileDropPlan {
	std::vector<std::pair<std::size_t, uint32_t>> topUps;
	std::vector<std::pair<world::WorldPoint, uint32_t>> spawns;
};

/// Lays `totalQty` units of one item onto the ground at `origin`, given what is already there.
///
/// Same-item piles within kPileMergeRadius of the origin are topped up to `stackCap` first,
/// nearest first. The rest spawns as new stack-capped piles on the first spots that will do of a
/// deterministic spiral (no RNG): the origin, then rings of 6, 12, 18... spots stepped by the
/// dropped item's own fullest ground, so overflow piles of one item sit side by side. Before ring N (N >= 1) of
/// the origin opens a new pile, same-item piles out to that ring's radius are topped up, nearest first, so repeated
/// drops fill the overflow piles earlier drops left. A pile where `isGround` fails (across a wall, say) is never topped
/// up, nor one that would grow into a wall or a body it is off now.
///
/// Without `isGround` a spot only has to be clear of every occupant, and of every pile this drop already placed, by
/// kGroundClearanceGap. With it the search runs kWalkableSearchRings rings around the origin, then as many around
/// `fallback` (where the goods came from, when it differs), then close rings around both, for the first spot
///  1. clear of everything, at the pile's fullest, then as it is drawn, then as it is drawn with no gap;
///  2. off walls and occupants, over what is installed;
///  3. off walls and bodies, kStackedPileSpacing from every centre;
///  4. off walls and that far from every centre, the spot least over a body, then only off walls;
///  5. across a wall, in the same order: no spot on the ground holds the whole of it.
/// Only then is the rest laid by clearance alone, spiralling from the fallback, so a drop where no ground is known still
/// lands. A `search` that stops sooner leaves what it found no spot for out of the plan. A spot that is `kept` is never used.
///
/// A stackCap of 0 or UINT32_MAX means unbounded: everything lands in one pile. The spiral is laid in a frame anchored at
/// the origin.
[[nodiscard]] inline PileDropPlan resourcePileDrops(
	uint32_t						   stackCap,
	uint32_t						   totalQty,
	world::WorldPoint				   originPoint,
	const DroppedGround&			   dropped,
	const std::vector<GroundOccupant>& nearby,
	const DropGround&				   ground = {},
	std::optional<world::WorldPoint>   fallback = std::nullopt,
	DropSearch						   search = DropSearch::Anywhere
) {
	PileDropPlan plan;
	if (totalQty == 0) {
		return plan;
	}
	const bool unbounded = stackCap == 0 || stackCap == UINT32_MAX;
	uint32_t   remaining = totalQty;

	const world::Frame frame = world::Frame::at(originPoint);
	const glm::vec2	   origin = frame.meters(originPoint);
	// Every occupant in the frame, and what this drop has placed after them.
	struct Placed {
		glm::vec2 position;
		GroundBox drawn;
		GroundBox fullest;
		bool	  body;
	};
	std::vector<Placed> occupied;
	occupied.reserve(nearby.size());
	for (const GroundOccupant& other : nearby) {
		occupied.push_back({frame.meters(other.position), other.drawn, other.fullest, other.body});
	}

	auto distSq = [](glm::vec2 a, glm::vec2 b) {
		const float dx = a.x - b.x;
		const float dy = a.y - b.y;
		return dx * dx + dy * dy;
	};
	const auto offWalls = [&](world::WorldPoint point, const GroundBox& box) { return !ground.offWalls || ground.offWalls(point, box); };

	// Whether the pile at `index` may hold `quantity`: grown to it, it meets no wall and no body it is off now.
	const auto mayGrow = [&](std::size_t index, uint32_t quantity) {
		const Placed&	pile = occupied[index];
		const GroundBox grown = dropped.drawn(quantity);
		if (!offWalls(nearby[index].position, grown) && offWalls(nearby[index].position, pile.drawn)) {
			return false;
		}
		return std::none_of(occupied.begin(), occupied.end(), [&](const Placed& other) {
			return other.body && groundBoxesMeet(pile.position, grown, other.position, other.drawn, 0.0F) &&
				   !groundBoxesMeet(pile.position, pile.drawn, other.position, other.drawn, 0.0F);
		});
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
			if (added > 0 && (!ground.isGround || ground.isGround(nearby[i].position)) && mayGrow(i, nearby[i].quantity + added)) {
				plan.topUps.emplace_back(i, added);
				remaining -= added;
			}
		}
	};
	topUpWithin(kPileMergeRadius);

	enum class Spot : uint8_t { ClearFullest, Clear, Touching, OverInstalled, OffBodies, LeastOverBodies, OnAnything };
	const auto offOccupants = [&](Spot wanted, glm::vec2 position, const GroundBox& drawn) {
		return std::none_of(occupied.begin(), occupied.end(), [&](const Placed& other) {
			const auto meets = [&](float gap) { return groundBoxesMeet(position, drawn, other.position, other.drawn, gap); };
			switch (wanted) {
				case Spot::ClearFullest:
					return groundBoxesMeet(position, dropped.fullest, other.position, other.fullest, kGroundClearanceGap);
				case Spot::Clear:
					return meets(kGroundClearanceGap);
				case Spot::Touching:
				case Spot::OverInstalled:
					return meets(0.0F);
				case Spot::OnAnything:
					return false;
				default:
					break;
			}
			const glm::vec2 apart = position + drawn.center - other.position - other.drawn.center;
			return glm::dot(apart, apart) < kStackedPileSpacing * kStackedPileSpacing || (wanted == Spot::OffBodies && other.body && meets(0.0F));
		});
	};
	const auto isOnGround = [&](world::WorldPoint point) { return (!ground.kept || !ground.kept(point)) && (!ground.isGround || ground.isGround(point)); };

	// Lays a pile at `position` when the spot will do; `onGround` answers the point's own tests.
	const auto layAt = [&](Spot wanted, bool keepOffBuilt, glm::vec2 position, const auto& onGround) {
		const uint32_t			quantity = (unbounded || remaining < stackCap) ? remaining : stackCap;
		const GroundBox			drawn = dropped.drawn(quantity);
		const GroundBox&		asked = wanted == Spot::ClearFullest ? dropped.fullest : drawn;
		const world::WorldPoint point = frame.point(position);
		if (!offOccupants(wanted, position, drawn) || !onGround(point) || (keepOffBuilt && !offWalls(point, asked)) ||
			(keepOffBuilt && wanted < Spot::OverInstalled && ground.offThings && !ground.offThings(point, asked))) {
			return;
		}
		plan.spawns.emplace_back(point, quantity);
		occupied.push_back({position, drawn, dropped.fullest, false});
		remaining -= quantity;
	};

	constexpr float kPi = 3.14159265358979323846F;
	constexpr float kMinStep = 0.05F;		   // a zero-size item still steps outward
	constexpr float kRingReachEpsilon = 1e-3F; // a pile an earlier drop put on this ring still counts as on it
	const float		step = std::max(2.0F * glm::length(dropped.fullest.half) + kGroundClearanceGap, kMinStep);

	// Calls `visit` with each spot of `rings` rings about `center`, and `beforeRing` with each ring's radius, while units remain.
	const auto spiral = [&](glm::vec2 center, uint32_t rings, float ringStep, const auto& visit, const auto& beforeRing) {
		for (uint32_t ring = 0; remaining > 0 && ring < rings; ++ring) {
			const uint32_t slotsInRing = (ring == 0) ? 1U : 6U * ring;
			const float	   radius = static_cast<float>(ring) * ringStep;
			beforeRing(radius);
			// Half-slot angular offset per ring so successive rings don't line up radially.
			const float baseAngle = (ring == 0) ? 0.0F : (kPi / static_cast<float>(slotsInRing));
			for (uint32_t slot = 0; slot < slotsInRing && remaining > 0; ++slot) {
				const float angle = baseAngle + (2.0F * kPi * static_cast<float>(slot) / static_cast<float>(slotsInRing));
				visit(glm::vec2{center.x + radius * std::cos(angle), center.y + radius * std::sin(angle)});
			}
		}
	};
	const auto noTopUps = [](float) {};
	// Fill the partial piles earlier drops left out to this ring before opening a new one.
	const auto topUpRings = [&](float radius) { topUpWithin(std::max(radius + kRingReachEpsilon, kPileMergeRadius)); };

	if (!ground.isGround) {
		spiral(origin, UINT32_MAX, step, [&](glm::vec2 at) { layAt(Spot::ClearFullest, true, at, isOnGround); }, topUpRings);
		return plan;
	}

	const glm::vec2		   from = fallback.has_value() ? frame.meters(*fallback) : origin;
	std::vector<glm::vec2> centers{origin};
	if (from != origin) {
		centers.push_back(from);
	}
	// The spots searched, each asked once whether it is ground: only the shape tests differ from one search to the next.
	struct SearchedSpot {
		glm::vec2			at;
		std::optional<bool> onGround;
	};
	std::vector<SearchedSpot> closeSpots;
	const auto				  spotOnGround = [&](SearchedSpot& spot) {
		if (!spot.onGround.has_value()) {
			spot.onGround = isOnGround(frame.point(spot.at));
		}
		return *spot.onGround;
	};
	// How far a pile at `position` would be into the body it is most over.
	const auto overBodies = [&](glm::vec2 position, const GroundBox& drawn) {
		float most = 0.0F;
		for (const Placed& other : occupied) {
			most = other.body ? std::max(most, groundBoxOverlap(position, drawn, other.position, other.drawn)) : most;
		}
		return most;
	};
	const auto layLeastOverBodies = [&](bool keepOffBuilt) {
		while (remaining > 0) {
			const GroundBox drawn = dropped.drawn((unbounded || remaining < stackCap) ? remaining : stackCap);
			SearchedSpot*	best = nullptr;
			float			least = std::numeric_limits<float>::max();
			for (SearchedSpot& spot : closeSpots) {
				const float over = overBodies(spot.at, drawn);
				if (over < least && offOccupants(Spot::LeastOverBodies, spot.at, drawn) && spotOnGround(spot) &&
					(!keepOffBuilt || offWalls(frame.point(spot.at), drawn))) {
					best = &spot;
					least = over;
				}
			}
			if (best == nullptr) {
				return;
			}
			layAt(Spot::LeastOverBodies, keepOffBuilt, best->at, [](world::WorldPoint) { return true; });
		}
	};
	std::vector<SearchedSpot> wideSpots;
	const auto				  gather = [&](std::vector<SearchedSpot>& spots, uint32_t rings, float ringStep) {
		 for (const glm::vec2 center : centers) {
			 spiral(center, rings, ringStep, [&](glm::vec2 at) { spots.push_back({at, std::nullopt}); }, noTopUps);
		 }
	};
	const auto layOnSpots = [&](std::vector<SearchedSpot>& spots, Spot wanted, bool keepOffBuilt) {
		for (std::size_t i = 0; remaining > 0 && i < spots.size(); ++i) {
			layAt(wanted, keepOffBuilt, spots[i].at, [&](world::WorldPoint) { return spotOnGround(spots[i]); });
		}
	};

	// Room for the fullest pile is worth a longer walk; anything less goes as near as it can.
	for (const glm::vec2 center : centers) {
		const auto lay = [&](glm::vec2 at) { layAt(Spot::ClearFullest, true, at, isOnGround); };
		if (center == origin) {
			spiral(center, kWalkableSearchRings, step, lay, topUpRings);
		} else {
			spiral(center, kWalkableSearchRings, step, lay, noTopUps);
		}
	}
	if (remaining == 0) {
		return plan;
	}
	gather(closeSpots, kCloseSearchRings, kCloseRingStep);
	gather(wideSpots, kWalkableSearchRings, step);
	const auto searchGround = [&](Spot wanted, bool keepOffBuilt) {
		layOnSpots(closeSpots, wanted, keepOffBuilt);
		layOnSpots(wideSpots, wanted, keepOffBuilt);
	};
	for (const Spot wanted : {Spot::ClearFullest, Spot::Clear, Spot::Touching}) {
		searchGround(wanted, true);
		if (remaining == 0) {
			return plan;
		}
	}
	if (search == DropSearch::Clear) {
		return plan;
	}
	for (const bool keepOffBuilt : {true, false}) {
		for (const Spot wanted : {Spot::OverInstalled, Spot::OffBodies, Spot::LeastOverBodies, Spot::OnAnything}) {
			if (wanted == Spot::LeastOverBodies) {
				if (search == DropSearch::OffBodies) {
					return plan;
				}
				layLeastOverBodies(keepOffBuilt);
			} else {
				searchGround(wanted, keepOffBuilt);
			}
			if (remaining == 0) {
				return plan;
			}
		}
	}
	spiral(from, UINT32_MAX, step, [&](glm::vec2 at) {
		layAt(Spot::ClearFullest, false, at, [&](world::WorldPoint point) { return !ground.kept || !ground.kept(point); });
	}, noTopUps);
	return plan;
}

} // namespace ecs
