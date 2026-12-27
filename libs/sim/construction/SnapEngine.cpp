#include "SnapEngine.h"

#include "ConstructionValidator.h"
#include "LeastDistance.h"
#include "ConstructionWorld.h"
#include "OpeningGeometry.h"
#include "SnapGuidesDetail.h"
#include "SnapLengthsDetail.h"
#include "StructureFrame.h"
#include "WallJoin.h"
#include "WallStand.h"

#include <assets/ConstructionRegistry.h>

#include <core/Int128.h>
#include <core/Vec2i64.h>
#include <predicates/Predicates.h>

#include <algorithm>
#include <array>
#include <cassert>
#include <cmath>
#include <cstdint>
#include <limits>
#include <numbers>
#include <optional>

namespace construction {

	namespace {

		float distanceMeters(::cedar::Vec2 a, ::cedar::Vec2 b) {
			const float dx = a.x - b.x;
			const float dy = a.y - b.y;
			return std::sqrt(dx * dx + dy * dy);
		}

		// Unclamped projection parameter of p onto the line through a->b. A value
		// strictly in (0,1) means the foot of the perpendicular lands on the
		// segment's interior; <=0 or >=1 means it clamps to an endpoint. Returns
		// 0 for a degenerate (zero-length) segment.
		float projectionParam(::cedar::Vec2 p, ::cedar::Vec2 a, ::cedar::Vec2 b) {
			const float abx = b.x - a.x;
			const float aby = b.y - a.y;
			const float lenSq = abx * abx + aby * aby;
			if (lenSq <= 0.0F) {
				return 0.0F;
			}
			return ((p.x - a.x) * abx + (p.y - a.y) * aby) / lenSq;
		}

		using geometry::Vec2d;
		using geometry::Vec2i64;
		using snap_guides::GuideContext;
		using snap_guides::GuideStudy;
		using snap_guides::toVec2d;

		constexpr double kMillimetersPerMeter = static_cast<double>(geometry::kMillimetersPerMeter);
		using snap_lengths::LengthRefinement;
		using snap_lengths::LengthStep;

		// A foundation outline closes once it has this many points.
		constexpr std::size_t kMinClosingShapePoints = 3;

		::cedar::Vec2 toVec2(Vec2d point) {
			return {static_cast<float>(point.x), static_cast<float>(point.y)};
		}

		double millimetersToMeters(std::int64_t millimeters) {
			return static_cast<double>(millimeters) / kMillimetersPerMeter;
		}

		// `result` built at `pointMeters` (frame metres) from the millimetre point `from`.
		void buildAt(SnapResult& result, const Vec2i64& from, Vec2d pointMeters) {
			result.point = toVec2(pointMeters);
			result.construction = SnapConstruction{.from = from, .offsetMillimeters = (pointMeters - metersOf(from)) * kMillimetersPerMeter};
		}

		// `result` built from the millimetre point `from` plus `offsetMillimeters`.
		void buildFrom(SnapResult& result, const Vec2i64& from, Vec2d offsetMillimeters) {
			result.point = toVec2(metersOf(from) + offsetMillimeters * (1.0 / kMillimetersPerMeter));
			result.construction = SnapConstruction{.from = from, .offsetMillimeters = offsetMillimeters};
		}

		// `result` on the millimetre point `point` itself.
		void buildOn(SnapResult& result, const Vec2i64& point) {
			result.point = metersFloatOf(point);
			result.construction = SnapConstruction{.from = point, .offsetMillimeters = {}};
		}

		// The millimetre point a move of `result` builds from: its construction's, or for a point only the pointer put
		// there, the millimetre nearest it.
		Vec2i64 baseOf(const SnapResult& result) {
			return result.construction ? result.construction->from : nearestMillimeter(result.point);
		}

		// The studies' working storage, reused by every snap on this thread so a moving
		// cursor allocates only while the inputs grow past anything seen before.
		struct SnapScratch {
			GuideStudy				  guides;
			snap_lengths::LengthStudy lengths;
			geometry::Ring			  insetRing;
		};

		SnapScratch& scratch() {
			thread_local SnapScratch studies;
			return studies;
		}

		// Moves the result's point to where the length step put it, built from the point it measured from, and
		// records why.
		void recordLength(SnapResult& result, const LengthRefinement& refined, const LengthStep& lengths) {
			buildAt(result, nearestMillimeter(refined.measuredFrom), refined.point);
			result.lengthSnap = refined.kind;
			result.lengthMeters = static_cast<float>(refined.lengthMeters);
			result.lengthFrom = toVec2(refined.measuredFrom);
			if (refined.kind != LengthSnapKind::CommonLength) {
				return;
			}
			const snap_lengths::LengthStudy& study = *lengths.study;
			for (const std::size_t index : study.walk) {
				const snap_lengths::LengthEntry& entry = study.entries[index];
				if (entry.group == refined.group && result.matchedEdgeCount < kMaxMatchedLengthEdges) {
					result.matchedEdges[result.matchedEdgeCount++] = LengthEdge{.start = toVec2(entry.start), .end = toVec2(entry.end)};
				}
			}
		}

		void addCommonLengths(SnapResult& result, const LengthStep& lengths) {
			if (lengths.study == nullptr) {
				return;
			}
			const snap_lengths::LengthStudy& study = *lengths.study;
			result.commonLengthCount = study.keptCount;
			for (std::size_t rank = 0; rank < result.commonLengthCount; ++rank) {
				result.commonLengths[rank] = static_cast<float>(study.groups[study.ranked[rank]].lengthMeters);
			}
		}

		struct CrossingYield {
			LengthRefinement			  refined;
			const snap_guides::GuideLine* line = nullptr;
		};

		// A crossing gives way to a common length along either of its lines, from the cursor's
		// foot on it: the smaller slide wins, the best line on a tie. Rounding never moves it.
		std::optional<CrossingYield> yieldCrossingToCommonLength(
			const snap_guides::GuideLine& bestLine,
			const snap_guides::GuideLine& otherLine,
			const LengthStep&			  lengths
		) {
			std::optional<CrossingYield> yielded;
			for (const snap_guides::GuideLine* line : {&bestLine, &otherLine}) {
				const auto refined = snap_lengths::refineLength(lengths, line->node.point, line->direction, line->foot, false);
				if (refined && (!yielded || refined->slideMeters < yielded->refined.slideMeters)) {
					yielded = CrossingYield{.refined = *refined, .line = line};
				}
			}
			return yielded;
		}

		// A geometry hit on the edge from `start` to `end`, moved to where a captured shape
		// guide crosses it near the cursor (squareOntoEdge), keeping its kind and hit ids. The
		// crossing is built from `from`, the stored point the edge is built from.
		SnapResult squareEdgeHit(
			SnapResult			hit,
			const GuideContext& context,
			const GuideStudy&	study,
			Vec2d				start,
			Vec2d				end,
			const Vec2i64&		from,
			bool				strictInterior
		) {
			const auto squared = snap_guides::squareOntoEdge(context, study, start, end, strictInterior);
			if (!squared) {
				return hit;
			}
			hit.footPoint = hit.point;
			buildAt(hit, from, squared->point);
			hit.guides[0] = snap_guides::makeGuide(context, study, study.lines[squared->line], squared->point);
			hit.guideCount = 1;
			return hit;
		}

		// The foot of `point` on the line `wall` was drawn as (WallSegment::lineStart, lineEnd). A piece of a
		// wall that others have joined bends by up to the join tolerance at each split; a point put on the
		// piece instead would carry that bend into the next junction, and the bends would add up.
		// Where `point` (frame metres) falls along the line `wall` was drawn as (WallSegment::lineStart, lineEnd),
		// 0 at its start and 1 at its end.
		double alongDrawnLine(const WallInFrame& wall, Vec2d point) {
			assert(wall.lineStart != wall.lineEnd && "a stored wall's drawn line is set where the wall is made");
			const Vec2d run = world::differenceMillimeters(wall.lineStart, wall.lineEnd);
			const Vec2d offset = (point - metersOf(wall.lineStart)) * kMillimetersPerMeter;
			return snap_guides::dot(offset, run) / snap_guides::dot(run, run);
		}

		// The foot of `point` on the line `wall` was drawn as, in frame metres. A piece of a wall that others have
		// joined bends by up to the join tolerance at each split; a point put on the piece instead would carry that
		// bend into the next junction, and the bends would add up.
		Vec2d footOnDrawnLine(const WallInFrame& wall, Vec2d point) {
			const Vec2d start = metersOf(wall.lineStart);
			return start + (metersOf(wall.lineEnd) - start) * alongDrawnLine(wall, point);
		}

		// From ring vertex `edgeIndex` to the foot of `point` (frame metres) on the edge it starts, clamped to the
		// edge, in millimetres: what a foot on a foundation edge is built from.
		Vec2d edgeFootOffset(const geometry::Ring& ring, std::size_t edgeIndex, Vec2d point) {
			const Vec2i64& start = ring[edgeIndex];
			const Vec2d	   run = world::differenceMillimeters(start, ring[(edgeIndex + 1) % ring.size()]);
			const double   runSquared = snap_guides::dot(run, run);
			if (runSquared <= 0.0) {
				return {};
			}
			const Vec2d offset = (point - metersOf(start)) * kMillimetersPerMeter;
			return run * std::clamp(snap_guides::dot(offset, run) / runSquared, 0.0, 1.0);
		}

		constexpr double kInteriorProbeMillimeters = 10.0;

		// Unit left normal of ring edge `edgeIndex` (ring[i] -> ring[i+1]): onto the floor from any edge of a region,
		// a hole's included. Zero for a degenerate (zero-length) edge. Read from differences of the ring's vertices
		// alone, so it is the same in every frame.
		Vec2d floorNormal(const geometry::Ring& ring, std::size_t edgeIndex) {
			const Vec2d	 run = world::differenceMillimeters(ring[edgeIndex], ring[(edgeIndex + 1) % ring.size()]);
			const double length = geometry::length(run);
			return length <= 0.0 ? Vec2d{} : Vec2d{-run.y / length, run.x / length};
		}

		// The same for an outline by itself, of either winding: the normal is flipped when a 10 mm probe off the edge's
		// midpoint (well within any legal foundation, min spacing 0.5 m) lands outside the ring.
		Vec2d inwardNormal(const geometry::Ring& ring, std::size_t edgeIndex) {
			const Vec2d normal = floorNormal(ring, edgeIndex);
			const Vec2d run = world::differenceMillimeters(ring[edgeIndex], ring[(edgeIndex + 1) % ring.size()]);
			const bool	outside =
				geometry::pointInPolygon(world::rounded(ring[edgeIndex], run * 0.5 + normal * kInteriorProbeMillimeters), ring) ==
				geometry::PointInPolygon::Outside;
			return outside ? normal * -1.0 : normal;
		}

		// Below this (square millimetres) the two edges at a corner are parallel and their inset lines coincide.
		constexpr double kParallelEdgesCrossSquareMillimeters = 1e-6;
		// The same in square metres, for edges measured in the frame.
		constexpr double kParallelEdgesCrossSquareMeters = 1e-12;

		// The mitered meeting point of the inset lines of the two edges at `vertexIndex`, unrounded, as millimetres
		// from that vertex: the same in every frame. `normalOf` is floorNormal or inwardNormal.
		Vec2d flushCornerOffset(
			const geometry::Ring& ring,
			std::size_t			  vertexIndex,
			std::int64_t		  halfThicknessMm,
			Vec2d (*normalOf)(const geometry::Ring&, std::size_t)
		) {
			const std::size_t count = ring.size();
			if (halfThicknessMm <= 0 || count < 3) {
				return {}; // zero-thickness or degenerate ring: the corner is returned unchanged
			}

			const double	  inset = static_cast<double>(halfThicknessMm + snap_guides::kFlushInsetSafetyMm);
			const std::size_t previousEdge = (vertexIndex + count - 1) % count; // edge previous -> vertex
			const std::size_t nextEdge = vertexIndex;							   // edge vertex -> next
			const Vec2d		  directionIn = world::differenceMillimeters(ring[previousEdge], ring[vertexIndex]);
			const Vec2d		  directionOut = world::differenceMillimeters(ring[vertexIndex], ring[(nextEdge + 1) % count]);
			const Vec2d		  anchorIn = normalOf(ring, previousEdge) * inset;
			const Vec2d		  anchorOut = normalOf(ring, nextEdge) * inset;

			// Each incident edge offset inward by the inset defines a line; the corner is their
			// intersection (the miter).
			const double denominator = directionIn.x * directionOut.y - directionIn.y * directionOut.x;
			if (std::abs(denominator) < kParallelEdgesCrossSquareMillimeters) {
				// (Near-)collinear edges (a straight pass-through vertex): the two inset
				// lines coincide, so a single-edge offset is the miter.
				return anchorIn;
			}
			const double parameter = ((anchorOut.x - anchorIn.x) * directionOut.y - (anchorOut.y - anchorIn.y) * directionOut.x) / denominator;
			return anchorIn + directionIn * parameter;
		}

		// How far off an inset line a wall end, rounded to the millimetre as a click places it, still counts
		// as on it. A point on the line rounds up to 0.71 mm off it, the inset corners included. Toward the
		// edge, that and the band's corners rounded again (up to 0.71 mm) stay within the 2 mm flush safety.
		// Inward nothing hangs over, and a millimetre also covers a line through placed points.
		constexpr double kFlushSlackTowardEdgeMeters = 0.00075;
		constexpr double kFlushSlackInwardMeters = 0.001;
		// Two bands nearer than this count as overlapping: rounding the end and both bands' corners to the
		// millimetre can close a gap of up to 1.42 mm.
		constexpr double kBandContactMeters = 0.0015;

		/// What a move out of the edge bands must keep to. The foundation is the one the point is on, or for
		/// an edge hit the one whose edge was caught (an edge hit near an acute corner lands just off it,
		/// over the adjoining edge).
		struct BandLimits {
			const world::Frame*	 frame = nullptr;
			FoundationId		 foundation = kInvalidFoundation;
			std::optional<Vec2d> previous;
			std::int64_t		 minimumSegmentMm = 0;
			double				 sharpestAngleDegrees = 0.0;
			std::int64_t		 halfThicknessMm = 0;
			double				 edgeCatchMeters = 0.0;
			double				 clearanceMeters = 0.0;
		};

		using BandCorners = std::array<Vec2d, 4>;

		// A wall's footprint from `from` to `to` with half-thickness `half`, square at both ends, as
		// geometry::band builds it.
		BandCorners bandCorners(Vec2d from, Vec2d to, double half) {
			const Vec2d	 run = to - from;
			const double length = geometry::length(run);
			const Vec2d	 across = length > 0.0 ? Vec2d{-run.y / length * half, run.x / length * half} : Vec2d{};
			return {from + across, to + across, to - across, from - across};
		}

		// Whether two wall footprints overlap or come within kBandContactMeters, by separating axes.
		bool bandsMeet(const BandCorners& first, const BandCorners& second) {
			const auto separated = [](const BandCorners& axisSource, const BandCorners& one, const BandCorners& other) {
				for (std::size_t side = 0; side < 2; ++side) {
					const Vec2d	 run = axisSource[side + 1] - axisSource[side];
					const double length = geometry::length(run);
					if (length <= 0.0) {
						continue;
					}
					const Vec2d axis{-run.y / length, run.x / length};
					double		oneLow = std::numeric_limits<double>::max();
					double		oneHigh = std::numeric_limits<double>::lowest();
					double		otherLow = oneLow;
					double		otherHigh = oneHigh;
					for (const Vec2d& corner : one) {
						oneLow = std::min(oneLow, snap_guides::dot(corner, axis));
						oneHigh = std::max(oneHigh, snap_guides::dot(corner, axis));
					}
					for (const Vec2d& corner : other) {
						otherLow = std::min(otherLow, snap_guides::dot(corner, axis));
						otherHigh = std::max(otherHigh, snap_guides::dot(corner, axis));
					}
					if (oneHigh < otherLow - kBandContactMeters || otherHigh < oneLow - kBandContactMeters) {
						return true;
					}
				}
				return false;
			};
			return !separated(first, first, second) && !separated(second, first, second);
		}

		// Where a click puts the pointer's point.
		Vec2d placed(Vec2d point) {
			return metersOf(nearestMillimeter(point));
		}

		// Where a wall's end blocks a wall flush along a foundation edge, whose centre line is the edge's
		// inset line between its two inset corners. Nearer the edge than that line (within it of any part
		// of the edge, or past the edge's end where the wall's band meets the flush wall's), the end's band
		// hangs over the edge or leaves a stub the flush wall crosses. Past the line, if the wall's band
		// meets the flush wall's band without the end being on its centre line, the validator refuses
		// whichever comes second as overlapping. Either is the edge's band. On the inset line, the end is
		// where a wall along that edge can start or end, and a wall along the whole edge passing it joins it
		// there: it is within the rounding of that wall's centre line (WallJoin.h).
		// Edges and corners are numbered over the whole outline, the outer ring's first and then each hole's.
		struct EdgeBands {
			const world::Frame*		frame = nullptr;
			geometry::RegionPolygon outline;
			std::int64_t		  halfThicknessMm = 0;
			double				  inset = 0.0;
			double				  halfThickness = 0.0;
			std::optional<Vec2d>  previous;
			// The farthest a move may take a point: what an edge hit needs at the sharpest corner a
			// foundation may have, inset / tan(corner / 2) from the inset corner (3.73 insets at 30
			// degrees). A wall coming in at angle a to an edge, its end in the edge's far band, slides at
			// most h / tan(a / 2) out to the inset line, within the reach from about 29 degrees up for the
			// default constraints; nothing makes a wall meet a foundation edge at the junction minimum, so a
			// shallower one stays and the flush wall along that edge is refused later. Farther is a line
			// running nearly along an edge.
			double reach = 0.0;

			struct Place {
				std::size_t ring = 0;
				std::size_t index = 0;
			};

			[[nodiscard]] std::size_t edgeCount() const {
				std::size_t count = outline.outer.size();
				for (const geometry::Ring& hole : outline.holes) {
					count += hole.size();
				}
				return count;
			}
			[[nodiscard]] Place placeOf(std::size_t corner) const {
				const geometry::RegionRings rings(outline);
				Place						place{.ring = 0, .index = corner};
				while (place.index >= rings[place.ring].size()) {
					place.index -= rings[place.ring].size();
					++place.ring;
				}
				return place;
			}
			// The corner `steps` on from `corner` round its own ring.
			[[nodiscard]] std::size_t cornerAfter(std::size_t corner, std::size_t steps = 1) const {
				const Place		  place = placeOf(corner);
				const std::size_t count = geometry::RegionRings(outline)[place.ring].size();
				return corner - place.index + (place.index + steps) % count;
			}
			[[nodiscard]] std::size_t cornerBefore(std::size_t corner) const {
				return cornerAfter(corner, geometry::RegionRings(outline)[placeOf(corner).ring].size() - 1);
			}
			[[nodiscard]] const Vec2i64& cornerAt(std::size_t corner) const {
				const Place place = placeOf(corner);
				return geometry::RegionRings(outline)[place.ring][place.index];
			}
			[[nodiscard]] Vec2i64 insetCornerAt(std::size_t corner) const {
				const Place place = placeOf(corner);
				return outerFaceFlushCorner(outline, place.ring, place.index, halfThicknessMm);
			}

			[[nodiscard]] Vec2d start(std::size_t edge) const { return metersOf(cornerAt(edge)); }
			[[nodiscard]] Vec2d end(std::size_t edge) const { return metersOf(cornerAt(cornerAfter(edge))); }
			[[nodiscard]] Vec2d inwardNormalOf(std::size_t edge) const {
				const Place place = placeOf(edge);
				return floorNormal(geometry::RegionRings(outline)[place.ring], place.index);
			}
			[[nodiscard]] Vec2d insetCorner(std::size_t corner) const { return metersOf(insetCornerAt(corner)); }

			// Whether a wall ending at `unplaced`, once placed, is in edge `edge`'s band. With no previous point
			// the wall's direction is not known yet, and it is taken square to the edge.
			[[nodiscard]] bool inBand(Vec2d unplaced, std::size_t edge) const {
				const Vec2d	 point = placed(unplaced);
				const Vec2d	 from = start(edge);
				const Vec2d	 normal = inwardNormalOf(edge);
				const double offset = snap_guides::dot(point - from, normal);
				if (offset < inset - kFlushSlackTowardEdgeMeters) {
					if (snap_guides::distanceToSegment(point, from, end(edge)) < inset - kFlushSlackTowardEdgeMeters) {
						return true;
					}
					// Past the edge's end at a reflex corner the flush wall still runs on to its inset corner, so
					// a point there is judged by the overlap below.
					const Vec2d	 run = end(edge) - from;
					const double along = snap_guides::dot(point - from, run);
					if (along >= 0.0 && along <= snap_guides::dot(run, run)) {
						return false;
					}
				} else if (offset <= inset + kFlushSlackInwardMeters) {
					return false;
				}
				const Vec2d		  wallStart = previous && *previous != point ? *previous : point + normal;
				const BandCorners body = bandCorners(wallStart, point, halfThickness);
				const BandCorners flushWall = bandCorners(insetCorner(edge), insetCorner(cornerAfter(edge)), halfThickness);
				// A wall whose start already meets the flush wall (a junction on its line, or a start left in
				// the band) overlaps it there whatever its end does, so only the end face counts.
				const BandCorners startFace{body[0], body[0], body[3], body[3]};
				const BandCorners endFace{body[1], body[1], body[2], body[2]};
				return bandsMeet(previous && bandsMeet(startFace, flushWall) ? endFace : body, flushWall);
			}

			[[nodiscard]] bool inAnyBand(Vec2d point) const {
				for (std::size_t edge = 0; edge < edgeCount(); ++edge) {
					if (inBand(point, edge)) {
						return true;
					}
				}
				return false;
			}

			// A line that closes on an edge by less than the flush safety margin over the whole reach runs
			// along that edge: the helper holds the point to it, no move along it changes the offset from
			// that edge, and the millimetre rounding of the points it runs through must not count against it.
			[[nodiscard]] bool runsAlong(Vec2d unit, std::size_t edge) const {
				return std::abs(snap_guides::dot(unit, inwardNormalOf(edge))) * reach <
					   static_cast<double>(snap_guides::kFlushInsetSafetyMm) / static_cast<double>(geometry::kMillimetersPerMeter);
			}

			[[nodiscard]] bool counts(Vec2d point, std::size_t edge, Vec2d unit) const {
				return inBand(point, edge) && !runsAlong(unit, edge);
			}

			[[nodiscard]] bool countsAny(Vec2d point, Vec2d unit) const {
				for (std::size_t edge = 0; edge < edgeCount(); ++edge) {
					if (counts(point, edge, unit)) {
						return true;
					}
				}
				return false;
			}
		};

		// The moved point is ahead of the previous point by at least the shortest segment, judged on the
		// millimetre points a click commits, as the validator judges it.
		bool aheadByAWholeSegment(Vec2d moved, Vec2d point, const BandLimits& limits) {
			if (!limits.previous) {
				return true;
			}
			if (snap_guides::dot(moved - *limits.previous, point - *limits.previous) <= 0.0) {
				return false;
			}
			const Vec2i64 span = nearestMillimeter(moved) - nearestMillimeter(*limits.previous);
			return !(geometry::dot(span, span) < geometry::Int128::product(limits.minimumSegmentMm, limits.minimumSegmentMm));
		}

		// A millimetre over the reach, for the float of a move landing exactly at it.
		constexpr double kReachSlackMeters = 0.001;

		// Whether a move from `point` to `moved` can stand: on the same foundation, within the reach, and
		// ahead of the previous point by a whole segment.
		bool moveFits(const ConstructionWorld& world, FoundationId foundation, const EdgeBands& bands, Vec2d point, Vec2d moved, const BandLimits& limits) {
			return moved != point && snap_guides::distanceBetween(moved, point) <= bands.reach + kReachSlackMeters &&
				   world.isOnFoundation(foundation, bands.frame->point(nearestMillimeter(moved))) && aheadByAWholeSegment(moved, point, limits);
		}

		// Slides `point` along `direction`, nearest crossing first, onto the inset line of each edge whose
		// band it is in, in or out. Kept only when the slide fits and leaves the point in no band but those
		// of edges the line runs along.
		std::optional<Vec2d> slideOutOfBands(
			const ConstructionWorld& world, FoundationId foundation, const EdgeBands& bands, Vec2d point, Vec2d direction, const BandLimits& limits
		) {
			const double directionLength = geometry::length(direction);
			if (directionLength <= 0.0) {
				return std::nullopt;
			}
			const Vec2d		  unit = direction * (1.0 / directionLength);
			const std::size_t edgeCount = bands.edgeCount();
			Vec2d			  slid = point;
			for (std::size_t pass = 0; pass < edgeCount; ++pass) {
				std::optional<double> slide;
				for (std::size_t edge = 0; edge < edgeCount; ++edge) {
					if (!bands.counts(slid, edge, unit)) {
						continue;
					}
					const Vec2d	 normal = bands.inwardNormalOf(edge);
					const double along = (bands.inset - snap_guides::dot(slid - bands.start(edge), normal)) / snap_guides::dot(unit, normal);
					if (!slide || std::abs(along) < std::abs(*slide)) {
						slide = along;
					}
				}
				if (!slide) {
					break;
				}
				slid = slid + unit * *slide;
			}
			if (!moveFits(world, foundation, bands, point, slid, limits) || bands.countsAny(slid, unit)) {
				return std::nullopt;
			}
			return slid;
		}

		struct InsetCornerMove {
			Vec2d		point;
			std::size_t vertex = 0;
		};

		// A point in the bands of two adjoining edges that no slide along its line clears goes to their
		// inset corner, the nearest that fits and is in no band itself.
		std::optional<InsetCornerMove> insetCornerOutOfBands(
			const ConstructionWorld& world, FoundationId foundation, const EdgeBands& bands, Vec2d point, const BandLimits& limits
		) {
			const std::size_t			   count = bands.edgeCount();
			std::optional<InsetCornerMove> nearest;
			for (std::size_t vertex = 0; vertex < count; ++vertex) {
				if (!bands.inBand(point, bands.cornerBefore(vertex)) || !bands.inBand(point, vertex)) {
					continue;
				}
				const Vec2d corner = bands.insetCorner(vertex);
				if (!moveFits(world, foundation, bands, point, corner, limits) || bands.inAnyBand(corner)) {
					continue;
				}
				if (!nearest || snap_guides::distanceBetween(corner, point) < snap_guides::distanceBetween(nearest->point, point)) {
					nearest = InsetCornerMove{.point = corner, .vertex = vertex};
				}
			}
			return nearest;
		}

		// The result slid along its guide `guideIndex` (made its only guide) or its own line; a length the
		// step set no longer holds.
		SnapResult slidResult(SnapResult result, Vec2d slid, std::size_t guideIndex) {
			buildAt(result, baseOf(result), slid);
			if (result.guideCount > 0) {
				if (guideIndex != 0) {
					result.guides[0] = result.guides[guideIndex];
				}
				if (result.kind == SnapKind::GuideCrossing) {
					result.kind = SnapKind::GuideLine;
				}
				result.guideCount = 1;
				SnapGuide& guide = result.guides[0];
				guide.to = result.point;
				guide.distanceFromNodeMeters = static_cast<float>(snap_guides::distanceBetween(toVec2d(guide.from), slid));
			}
			result.lengthSnap = LengthSnapKind::None;
			result.lengthMeters = 0.0F;
			result.lengthFrom = {0.0F, 0.0F};
			result.matchedEdgeCount = 0;
			return result;
		}

		// The foundation a move works on and its edge bands, or nothing when there is none.
		struct BandedFoundation {
			const Foundation* foundation = nullptr;
			EdgeBands		  bands;
		};

		std::optional<BandedFoundation> bandedFoundation(const ConstructionWorld& world, const BandLimits& limits) {
			if (limits.halfThicknessMm <= 0) {
				return std::nullopt;
			}
			const Foundation* foundation = world.get(limits.foundation);
			if (foundation == nullptr) {
				return std::nullopt;
			}
			std::optional<geometry::RegionPolygon> region = inFrame(*limits.frame, world, *foundation);
			if (!region) {
				return std::nullopt;
			}
			const double inset = snap_guides::flushInsetMeters(limits.halfThicknessMm);
			return BandedFoundation{
				.foundation = foundation,
				.bands = EdgeBands{
					.frame = limits.frame,
					.outline = std::move(*region),
					.halfThicknessMm = limits.halfThicknessMm,
					.inset = inset,
					.halfThickness = static_cast<double>(limits.halfThicknessMm) / static_cast<double>(geometry::kMillimetersPerMeter),
					.previous = limits.previous,
					.reach = inset / std::tan(limits.sharpestAngleDegrees * 0.5 * std::numbers::pi / 180.0),
				},
			};
		}

		// A wall end a helper left in an edge's band goes onto that edge's inset line along its own line, a
		// crossing trying its second line when the first doesn't fit, or else to the inset corner of the two
		// edges whose bands it is in. With none of these it stays and the validator judges it.
		SnapResult keepOutOfEdgeBands(const ConstructionWorld& world, SnapResult result, Vec2d direction, const BandLimits& limits) {
			const auto banded = bandedFoundation(world, limits);
			if (!banded || geometry::length(direction) <= 0.0) {
				return result;
			}
			const EdgeBands&   bands = banded->bands;
			const FoundationId foundationId = banded->foundation->id;
			const Vec2d		   point = constructedPoint(result);
			if (!bands.inAnyBand(point)) {
				return result;
			}
			if (const auto slid = slideOutOfBands(world, foundationId, bands, point, direction, limits)) {
				return slidResult(result, *slid, 0);
			}
			if (result.kind == SnapKind::GuideCrossing && result.guideCount > 1) {
				const Vec2d second = toVec2d(result.guides[1].to) - toVec2d(result.guides[1].from);
				if (const auto slid = slideOutOfBands(world, foundationId, bands, point, second, limits)) {
					return slidResult(result, *slid, 1);
				}
			}
			if (const auto corner = insetCornerOutOfBands(world, foundationId, bands, point, limits)) {
				SnapResult hit;
				hit.kind = SnapKind::Vertex;
				buildOn(hit, bands.insetCornerAt(corner->vertex));
				hit.rawCorner = metersFloatOf(bands.cornerAt(corner->vertex));
				return hit;
			}
			return result;
		}

		// A point within the flush safety of an inset corner, however it got there, is the inset corner
		// itself, the one millimetre point every wall flush to both edges ends on. The corner is rounded up
		// to 0.71 mm off the lines' meeting point, and a line through placed points or an angle step off a
		// wall between rounded corners carries a point about as far off them again.
		SnapResult ontoInsetCorner(const ConstructionWorld& world, SnapResult result, const BandLimits& limits) {
			const auto banded = bandedFoundation(world, limits);
			if (!banded) {
				return result;
			}
			const EdgeBands& bands = banded->bands;
			const Vec2d		 point = constructedPoint(result);
			const double	 catchMeters = static_cast<double>(snap_guides::kFlushInsetSafetyMm) / static_cast<double>(geometry::kMillimetersPerMeter);
			// An inset corner lies inset / sin(a / 2) = sqrt(reach^2 + inset^2) from its ring vertex at the
			// sharpest corner a foundation may have, a; the millimetre covers its rounding.
			const double cornerFromVertex = std::sqrt(bands.reach * bands.reach + bands.inset * bands.inset) + catchMeters + 0.001;
			for (std::size_t vertex = 0; vertex < bands.edgeCount(); ++vertex) {
				if (snap_guides::distanceBetween(bands.start(vertex), point) > cornerFromVertex) {
					continue;
				}
				const Vec2d corner = bands.insetCorner(vertex);
				if (snap_guides::distanceBetween(corner, point) > catchMeters) {
					continue;
				}
				const Vec2i64 stored = bands.insetCornerAt(vertex);
				if (committedPoint(result) == stored) {
					return result;
				}
				SnapResult moved = slidResult(result, corner, 0);
				buildOn(moved, stored);
				moved.footPoint.reset();
				return moved;
			}
			return result;
		}

		// A wall end just short of an existing wall vertex (a free end, a room corner, a T's junction) on the
		// same foundation can't be meant: its band overlaps that wall's, or leaves a crack the clearance refuses. So
		// where the two bands would touch, or miss by no more than an edge catches from, it goes onto that vertex.
		// Never from past the clearance, beyond which the end may stand on its own: zoomed out, an edge catches from
		// farther than that. Two cases take a vertex only inside the new wall's own band: an end resting on a wall, which
		// joins it, and a vertex the new wall could reach only by crossing a wall or lying along one, where it is always
		// refused (the far end of the wall it starts from). The previous point is never the one.
		SnapResult ontoNearbyWallEnd(const ConstructionWorld& world, SnapResult result, const BandLimits& limits) {
			if (limits.halfThicknessMm <= 0) {
				return result;
			}
			const FoundationId foundation = limits.foundation;
			if (foundation == kInvalidFoundation) {
				return result;
			}
			const world::Frame&			 frame = *limits.frame;
			const std::optional<Vec2i64> previous = limits.previous ? std::optional<Vec2i64>(nearestMillimeter(*limits.previous)) : std::nullopt;
			const Vec2d	  point = constructedPoint(result);
			const double  ownHalf = millimetersToMeters(limits.halfThicknessMm);
			const bool	  joinsAWall = wallUnderEnd(world, frame, committedPoint(result)) != kInvalidSegment;
			const auto	  reachOf = [&](const Vertex& vertex) {
				 std::int64_t thickestHalfMm = 0;
				 for (const SegmentId segment : vertex.segments) {
					 thickestHalfMm = std::max(thickestHalfMm, halfThicknessMm(*world.getSegment(segment)));
				 }
				 return std::min(ownHalf + millimetersToMeters(thickestHalfMm) + limits.edgeCatchMeters, limits.clearanceMeters);
			};
			const auto reachesCleanly = [&](const Vec2i64& position) {
				return !previous || std::ranges::none_of(meetWalls(world, frame, *previous, position), [](const WallContact& contact) {
					return contact.meeting == WallMeeting::Overlapping || contact.meeting == WallMeeting::Crossing;
				});
			};
			double		  best = std::numeric_limits<double>::max();
			const Vertex* nearest = nullptr;
			Vec2i64		  nearestPosition;
			for (const Vertex& vertex : world.vertices()) {
				const std::optional<Vec2i64> position = inFrame(frame, world, vertex);
				if (!position || (previous && *position == *previous)) {
					continue;
				}
				const double distance = snap_guides::distanceBetween(metersOf(*position), point);
				if (distance < best && distance < (joinsAWall ? ownHalf : reachOf(vertex)) && world.vertexOnFoundation(vertex, foundation) &&
					(distance < ownHalf || reachesCleanly(*position))) {
					best = distance;
					nearest = &vertex;
					nearestPosition = *position;
				}
			}
			if (nearest == nullptr) {
				return result;
			}
			SnapResult hit;
			hit.kind = SnapKind::WallEndpoint;
			buildOn(hit, nearestPosition);
			hit.hitVertex = nearest->id;
			return hit;
		}

		// A foot past either end of an inset edge is that edge's inset corner, which goes as the corner itself:
		// the one millimetre point both flush walls end on.
		struct NearestOnRing {
			Vec2d					   point;
			double					   distance = std::numeric_limits<double>::max();
			std::optional<std::size_t> corner;
			// The foot as the inset edge's start and the millimetres from it.
			Vec2i64 from;
			Vec2d	offsetMillimeters;
		};

		// The foot is built from the inset edge's start.
		NearestOnRing nearestOnRing(const geometry::Ring& insetRing, Vec2d point) {
			NearestOnRing nearest;
			for (std::size_t vertex = 0; vertex < insetRing.size(); ++vertex) {
				const std::size_t next = (vertex + 1) % insetRing.size();
				const Vec2d		  start = metersOf(insetRing[vertex]);
				const Vec2d		  run = metersOf(insetRing[next]) - start;
				const double	  runSquared = snap_guides::dot(run, run);
				const double	  along = runSquared > 0.0 ? std::clamp(snap_guides::dot(point - start, run) / runSquared, 0.0, 1.0) : 0.0;
				const Vec2d		  foot = start + run * along;
				const double	  distance = snap_guides::distanceBetween(point, foot);
				if (distance >= nearest.distance) {
					continue;
				}
				nearest.point = foot;
				nearest.distance = distance;
				nearest.from = insetRing[vertex];
				nearest.offsetMillimeters = world::differenceMillimeters(insetRing[vertex], insetRing[next]) * along;
				nearest.corner.reset();
				if (along <= 0.0) {
					nearest.corner = vertex;
				} else if (along >= 1.0) {
					nearest.corner = next;
				}
			}
			return nearest;
		}

		struct RingCrossing {
			Vec2d	point;
			Vec2i64 from; // the crossed inset edge's start, which the crossing is built from
			Vec2d	offsetMillimeters;
		};

		// The last crossing, nearest `to`: an earlier one is behind an inner corner the wall passes on the way.
		std::optional<RingCrossing> lastCrossingOfRing(const geometry::Ring& insetRing, Vec2d from, Vec2d to) {
			const Vec2d					run = to - from;
			std::optional<double>		latest;
			std::optional<RingCrossing> crossing;
			for (std::size_t vertex = 0; vertex < insetRing.size(); ++vertex) {
				const std::size_t next = (vertex + 1) % insetRing.size();
				const Vec2d		  start = metersOf(insetRing[vertex]);
				const Vec2d		  edge = metersOf(insetRing[next]) - start;
				const double denominator = run.x * edge.y - run.y * edge.x;
				if (std::abs(denominator) < kParallelEdgesCrossSquareMeters) {
					continue;
				}
				const Vec2d	 offset = start - from;
				const double alongRun = (offset.x * edge.y - offset.y * edge.x) / denominator;
				const double alongEdge = (offset.x * run.y - offset.y * run.x) / denominator;
				if (alongRun > 0.0 && alongRun < 1.0 && alongEdge >= 0.0 && alongEdge <= 1.0 && (!latest || alongRun > *latest)) {
					latest = alongRun;
					crossing = RingCrossing{
						.point = start + edge * alongEdge,
						.from = insetRing[vertex],
						.offsetMillimeters = world::differenceMillimeters(insetRing[vertex], insetRing[next]) * alongEdge,
					};
				}
			}
			return crossing;
		}

		// Outside the inset ring and within the flush inset of it is within the flush inset of an edge, or
		// behind a reflex corner in the rhombus between the two inset lines and the edges' extensions, no
		// farther from the corner than its inset corner, flushInset / sin(a / 2) for the corner's angle a.
		// A point deeper than both stays without the ring being built. The safety margin covers the rounding
		// of the inset corner and of the point.
		bool nearTheInsetRing(const geometry::Ring& ring, Vec2d point, double flushInset) {
			const double margin =
				static_cast<double>(snap_guides::kFlushInsetSafetyMm) / static_cast<double>(geometry::kMillimetersPerMeter);
			for (std::size_t vertex = 0; vertex < ring.size(); ++vertex) {
				const Vec2d corner = metersOf(ring[vertex]);
				const Vec2d next = metersOf(ring[(vertex + 1) % ring.size()]);
				if (snap_guides::distanceToSegment(point, corner, next) <= flushInset + kFlushSlackInwardMeters) {
					return true;
				}
				const Vec2d	 back = metersOf(ring[(vertex + ring.size() - 1) % ring.size()]) - corner;
				const Vec2d	 ahead = next - corner;
				const double lengths = geometry::length(back) * geometry::length(ahead);
				if (lengths <= 0.0) {
					continue;
				}
				const double halfAngleSine = std::sin(0.5 * std::acos(std::clamp(snap_guides::dot(back, ahead) / lengths, -1.0, 1.0)));
				if (halfAngleSine > 0.0 && snap_guides::distanceBetween(point, corner) <= flushInset / halfAngleSine + margin) {
					return true;
				}
			}
			return false;
		}

		// Staying on the foundation is a rule, not a helper. A wall end on the foundation but outside its inset
		// ring, or inside a hole's (every edge moved onto the floor by the flush inset), leaves the next wall's band hanging over the edge,
		// though the wall to it fits: that wall's band is square at its end. So whatever the helpers did, such an end goes straight onto
		// the nearest point of the inset ring, an inset corner when it is outside both lines there. The flush inset bounds the move, the
		// strip between the inset line and the edge; a point off the foundation, or farther in from a sharp corner's tip, stays and the
		// validator refuses it. Straight across can swing the wall arriving at the end over an inner corner of the foundation. When it
		// would, and that wall fits as drawn, the end goes back along the wall's own line onto the ring instead,
		// a shorter piece of a wall that fits, no farther back than a band move reaches; failing that, it stays. A
		// longer slide would take the end somewhere the pointer never was.
		SnapResult ontoInsetRing(const ConstructionWorld& world, SnapResult result, const BandLimits& limits) {
			const std::int64_t halfThicknessMm = limits.halfThicknessMm;
			const Foundation*  foundation = world.get(limits.foundation);
			if (halfThicknessMm <= 0 || foundation == nullptr || result.kind == SnapKind::WallEndpoint ||
				result.kind == SnapKind::WallSegment || result.kind == SnapKind::Origin) {
				return result;
			}
			const world::Frame& frame = *limits.frame;
			const Vec2i64		placedPoint = committedPoint(result);
			if (!world.isOnFoundation(limits.foundation, frame.point(placedPoint))) {
				return result;
			}
			const std::optional<geometry::RegionPolygon> inReach = inFrame(frame, world, *foundation);
			if (!inReach) {
				return result;
			}
			const geometry::RegionRings rings(*inReach);
			const Vec2d					point = metersOf(placedPoint);
			const double				flushInset = snap_guides::flushInsetMeters(halfThicknessMm);
			geometry::Ring&				insetRing = scratch().insetRing;
			const auto					hangsOver = [&](std::size_t ringIndex) {
				 if (!nearTheInsetRing(rings[ringIndex], point, flushInset)) {
					 return false;
				 }
				 insetRing.clear();
				 for (std::size_t vertex = 0; vertex < rings[ringIndex].size(); ++vertex) {
					 insetRing.push_back(outerFaceFlushCorner(rings, ringIndex, vertex, halfThicknessMm));
				 }
				 return geometry::pointInPolygon(placedPoint, insetRing) ==
						(ringIndex == 0 ? geometry::PointInPolygon::Outside : geometry::PointInPolygon::Inside);
			};
			// Rings stand at least the clearance apart, so one at most is near enough.
			std::size_t ringIndex = 0;
			while (ringIndex < rings.size() && !hangsOver(ringIndex)) {
				++ringIndex;
			}
			if (ringIndex == rings.size()) {
				return result;
			}
			const NearestOnRing nearest = nearestOnRing(insetRing, point);
			if (nearest.distance <= kFlushSlackTowardEdgeMeters || nearest.distance > flushInset) {
				return result;
			}
			SnapResult moved;
			moved.kind = SnapKind::Edge;
			buildFrom(moved, nearest.from, nearest.offsetMillimeters);
			if (nearest.corner) {
				moved = SnapResult{};
				moved.kind = SnapKind::Vertex;
				buildOn(moved, insetRing[*nearest.corner]);
				moved.rawCorner = metersFloatOf(rings[ringIndex][*nearest.corner]);
			}
			if (!limits.previous) {
				return moved;
			}
			const Vec2i64 previous = nearestMillimeter(*limits.previous);
			if (bandContainedInRing(previous, committedPoint(moved), halfThicknessMm, *inReach) ||
				!bandContainedInRing(previous, placedPoint, halfThicknessMm, *inReach)) {
				return moved;
			}
			const std::optional<BandedFoundation> withBands = bandedFoundation(world, limits);
			const std::optional<RingCrossing>	  crossing = lastCrossingOfRing(insetRing, *limits.previous, point);
			if (withBands && crossing && moveFits(world, limits.foundation, withBands->bands, point, crossing->point, limits) &&
				bandContainedInRing(previous, world::rounded(crossing->from, crossing->offsetMillimeters), halfThicknessMm, *inReach)) {
				SnapResult crossed;
				crossed.kind = SnapKind::Edge;
				buildFrom(crossed, crossing->from, crossing->offsetMillimeters);
				return crossed;
			}
			return result;
		}

		// Last for any point the edge, guide, angle, or length rules gave: onto the inset corner it is on,
		// then onto the wall vertex it is beside.
		SnapResult settle(const ConstructionWorld& world, SnapResult result, const BandLimits& limits) {
			return ontoNearbyWallEnd(world, ontoInsetCorner(world, result, limits), limits);
		}

		// Settles `ringed`, what the inset ring made of `before`. A corner or wall end a millimetre or two off
		// the point the ring chose can swing the arriving wall's band back over the edge, so when the arriving
		// wall fit to `before` it must still fit: the settled point if it does, else the ring's, which always
		// does (`ontoInsetRing` keeps the arriving wall fitting).
		SnapResult settleWhatTheRingMoved(
			const ConstructionWorld& world,
			const SnapResult&		 before,
			const SnapResult&		 ringed,
			const BandLimits&		 limits
		) {
			const SnapResult  settled = settle(world, ringed, limits);
			const Foundation* foundation = world.get(limits.foundation);
			if (ringed.point == before.point || settled.point == ringed.point || !limits.previous || foundation == nullptr) {
				return settled;
			}
			const std::optional<geometry::RegionPolygon> region = inFrame(*limits.frame, world, *foundation);
			if (!region) {
				return settled;
			}
			const Vec2i64 previous = nearestMillimeter(*limits.previous);
			const auto	  fits = [&](const SnapResult& end) {
				return bandContainedInRing(previous, committedPoint(end), limits.halfThicknessMm, *region);
			};
			if (fits(settled) || !fits(before)) {
				return settled;
			}
			return ringed;
		}

		// A guide or the angle step's ray is the line the point is held to; with neither, a length step
		// measured along the raw direction from the previous point.
		Vec2d helperSlideDirection(const SnapResult& result) {
			if (result.guideCount > 0) {
				return constructedPoint(result) - placedMeters(result.guides[0].from);
			}
			if (result.lengthSnap != LengthSnapKind::None) {
				return constructedPoint(result) - placedMeters(result.lengthFrom);
			}
			return {};
		}

	} // namespace

	geometry::Vec2i64 outerFaceFlushCorner(const geometry::Ring& ring, std::size_t vertexIndex, std::int64_t halfThicknessMm) {
		if (vertexIndex >= ring.size()) {
			return {}; // out-of-range index (covers an empty ring): nothing to inset
		}
		return world::rounded(ring[vertexIndex], flushCornerOffset(ring, vertexIndex, halfThicknessMm, &inwardNormal));
	}

	geometry::Vec2i64 outerFaceFlushCorner(
		const geometry::RegionRings& outline, std::size_t ringIndex, std::size_t vertexIndex, std::int64_t halfThicknessMm
	) {
		const geometry::Ring& ring = outline[ringIndex];
		return world::rounded(ring[vertexIndex], flushCornerOffset(ring, vertexIndex, halfThicknessMm, &floorNormal));
	}

	geometry::Vec2d metersOf(const geometry::Vec2i64& millimeters) {
		return {static_cast<double>(millimeters.x) / kMillimetersPerMeter, static_cast<double>(millimeters.y) / kMillimetersPerMeter};
	}

	::cedar::Vec2 metersFloatOf(const geometry::Vec2i64& millimeters) {
		return toVec2(metersOf(millimeters));
	}

	std::vector<::cedar::Vec2> metersFloatOf(const geometry::Ring& millimeters) {
		std::vector<::cedar::Vec2> result;
		result.reserve(millimeters.size());
		for (const geometry::Vec2i64& vertex : millimeters) {
			result.push_back(metersFloatOf(vertex));
		}
		return result;
	}

	geometry::Vec2i64 nearestMillimeter(::cedar::Vec2 meters) {
		return nearestMillimeter(toVec2d(meters));
	}

	geometry::Vec2i64 nearestMillimeter(geometry::Vec2d meters) {
		return {geometry::roundHalfUp(meters.x * kMillimetersPerMeter), geometry::roundHalfUp(meters.y * kMillimetersPerMeter)};
	}

	geometry::Ring nearestMillimeters(const std::vector<::cedar::Vec2>& meters) {
		geometry::Ring result;
		result.reserve(meters.size());
		for (const ::cedar::Vec2& vertex : meters) {
			result.push_back(nearestMillimeter(vertex));
		}
		return result;
	}

	geometry::Vec2d placedMeters(::cedar::Vec2 placedPoint) {
		return metersOf(nearestMillimeter(placedPoint));
	}

	geometry::Vec2d unroundedMillimeters(::cedar::Vec2 meters) {
		return toVec2d(meters) * kMillimetersPerMeter;
	}

	geometry::Vec2i64 committedPoint(const SnapResult& result) {
		return result.construction ? world::rounded(result.construction->from, result.construction->offsetMillimeters) : nearestMillimeter(result.point);
	}

	geometry::Vec2d constructedPoint(const SnapResult& result) {
		if (!result.construction) {
			return toVec2d(result.point);
		}
		return metersOf(result.construction->from) + result.construction->offsetMillimeters * (1.0 / kMillimetersPerMeter);
	}

	namespace {

		// Ring `ringIndex` of a foundation a scan in `frame` hit.
		geometry::Ring ringOf(const ConstructionWorld& world, const world::Frame& frame, FoundationId foundation, std::size_t ringIndex) {
			const geometry::RegionPolygon outline = *inFrame(frame, world, *world.get(foundation));
			return geometry::RegionRings(outline)[ringIndex];
		}

		// Whether a scan restricted to `only` (none when invalid) reads `foundation`.
		bool readsFoundation(FoundationId only, FoundationId foundation) {
			return only == kInvalidFoundation || only == foundation;
		}

		std::optional<FoundationCornerHit>
		nearestCornerOn(const ConstructionWorld& world, const world::Frame& frame, ::cedar::Vec2 cursor, float radiusMeters, FoundationId only) {
			std::optional<FoundationCornerHit> nearest;
			float							   best = radiusMeters;
			for (const Foundation& f : world.foundations()) {
				if (!readsFoundation(only, f.id)) {
					continue;
				}
				const std::optional<geometry::RegionPolygon> region = inFrame(frame, world, f);
				if (!region) {
					continue;
				}
				const geometry::RegionRings rings(*region);
				for (std::size_t ringIndex = 0; ringIndex < rings.size(); ++ringIndex) {
					const geometry::Ring& ring = rings[ringIndex];
					for (std::size_t i = 0; i < ring.size(); ++i) {
						const ::cedar::Vec2 corner = metersFloatOf(ring[i]);
						const float			d = distanceMeters(cursor, corner);
						if (d <= best) {
							best = d;
							nearest = FoundationCornerHit{
								.point = corner,
								.foundation = f.id,
								.ringIndex = ringIndex,
								.vertexIndex = i,
								.distanceMeters = d,
								.corner = ring[i],
							};
						}
					}
				}
			}
			return nearest;
		}

		std::optional<FoundationEdgeHit>
		nearestEdgeOn(const ConstructionWorld& world, const world::Frame& frame, ::cedar::Vec2 cursor, float radiusMeters, FoundationId only) {
			std::optional<FoundationEdgeHit> nearest;
			geometry::Ring					 nearestRing;
			float							 best = radiusMeters;
			for (const Foundation& f : world.foundations()) {
				if (!readsFoundation(only, f.id)) {
					continue;
				}
				const std::optional<geometry::RegionPolygon> region = inFrame(frame, world, f);
				if (!region) {
					continue;
				}
				const geometry::RegionRings rings(*region);
				for (std::size_t ringIndex = 0; ringIndex < rings.size(); ++ringIndex) {
					const geometry::Ring& ring = rings[ringIndex];
					const std::size_t	  n = ring.size();
					for (std::size_t i = 0; i < n; ++i) {
						const ::cedar::Vec2 a = metersFloatOf(ring[i]);
						const ::cedar::Vec2 b = metersFloatOf(ring[(i + 1) % n]);
						const ::cedar::Vec2 foot = closestOnSegment(cursor, a, b);
						const float			d = distanceMeters(cursor, foot);
						if (d <= best) {
							best = d;
							nearest = FoundationEdgeHit{
								.point = foot, .foundation = f.id, .ringIndex = ringIndex, .edgeIndex = i, .distanceMeters = d
							};
							nearestRing = ring;
						}
					}
				}
			}
			if (nearest) {
				nearest->foot = SnapConstruction{
					.from = nearestRing[nearest->edgeIndex],
					.offsetMillimeters = edgeFootOffset(nearestRing, nearest->edgeIndex, toVec2d(cursor)),
				};
				nearest->point = toVec2(metersOf(nearest->foot.from) + nearest->foot.offsetMillimeters * (1.0 / kMillimetersPerMeter));
			}
			return nearest;
		}

		// How far `pointer` is from `foundation`'s nearest corner and nearest edge, in double.
		struct OutlineDistances {
			double corner = std::numeric_limits<double>::max();
			double edge = std::numeric_limits<double>::max();
		};

		// Nothing when `frame` does not reach the foundation, which is then nowhere near the pointer.
		std::optional<OutlineDistances> outlineDistances(const world::Frame& frame, const ConstructionWorld& world, const Foundation& foundation, Vec2d pointer) {
			const std::optional<geometry::RegionPolygon> region = inFrame(frame, world, foundation);
			if (!region) {
				return std::nullopt;
			}
			OutlineDistances distances;
			for (const geometry::Ring& ring : geometry::RegionRings(*region)) {
				const std::size_t count = ring.size();
				for (std::size_t i = 0; i < count; ++i) {
					const Vec2d start = metersOf(ring[i]);
					const Vec2d end = metersOf(ring[(i + 1) % count]);
					distances.corner = std::min(distances.corner, snap_guides::distanceBetween(start, pointer));
					distances.edge = std::min(distances.edge, snap_guides::distanceToSegment(pointer, start, end));
				}
			}
			return distances;
		}

		// The foundation a helper's point moves on: with `only` set, that one when the point or the pointer is on
		// it, else the lowest-id one the point is on, else the lowest-id one the pointer is on. Invalid when none.
		FoundationId helperFoundation(
			const ConstructionWorld& world, const world::Frame& frame, ::cedar::Vec2 point, ::cedar::Vec2 pointer, FoundationId only
		) {
			const world::WorldPoint pointPoint = frame.point(nearestMillimeter(point));
			const world::WorldPoint pointerPoint = frame.point(nearestMillimeter(pointer));
			if (only != kInvalidFoundation) {
				const bool onIt = world.isOnFoundation(only, pointPoint) || world.isOnFoundation(only, pointerPoint);
				return onIt ? only : kInvalidFoundation;
			}
			const FoundationId underPoint = world.lowestFoundationAt(pointPoint);
			return underPoint != kInvalidFoundation ? underPoint : world.lowestFoundationAt(pointerPoint);
		}

	} // namespace

	std::vector<FoundationId>
	foundationsInReach(const ConstructionWorld& world, const world::Frame& frame, ::cedar::Vec2 pointer, const assets::SnappingConfig& snapping) {
		std::vector<FoundationId> inReach;
		const world::WorldPoint	  pointerPoint = frame.point(nearestMillimeter(pointer));
		for (const Foundation& foundation : world.foundations()) {
			const std::optional<OutlineDistances> distances = outlineDistances(frame, world, foundation, toVec2d(pointer));
			if (!distances) {
				continue;
			}
			if (world.isOnFoundation(foundation.id, pointerPoint) || distances->corner <= static_cast<double>(snapping.vertexSnapRadiusMeters) ||
				distances->edge <= static_cast<double>(snapping.edgeSnapRadiusMeters)) {
				inReach.push_back(foundation.id);
			}
		}
		return inReach;
	}

	FoundationId pointedFoundation(
		const ConstructionWorld&		  world,
		const world::Frame&				  frame,
		::cedar::Vec2					  pointer,
		const assets::SnappingConfig&	  snapping,
		const std::vector<FoundationId>& among
	) {
		FoundationId under = kInvalidFoundation;
		FoundationId byCorner = kInvalidFoundation;
		FoundationId byEdge = kInvalidFoundation;
		double		 nearestCorner = static_cast<double>(snapping.vertexSnapRadiusMeters);
		double		 nearestEdge = static_cast<double>(snapping.edgeSnapRadiusMeters);
		const world::WorldPoint pointerPoint = frame.point(nearestMillimeter(pointer));
		for (const Foundation& foundation : world.foundations()) {
			if (!among.empty() && std::ranges::find(among, foundation.id) == among.end()) {
				continue;
			}
			const std::optional<OutlineDistances> distances = outlineDistances(frame, world, foundation, toVec2d(pointer));
			if (!distances) {
				continue;
			}
			if (under == kInvalidFoundation && world.isOnFoundation(foundation.id, pointerPoint)) {
				under = foundation.id;
			}
			if (distances->corner < nearestCorner || (byCorner == kInvalidFoundation && distances->corner == nearestCorner)) {
				nearestCorner = distances->corner;
				byCorner = foundation.id;
			}
			if (distances->edge < nearestEdge || (byEdge == kInvalidFoundation && distances->edge == nearestEdge)) {
				nearestEdge = distances->edge;
				byEdge = foundation.id;
			}
		}
		if (under != kInvalidFoundation) {
			return under;
		}
		return byCorner != kInvalidFoundation ? byCorner : byEdge;
	}

	std::optional<FoundationCornerHit>
	nearestFoundationCorner(const ConstructionWorld& world, const world::Frame& frame, ::cedar::Vec2 cursor, float radiusMeters) {
		return nearestCornerOn(world, frame, cursor, radiusMeters, kInvalidFoundation);
	}

	std::optional<FoundationEdgeHit>
	nearestFoundationEdge(const ConstructionWorld& world, const world::Frame& frame, ::cedar::Vec2 cursor, float radiusMeters) {
		return nearestEdgeOn(world, frame, cursor, radiusMeters, kInvalidFoundation);
	}

	bool SnapEngine::snapToWallVertex(::cedar::Vec2 cursor, FoundationId foundation, ::cedar::Vec2& out, VertexId& outVertex) const {
		const float radius = snapping_->vertexSnapRadiusMeters;
		float		best = radius;
		bool		found = false;
		for (const Vertex& v : world_->vertices()) {
			const std::optional<Vec2i64> position = inFrame(frame_, *world_, v);
			if (!position) {
				continue;
			}
			const ::cedar::Vec2 vm = metersFloatOf(*position);
			const float				 d = distanceMeters(cursor, vm);
			// Strict-< on a tie keeps the lowest-id vertex (vertices() is in
			// ascending-id insertion order), so ties resolve deterministically.
			if (d < best && (foundation == kInvalidFoundation || world_->vertexOnFoundation(v, foundation))) {
				best = d;
				out = vm;
				outVertex = v.id;
				found = true;
			}
		}
		return found;
	}

	bool SnapEngine::snapToWallSegment(::cedar::Vec2 cursor, FoundationId foundation, ::cedar::Vec2& out, SegmentId& outSegment) const {
		const float radius = snapping_->edgeSnapRadiusMeters;
		float		best = radius;
		bool		found = false;
		for (const WallSegment& s : world_->segments()) {
			if (!readsFoundation(foundation, s.hostFoundation)) {
				continue;
			}
			const std::optional<WallInFrame> wall = inFrame(frame_, *world_, s);
			if (!wall) {
				continue;
			}
			const ::cedar::Vec2 a = metersFloatOf(wall->start);
			const ::cedar::Vec2 b = metersFloatOf(wall->end);
			// Endpoints are explicitly NOT segment hits: a projection that clamps to
			// either end is an endpoint join (the wall-vertex tier owns it), not a
			// T-junction. Only a foot of perpendicular landing strictly inside the
			// span (0 < t < 1) is a genuine interior point-on-wall, so skip the rest.
			// Without this, a cursor near a segment's end but outside the vertex
			// radius would report WallSegment with hitSegment set, telling the
			// WallTool to T-split when it should plain-join the endpoint.
			const float t = projectionParam(cursor, a, b);
			if (t <= 0.0F || t >= 1.0F) {
				continue;
			}
			const ::cedar::Vec2 c = toVec2(footOnDrawnLine(*wall, toVec2d(cursor)));
			const float				 d = distanceMeters(cursor, c);
			// Strict-< keeps the lowest-id segment on a tie; segments() is in
			// ascending-id order. (segmentAt's stored tie-break is highest-id, but
			// that is the pick query, not snapping; here the wall vertices already
			// handle endpoint priority, so the segment tie-break only ever picks
			// among true interior projections and lowest-id is the simplest rule.)
			if (d < best) {
				best = d;
				out = c;
				outSegment = s.id;
				found = true;
			}
		}
		return found;
	}

	std::optional<SnapResult>
	SnapEngine::snapAngle(const std::vector<::cedar::Vec2>& points, ::cedar::Vec2 cursor, const GuideContext& context, GuideStudy& study, const LengthStep& lengths) const {
		const Vec2d	 previous = placedMeters(points.back());
		const Vec2d	 offset = toVec2d(cursor) - previous;
		const double span = geometry::length(offset);
		const double increment = static_cast<double>(snapping_->angleIncrementDegrees) * (std::numbers::pi / 180.0);
		if (span <= 0.0 || increment <= 0.0) {
			return std::nullopt;
		}

		// Reference direction: the previous segment if there is one, else the edge the point is on, else +x axis.
		double reference = 0.0;
		if (points.size() < 2) {
			reference = snap_guides::directionAt(context, study, previous, offset);
		} else {
			const Vec2d before = placedMeters(points[points.size() - 2]);
			reference = std::atan2(previous.y - before.y, previous.x - before.x);
		}
		const double steps = static_cast<double>(geometry::roundHalfUp((std::atan2(offset.y, offset.x) - reference) / increment));
		const double snappedAngle = reference + steps * increment;
		const Vec2d	 direction{std::cos(snappedAngle), std::sin(snappedAngle)};

		SnapResult result;
		buildAt(result, nearestMillimeter(points.back()), previous + direction * span);
		result.kind = SnapKind::Angle;
		double guideLength = span;
		if (const auto refined = snap_lengths::refineLength(lengths, previous, direction, previous + direction * span, true)) {
			recordLength(result, *refined, lengths);
			guideLength = refined->lengthMeters;
		}
		result.guides[0] = SnapGuide{
			.from = points.back(),
			.to = result.point,
			.source = points.size() >= 2 ? GuideSource::DrawnShape : GuideSource::NorthAndSouth,
			.relation = GuideRelation::AngleStep,
			.distanceFromNodeMeters = static_cast<float>(guideLength),
			.throughPreviousPoint = true,
		};
		result.guideCount = 1;
		return result;
	}

	GuideContext SnapEngine::guideContext(
		const std::vector<::cedar::Vec2>& points,
		::cedar::Vec2					   cursor,
		const SnapInput&					   input,
		bool								   wallTool
	) const {
		return GuideContext{
			.snapping = snapping_,
			.world = world_,
			.frame = &frame_,
			.points = &points,
			.cursor = toVec2d(cursor),
			.aids = input.aids,
			.tool = wallTool ? snap_guides::SnapTool::Wall : snap_guides::SnapTool::Foundation,
			.wallHalfThicknessMm = input.wallHalfThicknessMm,
			.maxPoints = input.maxPoints,
		};
	}

	std::optional<SnapResult> SnapEngine::alignToGuides(
		const GuideContext& context,
		const GuideStudy&	study,
		const LengthStep&	lengths,
		std::size_t			minClosePoints,
		float				originCloseRadiusMeters
	) const {
		if (!study.winner) {
			return std::nullopt;
		}
		const snap_guides::GuideCandidate& winner = study.candidates[*study.winner];
		const std::vector<Vec2d>&		   points = study.shapePoints;
		const snap_guides::GuideLine&	   bestLine = study.lines[winner.bestLine];
		const snap_guides::GuideLine&	   otherLine = study.lines[winner.otherLine];

		SnapResult result;
		Vec2d	   point = winner.point;
		result.kind = winner.isCrossing ? SnapKind::GuideCrossing : SnapKind::GuideLine;
		const float radius = originCloseRadiusMeters >= 0.0F ? originCloseRadiusMeters : snapping_->originCloseRadiusMeters;
		if (points.size() >= minClosePoints && geometry::length(point - points.front()) <= static_cast<double>(radius)) {
			// Closes onto the first point exactly, so the tool sees the close. No length step.
			point = points.front();
			result.kind = SnapKind::Origin;
			buildOn(result, nearestMillimeter(context.points->front()));
			result.point = context.points->front();
		} else if (winner.isCrossing) {
			buildAt(result, nearestMillimeter(bestLine.node.point), point);
			const auto yielded =
				snapping_->commonLengthBeatsCrossing ? yieldCrossingToCommonLength(bestLine, otherLine, lengths) : std::nullopt;
			if (yielded) {
				result.kind = SnapKind::GuideLine;
				recordLength(result, yielded->refined, lengths);
				result.guides[result.guideCount++] = snap_guides::makeGuide(context, study, *yielded->line, yielded->refined.point);
				return result;
			}
		} else {
			// The guide through the previous point sets the segment's length. Through any other
			// point, with guideDistance, a common length still catches on the segment, else the
			// distance along the guide from its node rounds.
			const bool throughPrevious =
				lengths.segmentStart && snap_guides::distanceBetween(bestLine.node.point, *lengths.segmentStart) <= snap_guides::kCoincidenceMeters;
			const bool roundGuideDistance = !throughPrevious && snapping_->lengthRoundingOnGuides == assets::GuideRounding::GuideDistance;
			auto refined = snap_lengths::refineLength(lengths, bestLine.node.point, bestLine.direction, point, !roundGuideDistance);
			if (!refined && roundGuideDistance && lengths.rounding) {
				refined = snap_lengths::roundAlongGuide(lengths, bestLine.node.point, bestLine.direction, point);
			}
			buildAt(result, nearestMillimeter(bestLine.node.point), point);
			if (refined) {
				point = refined->point;
				recordLength(result, *refined, lengths);
			}
		}
		result.guides[result.guideCount++] = snap_guides::makeGuide(context, study, bestLine, point);
		if (winner.isCrossing) {
			result.guides[result.guideCount++] = snap_guides::makeGuide(context, study, otherLine, point);
		}
		return result;
	}

	SnapResult SnapEngine::snapToHelpers(
		const std::vector<::cedar::Vec2>& points,
		::cedar::Vec2					   cursor,
		const SnapInput&					   input,
		const GuideContext&					   context,
		GuideStudy&							   study,
		const LengthStep&					   lengths,
		std::size_t							   minClosePoints
	) const {
		if (input.freeform) {
			return {cursor, SnapKind::None};
		}
		if (auto guided = alignToGuides(context, study, lengths, minClosePoints, input.originCloseRadiusMeters)) {
			return *guided;
		}
		if (input.aids.angleSteps && !points.empty()) {
			if (auto angled = snapAngle(points, cursor, context, study, lengths)) {
				return *angled;
			}
		}
		SnapResult raw{cursor, SnapKind::None};
		// The raw direction from the previous point, when the cursor is off it.
		if (lengths.segmentStart && snapping_->commonLengthAfterRawCursor) {
			const Vec2d offset = toVec2d(cursor) - *lengths.segmentStart;
			const double span = geometry::length(offset);
			if (span > 0.0) {
				if (const auto refined = snap_lengths::refineLength(lengths, *lengths.segmentStart, offset * (1.0 / span), toVec2d(cursor), true)) {
					recordLength(raw, *refined, lengths);
				}
			}
		}
		return raw;
	}

	bool SnapEngine::snapToOrigin(
		const std::vector<::cedar::Vec2>& points,
		::cedar::Vec2					   cursor,
		std::size_t							   minPoints,
		float								   radiusMeters
	) const {
		if (points.size() < minPoints) {
			return false;
		}
		const float radius = radiusMeters >= 0.0F ? radiusMeters : snapping_->originCloseRadiusMeters;
		return distanceMeters(cursor, points.front()) <= radius;
	}

	SnapResult SnapEngine::snap(const std::vector<::cedar::Vec2>& points, ::cedar::Vec2 cursor, const SnapInput& input) const {
		const GuideContext context = guideContext(points, cursor, input, /*wallTool=*/false);
		const LengthStep   lengths = snap_lengths::prepareLengthStep(context, input.freeform, scratch().lengths);
		SnapResult		   result = foundationRules(points, cursor, input, context, lengths);
		addCommonLengths(result, lengths);
		return result;
	}

	SnapResult SnapEngine::foundationRules(
		const std::vector<::cedar::Vec2>& points,
		::cedar::Vec2					   cursor,
		const SnapInput&					   input,
		const GuideContext&					   context,
		const LengthStep&					   lengths
	) const {
		// Origin-close: once a closeable shape exists (>= 3 points), being within
		// the origin radius snaps onto the first point and signals a close.
		if (snapToOrigin(points, cursor, kMinClosingShapePoints, input.originCloseRadiusMeters)) {
			SnapResult close;
			close.kind = SnapKind::Origin;
			buildOn(close, nearestMillimeter(points.front()));
			close.point = points.front(); // exactly, so the tool sees the close
			return close;
		}

		// Existing-geometry snapping (always on): vertices beat edges.
		if (const auto corner = nearestFoundationCorner(*world_, frame_, cursor, snapping_->vertexSnapRadiusMeters)) {
			SnapResult hit;
			hit.kind = SnapKind::Vertex;
			buildOn(hit, corner->corner);
			return hit;
		}

		GuideStudy& study = scratch().guides;
		if (!input.freeform) {
			snap_guides::studyGuides(context, study);
		}

		if (const auto edge = nearestFoundationEdge(*world_, frame_, cursor, snapping_->edgeSnapRadiusMeters)) {
			const geometry::Ring  ring = ringOf(*world_, frame_, edge->foundation, edge->ringIndex);
			SnapResult			  hit;
			hit.kind = SnapKind::Edge;
			buildFrom(hit, edge->foot.from, edge->foot.offsetMillimeters);
			if (input.freeform) {
				return hit;
			}
			return squareEdgeHit(
				hit,
				context,
				study,
				metersOf(ring[edge->edgeIndex]),
				metersOf(ring[(edge->edgeIndex + 1) % ring.size()]),
				ring[edge->edgeIndex],
				/*strictInterior=*/false
			);
		}

		return snapToHelpers(points, cursor, input, context, study, lengths, kMinClosingShapePoints);
	}

	OpeningSnap SnapEngine::snapOpening(::cedar::Vec2 cursor, float openingWidthMeters) const {
		const float radius = snapping_->edgeSnapRadiusMeters;
		// End margin is a construction CONSTRAINT, not a snapping one; read it from the
		// registry (the production source of truth) the same way the validator resolves
		// config it doesn't directly hold. An unloaded registry yields the struct
		// default (0.3 m), which is deterministic.
		const double margin = static_cast<double>(assets::ConstructionRegistry::Get().constraints().openingMarginMeters);

		float		best = radius;
		OpeningSnap result;
		for (const WallSegment& s : world_->segments()) {
			const std::optional<Vec2i64> start = vertexInFrame(frame_, *world_, s.v0);
			const std::optional<Vec2i64> end = vertexInFrame(frame_, *world_, s.v1);
			if (!start || !end) {
				continue;
			}
			const ::cedar::Vec2 a = metersFloatOf(*start);
			const ::cedar::Vec2 b = metersFloatOf(*end);
			const ::cedar::Vec2 c = closestOnSegment(cursor, a, b);
			const float				 d = distanceMeters(cursor, c);
			// Strict-< keeps the lowest-id segment on a tie; segments() is in
			// ascending-id insertion order (deterministic).
			if (d >= best) {
				continue;
			}
			// The range only for a segment nearer than the best so far, so a move
			// resolves the corners of few walls. One too short to host the opening is
			// skipped: a closer short wall must not shadow a farther one that fits.
			const std::optional<OpeningRange> range = openingRange(*world_, s.id, static_cast<double>(openingWidthMeters), margin);
			if (!range || !range->fits()) {
				continue;
			}
			const float t = std::clamp(projectionParam(cursor, a, b), range->minT, range->maxT);
			best = d;
			result = {.segment = s.id, .t = t, .point = {a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t}, .valid = true};
		}
		return result;
	}

	SnapResult
	SnapEngine::snapWall(const std::vector<::cedar::Vec2>& points, ::cedar::Vec2 cursor, const SnapInput& input) const {
		const GuideContext context = guideContext(points, cursor, input, /*wallTool=*/true);
		const LengthStep   lengths = snap_lengths::prepareLengthStep(context, input.freeform, scratch().lengths);
		SnapResult		   result = ontoTheFaceItMeets(wallRules(points, cursor, input, context, lengths), points, input);
		addCommonLengths(result, lengths);
		return result;
	}

	SnapResult SnapEngine::ontoTheFaceItMeets(const SnapResult& result, const std::vector<::cedar::Vec2>& points, const SnapInput& input) const {
		if (result.kind == SnapKind::Origin || input.wallHalfThicknessMm <= 0) {
			return result;
		}
		const Vec2i64	   end = committedPoint(result);
		const FoundationId host = input.wallFoundation != kInvalidFoundation ? input.wallFoundation : world_->foundationAt(frame_.point(end));
		const auto		   face =
			faceUnderEnd(*world_, frame_, points.empty() ? end : geometry::quantize(points.back()), end, input.wallHalfThicknessMm, host);
		if (!face) {
			return result;
		}
		SnapResult joined;
		buildFrom(joined, inFrame(frame_, *world_, *world_->getSegment(face->wall))->lineStart, face->offsetMillimeters);
		joined.kind = SnapKind::WallSegment;
		joined.hitSegment = face->wall;
		return joined;
	}

	SnapResult SnapEngine::wallRules(
		const std::vector<::cedar::Vec2>& points,
		::cedar::Vec2					   cursor,
		const SnapInput&					   input,
		const GuideContext&					   context,
		const LengthStep&					   lengths
	) const {
		// Priority, most specific first (design Walls > Drawing walls), led by the close onto
		// the chain's first point as in snap(). The point comes back exactly, so
		// closesWallChain sees the close.
		if (!input.freeform && snapToOrigin(points, cursor, kMinClosingWallChainPoints, input.originCloseRadiusMeters)) {
			SnapResult close;
			close.kind = SnapKind::Origin;
			buildOn(close, nearestMillimeter(points.front()));
			close.point = points.front(); // exactly, so the tool sees the close
			return close;
		}

		::cedar::Vec2 wv{};
		VertexId		   wvId = kInvalidVertex;
		if (snapToWallVertex(cursor, input.wallFoundation, wv, wvId)) {
			SnapResult r;
			buildOn(r, *vertexInFrame(frame_, *world_, wvId));
			r.kind = SnapKind::WallEndpoint;
			r.hitVertex = wvId;
			return r;
		}

		// Foundation corner: proximity is to the raw corner, the point is the
		// outer-face-flush miter so a perimeter wall sits ON the foundation (design
		// "Alignment").
		const std::int64_t insetMm = input.wallHalfThicknessMm;
		const BandLimits slideLimits{
			.frame = &frame_,
			.previous = points.empty() ? std::nullopt : std::optional<Vec2d>(placedMeters(points.back())),
			.minimumSegmentMm = leastMeasuredMm(input.minSegmentLengthMm),
			.sharpestAngleDegrees = static_cast<double>(std::min(input.minCornerAngleDegrees, input.minWallJunctionAngleDegrees)),
			.halfThicknessMm = insetMm,
			.edgeCatchMeters = static_cast<double>(snapping_->edgeSnapRadiusMeters),
			.clearanceMeters = millimetersToMeters(leastMeasuredMm(input.minParallelClearanceMm)),
		};
		if (const auto corner = nearestCornerOn(*world_, frame_, cursor, snapping_->vertexSnapRadiusMeters, input.wallFoundation)) {
			const geometry::RegionPolygon outline = *inFrame(frame_, *world_, *world_->get(corner->foundation));
			SnapResult					  hit;
			hit.kind = SnapKind::Vertex;
			buildOn(hit, outerFaceFlushCorner(outline, corner->ringIndex, corner->vertexIndex, insetMm));
			hit.rawCorner = corner->point;
			BandLimits onCornerFoundation = slideLimits;
			onCornerFoundation.foundation = corner->foundation;
			return ontoNearbyWallEnd(*world_, hit, onCornerFoundation);
		}

		GuideStudy& study = scratch().guides;
		if (!input.freeform) {
			snap_guides::studyGuides(context, study);
		}

		::cedar::Vec2 ws{};
		SegmentId		   wsId = kInvalidSegment;
		if (snapToWallSegment(cursor, input.wallFoundation, ws, wsId)) {
			// The foot on the line the wall was drawn as, built from its start.
			const WallInFrame segment = *inFrame(frame_, *world_, *world_->getSegment(wsId));
			SnapResult		  r;
			buildFrom(r, segment.lineStart, world::differenceMillimeters(segment.lineStart, segment.lineEnd) * alongDrawnLine(segment, toVec2d(cursor)));
			r.kind = SnapKind::WallSegment;
			r.hitSegment = wsId;
			if (input.freeform) {
				return r;
			}
			// Squared strictly inside the segment, so the point stays a T-junction.
			// On the line the wall was drawn as, between the feet of this piece's ends.
			return squareEdgeHit(
				r,
				context,
				study,
				footOnDrawnLine(segment, metersOf(segment.start)),
				footOnDrawnLine(segment, metersOf(segment.end)),
				segment.lineStart,
				/*strictInterior=*/true
			);
		}

		// Foundation edge: proximity is to the raw edge, the point is the foot moved
		// inward by the half-thickness (outer-face-flush), and squaring is on that inset line.
		// Near a corner the slide along the inset line stops at the inset corner.
		if (const auto edge = nearestEdgeOn(*world_, frame_, cursor, snapping_->edgeSnapRadiusMeters, input.wallFoundation)) {
			const geometry::Ring  ring = ringOf(*world_, frame_, edge->foundation, edge->ringIndex);
			const Vec2d			  edgeStart = metersOf(ring[edge->edgeIndex]);
			const Vec2d			  edgeEnd = metersOf(ring[(edge->edgeIndex + 1) % ring.size()]);
			Vec2d				  offset{};
			if (insetMm > 0) {
				offset = floorNormal(ring, edge->edgeIndex) * snap_guides::flushInsetMeters(insetMm);
			}
			// The foot moved in by the inset, built from the edge's start.
			SnapResult hit;
			hit.kind = SnapKind::Edge;
			buildFrom(
				hit, edge->foot.from, edge->foot.offsetMillimeters + offset * kMillimetersPerMeter
			);
			if (!input.freeform) {
				hit = squareEdgeHit(hit, context, study, edgeStart + offset, edgeEnd + offset, ring[edge->edgeIndex], /*strictInterior=*/false);
			}
			// Along the edge, not the squaring guide: the point stays flush to the edge it caught. The guide
			// and the foot it squared from then mark nothing, so they go.
			BandLimits onCaughtFoundation = slideLimits;
			onCaughtFoundation.foundation = edge->foundation;
			const SnapResult kept = keepOutOfEdgeBands(*world_, hit, edgeEnd - edgeStart, onCaughtFoundation);
			const SnapResult ringed = ontoInsetRing(*world_, kept, onCaughtFoundation);
			SnapResult		 slid = settleWhatTheRingMoved(*world_, kept, ringed, onCaughtFoundation);
			if (slid.point != hit.point) {
				slid.guideCount = 0;
				slid.footPoint.reset();
			}
			return slid;
		}

		// A wall's guide point is NOT inset for outer-face-flush: it lines up with a
		// node's coordinate, not a foundation face, so the centerline lands on the guide.
		// A helper may leave the point in an edge's band, where no wall along that edge can meet it.
		const SnapResult helped = snapToHelpers(points, cursor, input, context, study, lengths, kMinClosingWallChainPoints);
		if (helped.kind == SnapKind::Origin) {
			return helped;
		}
		// A helper can carry the point just off the foundation the pointer is on, hanging over its edge.
		BandLimits onPointedFoundation = slideLimits;
		onPointedFoundation.foundation = helperFoundation(*world_, frame_, helped.point, cursor, input.wallFoundation);
		if (onPointedFoundation.foundation == kInvalidFoundation) {
			return helped;
		}
		const SnapResult banded = keepOutOfEdgeBands(*world_, helped, helperSlideDirection(helped), onPointedFoundation);
		const SnapResult kept = ontoInsetRing(*world_, banded, onPointedFoundation);
		// A raw pointer nothing snapped, Alt's included, stays where it is unless the inset ring moved it.
		if (helped.kind == SnapKind::None && helped.lengthSnap == LengthSnapKind::None && kept.point == banded.point) {
			return kept;
		}
		return settleWhatTheRingMoved(*world_, banded, kept, onPointedFoundation);
	}
} // namespace construction
