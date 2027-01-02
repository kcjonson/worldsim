#pragma once

// What a seen record and the feed of one colonist's sight into it go by (sight-softening.md 6, player-visibility.md 3.3), on
// whatever ground the record is kept: the slack and the budgets, and a sight's shape told by its sides.

#include <core/Vec2i64.h>
#include <visibility/ForestDepth.h>
#include <visibility/SightPolygon.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace vision {

	// Updates from one of sight's passes to the next. Not 5: at 2 m/s he walks the 0.5 m rebuild step in just that, and the
	// rounding of his steps would say whether he looks anew after 0.5 m or after 1.
	constexpr std::uint32_t kSightPassUpdates = 3;

	// A shape's range on each side of the sight polygon, in millimetres from its point
	// (sight-softening.md 6.3).
	using SightRanges = geometry::SightSideValues;

	// How far each side of a shape lies from its point, in millimetres.
	using SideOffsets = std::array<std::int64_t, geometry::kSightSides>;

	// How far a path may wobble from a leg's straight line, or step back from its farthest reach,
	// before the leg ends. A leg's ranges are sight less this.
	constexpr std::int64_t kSeenSlackMm = 50;
	// A step longer than this in one frame ends the leg without bridging it.
	constexpr double kSeenJumpMeters = 2.0;
	// Shapes tested a tick, first in, first out, whatever waits: above the 3 a tick that 50 colonists
	// indoors make, at about 15 us a test (player-visibility.md 6.6).
	constexpr std::size_t kSeenRingsPerTick = 16;
	// Pieces registered a tick: each is a patch, whose cost grows with the rings registered where it
	// lands. Shapes that add ground are cut while fewer than this wait (sight-softening.md 6.6).
	constexpr std::size_t kSeenPiecesRegisteredPerTick = 12;
	// Sweep points whose shapes are built a tick, whatever else waits (sight-softening.md 6.6).
	constexpr std::size_t kSeenSweepPointsPerTick = 12;
	// The most sweep points that wait: a second of play's building at
	// kSeenSweepPointsPerTick. A shape queues a point every kSeenSweepSpacingMm of the walk before it, so many colonists
	// walking beside walls queue more than the budget builds. Past this each run, a walk's points
	// between two builds' shapes, is thinned on its own, keeping its ends and every other point between;
	// when no run has a point between its ends left, the oldest run goes whole. Ground seen only in
	// passing between two kept points may stay unrecorded (sight-softening.md 6.6).
	constexpr std::size_t kSeenSweepPointsMost = 240;
	// The most vertices a leg's ring holds (sight-softening.md 6.2).
	constexpr std::size_t kSoftLegMostVertices = 256;
	// No leg is held below this sight radius: a sight polygon smaller than this can be non-convex
	// once its vertices are pulled inside the circle, and a leg's ring needs it convex.
	constexpr std::int64_t kSeenLeastRadiusMm = 1000;
	// A sight shape that adds ground near its rim is followed by the sweep: shapes from points this
	// far apart on the walk back to the build before it, so the seen edge where a shadow keeps old
	// ground uncovered steps by at most this much instead of by a whole rebuild step
	// (player-visibility.md 3.3).
	constexpr std::int64_t kSeenSweepSpacingMm = 100;
	// How near its rim a sight shape must add ground to be swept: the steps are where one build's rim
	// and the next's, a rebuild step apart, leave a notch. A rebuild step, the skirt, and margin.
	constexpr std::int64_t kSeenSweepRimBandMm = 600;
	// The most changed boxes the record keeps for its reader (takeChangedBoxes): a second of
	// play at kSeenPiecesRegisteredPerTick.
	constexpr std::size_t kSeenChangedBoxesMost = 240;

	// The radius of the disc drawn as visible round a colonist of sight `sightMm` in the open, before
	// the eased rim's inset (sight-softening.md 6.3). Every held position lies within kSeenSlackMm of
	// his open leg's line and no more than kSeenSlackMm past its end, so within kSeenSlackMm x sqrt(2)
	// of the segment; the leg's ring reaches at least sightInradius(sight - kSeenSlackMm) from it, so a
	// disc this much smaller lies in it.
	std::int64_t drawnVisibleRadiusMm(std::int64_t sightMm);

	SightRanges equalRanges(std::int64_t radiusMm);
	bool		allEqual(const SightRanges& ranges);

	// The convex ring of `ranges` round `centre`, counter-clockwise: the sight polygon when every range
	// is equal, the forest shape otherwise (sight-softening.md 4.2).
	std::vector<geometry::Vec2i64> rimOf(const geometry::Vec2i64& centre, const SightRanges& ranges);

	// How far a side's greatest range over a leg may exceed its least for a walker who covers
	// `metersPerSecond` of play (sight-softening.md 6.6): `toleranceMm` scaled by the
	// distance between builds, the walk between two of sight's passes times the passes it
	// takes to cover the rebuild step, against that at 2 m/s. `toleranceMm` itself when he covers nothing.
	[[nodiscard]] std::int64_t legToleranceMm(std::int64_t toleranceMm, double metersPerSecond);

	// The ranges whose forest shape has the given side offsets, each rounded so the shape lies inside.
	[[nodiscard]] SightRanges rangesOfOffsets(const SideOffsets& offsets);

	// Why a leg ended.
	enum class LegEnd : std::uint8_t { Turn, Jump, Spread, Vertices, Path, Count };

} // namespace vision
