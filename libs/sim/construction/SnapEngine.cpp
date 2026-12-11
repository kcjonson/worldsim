#include "SnapEngine.h"

#include "ConstructionValidator.h"
#include "ConstructionWorld.h"
#include "OpeningGeometry.h"
#include "SnapGuidesDetail.h"
#include "SnapLengthsDetail.h"
#include "WallStand.h"

#include <assets/ConstructionRegistry.h>

#include <core/Int128.h>
#include <core/Vec2i64.h>
#include <predicates/Predicates.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <numbers>
#include <optional>
#include <type_traits>

namespace construction {

	namespace {

		float distanceMeters(::Foundation::Vec2 a, ::Foundation::Vec2 b) {
			const float dx = a.x - b.x;
			const float dy = a.y - b.y;
			return std::sqrt(dx * dx + dy * dy);
		}

		// Unclamped projection parameter of p onto the line through a->b. A value
		// strictly in (0,1) means the foot of the perpendicular lands on the
		// segment's interior; <=0 or >=1 means it clamps to an endpoint. Returns
		// 0 for a degenerate (zero-length) segment.
		float projectionParam(::Foundation::Vec2 p, ::Foundation::Vec2 a, ::Foundation::Vec2 b) {
			const float abx = b.x - a.x;
			const float aby = b.y - a.y;
			const float lenSq = abx * abx + aby * aby;
			if (lenSq <= 0.0F) {
				return 0.0F;
			}
			return ((p.x - a.x) * abx + (p.y - a.y) * aby) / lenSq;
		}

		using geometry::Vec2d;
		using snap_guides::GuideContext;
		using snap_guides::GuideStudy;
		using snap_guides::meters;
		using snap_guides::toVec2d;
		using snap_lengths::LengthRefinement;
		using snap_lengths::LengthStep;

		// A foundation outline closes once it has this many points.
		constexpr std::size_t kMinClosingShapePoints = 3;

		::Foundation::Vec2 toVec2(Vec2d point) {
			return {static_cast<float>(point.x), static_cast<float>(point.y)};
		}

		// The studies' working storage, reused by every snap on this thread so a moving
		// cursor allocates only while the inputs grow past anything seen before.
		struct SnapScratch {
			GuideStudy				  guides;
			snap_lengths::LengthStudy lengths;
		};

		SnapScratch& scratch() {
			thread_local SnapScratch studies;
			return studies;
		}

		// Moves the result's point to where the length step put it and records why.
		void recordLength(SnapResult& result, const LengthRefinement& refined, const LengthStep& lengths) {
			result.point = toVec2(refined.point);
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
		// guide crosses it near the cursor (squareOntoEdge), keeping its kind and hit ids.
		SnapResult
		squareEdgeHit(SnapResult hit, const GuideContext& context, const GuideStudy& study, Vec2d start, Vec2d end, bool strictInterior) {
			const auto squared = snap_guides::squareOntoEdge(context, study, start, end, strictInterior);
			if (!squared) {
				return hit;
			}
			hit.footPoint = hit.point;
			hit.point = toVec2(squared->point);
			hit.guides[0] = snap_guides::makeGuide(context, study, study.lines[squared->line], squared->point);
			hit.guideCount = 1;
			return hit;
		}

		// The outer-face-flush inset, written once for either precision. The snap stages read
		// it in float, the precision their tuned results were checked in; the length study
		// reads it in double, as the prototype measures the edges between inset corners.
		template <typename Real>
		struct InsetPoint {
			Real x;
			Real y;
		};

		template <typename Real>
		InsetPoint<Real> ringPoint(const geometry::Vec2i64& millimeters) {
			const auto perMeter = static_cast<double>(geometry::kMillimetersPerMeter);
			return {
				static_cast<Real>(static_cast<double>(millimeters.x) / perMeter),
				static_cast<Real>(static_cast<double>(millimeters.y) / perMeter),
			};
		}

		// Below this the two edges at a corner are parallel and their inset lines coincide:
		// float's bound is the one the tuned snap results use, double's the prototype's.
		template <typename Real>
		constexpr Real kParallelEdgesCross = std::is_same_v<Real, float> ? Real(1e-6) : Real(1e-12);

		// Unit interior normal (meters) of ring edge `edgeIndex` (ring[i] -> ring[i+1]),
		// pointing toward the polygon interior. The candidate left normal is flipped
		// when a probe just off the edge midpoint lands outside the ring, so this is
		// correct for either winding without relying on a coordinate-handedness
		// assumption. Zero for a degenerate (zero-length) edge.
		template <typename Real>
		InsetPoint<Real> inwardNormal(const geometry::Ring& ring, std::size_t edgeIndex) {
			const InsetPoint<Real> start = ringPoint<Real>(ring[edgeIndex]);
			const InsetPoint<Real> end = ringPoint<Real>(ring[(edgeIndex + 1) % ring.size()]);
			const Real			   alongX = end.x - start.x;
			const Real			   alongY = end.y - start.y;
			const Real			   length = std::sqrt(alongX * alongX + alongY * alongY);
			if (length <= Real(0)) {
				return {Real(0), Real(0)};
			}
			InsetPoint<Real> normal{-alongY / length, alongX / length};
			// Disambiguate the interior side exactly: a 10 mm probe off the midpoint
			// (well within any legal foundation, min spacing 0.5 m) that lands outside
			// means we picked the exterior normal, so flip.
			const InsetPoint<Real>	middle{(start.x + end.x) * Real(0.5), (start.y + end.y) * Real(0.5)};
			const Real				probe = Real(0.01);
			const auto				perMeter = static_cast<double>(geometry::kMillimetersPerMeter);
			const geometry::Vec2i64 probePoint{
				std::llround(static_cast<double>(middle.x + normal.x * probe) * perMeter),
				std::llround(static_cast<double>(middle.y + normal.y * probe) * perMeter),
			};
			if (geometry::pointInPolygon(probePoint, ring) == geometry::PointInPolygon::Outside) {
				normal = {-normal.x, -normal.y};
			}
			return normal;
		}

		template <typename Real>
		InsetPoint<Real> flushCorner(const geometry::Ring& ring, std::size_t vertexIndex, std::int64_t halfThicknessMm) {
			const std::size_t count = ring.size();
			if (vertexIndex >= count) {
				return {Real(0), Real(0)}; // out-of-range index (covers an empty ring): nothing to inset
			}
			const InsetPoint<Real> vertex = ringPoint<Real>(ring[vertexIndex]);
			if (halfThicknessMm <= 0 || count < 3) {
				return vertex; // zero-thickness or degenerate ring: the corner is returned unchanged
			}

			const auto			   inset = static_cast<Real>(snap_guides::flushInsetMeters(halfThicknessMm));
			const std::size_t	   previousEdge = (vertexIndex + count - 1) % count; // edge previous -> vertex
			const std::size_t	   nextEdge = vertexIndex;							 // edge vertex -> next
			const InsetPoint<Real> previous = ringPoint<Real>(ring[previousEdge]);
			const InsetPoint<Real> next = ringPoint<Real>(ring[(nextEdge + 1) % count]);
			const InsetPoint<Real> normalIn = inwardNormal<Real>(ring, previousEdge);
			const InsetPoint<Real> normalOut = inwardNormal<Real>(ring, nextEdge);

			// Each incident edge offset inward by the inset defines a line; the corner is their
			// intersection (the miter). The line in passes through anchorIn along directionIn
			// (previous -> vertex), the line out through anchorOut along directionOut (vertex -> next).
			const InsetPoint<Real> directionIn{vertex.x - previous.x, vertex.y - previous.y};
			const InsetPoint<Real> directionOut{next.x - vertex.x, next.y - vertex.y};
			const InsetPoint<Real> anchorIn{vertex.x + normalIn.x * inset, vertex.y + normalIn.y * inset};
			const InsetPoint<Real> anchorOut{vertex.x + normalOut.x * inset, vertex.y + normalOut.y * inset};

			const Real denominator = directionIn.x * directionOut.y - directionIn.y * directionOut.x;
			if (std::abs(denominator) < kParallelEdgesCross<Real>) {
				// (Near-)collinear edges (a straight pass-through vertex): the two inset
				// lines coincide, so a single-edge offset is the miter.
				return anchorIn;
			}
			const Real parameter =
				((anchorOut.x - anchorIn.x) * directionOut.y - (anchorOut.y - anchorIn.y) * directionOut.x) / denominator;
			return {anchorIn.x + parameter * directionIn.x, anchorIn.y + parameter * directionIn.y};
		}

		// A point within half a millimetre of an inset line is on it: the inset is computed in float and
		// a slid point lands on it only to that precision, so nothing nearer flush than this moves.
		constexpr double kStripInsetSlackMeters = 0.0005;

		/// What a slide out of the edge strips must keep to. The foundation is the one the point is on,
		/// or for an edge hit the one whose edge was caught (an edge hit near an acute corner lands just
		/// off it, over the adjoining edge).
		struct StripSlideLimits {
			FoundationId		 foundation = kInvalidFoundation;
			std::optional<Vec2d> previous;
			std::int64_t		 minimumSegmentMm = 0;
			double				 minimumCornerDegrees = 0.0;
			std::int64_t		 halfThicknessMm = 0;
		};

		struct EdgeStrips {
			const geometry::Ring* ring = nullptr;
			double				  inset = 0.0;
			// The farthest a slide may move a point. The longest a wall point needs is at the sharpest
			// corner a foundation may have: an edge hit's foot moved in by the inset, at the far end of
			// the edge, sits inset / tan(corner / 2) from the inset corner (3.73 insets at 30 degrees);
			// a line meeting the adjoining edge's strip there crosses it within inset / sin(corner)
			// (2 insets). Farther is a line running nearly along an edge, not into a corner.
			double reach = 0.0;
			Vec2d  unit;

			// A line that closes on an edge by less than the flush safety margin over the whole reach
			// runs along that edge: the helper holds the point to it, no slide along it changes the
			// distance to that edge, and a millimetre of rounding in the points it runs through (a
			// rotated edge's placed corners sit up to 0.7 mm across their inset lines) must not count it
			// as being in that edge's strip.
			[[nodiscard]] bool runsAlong(Vec2d normal) const {
				return std::abs(snap_guides::dot(unit, normal)) * reach <
					   static_cast<double>(snap_guides::kFlushInsetSafetyMm) / static_cast<double>(geometry::kMillimetersPerMeter);
			}

			[[nodiscard]] Vec2d inwardNormalOf(std::size_t edge) const {
				const InsetPoint<double> inward = inwardNormal<double>(*ring, edge);
				return {inward.x, inward.y};
			}

			// Whether `point` is nearer edge `edge` than its inset line, counting only an edge the line
			// does not run along.
			[[nodiscard]] bool holds(Vec2d point, std::size_t edge) const {
				return !runsAlong(inwardNormalOf(edge)) &&
					   snap_guides::distanceToSegment(point, meters((*ring)[edge]), meters((*ring)[(edge + 1) % ring->size()])) <
						   inset - kStripInsetSlackMeters;
			}

			[[nodiscard]] bool holdAny(Vec2d point) const {
				for (std::size_t edge = 0; edge < ring->size(); ++edge) {
					if (holds(point, edge)) {
						return true;
					}
				}
				return false;
			}
		};

		// The slid point is ahead of the previous point by at least the shortest segment, judged on the
		// millimetre points a click commits, as the validator judges it.
		bool aheadByAWholeSegment(Vec2d slid, Vec2d point, const StripSlideLimits& limits) {
			if (!limits.previous) {
				return true;
			}
			if (snap_guides::dot(slid - *limits.previous, point - *limits.previous) <= 0.0) {
				return false;
			}
			const geometry::Vec2i64 span = geometry::quantize(toVec2(slid)) - geometry::quantize(toVec2(*limits.previous));
			return !(geometry::dot(span, span) < geometry::Int128::product(limits.minimumSegmentMm, limits.minimumSegmentMm));
		}

		// A wall point nearer a foundation edge than the flush inset hangs the band over that edge, or
		// leaves too little room for a wall along it to meet this one. Slides `point` along `direction`,
		// nearest crossing first, onto the inset line of each edge whose strip it is in. The slide is kept
		// only when it lands on the foundation out of every strip, within the reach, and ahead of the
		// previous point by a whole segment; otherwise the point stays where it is and the validator
		// judges it.
		Vec2d slideOutOfEdgeStrips(const ConstructionWorld& world, Vec2d point, Vec2d direction, const StripSlideLimits& limits) {
			const double directionLength = geometry::length(direction);
			if (limits.halfThicknessMm <= 0 || directionLength <= 0.0) {
				return point;
			}
			const FoundationId foundationId =
				limits.foundation != kInvalidFoundation ? limits.foundation : world.foundationAt(geometry::quantize(toVec2(point)));
			const Foundation* foundation = world.get(foundationId);
			if (foundation == nullptr) {
				return point;
			}
			const geometry::Ring& ring = foundation->ring;
			const double		  inset = snap_guides::flushInsetMeters(limits.halfThicknessMm);
			const double		  halfCorner = limits.minimumCornerDegrees * 0.5 * std::numbers::pi / 180.0;
			const EdgeStrips	  strips{
					 .ring = &ring,
					 .inset = inset,
					 .reach = inset / std::tan(halfCorner),
					 .unit = direction * (1.0 / directionLength),
			};
			Vec2d slid = point;
			for (std::size_t pass = 0; pass < ring.size(); ++pass) {
				std::optional<double> slide;
				for (std::size_t edge = 0; edge < ring.size(); ++edge) {
					if (!strips.holds(slid, edge)) {
						continue;
					}
					const Vec2d	 normal = strips.inwardNormalOf(edge);
					const double along = (inset - snap_guides::dot(slid - meters(ring[edge]), normal)) / snap_guides::dot(strips.unit, normal);
					if (!slide || std::abs(along) < std::abs(*slide)) {
						slide = along;
					}
				}
				if (!slide) {
					break;
				}
				slid = slid + strips.unit * *slide;
			}

			// A millimetre over the reach, for the float of an edge hit landing exactly at it.
			constexpr double kReachSlackMeters = 0.001;
			const bool		 kept = slid != point && snap_guides::distanceBetween(slid, point) <= strips.reach + kReachSlackMeters &&
							  world.foundationAt(geometry::quantize(toVec2(slid))) == foundationId && !strips.holdAny(slid) &&
							  aheadByAWholeSegment(slid, point, limits);
			return kept ? slid : point;
		}

		// The result moved out of the edge strips along `direction`. A crossing slides along its first
		// line and leaves the second; a length the step set no longer holds.
		SnapResult
		keepOutOfEdgeStrips(const ConstructionWorld& world, SnapResult result, Vec2d direction, const StripSlideLimits& limits) {
			const Vec2d point = toVec2d(result.point);
			const Vec2d slid = slideOutOfEdgeStrips(world, point, direction, limits);
			if (slid == point) {
				return result;
			}
			result.point = toVec2(slid);
			if (result.kind == SnapKind::GuideCrossing) {
				result.kind = SnapKind::GuideLine;
				result.guideCount = 1;
			}
			if (result.guideCount > 0) {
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

		// A guide or the angle step's ray is the line the point is held to; with neither, a length step
		// measured along the raw direction from the previous point.
		Vec2d helperSlideDirection(const SnapResult& result) {
			if (result.guideCount > 0) {
				return toVec2d(result.guides[0].to) - toVec2d(result.guides[0].from);
			}
			if (result.lengthSnap != LengthSnapKind::None) {
				return toVec2d(result.point) - toVec2d(result.lengthFrom);
			}
			return {};
		}

	} // namespace

	::Foundation::Vec2 outerFaceFlushCorner(const geometry::Ring& ring, std::size_t vertexIndex, std::int64_t halfThicknessMm) {
		const InsetPoint<float> corner = flushCorner<float>(ring, vertexIndex, halfThicknessMm);
		return {corner.x, corner.y};
	}

	geometry::Vec2d
	snap_guides::outerFaceFlushCornerDouble(const geometry::Ring& ring, std::size_t vertexIndex, std::int64_t halfThicknessMm) {
		const InsetPoint<double> corner = flushCorner<double>(ring, vertexIndex, halfThicknessMm);
		return {corner.x, corner.y};
	}

	std::optional<FoundationCornerHit>
	nearestFoundationCorner(const ConstructionWorld& world, ::Foundation::Vec2 cursor, float radiusMeters) {
		std::optional<FoundationCornerHit> nearest;
		float							   best = radiusMeters;
		for (const Foundation& f : world.foundations()) {
			for (std::size_t i = 0; i < f.ring.size(); ++i) {
				const ::Foundation::Vec2 corner = geometry::dequantize(f.ring[i]);
				const float				 d = distanceMeters(cursor, corner);
				if (d <= best) {
					best = d;
					nearest = FoundationCornerHit{.point = corner, .foundation = f.id, .vertexIndex = i, .distanceMeters = d};
				}
			}
		}
		return nearest;
	}

	std::optional<FoundationEdgeHit> nearestFoundationEdge(const ConstructionWorld& world, ::Foundation::Vec2 cursor, float radiusMeters) {
		std::optional<FoundationEdgeHit> nearest;
		float							 best = radiusMeters;
		for (const Foundation& f : world.foundations()) {
			const std::size_t n = f.ring.size();
			for (std::size_t i = 0; i < n; ++i) {
				const ::Foundation::Vec2 a = geometry::dequantize(f.ring[i]);
				const ::Foundation::Vec2 b = geometry::dequantize(f.ring[(i + 1) % n]);
				const ::Foundation::Vec2 foot = closestOnSegment(cursor, a, b);
				const float				 d = distanceMeters(cursor, foot);
				if (d <= best) {
					best = d;
					nearest = FoundationEdgeHit{.point = foot, .foundation = f.id, .edgeIndex = i, .distanceMeters = d};
				}
			}
		}
		return nearest;
	}

	bool SnapEngine::snapToWallVertex(::Foundation::Vec2 cursor, ::Foundation::Vec2& out, VertexId& outVertex) const {
		const float radius = snapping_->vertexSnapRadiusMeters;
		float		best = radius;
		bool		found = false;
		for (const Vertex& v : world_->vertices()) {
			const ::Foundation::Vec2 vm = geometry::dequantize(v.pos);
			const float				 d = distanceMeters(cursor, vm);
			// Strict-< on a tie keeps the lowest-id vertex (vertices() is in
			// ascending-id insertion order), so ties resolve deterministically.
			if (d < best) {
				best = d;
				out = vm;
				outVertex = v.id;
				found = true;
			}
		}
		return found;
	}

	bool SnapEngine::snapToWallSegment(::Foundation::Vec2 cursor, ::Foundation::Vec2& out, SegmentId& outSegment) const {
		const float radius = snapping_->edgeSnapRadiusMeters;
		float		best = radius;
		bool		found = false;
		for (const WallSegment& s : world_->segments()) {
			const Vertex* v0 = world_->getVertex(s.v0);
			const Vertex* v1 = world_->getVertex(s.v1);
			if (v0 == nullptr || v1 == nullptr) {
				continue;
			}
			const ::Foundation::Vec2 a = geometry::dequantize(v0->pos);
			const ::Foundation::Vec2 b = geometry::dequantize(v1->pos);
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
			const ::Foundation::Vec2 c = closestOnSegment(cursor, a, b);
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
	SnapEngine::snapAngle(const std::vector<::Foundation::Vec2>& points, ::Foundation::Vec2 cursor, const LengthStep& lengths) const {
		const Vec2d	 previous = toVec2d(points.back());
		const Vec2d	 offset = toVec2d(cursor) - previous;
		const double span = geometry::length(offset);
		const double increment = static_cast<double>(snapping_->angleIncrementDegrees) * (std::numbers::pi / 180.0);
		if (span <= 0.0 || increment <= 0.0) {
			return std::nullopt;
		}

		// Reference direction: the previous segment if there is one, else +x axis.
		double reference = 0.0;
		if (points.size() >= 2) {
			const Vec2d before = toVec2d(points[points.size() - 2]);
			reference = std::atan2(previous.y - before.y, previous.x - before.x);
		}
		const double steps = snap_guides::roundHalfUp((std::atan2(offset.y, offset.x) - reference) / increment);
		const double snappedAngle = reference + steps * increment;
		const Vec2d	 direction{std::cos(snappedAngle), std::sin(snappedAngle)};

		SnapResult result;
		result.point = toVec2(previous + direction * span);
		result.kind = SnapKind::Angle;
		double guideLength = span;
		if (const auto refined = snap_lengths::refineLength(lengths, previous, direction, previous + direction * span, true)) {
			recordLength(result, *refined, lengths);
			guideLength = refined->lengthMeters;
		}
		result.guides[0] = SnapGuide{
			.from = points.back(),
			.to = result.point,
			.source = points.size() >= 2 ? GuideSource::DrawnShape : GuideSource::WorldAxes,
			.relation = GuideRelation::AngleStep,
			.distanceFromNodeMeters = static_cast<float>(guideLength),
			.throughPreviousPoint = true,
		};
		result.guideCount = 1;
		return result;
	}

	GuideContext SnapEngine::guideContext(
		const std::vector<::Foundation::Vec2>& points,
		::Foundation::Vec2					   cursor,
		const SnapInput&					   input,
		bool								   wallTool
	) const {
		return GuideContext{
			.snapping = snapping_,
			.world = world_,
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
			result.point = context.points->front();
		} else if (winner.isCrossing) {
			result.point = toVec2(point);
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
			result.point = toVec2(point);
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
		const std::vector<::Foundation::Vec2>& points,
		::Foundation::Vec2					   cursor,
		const SnapInput&					   input,
		const GuideContext&					   context,
		const GuideStudy&					   study,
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
			if (auto angled = snapAngle(points, cursor, lengths)) {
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
		const std::vector<::Foundation::Vec2>& points,
		::Foundation::Vec2					   cursor,
		std::size_t							   minPoints,
		float								   radiusMeters
	) const {
		if (points.size() < minPoints) {
			return false;
		}
		const float radius = radiusMeters >= 0.0F ? radiusMeters : snapping_->originCloseRadiusMeters;
		return distanceMeters(cursor, points.front()) <= radius;
	}

	SnapResult SnapEngine::snap(const std::vector<::Foundation::Vec2>& points, ::Foundation::Vec2 cursor, const SnapInput& input) const {
		const GuideContext context = guideContext(points, cursor, input, /*wallTool=*/false);
		const LengthStep   lengths = snap_lengths::prepareLengthStep(context, input.freeform, scratch().lengths);
		SnapResult		   result = foundationRules(points, cursor, input, context, lengths);
		addCommonLengths(result, lengths);
		return result;
	}

	SnapResult SnapEngine::foundationRules(
		const std::vector<::Foundation::Vec2>& points,
		::Foundation::Vec2					   cursor,
		const SnapInput&					   input,
		const GuideContext&					   context,
		const LengthStep&					   lengths
	) const {
		// Origin-close: once a closeable shape exists (>= 3 points), being within
		// the origin radius snaps onto the first point and signals a close.
		if (snapToOrigin(points, cursor, kMinClosingShapePoints, input.originCloseRadiusMeters)) {
			return {points.front(), SnapKind::Origin};
		}

		// Existing-geometry snapping (always on): vertices beat edges.
		if (const auto corner = nearestFoundationCorner(*world_, cursor, snapping_->vertexSnapRadiusMeters)) {
			return {corner->point, SnapKind::Vertex};
		}

		GuideStudy& study = scratch().guides;
		if (!input.freeform) {
			snap_guides::studyGuides(context, study);
		}

		if (const auto edge = nearestFoundationEdge(*world_, cursor, snapping_->edgeSnapRadiusMeters)) {
			const SnapResult hit{edge->point, SnapKind::Edge};
			if (input.freeform) {
				return hit;
			}
			const geometry::Ring& ring = world_->get(edge->foundation)->ring;
			return squareEdgeHit(
				hit,
				context,
				study,
				meters(ring[edge->edgeIndex]),
				meters(ring[(edge->edgeIndex + 1) % ring.size()]),
				/*strictInterior=*/false
			);
		}

		return snapToHelpers(points, cursor, input, context, study, lengths, kMinClosingShapePoints);
	}

	OpeningSnap SnapEngine::snapOpening(::Foundation::Vec2 cursor, float openingWidthMeters) const {
		const float radius = snapping_->edgeSnapRadiusMeters;
		// End margin is a construction CONSTRAINT, not a snapping one; read it from the
		// registry (the production source of truth) the same way the validator resolves
		// config it doesn't directly hold. An unloaded registry yields the struct
		// default (0.3 m), which is deterministic.
		const double margin = static_cast<double>(assets::ConstructionRegistry::Get().constraints().openingMarginMeters);

		float		best = radius;
		OpeningSnap result;
		for (const WallSegment& s : world_->segments()) {
			const Vertex* v0 = world_->getVertex(s.v0);
			const Vertex* v1 = world_->getVertex(s.v1);
			if (v0 == nullptr || v1 == nullptr) {
				continue;
			}
			const ::Foundation::Vec2 a = geometry::dequantize(v0->pos);
			const ::Foundation::Vec2 b = geometry::dequantize(v1->pos);
			const ::Foundation::Vec2 c = closestOnSegment(cursor, a, b);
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
			best = d;
			const float t = std::clamp(projectionParam(cursor, a, b), range->minT, range->maxT);
			result.segment = s.id;
			result.t = t;
			result.point = {a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t};
			result.valid = true;
		}
		return result;
	}

	SnapResult
	SnapEngine::snapWall(const std::vector<::Foundation::Vec2>& points, ::Foundation::Vec2 cursor, const SnapInput& input) const {
		const GuideContext context = guideContext(points, cursor, input, /*wallTool=*/true);
		const LengthStep   lengths = snap_lengths::prepareLengthStep(context, input.freeform, scratch().lengths);
		SnapResult		   result = wallRules(points, cursor, input, context, lengths);
		addCommonLengths(result, lengths);
		return result;
	}

	SnapResult SnapEngine::wallRules(
		const std::vector<::Foundation::Vec2>& points,
		::Foundation::Vec2					   cursor,
		const SnapInput&					   input,
		const GuideContext&					   context,
		const LengthStep&					   lengths
	) const {
		// Priority, most specific first (design Walls > Drawing walls), led by the close onto
		// the chain's first point as in snap(). The point comes back exactly, so
		// closesWallChain sees the close.
		if (!input.freeform && snapToOrigin(points, cursor, kMinClosingWallChainPoints, input.originCloseRadiusMeters)) {
			return {points.front(), SnapKind::Origin};
		}

		::Foundation::Vec2 wv{};
		VertexId		   wvId = kInvalidVertex;
		if (snapToWallVertex(cursor, wv, wvId)) {
			SnapResult r;
			r.point = wv;
			r.kind = SnapKind::WallEndpoint;
			r.hitVertex = wvId;
			return r;
		}

		// Foundation corner: proximity is to the raw corner, the point is the
		// outer-face-flush miter so a perimeter wall sits ON the foundation (design
		// "Alignment").
		const std::int64_t insetMm = input.wallHalfThicknessMm;
		const StripSlideLimits slideLimits{
			.previous = points.empty() ? std::nullopt : std::optional<Vec2d>(toVec2d(points.back())),
			.minimumSegmentMm = input.minSegmentLengthMm,
			.minimumCornerDegrees = static_cast<double>(input.minCornerAngleDegrees),
			.halfThicknessMm = insetMm,
		};
		if (const auto corner = nearestFoundationCorner(*world_, cursor, snapping_->vertexSnapRadiusMeters)) {
			const ::Foundation::Vec2 point =
				insetMm > 0 ? outerFaceFlushCorner(world_->get(corner->foundation)->ring, corner->vertexIndex, insetMm) : corner->point;
			SnapResult hit{point, SnapKind::Vertex};
			hit.rawCorner = corner->point;
			return hit;
		}

		GuideStudy& study = scratch().guides;
		if (!input.freeform) {
			snap_guides::studyGuides(context, study);
		}

		::Foundation::Vec2 ws{};
		SegmentId		   wsId = kInvalidSegment;
		if (snapToWallSegment(cursor, ws, wsId)) {
			SnapResult r;
			r.point = ws;
			r.kind = SnapKind::WallSegment;
			r.hitSegment = wsId;
			if (input.freeform) {
				return r;
			}
			// Squared strictly inside the segment, so the point stays a T-junction.
			const WallSegment* segment = world_->getSegment(wsId);
			return squareEdgeHit(
				r,
				context,
				study,
				meters(world_->getVertex(segment->v0)->pos),
				meters(world_->getVertex(segment->v1)->pos),
				/*strictInterior=*/true
			);
		}

		// Foundation edge: proximity is to the raw edge, the point is the foot moved
		// inward by the half-thickness (outer-face-flush), and squaring is on that inset line.
		// Near a corner the slide along the inset line stops at the inset corner.
		if (const auto edge = nearestFoundationEdge(*world_, cursor, snapping_->edgeSnapRadiusMeters)) {
			const geometry::Ring& ring = world_->get(edge->foundation)->ring;
			const Vec2d			  edgeStart = meters(ring[edge->edgeIndex]);
			const Vec2d			  edgeEnd = meters(ring[(edge->edgeIndex + 1) % ring.size()]);
			Vec2d				  offset{};
			if (insetMm > 0) {
				const InsetPoint<float> normal = inwardNormal<float>(ring, edge->edgeIndex);
				offset = Vec2d{normal.x, normal.y} * snap_guides::flushInsetMeters(insetMm);
			}
			SnapResult hit{toVec2(toVec2d(edge->point) + offset), SnapKind::Edge};
			if (!input.freeform) {
				hit = squareEdgeHit(hit, context, study, edgeStart + offset, edgeEnd + offset, /*strictInterior=*/false);
			}
			// Along the edge, not the squaring guide: the point stays flush to the edge it caught. The guide
			// and the foot it squared from then mark nothing, so they go.
			StripSlideLimits onCaughtFoundation = slideLimits;
			onCaughtFoundation.foundation = edge->foundation;
			SnapResult slid = keepOutOfEdgeStrips(*world_, hit, edgeEnd - edgeStart, onCaughtFoundation);
			if (slid.point != hit.point) {
				slid.guideCount = 0;
				slid.footPoint.reset();
			}
			return slid;
		}

		// A wall's guide point is NOT inset for outer-face-flush: it lines up with a
		// node's coordinate, not a foundation face, so the centerline lands on the guide.
		// A helper may hold the point in an edge's strip, where no wall along that edge can meet it.
		const SnapResult helped = snapToHelpers(points, cursor, input, context, study, lengths, kMinClosingWallChainPoints);
		if (helped.kind == SnapKind::Origin) {
			return helped;
		}
		return keepOutOfEdgeStrips(*world_, helped, helperSlideDirection(helped), slideLimits);
	}
} // namespace construction
