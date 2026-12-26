#pragma once

#include <polygon/Region.h>
#include <world/coordinates/WorldPoint.h>

#include <glm/vec2.hpp>

#include <cstddef>
#include <span>
#include <vector>

// Builder work slots on a foundation (WOR-509): how many colonists may build it at once, and the
// candidate point each one works from. Pure geometry over the foundation's outline and holes; where a builder
// can actually stand near a candidate is the nav mesh's answer, not this file's.

namespace construction {

	/// The perimeter in meters of every ring of the footprint, closing edges included.
	[[nodiscard]] double ringPerimeterMeters(const geometry::RegionRings& footprint);

	/// A ceiling on the builder spot count that only an absurd configuration reaches (a tiny spacing
	/// with a huge rate); it keeps the count inside an int.
	inline constexpr int kMaxBuilderSpots = 1000;

	/// `capBase + floor(area * capPerSquareMeter)`, capped at `floor(perimeter / minSpacingMeters)` so
	/// spots spread round a ring are at least that far apart, and at kMaxBuilderSpots, and never
	/// below 1. A floor can have room for fewer (builderSpots). `areaSquareMeters` is taken as its absolute value.
	[[nodiscard]] int builderSpotCount(
		double areaSquareMeters, double perimeterMeters, int capBase, float capPerSquareMeter, float minSpacingMeters
	);

	/// Up to `count` points in metres, measured in the frame the footprint's millimetres are in. Each ring, the outer and
	/// the holes, takes its share of them by its perimeter, the outer's first, spaced evenly by arc length round it:
	/// spot k of a ring sits on it `(k + 0.5) * perimeter / its count` from its first vertex, then `insetMeters` into
	/// the footprint along that edge's inward normal, whichever way the ring winds. A spot within a
	/// millimetre of a vertex goes along the bisector of its two edges instead, so at a right angle it
	/// ends `insetMeters / sqrt(2)` from each edge. A spot whose inset would not end strictly inside the
	/// footprint, or would cross another edge of any ring on the way (a strip thinner than twice the inset, a spot
	/// just short of a sharp corner), stays on the ring. A spot on an edge near a convex corner keeps
	/// its inset from its own edge and can be much closer than that to the adjacent one; the spot is
	/// only a candidate, and the nav mesh decides where the builder stands.
	/// Without holes there are `count`, except where two would land in one place (off both sides of a strip twice the
	/// inset wide). There, and with holes, whose insets can meet those of another ring on the floor between,
	/// a spot nearer than `minSpacingMeters` to one before it goes to the clearest place on its own share of the ring,
	/// and is left out when that is too near as well; the first always stands.
	/// Empty for an outer ring of fewer than three vertices or a count below 1.
	[[nodiscard]] std::vector<glm::vec2>
	builderSpots(const geometry::RegionRings& footprint, int count, float insetMeters, float minSpacingMeters);

	/// A stored outline's spots: builderSpots worked in the frame at its first vertex (rule 12), each to the millimetre.
	[[nodiscard]] std::vector<world::WorldPoint> builderSpots(
		const world::PointRing&			  outline,
		int								  count,
		float							  insetMeters,
		float							  minSpacingMeters,
		std::span<const world::PointRing> holes = {}
	);

	/// How far from spot `spot` of `spots` a builder may stand and still work from it: half the way to the
	/// nearest other spot, so two spots never share a stand point; with one spot, any distance.
	[[nodiscard]] float builderSpotSlack(std::span<const world::WorldPoint> spots, std::size_t spot);

	/// Whether a builder standing at `stand` works spot `spot` of `spots` on the foundation `outline` (null when
	/// it is not known) with `holes` in it: the one rule the selection accepts a stand point by and a running build is held to. With
	/// several spots, nearer the spot than builderSpotSlack. A lone spot has no other to share a stand point with,
	/// so its builder must stand on the floor, or no further off its edge than half `minimumSpacingMeters`, the
	/// tightest reach any spot is given; with no outline known, anywhere.
	[[nodiscard]] bool standServesBuilderSpot(
		std::span<const world::WorldPoint> spots,
		std::size_t						   spot,
		const world::WorldPoint&		   stand,
		const world::PointRing*			   outline,
		float							   minimumSpacingMeters,
		std::span<const world::PointRing>  holes = {}
	);

} // namespace construction
