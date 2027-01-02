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
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <limits>
#include <numbers>
#include <numeric>
#include <optional>
#include <utility>
#include <vector>

#include <world/coordinates/Frame.h>
#include <world/coordinates/WorldPoint.h>

#include <glm/geometric.hpp>
#include <glm/vec2.hpp>

namespace ecs {

/// Count of an item in a loose ground pile, which a unique item has to itself.
struct ResourceStack {
	uint32_t quantity = 0;
	EntityID uniqueItem = kInvalidEntity; ///< the item itself, when its definition stacks to 1 (UniqueItem)
	/// When its first goods were put down, dropped, or cut, on the simulation clock; none where no clock runs. What joins
	/// them later has waited as long.
	std::optional<double> waitingSince;
	/// The storage container whose minimum its goods were cut or fetched for (GoodsBound::boundFor), the last laid here
	/// where they differ; none for others. One since gone matches no container, as an EntityID is never used again.
	EntityID boundFor = kInvalidEntity;
	/// Some of it comes of what the player marked or ordered (Goods::askedFor).
	bool askedFor = false;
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

	/// The furthest any of it is from the thing's point.
	[[nodiscard]] float reach() const { return glm::length(center) + glm::length(half); }
	friend bool operator==(const GroundBox&, const GroundBox&) = default;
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

/// How near two things' points must be for any of their ground to be within `gap`: past this groundBoxesMeet is false. The
/// sides' directions see at least 1 / sqrt(2) of the way between the points.
[[nodiscard]] inline float groundBoxesReach(float firstReach, float secondReach, float gap) {
	return std::numbers::sqrt2_v<float> * (firstReach + secondReach + gap);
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

/// The ground one pile of the dropped item covers, by what it holds; a full stack's for `fullest`, which no smaller pile
/// reaches past.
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

/// How far apart the wide rings are: two of the item's fullest piles lie side by side.
[[nodiscard]] inline float dropRingStep(const GroundBox& fullest) {
	constexpr float kMinStep = 0.05F; // a zero-size item still steps outward
	return std::max(2.0F * glm::length(fullest.half) + kGroundClearanceGap, kMinStep);
}

/// How far from the origin or the fallback any ground a drop asks `isGround`, `offWalls`, or `offThings` about can be.
[[nodiscard]] inline float dropSearchReach(const GroundBox& fullest) {
	const float wide = static_cast<float>(kWalkableSearchRings) * dropRingStep(fullest);
	return std::max(wide, static_cast<float>(kCloseSearchRings) * kCloseRingStep) + groundBoxesReach(fullest.reach(), 0.0F, 0.0F);
}

/// How far a drop's search goes before it gives up: spots clear of everything, or any spot on the ground, or anywhere at
/// all, so that nothing is left unlaid.
enum class DropSearch : uint8_t { Clear, OnGround, Anywhere };

/// Which rings a drop searches first: the wide ones, where room for the fullest pile is worth a longer walk, or the close
/// ones, for a thing that is to lie as near as it can.
enum class DropOrder : uint8_t { WideFirst, CloseFirst };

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
/// up, nor one that would grow into a wall or a thing it is off now, or further over a body.
///
/// Without `isGround` a spot only has to be clear of every occupant, and of every pile this drop already placed, by
/// kGroundClearanceGap. With it the search runs kWalkableSearchRings rings around the origin, then as many around
/// `fallback` (where the goods came from, when it differs), then close rings around both, for the first spot
///  1. clear of everything, at the pile's fullest, then as it is drawn, then as it is drawn with no gap;
///  2. off walls and occupants, over what is installed;
///  3. off walls and bodies, kStackedPileSpacing from every centre, then without the spacing;
///  4. off walls and that far from every centre, the spot least over a body, then only off walls;
///  5. across a wall, in the same order: no spot on the ground holds the whole of it.
/// A last pile drawn smaller than the one before it starts these again, so it takes the best spot it fits.
/// Only then is the rest laid by clearance alone, spiralling from the fallback, so a drop where no ground is known still
/// lands. An `until` that stops sooner leaves what it found no spot for out of the plan. A spot that is `kept` is never used.
///
/// `CloseFirst` takes a spot of the close rings clear of everything before any of that: the nearest there is to within
/// kCloseRingStep, which the wide rings may step over.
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
	DropSearch						   until = DropSearch::Anywhere,
	DropOrder						   order = DropOrder::WideFirst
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
		float	  reach;
		bool	  body;
	};
	std::vector<Placed> occupied;
	occupied.reserve(nearby.size());
	for (const GroundOccupant& other : nearby) {
		occupied.push_back(
			{frame.meters(other.position), other.drawn, other.fullest, std::max(other.drawn.reach(), other.fullest.reach()), other.body}
		);
	}

	const auto distSq = [](glm::vec2 a, glm::vec2 b) { return glm::dot(a - b, a - b); };
	const auto offWalls = [&](world::WorldPoint point, const GroundBox& box) { return !ground.offWalls || ground.offWalls(point, box); };
	const auto offThings = [&](world::WorldPoint point, const GroundBox& box) { return !ground.offThings || ground.offThings(point, box); };

	// The next pile laid: what it holds, and the ground it covers.
	uint32_t   quantity = 0;
	GroundBox  drawn;
	const auto take = [&](uint32_t units) {
		remaining -= units;
		quantity = unbounded ? remaining : std::min(remaining, stackCap);
		drawn = dropped.drawn(quantity);
	};
	take(0);

	// Whether the pile at `index` may be drawn as `grown`: it meets no wall and no thing it is off now, and is no further over
	// a body.
	const auto mayGrow = [&](std::size_t index, const GroundBox& grown) {
		const Placed&			pile = occupied[index];
		const world::WorldPoint point = nearby[index].position;
		if ((!offWalls(point, grown) && offWalls(point, pile.drawn)) || (!offThings(point, grown) && offThings(point, pile.drawn))) {
			return false;
		}
		for (std::size_t i = 0; i < occupied.size(); ++i) {
			const Placed& other = occupied[i];
			const float	  reach = groundBoxesReach(grown.reach(), other.reach, 0.0F);
			if (i == index || distSq(pile.position, other.position) > reach * reach ||
				!groundBoxesMeet(pile.position, grown, other.position, other.drawn, 0.0F)) {
				continue;
			}
			constexpr float kSlack = 1e-4F;
			const float		over = groundBoxOverlap(pile.position, pile.drawn, other.position, other.drawn);
			if (over <= kSlack || (other.body && groundBoxOverlap(pile.position, grown, other.position, other.drawn) > over + kSlack)) {
				return false;
			}
		}
		return true;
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
	const auto	topUpWithin = [&](float reach) {
		 for (; topUpCursor < sameDefByDistance.size() && remaining > 0; ++topUpCursor) {
			 const std::size_t i = sameDefByDistance[topUpCursor];
			 if (distSq(occupied[i].position, origin) > reach * reach) {
				 return;
			 }
			 const uint32_t room = unbounded ? remaining : (nearby[i].quantity < stackCap ? stackCap - nearby[i].quantity : 0U);
			 const uint32_t added = std::min(room, remaining);
			 if (added == 0 || (ground.isGround && !ground.isGround(nearby[i].position))) {
				 continue;
			 }
			 if (const GroundBox grown = dropped.drawn(nearby[i].quantity + added); mayGrow(i, grown)) {
				 plan.topUps.emplace_back(i, added);
				 occupied[i].drawn = grown;
				 occupied[i].reach = std::max(occupied[i].reach, grown.reach());
				 take(added);
			 }
		 }
	};
	topUpWithin(kPileMergeRadius);

	// A spot searched, asked once whether it is ground and once for each shape whether that is off the walls: the searches
	// differ only in what lies there.
	struct SearchedSpot {
		glm::vec2								 at;
		float									 ring = 0.0F;		 // its ring's radius
		bool									 aboutOrigin = true; // else about the fallback
		std::optional<bool>						 onGround;
		std::optional<std::pair<GroundBox, bool>> offWalls;
	};
	// The spots of some rings, and what is near enough to lie on any of them.
	struct SearchedGround {
		std::vector<SearchedSpot> spots;
		std::vector<std::size_t>  occupants;
	};
	SearchedGround closeGround;
	SearchedGround wideGround;
	// Everything, for a search with no bound.
	SearchedGround allGround;
	allGround.occupants.resize(occupied.size());
	std::iota(allGround.occupants.begin(), allGround.occupants.end(), std::size_t{0});

	enum class Spot : uint8_t { ClearFullest, Clear, Touching, OverInstalled, OffBodiesApart, OffBodies, LeastOverBodies, OnAnything };
	const float fullestReach = dropped.fullest.reach();
	// How near a spot must be for `other` to bear on it in any search.
	const auto bearingReach = [&](const Placed& other) {
		return std::max(groundBoxesReach(fullestReach, other.reach, kGroundClearanceGap), fullestReach + other.reach + kStackedPileSpacing);
	};
	const auto offOccupants = [&](Spot wanted, glm::vec2 position, const std::vector<std::size_t>& occupants) {
		 return std::ranges::none_of(occupants, [&](std::size_t index) {
			 const Placed& other = occupied[index];
			 const float   reach = bearingReach(other);
			 if (distSq(position, other.position) > reach * reach) {
				 return false;
			 }
			 const auto meets = [&](float gap) { return groundBoxesMeet(position, drawn, other.position, other.drawn, gap); };
			 const auto stacked = [&] {
				 return distSq(position + drawn.center, other.position + other.drawn.center) < kStackedPileSpacing * kStackedPileSpacing;
			 };
			 switch (wanted) {
				 case Spot::ClearFullest:
					 return groundBoxesMeet(position, dropped.fullest, other.position, other.fullest, kGroundClearanceGap);
				 case Spot::Clear:
					 return meets(kGroundClearanceGap);
				 case Spot::Touching:
				 case Spot::OverInstalled:
					 return meets(0.0F);
				 case Spot::OffBodiesApart:
					 return stacked() || (other.body && meets(0.0F));
				 case Spot::OffBodies:
					 return other.body && meets(0.0F);
				 case Spot::LeastOverBodies:
					 return stacked();
				 case Spot::OnAnything:
					 break;
			 }
			 return false;
		 });
	};
	const auto isKept = [&](world::WorldPoint point) { return ground.kept && ground.kept(point); };
	const auto spotOnGround = [&](SearchedSpot& spot) {
		if (!spot.onGround.has_value()) {
			const world::WorldPoint point = frame.point(spot.at);
			spot.onGround = !isKept(point) && (!ground.isGround || ground.isGround(point));
		}
		return *spot.onGround;
	};
	const auto spotOffWalls = [&](SearchedSpot& spot, const GroundBox& asked) {
		if (!spot.offWalls.has_value() || spot.offWalls->first != asked) {
			spot.offWalls = std::pair(asked, offWalls(frame.point(spot.at), asked));
		}
		return spot.offWalls->second;
	};

	// While `mayStartOver`, a pile laid that leaves a rest drawn otherwise asks for the passes again: the rest may fit where
	// that one did not.
	bool	   mayStartOver = false;
	bool	   startOver = false;
	const auto lay = [&](glm::vec2 position) {
		const GroundBox laid = drawn;
		plan.spawns.emplace_back(frame.point(position), quantity);
		for (SearchedGround* searched : {&closeGround, &wideGround, &allGround}) {
			searched->occupants.push_back(occupied.size());
		}
		occupied.push_back({position, drawn, dropped.fullest, fullestReach, false});
		take(quantity);
		startOver = mayStartOver && remaining > 0 && drawn != laid;
	};
	// Lays a pile on `spot` when it will do.
	const auto layAt = [&](Spot wanted, bool keepOffBuilt, SearchedSpot& spot, const std::vector<std::size_t>& occupants) {
		const GroundBox& asked = wanted == Spot::ClearFullest ? dropped.fullest : drawn;
		if (spot.onGround == false || !offOccupants(wanted, spot.at, occupants) || !spotOnGround(spot) ||
			(keepOffBuilt && !spotOffWalls(spot, asked)) ||
			(keepOffBuilt && wanted < Spot::OverInstalled && !offThings(frame.point(spot.at), asked))) {
			return;
		}
		lay(spot.at);
	};

	constexpr float kPi = std::numbers::pi_v<float>;
	constexpr float kRingReachEpsilon = 1e-3F; // a pile an earlier drop put on this ring still counts as on it
	const float		step = dropRingStep(dropped.fullest);

	// Calls `visit` with each spot of `rings` rings about `center`, and its ring's radius, while units remain.
	const auto spiral = [&](glm::vec2 center, uint32_t rings, float ringStep, const auto& visit) {
		for (uint32_t ring = 0; remaining > 0 && ring < rings; ++ring) {
			const uint32_t slotsInRing = (ring == 0) ? 1U : 6U * ring;
			const float	   radius = static_cast<float>(ring) * ringStep;
			// Half-slot angular offset per ring so successive rings don't line up radially.
			const float baseAngle = (ring == 0) ? 0.0F : (kPi / static_cast<float>(slotsInRing));
			for (uint32_t slot = 0; slot < slotsInRing && remaining > 0; ++slot) {
				const float angle = baseAngle + (2.0F * kPi * static_cast<float>(slot) / static_cast<float>(slotsInRing));
				visit(glm::vec2{center.x + radius * std::cos(angle), center.y + radius * std::sin(angle)}, radius);
			}
		}
	};
	// Fill the partial piles earlier drops left out to this ring before opening a new one on it.
	const auto topUpRing = [&](float radius) { topUpWithin(std::max(radius + kRingReachEpsilon, kPileMergeRadius)); };

	if (!ground.isGround) {
		spiral(origin, UINT32_MAX, step, [&](glm::vec2 at, float radius) {
			topUpRing(radius);
			if (SearchedSpot spot{.at = at}; remaining > 0) {
				layAt(Spot::ClearFullest, true, spot, allGround.occupants);
			}
		});
		return plan;
	}

	const glm::vec2		   from = fallback.has_value() ? frame.meters(*fallback) : origin;
	std::vector<glm::vec2> centers{origin};
	if (from != origin) {
		centers.push_back(from);
	}
	const auto gather = [&](SearchedGround& searched, uint32_t rings, float ringStep) {
		for (const glm::vec2 center : centers) {
			spiral(center, rings, ringStep, [&](glm::vec2 at, float radius) {
				searched.spots.push_back({.at = at, .ring = radius, .aboutOrigin = center == origin});
			});
		}
		for (std::size_t i = 0; i < occupied.size(); ++i) {
			const float reach = static_cast<float>(rings) * ringStep + bearingReach(occupied[i]);
			if (std::ranges::any_of(centers, [&](glm::vec2 center) { return distSq(occupied[i].position, center) <= reach * reach; })) {
				searched.occupants.push_back(i);
			}
		}
	};
	const auto search = [&](SearchedGround& searched, Spot wanted, bool keepOffBuilt) {
		for (std::size_t i = 0; remaining > 0 && !startOver && i < searched.spots.size(); ++i) {
			layAt(wanted, keepOffBuilt, searched.spots[i], searched.occupants);
		}
	};
	const auto layLeastOverBodies = [&](bool keepOffBuilt) {
		while (remaining > 0 && !startOver) {
			const SearchedSpot* best = nullptr;
			float				least = std::numeric_limits<float>::max();
			for (SearchedSpot& spot : closeGround.spots) {
				if (spot.onGround == false) {
					continue;
				}
				float over = 0.0F;
				for (const std::size_t index : closeGround.occupants) {
					if (const Placed& other = occupied[index]; other.body) {
						over = std::max(over, groundBoxOverlap(spot.at, drawn, other.position, other.drawn));
					}
				}
				if (over < least && offOccupants(Spot::LeastOverBodies, spot.at, closeGround.occupants) && spotOnGround(spot) &&
					(!keepOffBuilt || spotOffWalls(spot, drawn))) {
					best = &spot;
					least = over;
				}
			}
			if (best == nullptr) {
				return;
			}
			lay(best->at);
		}
	};

	const auto searchClose = [&] {
		gather(closeGround, kCloseSearchRings, kCloseRingStep);
		search(closeGround, Spot::ClearFullest, true);
	};
	if (order == DropOrder::CloseFirst) {
		searchClose();
		if (remaining == 0) {
			return plan;
		}
	}

	// Room for the fullest pile is worth a longer walk; anything less goes as near as it can.
	gather(wideGround, kWalkableSearchRings, step);
	for (std::size_t i = 0; remaining > 0 && i < wideGround.spots.size(); ++i) {
		SearchedSpot& spot = wideGround.spots[i];
		if (spot.aboutOrigin) {
			topUpRing(spot.ring);
		}
		if (remaining > 0) {
			layAt(Spot::ClearFullest, true, spot, wideGround.occupants);
		}
	}
	if (remaining == 0) {
		return plan;
	}
	if (order == DropOrder::WideFirst) {
		searchClose();
	}

	const auto drawnAtFullest = [&] {
		const auto atFullest = [&](std::size_t index) { return occupied[index].drawn == occupied[index].fullest; };
		return drawn == dropped.fullest && std::ranges::all_of(closeGround.occupants, atFullest) &&
			   std::ranges::all_of(wideGround.occupants, atFullest);
	};
	struct Pass {
		Spot wanted;
		bool keepOffBuilt;
	};
	constexpr std::array<Pass, 12> kPasses{{
		{Spot::Clear, true},
		{Spot::Touching, true},
		{Spot::OverInstalled, true},
		{Spot::OffBodiesApart, true},
		{Spot::OffBodies, true},
		{Spot::LeastOverBodies, true},
		{Spot::OnAnything, true},
		{Spot::OverInstalled, false},
		{Spot::OffBodiesApart, false},
		{Spot::OffBodies, false},
		{Spot::LeastOverBodies, false},
		{Spot::OnAnything, false},
	}};
	mayStartOver = true;
	for (std::size_t next = 0; remaining > 0 && next < kPasses.size();) {
		const auto [wanted, keepOffBuilt] = kPasses[next++];
		if (wanted > Spot::Touching && until == DropSearch::Clear) {
			return plan;
		}
		if (wanted == Spot::LeastOverBodies) {
			layLeastOverBodies(keepOffBuilt);
		} else if (wanted != Spot::Clear || !drawnAtFullest()) {
			search(closeGround, wanted, keepOffBuilt);
			search(wideGround, wanted, keepOffBuilt);
		}
		if (startOver) {
			mayStartOver = false;
			startOver = false;
			next = 0;
		}
	}
	if (until == DropSearch::Anywhere) {
		spiral(from, UINT32_MAX, step, [&](glm::vec2 at, float) {
			SearchedSpot spot{.at = at, .onGround = !isKept(frame.point(at))};
			layAt(Spot::ClearFullest, false, spot, allGround.occupants);
		});
	}
	return plan;
}

} // namespace ecs
