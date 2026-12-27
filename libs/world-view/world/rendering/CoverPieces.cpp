#include "CoverPieces.h"

#include "world/rendering/WallView.h"

#include <offset/WallPrism.h>
#include <predicates/Predicates.h>

#include <cedar/vector/Tessellator.h>

#include <glm/common.hpp>
#include <glm/geometric.hpp>
#include <glm/vector_relational.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <iterator>
#include <limits>
#include <map>
#include <numbers>
#include <numeric>

namespace worldview {

	namespace {

		constexpr double kDegree = std::numbers::pi / 180.0;
		// The band's far arc is drawn in steps no wider than this, so its chords stay well past the far reach.
		constexpr double kBandArcStep = 30.0 * kDegree;
		// How far a band's lit side laps the hidden ground on its shadow side, so no crack shows between them.
		constexpr double kLitLapMm = 1.0;

		glm::dvec2 toDouble(const geometry::Vec2i64& point) {
			return {static_cast<double>(point.x), static_cast<double>(point.y)};
		}

		inline double crossOf(glm::dvec2 first, glm::dvec2 second) {
			return first.x * second.y - first.y * second.x;
		}

		glm::dvec2 turned(glm::dvec2 direction, double angle) {
			const double cosine = std::cos(angle);
			const double sine = std::sin(angle);
			return {direction.x * cosine - direction.y * sine, direction.x * sine + direction.y * cosine};
		}

		glm::dvec2 leftOf(glm::dvec2 direction) {
			return {-direction.y, direction.x};
		}

		void appendTriangle(
			glm::dvec2					first,
			float						firstValue,
			glm::dvec2					second,
			float						secondValue,
			glm::dvec2					third,
			float						thirdValue,
			std::vector<ValueTriangle>& out
		) {
			out.push_back({.points = {first, second, third}, .values = {firstValue, secondValue, thirdValue}});
		}

		// A convex polygon with a linear value, its corners in reused storage.
		struct ClipPolygon {
			std::vector<glm::dvec2> points;
			std::vector<float>		values;
		};

		// The part of `polygon` on the left of the line from `from` along `along` into `kept`, its values
		// linear along each cut side, as Sutherland and Hodgman clip. Any number of corners.
		void clipLeftOf(const ClipPolygon& polygon, glm::dvec2 from, glm::dvec2 along, ClipPolygon& kept) {
			kept.points.clear();
			kept.values.clear();
			const std::size_t count = polygon.points.size();
			for (std::size_t corner = 0; corner < count; ++corner) {
				const std::size_t next = (corner + 1) % count;
				const double	  here = crossOf(along, polygon.points[corner] - from);
				const double	  there = crossOf(along, polygon.points[next] - from);
				if (here >= 0.0) {
					kept.points.push_back(polygon.points[corner]);
					kept.values.push_back(polygon.values[corner]);
				}
				if ((here >= 0.0) != (there >= 0.0)) {
					const double share = here / (here - there);
					kept.points.push_back(polygon.points[corner] + share * (polygon.points[next] - polygon.points[corner]));
					kept.values.push_back(
						static_cast<float>(
							static_cast<double>(polygon.values[corner]) +
							share * static_cast<double>(polygon.values[next] - polygon.values[corner])
						)
					);
				}
			}
		}

		void appendFan(const ClipPolygon& polygon, std::vector<ValueTriangle>& out) {
			for (std::size_t corner = 1; corner + 1 < polygon.points.size(); ++corner) {
				appendTriangle(
					polygon.points[0],
					polygon.values[0],
					polygon.points[corner],
					polygon.values[corner],
					polygon.points[corner + 1],
					polygon.values[corner + 1],
					out
				);
			}
		}

		// How far along `direction` (unit) from `eye` the ray first meets the outline, or none.
		std::optional<double> rangeToOutline(std::span<const geometry::Vec2i64> outline, glm::dvec2 eye, glm::dvec2 direction) {
			std::optional<double> nearest;
			for (std::size_t side = 0; side < outline.size(); ++side) {
				const glm::dvec2 from = toDouble(outline[side]) - eye;
				const glm::dvec2 along = toDouble(outline[(side + 1) % outline.size()]) - toDouble(outline[side]);
				const double	 facing = crossOf(direction, along);
				if (facing == 0.0) {
					continue;
				}
				const double range = crossOf(from, along) / facing;
				const double onSide = crossOf(from, direction) / facing;
				if (range > 0.0 && onSide >= 0.0 && onSide <= 1.0 && (!nearest.has_value() || range < *nearest)) {
					nearest = range;
				}
			}
			return nearest;
		}

		// The convex hull of the body's corners, counter-clockwise, into `hull` (`points` is scratch).
		void hullOf(const vision::SightBody& body, std::vector<glm::dvec2>& points, std::vector<glm::dvec2>& hull) {
			points.clear();
			for (const geometry::OccluderSegment& edge : body.edges) {
				points.push_back(toDouble(edge.a));
			}
			std::ranges::sort(points, [](glm::dvec2 first, glm::dvec2 second) {
				return first.x < second.x || (first.x == second.x && first.y < second.y);
			});
			points.erase(std::unique(points.begin(), points.end()), points.end());
			hull.assign(2 * points.size() + 1, glm::dvec2{0.0});
			if (points.size() < 3) {
				hull.assign(points.begin(), points.end());
				return;
			}
			std::size_t size = 0;
			for (const glm::dvec2 point : points) {
				while (size >= 2 && crossOf(hull[size - 1] - hull[size - 2], point - hull[size - 1]) <= 0.0) {
					--size;
				}
				hull[size++] = point;
			}
			const std::size_t lower = size + 1;
			for (auto it = points.rbegin() + 1; it != points.rend(); ++it) {
				while (size >= lower && crossOf(hull[size - 1] - hull[size - 2], *it - hull[size - 1]) <= 0.0) {
					--size;
				}
				hull[size++] = *it;
			}
			hull.resize(size - 1);
		}

		double distanceToSegment(glm::dvec2 point, glm::dvec2 from, glm::dvec2 to) {
			const glm::dvec2 along = to - from;
			const double	 length = glm::dot(along, along);
			const double	 share = length > 0.0 ? std::clamp(glm::dot(point - from, along) / length, 0.0, 1.0) : 0.0;
			return glm::length(point - (from + share * along));
		}

		// Two corners of a footprint this near are one, rounded twice.
		constexpr double kOneCornerMm = 3.0;

		// How far a lit side runs over the lit ground at its foot: their edges are rounded to the millimetre apart.
		constexpr double kFootOverMm = 2.0;

		// How far a part runs over those round it: edges that meet are floats once drawn, and a pixel can fall between them.
		constexpr double kSeamOverMm = 0.5;

		constexpr double kEverywhere = std::numeric_limits<double>::infinity();

		glm::dvec2 directionOf(const geometry::WallSegment& wall) {
			return glm::normalize(toDouble(wall.b) - toDouble(wall.a));
		}

		bool anyIn(std::span<const construction::SegmentId> walls, std::span<const construction::SegmentId> ascending) {
			return std::ranges::any_of(walls, [ascending](construction::SegmentId wall) { return std::ranges::binary_search(ascending, wall); });
		}

		// Whether a direction along a side is along its wall: over a wall's thickness the rounding of its corners to the
		// millimetre turns its end by up to 0.02.
		bool isAlong(glm::dvec2 direction, glm::dvec2 axis) {
			return std::abs(crossOf(direction, axis)) < 0.05;
		}

		// Cuts a convex polygon down to where `measure` is at least `least`.
		template <typename Measure>
		void keepFrom(StandingPolygon& polygon, double least, Measure&& measure) {
			thread_local StandingPolygon kept;
			kept.clear();
			for (std::size_t corner = 0; corner < polygon.size(); ++corner) {
				const StandingCorner& here = polygon[corner];
				const StandingCorner& next = polygon[(corner + 1) % polygon.size()];
				const double		  from = measure(here) - least;
				const double		  to = measure(next) - least;
				if (from >= 0.0) {
					kept.push_back(here);
				}
				if ((from > 0.0 && to < 0.0) || (from < 0.0 && to > 0.0)) {
					const double share = from / (from - to);
					kept.push_back({.ground = glm::mix(here.ground, next.ground, share), .raise = glm::mix(here.raise, next.raise, share)});
				}
			}
			std::swap(polygon, kept);
		}

		// The part of a convex polygon where `measure` is between two values; empty where there is none.
		template <typename Measure>
		StandingPolygon between(StandingPolygon polygon, double least, double most, Measure&& measure) {
			if (std::isfinite(least)) {
				keepFrom(polygon, least, measure);
			}
			if (std::isfinite(most)) {
				keepFrom(polygon, -most, [&](const StandingCorner& corner) { return -measure(corner); });
			}
			if (polygon.size() < 3) {
				polygon.clear();
			}
			return polygon;
		}

		std::vector<glm::dvec2> pathOf(const geometry::Ring& ring) {
			std::vector<glm::dvec2> path;
			std::ranges::transform(ring, std::back_inserter(path), [](const geometry::Vec2i64& point) { return toDouble(point); });
			return path;
		}

		// Rings filled together by the nonzero rule, as triangles.
		std::vector<std::array<glm::dvec2, 3>> trianglesOf(std::span<const std::vector<glm::dvec2>> rings) {
			std::vector<cedar::VectorPath> paths;
			for (const std::vector<glm::dvec2>& ring : rings) {
				if (ring.size() >= 3) {
					paths.emplace_back(std::vector<glm::vec2>(ring.begin(), ring.end()), true);
				}
			}
			std::vector<std::array<glm::dvec2, 3>> triangles;
			cedar::TessellatedMesh				   mesh;
			cedar::Tessellator					   tessellator;
			if (paths.empty() ||
				!tessellator.Tessellate(std::span<const cedar::VectorPath>(paths), mesh, cedar::TessellatorOptions{.useNonZeroFillRule = true})) {
				return triangles;
			}
			for (std::size_t index = 0; index + 2 < mesh.indices.size(); index += 3) {
				std::array<glm::dvec2, 3>& triangle = triangles.emplace_back();
				for (std::size_t corner = 0; corner < 3; ++corner) {
					triangle[corner] = glm::dvec2(mesh.vertices[mesh.indices[index + corner]]);
				}
				if (crossOf(triangle[1] - triangle[0], triangle[2] - triangle[0]) < 0.0) {
					std::swap(triangle[1], triangle[2]);
				}
			}
			return triangles;
		}

		// A face's rings in convex polygons, the face standing on the line from `foot` along `along`. A face cut where walls
		// close on each other can be of any shape, and is taken apart as it stands: so far along, so far up.
		std::vector<StandingPolygon> facePolygons(
			const std::vector<std::vector<geometry::RaisedPoint>>& rings, glm::dvec2 foot, glm::dvec2 along, double insetMm
		) {
			constexpr double			 kUpMm = 1000.0;
			std::vector<StandingPolygon> polygons;
			for (const std::vector<geometry::RaisedPoint>& ring : rings) {
				if (ring.size() <= 4) {
					StandingPolygon& polygon = polygons.emplace_back();
					for (const geometry::RaisedPoint& point : ring) {
						polygon.push_back({.ground = toDouble(point.point), .raise = point.raise});
					}
					continue;
				}
				std::vector<glm::dvec2> flat;
				for (const geometry::RaisedPoint& point : ring) {
					flat.emplace_back(glm::dot(toDouble(point.point) - foot, along), point.raise * kUpMm);
				}
				for (const std::array<glm::dvec2, 3>& triangle : trianglesOf(std::span(&flat, 1))) {
					StandingPolygon& polygon = polygons.emplace_back();
					for (const glm::dvec2 corner : triangle) {
						// The point itself, so that the faces that share it meet; one where the ring crosses itself has none.
						const auto same = std::ranges::find_if(flat, [corner](glm::dvec2 point) { return glm::distance(point, corner) < 0.01; });
						if (same != flat.end()) {
							const geometry::RaisedPoint& point = ring[static_cast<std::size_t>(same - flat.begin())];
							polygon.push_back({.ground = toDouble(point.point), .raise = point.raise});
						} else {
							const double raise = corner.y / kUpMm;
							polygon.push_back({.ground = foot + along * corner.x + leftOf(along) * (insetMm * raise), .raise = raise});
						}
					}
				}
			}
			return polygons;
		}

		struct Box {
			glm::dvec2 low{std::numeric_limits<double>::infinity()};
			glm::dvec2 high{-std::numeric_limits<double>::infinity()};

			void hold(glm::dvec2 point) {
				low = glm::min(low, point);
				high = glm::max(high, point);
			}
			[[nodiscard]] bool meets(const Box& other) const {
				return glm::all(glm::lessThanEqual(low, other.high)) && glm::all(glm::lessThanEqual(other.low, high));
			}
			[[nodiscard]] Box grown(double by) const { return {low - by, high + by}; }
		};

		bool crosses(const Box& box, glm::dvec2 from, glm::dvec2 to) {
			double least = 0.0;
			double most = 1.0;
			for (const int axis : {0, 1}) {
				const double along = to[axis] - from[axis];
				if (along == 0.0) {
					if (from[axis] < box.low[axis] || from[axis] > box.high[axis]) {
						return false;
					}
					continue;
				}
				const auto [enters, leaves] = std::minmax({(box.low[axis] - from[axis]) / along, (box.high[axis] - from[axis]) / along});
				least = std::max(least, enters);
				most = std::min(most, leaves);
			}
			return least <= most;
		}

		// Whether a simple ring's ground and a box have any in common.
		bool liesOver(const Box& box, std::span<const glm::dvec2> ring) {
			bool isInside = false; // the box's low corner, in the ring
			for (std::size_t corner = 0; corner < ring.size(); ++corner) {
				const glm::dvec2 from = ring[corner];
				const glm::dvec2 to = ring[(corner + 1) % ring.size()];
				if (crosses(box, from, to)) {
					return true;
				}
				if ((from.y > box.low.y) != (to.y > box.low.y) && box.low.x < from.x + (to.x - from.x) * (box.low.y - from.y) / (to.y - from.y)) {
					isInside = !isInside;
				}
			}
			return isInside;
		}

		// The part of a ring on the left of a line, the ring run along the line where it is cut: what it winds round there is
		// what it did.
		std::vector<glm::dvec2> leftPart(std::span<const glm::dvec2> ring, glm::dvec2 from, glm::dvec2 along) {
			std::vector<glm::dvec2> kept;
			for (std::size_t corner = 0; corner < ring.size(); ++corner) {
				const glm::dvec2 next = ring[(corner + 1) % ring.size()];
				const double	 here = crossOf(along, ring[corner] - from);
				const double	 there = crossOf(along, next - from);
				if (here >= 0.0) {
					kept.push_back(ring[corner]);
				}
				if ((here > 0.0 && there < 0.0) || (here < 0.0 && there > 0.0)) {
					kept.push_back(glm::mix(ring[corner], next, here / (here - there)));
				}
			}
			return kept;
		}

		// The part of the top over a piece's ground, onto its own. Cut out before it is taken apart, so that it is in as few
		// polygons whatever the rest of the building is.
		void appendTop(std::span<const std::vector<glm::dvec2>> cap, const geometry::Ring& ground, std::vector<StandingPolygon>& top) {
			const std::vector<glm::dvec2>		 ring = pathOf(ground);
			std::vector<std::vector<glm::dvec2>> convex{ring};
			bool								 isConvex = true;
			for (std::size_t corner = 0; corner < ring.size(); ++corner) {
				const glm::dvec2 next = ring[(corner + 1) % ring.size()];
				isConvex = isConvex && crossOf(next - ring[corner], ring[(corner + 2) % ring.size()] - next) > 0.0;
			}
			if (!isConvex) {
				convex.clear();
				for (const std::array<glm::dvec2, 3>& triangle : trianglesOf(std::span(&ring, 1))) {
					convex.emplace_back(triangle.begin(), triangle.end());
				}
			}
			for (const std::vector<glm::dvec2>& over : convex) {
				std::vector<std::vector<glm::dvec2>> parts;
				for (const std::vector<glm::dvec2>& loop : cap) {
					std::vector<glm::dvec2> part = loop;
					for (std::size_t side = 0; side < over.size() && !part.empty(); ++side) {
						part = leftPart(part, over[side], over[(side + 1) % over.size()] - over[side]);
					}
					parts.push_back(std::move(part));
				}
				for (const std::array<glm::dvec2, 3>& triangle : trianglesOf(parts)) {
					StandingPolygon& polygon = top.emplace_back();
					std::ranges::transform(triangle, std::back_inserter(polygon), [](glm::dvec2 corner) { return StandingCorner{.ground = corner, .raise = 1.0}; });
				}
			}
		}

	} // namespace

	std::vector<cedar::TessellatedMesh> valueMeshes(std::span<const ValueTriangle> pieces) {
		constexpr std::size_t				   kTrianglesPerMesh = 65535 / 3;
		std::vector<cedar::TessellatedMesh> meshes;
		for (std::size_t first = 0; first < pieces.size(); first += kTrianglesPerMesh) {
			const std::size_t		  count = std::min(kTrianglesPerMesh, pieces.size() - first);
			cedar::TessellatedMesh mesh;
			mesh.vertices.reserve(3 * count);
			mesh.indices.reserve(3 * count);
			mesh.colors.reserve(3 * count);
			for (std::size_t piece = first; piece < first + count; ++piece) {
				for (std::size_t corner = 0; corner < 3; ++corner) {
					const glm::dvec2 metres = pieces[piece].points[corner] / 1000.0;
					mesh.indices.push_back(static_cast<std::uint16_t>(mesh.vertices.size()));
					mesh.vertices.push_back({static_cast<float>(metres.x), static_cast<float>(metres.y)});
					mesh.colors.push_back({1.0F, 1.0F, 1.0F, pieces[piece].values[corner]});
				}
			}
			meshes.push_back(std::move(mesh));
		}
		return meshes;
	}

	void appendFeatherFan(glm::dvec2 corner, glm::dvec2 incoming, glm::dvec2 outgoing, double featherMm, std::vector<ValueTriangle>& out) {
		const double incomingLength = glm::length(incoming);
		const double outgoingLength = glm::length(outgoing);
		if (incomingLength == 0.0 || outgoingLength == 0.0) {
			return;
		}
		const glm::dvec2 arriving = incoming / incomingLength;
		const glm::dvec2 leaving = outgoing / outgoingLength;
		const double	 turn = crossOf(arriving, leaving);
		const double	 along = glm::dot(arriving, leaving);
		if (turn > 0.0 || (turn == 0.0 && along > 0.0)) {
			return;
		}
		// Clockwise from the arriving edge's inward normal to the leaving one's.
		const double	 sweep = std::atan2(-turn, along);
		const auto		 steps = static_cast<int>(std::ceil(sweep / (kFeatherFanStepDegrees * kDegree) - 1e-9));
		const glm::dvec2 start = leftOf(arriving);
		for (int step = 0; step < steps; ++step) {
			const glm::dvec2 from = turned(start, -sweep * static_cast<double>(step) / static_cast<double>(steps));
			const glm::dvec2 to = turned(start, -sweep * static_cast<double>(step + 1) / static_cast<double>(steps));
			appendTriangle(corner, 1.0F, corner + featherMm * from, 0.0F, corner + featherMm * to, 0.0F, out);
		}
	}

	void appendFeather(std::span<const DirectedEdge> edges, double featherMm, double overlapMm, std::vector<ValueTriangle>& out) {
		std::multimap<geometry::Vec2i64, std::size_t> starting;
		for (std::size_t index = 0; index < edges.size(); ++index) {
			const glm::dvec2 first = toDouble(edges[index].first);
			const glm::dvec2 second = toDouble(edges[index].second);
			const double	 length = glm::length(second - first);
			if (length == 0.0) {
				continue;
			}
			const glm::dvec2 along = (second - first) / length;
			const glm::dvec2 start = first - overlapMm * along;
			const glm::dvec2 end = second + overlapMm * along;
			const glm::dvec2 inward = leftOf(along) * featherMm;
			appendTriangle(start, 1.0F, end, 1.0F, end + inward, 0.0F, out);
			appendTriangle(start, 1.0F, end + inward, 0.0F, start + inward, 0.0F, out);
			if (overlapMm > 0.0) {
				const glm::dvec2 outward = leftOf(along) * -overlapMm;
				appendTriangle(start + outward, 1.0F, end + outward, 1.0F, end, 1.0F, out);
				appendTriangle(start + outward, 1.0F, end, 1.0F, start, 1.0F, out);
			}
			starting.emplace(edges[index].first, index);
		}
		for (const DirectedEdge& edge : edges) {
			const auto [first, last] = starting.equal_range(edge.second);
			for (auto next = first; next != last; ++next) {
				const DirectedEdge& leaving = edges[next->second];
				appendFeatherFan(
					toDouble(edge.second),
					toDouble(edge.second) - toDouble(edge.first),
					toDouble(leaving.second) - toDouble(leaving.first),
					featherMm,
					out
				);
			}
		}
	}

	std::optional<SoftShadow> appendSoftShadow(
		const vision::SightBody&		   body,
		glm::dvec2						   eyeMm,
		const vision::SightTunables&	   tunables,
		std::span<const geometry::Vec2i64> bright,
		std::vector<ValueTriangle>&		   out
	) {
		const std::optional<vision::Silhouette> silhouette = vision::silhouetteFrom(body, eyeMm);
		if (!silhouette.has_value()) {
			return std::nullopt;
		}
		const glm::dvec2 clockwiseCorner = toDouble(body.edges[silhouette->clockwise].a);
		const glm::dvec2 counterClockwiseCorner = toDouble(body.edges[silhouette->counterClockwise].a);
		const glm::dvec2 bisector =
			glm::normalize(glm::normalize(clockwiseCorner - eyeMm) + glm::normalize(counterClockwiseCorner - eyeMm));

		// The width across the bisector and the nearest point, in one pass over the outline (2.3).
		const glm::dvec2 across = leftOf(bisector);
		double			 least = std::numeric_limits<double>::max();
		double			 most = std::numeric_limits<double>::lowest();
		double			 nearestSquared = std::numeric_limits<double>::max();
		for (const geometry::OccluderSegment& edge : body.edges) {
			const glm::dvec2 from = toDouble(edge.a) - eyeMm;
			const glm::dvec2 along = toDouble(edge.b) - toDouble(edge.a);
			const double	 offset = glm::dot(from, across);
			least = std::min(least, offset);
			most = std::max(most, offset);
			const double	 length = glm::dot(along, along);
			const double	 share = length > 0.0 ? std::clamp(-glm::dot(from, along) / length, 0.0, 1.0) : 0.0;
			const glm::dvec2 nearest = from + share * along;
			nearestSquared = std::min(nearestSquared, glm::dot(nearest, nearest));
		}
		const double width = most - least;
		const double rayWidth = static_cast<double>(tunables.softShadowRayWidthMm);
		if (width <= 0.0 || width >= rayWidth) {
			return std::nullopt;
		}
		SoftShadow shadow;
		shadow.widthAsSeen = width;
		shadow.distance = std::sqrt(nearestSquared);
		shadow.footValue = static_cast<double>(tunables.softShadowStrengthPercent) / 100.0 * width / rayWidth *
						   static_cast<double>(body.arrival) / static_cast<double>(geometry::kFractionOne);
		shadow.shadowLength = shadow.distance * width / (rayWidth - width);
		const double				nearRange = shadow.distance;
		const double				tipRange = shadow.distance + shadow.shadowLength;
		const std::array<double, 2> endAngle = {
			std::atan2(crossOf(bisector, clockwiseCorner - eyeMm), glm::dot(bisector, clockwiseCorner - eyeMm)),
			std::atan2(crossOf(bisector, counterClockwiseCorner - eyeMm), glm::dot(bisector, counterClockwiseCorner - eyeMm)),
		};
		// Where the bright rim cuts a triangle short, it may carry at most kSoftShadowRimMostValue there
		// (limit 3): a triangle that would carry more fades by the share that brings it down. The rim is
		// read where it first crosses the bisector or either side's ray, so an eased rim pulled in across
		// one side is held too.
		double rimRange = std::numeric_limits<double>::infinity();
		for (const glm::dvec2 direction : {bisector, turned(bisector, endAngle[0]), turned(bisector, endAngle[1])}) {
			if (const std::optional<double> rim = rangeToOutline(bright, eyeMm, direction); rim.has_value()) {
				rimRange = std::min(rimRange, *rim);
			}
		}
		if (rimRange < tipRange) {
			const double atRim = shadow.footValue * (1.0 - std::max(0.0, rimRange - nearRange) / shadow.shadowLength);
			if (atRim > kSoftShadowRimMostValue) {
				shadow.footValue *= kSoftShadowRimMostValue / atRim;
			}
		}
		// A triangle whose darkest point is within the tolerance of nothing shows nothing.
		// The tolerance in the mask: softShadowToleranceThousandths is what the player sees, the mask times
		// the tint's alpha.
		const double tolerance = static_cast<double>(tunables.softShadowToleranceThousandths) / 1000.0 / static_cast<double>(kSeenDimAlpha);
		if (shadow.footValue <= tolerance || shadow.shadowLength <= 0.0) {
			return shadow;
		}

		const std::array<double, 2> cornerRange = {glm::length(clockwiseCorner - eyeMm), glm::length(counterClockwiseCorner - eyeMm)};
		const auto					progressAt = [&](double range) {
			 return std::clamp((range - nearRange) / shadow.shadowLength, 0.0, 1.0);
		};
		const auto valueAt = [&](double range) {
			return shadow.footValue * (1.0 - progressAt(range));
		};
		const double halfRay = static_cast<double>(tunables.shadowEdgeWidthMm) / 2.0;

		// Slices along the length (7.3). The triangle's own value falls linearly along it, so it needs no
		// slice for its value, only for its curved sides. A side at range r lies r x angle x (1 - progress) across the
		// bisector, a parabola whose chord over h strays angle x h^2 / (4 x shadowLength) from it. Where the
		// side is hard (before its fin starts) the stray is held to kDrawnShadowSliceToleranceMm; past it
		// the fin carries the value from the side to 0 across its width, so a stray s moves the value at a
		// point by at most value x s / finWidth, held to the tolerance.
		const double widest = std::max(std::abs(endAngle[0]), std::abs(endAngle[1]));
		const auto	 allowedStray = [&](double range) {
			  const double value = valueAt(range);
			  if (value <= tolerance) {
				  return std::numeric_limits<double>::infinity();
			  }
			  double allowed = std::numeric_limits<double>::infinity();
			  for (std::size_t side = 0; side < 2; ++side) {
				  const double fin = range > cornerRange[side] ? halfRay * (range - cornerRange[side]) / cornerRange[side] : 0.0;
				  allowed = std::min(allowed, std::max(kDrawnShadowSliceToleranceMm, tolerance * fin / value));
			  }
			  return allowed;
		};
		// Scratch reused across calls, which the render thread alone makes.
		thread_local std::vector<double> ranges;
		ranges.clear();
		ranges.push_back(nearRange);
		for (double range = nearRange; range < tipRange;) {
			const double stray = allowedStray(range);
			double		 length =
				  widest > 0.0 && std::isfinite(stray) ? 2.0 * std::sqrt(stray * shadow.shadowLength / widest) : shadow.shadowLength;
			const double next = std::min(tipRange, range + std::max(length, 1.0));
			ranges.push_back(next);
			range = next;
		}

		// Each boundary's two side points and value.
		thread_local std::vector<std::array<glm::dvec2, 2>> sides;
		thread_local std::vector<float>						values;
		sides.resize(ranges.size());
		values.resize(ranges.size());
		for (std::size_t boundary = 0; boundary < ranges.size(); ++boundary) {
			const double shrink = 1.0 - progressAt(ranges[boundary]);
			values[boundary] = static_cast<float>(shadow.footValue * shrink);
			for (std::size_t side = 0; side < 2; ++side) {
				sides[boundary][side] = eyeMm + ranges[boundary] * turned(bisector, endAngle[side] * shrink);
			}
		}

		// From where each ray first meets the body outward: the far side of every hull face that faces the eye.
		thread_local std::vector<glm::dvec2>						hullPoints;
		thread_local std::vector<glm::dvec2>						hull;
		thread_local std::vector<std::pair<glm::dvec2, glm::dvec2>> nearFaces;
		hullOf(body, hullPoints, hull);
		nearFaces.clear();
		double nearFacesReach = nearRange;
		for (std::size_t corner = 0; corner < hull.size(); ++corner) {
			const glm::dvec2 from = hull[corner];
			const glm::dvec2 along = hull[(corner + 1) % hull.size()] - from;
			if (crossOf(along, eyeMm - from) < 0.0) {
				nearFaces.emplace_back(from, along);
				nearFacesReach =
					std::max({nearFacesReach, glm::length(from - eyeMm), glm::length(hull[(corner + 1) % hull.size()] - eyeMm)});
			}
		}
		// The near end is clipped to the near faces only where they lie more than the hard side's tolerance
		// past the triangle's first chord, inside its angle: seen face on they lie within a few millimetres.
		const glm::dvec2 chord = sides[0][1] - sides[0][0];
		const double	 chordLength = glm::length(chord);
		bool			 clipNearEnd = false;
		if (chordLength > 0.0) {
			const glm::dvec2 away = -leftOf(chord / chordLength) * (crossOf(chord, eyeMm - sides[0][0]) > 0.0 ? 1.0 : -1.0);
			for (const auto& [faceFrom, faceAlong] : nearFaces) {
				for (const glm::dvec2 vertex : {faceFrom, faceFrom + faceAlong}) {
					const double angle = std::atan2(crossOf(bisector, vertex - eyeMm), glm::dot(bisector, vertex - eyeMm));
					const bool	 inside =
						angle >= std::min(endAngle[0], endAngle[1]) - 1e-9 && angle <= std::max(endAngle[0], endAngle[1]) + 1e-9;
					if (inside && glm::dot(vertex - sides[0][0], away) > kDrawnShadowSliceToleranceMm) {
						clipNearEnd = true;
					}
				}
			}
		}

		thread_local ClipPolygon half;
		thread_local ClipPolygon clipped;
		for (std::size_t slice = 0; slice + 1 < ranges.size(); ++slice) {
			const double from = ranges[slice];
			const double to = ranges[slice + 1];
			if (to <= from) {
				continue;
			}
			const glm::dvec2 nearRight = sides[slice][0];
			const glm::dvec2 farRight = sides[slice + 1][0];
			const glm::dvec2 farLeft = sides[slice + 1][1];
			const glm::dvec2 nearLeft = sides[slice][1];
			const float		 nearValue = values[slice];
			const float		 farValue = values[slice + 1];
			if (clipNearEnd && from < nearFacesReach) {
				for (const bool first : {true, false}) {
					half.points.assign({nearRight, first ? farRight : farLeft, first ? farLeft : nearLeft});
					half.values.assign({nearValue, farValue, first ? farValue : nearValue});
					for (const auto& [faceFrom, faceAlong] : nearFaces) {
						if (half.points.size() < 3) {
							break;
						}
						clipLeftOf(half, faceFrom, faceAlong, clipped);
						std::swap(half, clipped);
					}
					appendFan(half, out);
				}
			} else {
				// At the tip both far points are one: the slice is one triangle.
				if (farRight != farLeft) {
					appendTriangle(nearRight, nearValue, farRight, farValue, farLeft, farValue, out);
				}
				appendTriangle(nearRight, nearValue, farLeft, farValue, nearLeft, nearValue, out);
			}
		}

		// The fins. A side's fin lies outside it, away from the bisector, from its corner's range to the
		// tip, (shadowEdgeWidthMm / 2) x (range - corner) / corner wide, its value the side's falling across
		// to 0: a product, which no linear piece holds. Its lines of one share across all run from the
		// corner, and along each the value is linear, so its first stretch is a fan from the corner of as
		// many triangles as hold the share's step within the tolerance, each taking the value at the middle
		// of its share at the corner (the fade there is under a pixel wide). Past a slice boundary each
		// stretch is cut across into columns, as many as hold both the taper's stray, value x (ratio - 1) /
		// (ratio + 1) / 2 a column for a stretch whose width grows by that ratio, and the fall along's,
		// |step| / 4 a column, within it.
		if (halfRay > 0.0) {
			const auto innerAt = [&](double range, std::size_t side) {
				for (std::size_t slice = 0; slice + 1 < ranges.size(); ++slice) {
					if (range <= ranges[slice + 1] || slice + 2 == ranges.size()) {
						const double share = std::clamp((range - ranges[slice]) / (ranges[slice + 1] - ranges[slice]), 0.0, 1.0);
						return sides[slice][side] + share * (sides[slice + 1][side] - sides[slice][side]);
					}
				}
				return sides.back()[side];
			};
			for (std::size_t side = 0; side < 2; ++side) {
				const double corner = std::max(cornerRange[side], nearRange);
				const double outward = side == 0 ? -1.0 : 1.0;
				const auto	 pointAt = [&](double range, double across) {
					  const glm::dvec2 inner = innerAt(range, side);
					  return inner + leftOf(glm::normalize(inner - eyeMm)) * (outward * across * halfRay * (range - corner) / corner);
				};
				std::size_t boundary = 0;
				while (boundary < ranges.size() && ranges[boundary] <= corner + 1e-6) {
					++boundary;
				}
				if (boundary == ranges.size()) {
					continue;
				}
				const glm::dvec2 apex = innerAt(corner, side);
				const double	 apexValue = valueAt(corner);
				const double	 firstRange = ranges[boundary];
				const double	 firstValue = valueAt(firstRange);
				const auto fanSteps = std::max<std::size_t>(1, static_cast<std::size_t>(std::ceil(apexValue / (2.0 * tolerance) - 1e-9)));
				for (std::size_t step = 0; step < fanSteps; ++step) {
					const double inside = static_cast<double>(step) / static_cast<double>(fanSteps);
					const double outside = static_cast<double>(step + 1) / static_cast<double>(fanSteps);
					appendTriangle(
						apex,
						static_cast<float>(apexValue * (1.0 - (inside + outside) / 2.0)),
						pointAt(firstRange, inside),
						static_cast<float>(firstValue * (1.0 - inside)),
						pointAt(firstRange, outside),
						static_cast<float>(firstValue * (1.0 - outside)),
						out
					);
				}
				for (std::size_t slice = boundary; slice + 1 < ranges.size(); ++slice) {
					const double from = ranges[slice];
					const double to = ranges[slice + 1];
					const double fromValue = valueAt(from);
					const double toValue = valueAt(to);
					const double ratio = (to - corner) / (from - corner);
					const double stray = fromValue * (ratio - 1.0) / (ratio + 1.0) / 2.0 + std::abs(fromValue - toValue) / 4.0;
					const auto	 columns = std::max<std::size_t>(1, static_cast<std::size_t>(std::ceil(stray / tolerance - 1e-9)));
					for (std::size_t column = 0; column < columns; ++column) {
						const double inside = static_cast<double>(column) / static_cast<double>(columns);
						const double outside = static_cast<double>(column + 1) / static_cast<double>(columns);
						const auto	 fromIn = static_cast<float>(fromValue * (1.0 - inside));
						const auto	 fromOut = static_cast<float>(fromValue * (1.0 - outside));
						const auto	 toIn = static_cast<float>(toValue * (1.0 - inside));
						const auto	 toOut = static_cast<float>(toValue * (1.0 - outside));
						appendTriangle(pointAt(from, inside), fromIn, pointAt(to, inside), toIn, pointAt(to, outside), toOut, out);
						appendTriangle(pointAt(from, inside), fromIn, pointAt(to, outside), toOut, pointAt(from, outside), fromOut, out);
					}
				}
			}
		}
		return shadow;
	}

	ShadowBand shadowBandAt(glm::dvec2 eyeMm, glm::dvec2 apexMm, int litTurn, double wideningMm, const vision::SightTunables& tunables) {
		ShadowBand band;
		band.apex = apexMm;
		band.litTurn = litTurn;
		band.widening = wideningMm;
		band.cornerDistance = glm::length(apexMm - eyeMm);
		band.ray = band.cornerDistance > 0.0 ? (apexMm - eyeMm) / band.cornerDistance : glm::dvec2{1.0, 0.0};
		const double reach = band.cornerDistance > 0.0 ? wideningMm / band.cornerDistance : 1.0;
		band.litAngle = std::asin(std::min(reach, std::sin(static_cast<double>(tunables.shadowWideningMostDegrees) * kDegree)));
		const double ramp = wideningMm > 0.0 ? std::clamp(2.0 - band.cornerDistance / wideningMm, 0.0, 1.0) : 0.0;
		band.shadowAngle = std::min(std::numbers::pi, std::asin(std::min(1.0, reach)) + std::numbers::pi / 2.0 * ramp);
		band.finAngle = band.cornerDistance > 0.0
							? std::min(
								  static_cast<double>(tunables.shadowFinMostDegrees) * kDegree,
								  std::atan(static_cast<double>(tunables.shadowEdgeWidthMm) / (2.0 * band.cornerDistance))
							  )
							: 0.0;
		return band;
	}

	void appendHidingFaces(const vision::SightBody& body, glm::dvec2 eyeMm, std::vector<HidingFace>& out) {
		for (const vision::Face& face : body.faces) {
			const glm::dvec2 from = toDouble(face.from);
			const glm::dvec2 to = toDouble(face.to);
			// The solid is on the left of a face.
			if (crossOf(to - from, eyeMm - from) < 0.0) {
				const glm::dvec2 clockwiseRay = glm::normalize(to - eyeMm);
				const glm::dvec2 counterClockwiseRay = glm::normalize(from - eyeMm);
				out.push_back(
					{.clockwise = to,
					 .counterClockwise = from,
					 .clockwiseRay = clockwiseRay,
					 .counterClockwiseRay = counterClockwiseRay,
					 .sweep = std::atan2(crossOf(clockwiseRay, counterClockwiseRay), glm::dot(clockwiseRay, counterClockwiseRay))}
				);
			}
		}
	}

	namespace {

		// The ground on the band's shadow side that its hiding faces hide, out to `farMm` from the eye.
		void appendHiddenGround(const ShadowBand& band, double farMm, std::vector<ValueTriangle>& out) {
			const double	 turn = static_cast<double>(band.litTurn);
			const glm::dvec2 eye = band.apex - band.ray * band.cornerDistance;
			// The hidden ground is kept on the left of each.
			const glm::dvec2 alongRay = -turn * band.ray;
			const glm::dvec2 alongShadowLine = turn * turned(band.ray, -turn * band.shadowAngle);
			const double	 apexOfLine = crossOf(alongShadowLine, band.apex);
			thread_local ClipPolygon hidden;
			thread_local ClipPolygon kept;
			for (const HidingFace& face : band.hiding) {
				// All a face hides lies onward from its ends along the rays through them, and his ray runs from the eye.
				const double clockwiseOfRay = crossOf(alongRay, face.clockwiseRay);
				const double counterClockwiseOfRay = crossOf(alongRay, face.counterClockwiseRay);
				if (clockwiseOfRay <= 0.0 && counterClockwiseOfRay <= 0.0) {
					continue;
				}
				const double clockwiseRayOfLine = crossOf(alongShadowLine, face.clockwiseRay);
				const double counterClockwiseRayOfLine = crossOf(alongShadowLine, face.counterClockwiseRay);
				const double clockwiseOfLine = crossOf(alongShadowLine, face.clockwise) - apexOfLine;
				const double counterClockwiseOfLine = crossOf(alongShadowLine, face.counterClockwise) - apexOfLine;
				if (clockwiseRayOfLine <= 0.0 && counterClockwiseRayOfLine <= 0.0 && clockwiseOfLine <= 0.0 && counterClockwiseOfLine <= 0.0) {
					continue;
				}
				const double reach = std::max({farMm, glm::length(face.clockwise - eye), glm::length(face.counterClockwise - eye)});
				const auto	 arcSteps = std::max(1, static_cast<int>(std::ceil(face.sweep / kBandArcStep)));
				const double arcReach = reach / std::cos(kBandArcStep / 2.0);
				hidden.points.assign({face.counterClockwise, face.clockwise, eye + arcReach * face.clockwiseRay});
				for (int step = 1; step < arcSteps; ++step) {
					const double angle = face.sweep * static_cast<double>(step) / static_cast<double>(arcSteps);
					hidden.points.push_back(eye + arcReach * turned(face.clockwiseRay, angle));
				}
				hidden.points.push_back(eye + arcReach * face.counterClockwiseRay);
				hidden.values.assign(hidden.points.size(), 1.0F);
				if (std::min(clockwiseOfRay, counterClockwiseOfRay) < 0.0) {
					clipLeftOf(hidden, band.apex, alongRay, kept);
					std::swap(hidden, kept);
				}
				if (clockwiseRayOfLine < 0.0 || counterClockwiseRayOfLine < 0.0 || clockwiseOfLine < 0.0 || counterClockwiseOfLine < 0.0) {
					clipLeftOf(hidden, band.apex, alongShadowLine, kept);
					std::swap(hidden, kept);
				}
				appendFan(hidden, out);
			}
		}

		bool isHidden(glm::dvec2 point, const ShadowBand& band) {
			const glm::dvec2 eye = band.apex - band.ray * band.cornerDistance;
			return std::ranges::any_of(band.hiding, [&](const HidingFace& face) {
				return crossOf(face.clockwise - eye, point - eye) >= 0.0 && crossOf(point - eye, face.counterClockwise - eye) >= 0.0 &&
					   crossOf(face.counterClockwise - face.clockwise, point - face.clockwise) <= 0.0;
			});
		}

	} // namespace

	void appendShadowBand(const ShadowBand& band, double farMm, std::vector<ValueTriangle>& out) {
		if (band.cornerDistance <= 0.0) {
			return;
		}
		const double	 turn = static_cast<double>(band.litTurn);
		const double	 litEdge = turn * band.litAngle;
		const double	 litReach = farMm / std::cos(band.litAngle / 2.0);
		const glm::dvec2 lap = -turn * kLitLapMm * leftOf(band.ray);
		const glm::dvec2 onRay = band.apex + litReach * band.ray + lap;
		appendTriangle(band.apex, 1.0F, onRay, 1.0F, band.apex + litReach * turned(band.ray, litEdge), 1.0F, out);
		appendTriangle(band.apex, 1.0F, band.apex + lap, 1.0F, onRay, 1.0F, out);
		appendHiddenGround(band, farMm, out);

		// The fin: from the lit line a further finAngle on, its value 1 there and 0 at its outer line,
		// constant along each ray from the apex, cut across into kShadowFinSlices triangles, each exact on
		// its far side and at the mean of its two values at the apex.
		if (band.finAngle <= 0.0) {
			return;
		}
		const double sliceAngle = band.finAngle / static_cast<double>(kShadowFinSlices);
		const double finReach = farMm / std::cos(sliceAngle / 2.0);
		for (std::size_t slice = 0; slice < kShadowFinSlices; ++slice) {
			const double	 innerAngle = litEdge + turn * sliceAngle * static_cast<double>(slice);
			const double	 outerAngle = litEdge + turn * sliceAngle * static_cast<double>(slice + 1);
			const auto		 innerValue = static_cast<float>(1.0 - static_cast<double>(slice) / static_cast<double>(kShadowFinSlices));
			const auto		 outerValue = static_cast<float>(1.0 - static_cast<double>(slice + 1) / static_cast<double>(kShadowFinSlices));
			const glm::dvec2 inner = band.apex + finReach * turned(band.ray, innerAngle);
			const glm::dvec2 outer = band.apex + finReach * turned(band.ray, outerAngle);
			appendTriangle(band.apex, (innerValue + outerValue) / 2.0F, inner, innerValue, outer, outerValue, out);
		}
	}

	double DrawnGround::darknessAt(glm::dvec2 point) const {
		if (geometry::pointInPolygon({std::llround(point.x), std::llround(point.y)}, bright) == geometry::PointInPolygon::Outside) {
			return 1.0;
		}
		double darkness = 0.0;
		for (const auto& [from, to] : rim) {
			darkness = std::max(darkness, 1.0 - distanceToSegment(point, toDouble(from), toDouble(to)) / featherMm);
		}
		std::optional<bool> hidden; // the same for every band
		for (const ShadowBand& band : bands) {
			if (darkness >= 1.0) {
				return 1.0;
			}
			const glm::dvec2 offset = point - band.apex;
			if (band.cornerDistance <= 0.0) {
				continue;
			}
			const double angle = static_cast<double>(band.litTurn) * std::atan2(crossOf(band.ray, offset), glm::dot(offset, band.ray));
			if (angle < -band.shadowAngle || angle >= band.litAngle + band.finAngle) {
				continue;
			}
			if (angle < 0.0) {
				if (!hidden.has_value()) {
					hidden = isHidden(point, band);
				}
				if (!*hidden) {
					continue;
				}
			}
			darkness = std::max(darkness, angle <= band.litAngle ? 1.0 : 1.0 - (angle - band.litAngle) / band.finAngle);
		}
		return darkness;
	}

	double WallReading::hiddenFrom(glm::dvec2 eye) const {
		const double behind = glm::dot(ground - eye, outward) - offMm;
		return std::clamp((behind - thicknessMm) / kWallTurnedMm, 0.0, 1.0);
	}

	bool StandingRun::holdsAny(std::span<const construction::SegmentId> ascending) const {
		return std::ranges::any_of(pieces, [ascending](const Piece& piece) { return anyIn(piece.walls, ascending); });
	}

	StandingRun standingRun(const construction::WallGraphShape& shape, std::span<const std::vector<WallOpening>> openings) {
		StandingRun		  run;
		const std::size_t count = shape.segments.size();
		const auto		  builtOf = [&shape](std::span<const std::size_t> segments) {
			   std::vector<std::size_t> built;
			   std::ranges::copy_if(segments, std::back_inserter(built), [&shape](std::size_t segment) { return shape.built[segment] != 0; });
			   return built;
		};
		// The built walls stand as one, with every junction and closure one of them is at (WallView's junctionOwner).
		std::vector<std::size_t> regionOf;
		std::ranges::transform(shape.built, std::back_inserter(regionOf), [](std::uint8_t built) { return built != 0 ? 0U : 1U; });
		const auto ownerOf = [&builtOf](std::span<const std::size_t> meeting) {
			const std::vector<std::size_t> built = builtOf(meeting);
			return built.empty() ? meeting.front() : built.front();
		};
		std::vector<std::size_t> junctionOwner;
		std::vector<std::size_t> fillOwner;
		std::ranges::transform(shape.bands.junctionSegments, std::back_inserter(junctionOwner), ownerOf);
		std::ranges::transform(shape.fills, std::back_inserter(fillOwner), [&](const geometry::WallFill& fill) { return ownerOf(fill.segments); });
		const geometry::WallRegionOutlines outlines =
			geometry::wallRegionOutlines(shape.geometrySegments, {}, shape.bands, regionOf, junctionOwner, shape.fills, fillOwner);
		if (outlines.regions.empty() || outlines.regions.front().empty()) {
			return run;
		}
		const std::vector<std::vector<geometry::RegionEdge>>& loops = outlines.regions.front();
		const WallPrism										  prism = wallPrism(shape, loops, shape.taperMm, 0.0, 0.0);
		if (!prism.outline.simple) {
			return run;
		}
		const WallFaces faces = wallFaces(prism);

		// The pieces an edge of each segment's can be on: a planned wall's is, at the junction it shares with a built one.
		std::vector<std::vector<std::size_t>> piecesOf(count);
		const auto							  addPiece = [&](const geometry::Ring& ring, std::span<const std::size_t> meeting) {
			   StandingRun::Piece			  piece{.ring = ring};
			   const std::vector<std::size_t> segments = builtOf(meeting);
			   for (const std::size_t segment : meeting) {
				   piecesOf[segment].push_back(run.pieces.size());
			   }
			   // A junction runs the way of a wall that goes on through it.
			   std::size_t through = segments.front();
			   for (const std::size_t segment : segments) {
				   piece.walls.push_back(shape.segments[segment]);
				   for (const std::size_t other : segments) {
					   if (other < segment && isAlong(directionOf(shape.geometrySegments[segment]), directionOf(shape.geometrySegments[other]))) {
						   through = segment;
					   }
				   }
			   }
			   piece.axis = directionOf(shape.geometrySegments[through]);
			   run.pieces.push_back(std::move(piece));
			   return run.pieces.size() - 1;
		};
		struct End {
			std::size_t band = 0;
			glm::dvec2	at{0.0};
		};
		std::map<geometry::Vec2i64, std::vector<End>> endsAt; // by vertex
		std::vector<std::optional<std::size_t>>		  bandOf(count);
		for (std::size_t segment = 0; segment < count; ++segment) {
			if (shape.built[segment] == 0 || shape.bands.bands[segment].size() < 3) {
				continue;
			}
			const std::size_t			 band = addPiece(shape.bands.bands[segment], std::span(&segment, 1));
			const geometry::WallSegment& wall = shape.geometrySegments[segment];
			const glm::dvec2			 along = directionOf(wall);
			run.pieces[band].isBand = true;
			run.pieces[band].openings = openings[segment];
			endsAt[wall.a].push_back({.band = band, .at = toDouble(wall.a) + along * static_cast<double>(shape.bands.trimAtA[segment])});
			endsAt[wall.b].push_back({.band = band, .at = toDouble(wall.b) - along * static_cast<double>(shape.bands.trimAtB[segment])});
			bandOf[segment] = band;
		}
		for (std::size_t index = 0; index < shape.bands.junctions.size(); ++index) {
			if (const std::vector<std::size_t>& meeting = shape.bands.junctionSegments[index]; !builtOf(meeting).empty()) {
				const std::size_t junction = addPiece(shape.bands.junctions[index], meeting);
				for (const geometry::Vec2i64& vertex : shape.bands.junctionVertices[index]) {
					for (const End& end : endsAt[vertex]) {
						run.joints.push_back({.first = junction, .second = end.band, .at = end.at});
					}
					endsAt.erase(vertex);
				}
			}
		}
		for (const auto& [vertex, ends] : endsAt) { // where no junction is, walls run straight on
			for (std::size_t next = 1; next < ends.size(); ++next) {
				run.joints.push_back({.first = ends[next - 1].band, .second = ends[next].band, .at = toDouble(vertex)});
			}
		}
		if (run.pieces.empty()) {
			return run;
		}
		// The piece a point is of: of some walls', the one whose side it lies nearest, or of any where they have none.
		std::vector<std::size_t> everyPiece(run.pieces.size());
		std::iota(everyPiece.begin(), everyPiece.end(), std::size_t{0});
		const auto pieceAt = [&](std::span<const std::size_t> segments, glm::dvec2 point) {
			std::vector<std::size_t> candidates;
			for (const std::size_t segment : segments) {
				candidates.insert(candidates.end(), piecesOf[segment].begin(), piecesOf[segment].end());
			}
			const auto off = [&](std::size_t piece) {
				const geometry::Ring& ring = run.pieces[piece].ring;
				double				  nearest = kEverywhere;
				for (std::size_t corner = 0; corner < ring.size(); ++corner) {
					nearest = std::min(nearest, distanceToSegment(point, toDouble(ring[corner]), toDouble(ring[(corner + 1) % ring.size()])));
				}
				return nearest;
			};
			return *std::ranges::min_element(candidates.empty() ? everyPiece : candidates, {}, off);
		};

		// A closure is a few millimetres of the wall beside it, or carries one on to the next.
		std::vector<std::size_t> closureOwner;
		for (const geometry::WallFill& closure : shape.fills) {
			const std::vector<std::size_t> built = builtOf(closure.segments);
			if (built.empty() || closure.ring.empty()) {
				continue;
			}
			glm::dvec2 middle{0.0};
			for (const geometry::Vec2i64& corner : closure.ring) {
				middle += toDouble(corner) / static_cast<double>(closure.ring.size());
			}
			closureOwner.push_back(pieceAt(built, middle));
			run.closures.push_back(closure.ring);
			// Walls side by side along it do not run on into each other.
			const auto isPastAnEnd = [&](std::size_t segment) {
				const geometry::WallSegment& wall = shape.geometrySegments[segment];
				const double				 along = glm::dot(middle - toDouble(wall.a), directionOf(wall));
				return along <= static_cast<double>(shape.bands.trimAtA[segment]) ||
					   along >= glm::distance(toDouble(wall.a), toDouble(wall.b)) - static_cast<double>(shape.bands.trimAtB[segment]);
			};
			for (std::size_t first = 0; first < built.size(); ++first) {
				for (std::size_t second = first + 1; second < built.size(); ++second) {
					const auto from = bandOf[built[first]];
					const auto to = bandOf[built[second]];
					if (from.has_value() && to.has_value() && (isPastAnEnd(built[first]) || isPastAnEnd(built[second]))) {
						run.joints.push_back({.first = *from, .second = *to, .at = middle});
					}
				}
			}
		}

		// An edge of the prism is a run of the outline's on one line, each a stretch of its face.
		for (std::size_t loopIndex = 0; loopIndex < loops.size(); ++loopIndex) {
			const std::vector<geometry::RegionEdge>& loop = loops[loopIndex];
			const std::vector<geometry::RegionEdge>& joined = prism.loops[loopIndex];
			const auto								 first = std::ranges::find(loop, joined.front().from, &geometry::RegionEdge::from);
			auto									 next = static_cast<std::size_t>(first - loop.begin());
			for (std::size_t edge = 0; edge < joined.size(); ++edge) {
				const glm::dvec2				   foot = toDouble(joined[edge].from);
				const glm::dvec2				   along = glm::normalize(toDouble(joined[edge].to) - foot);
				const double					   insetMm = static_cast<double>(prism.insetsMm[loopIndex][edge]);
				const std::vector<StandingPolygon> polygons = facePolygons(faces[loopIndex][edge], foot, along, insetMm);
				const auto						   alongIt = [&](const StandingCorner& corner) { return glm::dot(corner.ground - foot, along); };
				bool							   more = true;
				for (std::size_t taken = 0; more && taken < loop.size(); ++taken) {
					const geometry::RegionEdge& stretch = loop[next % loop.size()];
					++next;
					more = stretch.to != joined[edge].to;
					StandingRun::Face face;
					face.from = toDouble(stretch.from);
					face.to = toDouble(stretch.to);
					face.outward = -leftOf(along);
					face.back = glm::distance(foot, (face.from + face.to) * 0.5);
					face.on = glm::distance((face.from + face.to) * 0.5, toDouble(joined[edge].to));
					face.insetMm = insetMm;
					// The face runs on past its foot at a corner, or stops short of it.
					const double start = taken == 0 ? -kEverywhere : glm::dot(face.from - foot, along);
					const double end = more ? glm::dot(face.to - foot, along) : kEverywhere;
					for (const StandingPolygon& polygon : polygons) {
						if (StandingPolygon part = between(polygon, start, end, alongIt); !part.empty()) {
							face.polygons.push_back(std::move(part));
						}
					}
					run.pieces[pieceAt(std::span(&stretch.index, 1), (face.from + face.to) * 0.5)].faces.push_back(std::move(face));
				}
			}
		}
		std::vector<std::vector<glm::dvec2>> cap;
		std::ranges::transform(prism.outline.cap, std::back_inserter(cap), pathOf);
		for (StandingRun::Piece& piece : run.pieces) {
			appendTop(cap, piece.ring, piece.top);
		}
		for (std::size_t closure = 0; closure < run.closures.size(); ++closure) {
			appendTop(cap, run.closures[closure], run.pieces[closureOwner[closure]].top);
		}
		for (StandingRun::Piece& piece : run.pieces) {
			Box box;
			for (const geometry::Vec2i64& corner : piece.ring) {
				box.hold(toDouble(corner));
			}
			for (const StandingRun::Face& face : piece.faces) {
				box.hold(face.from);
				box.hold(face.to);
			}
			for (const StandingPolygon& polygon : piece.top) {
				std::ranges::for_each(polygon, [&box](const StandingCorner& corner) { box.hold(corner.ground); });
			}
			piece.low = box.low;
			piece.high = box.high;
		}
		return run;
	}

	bool SeenRun::cover(glm::dvec2 lift, std::span<const std::vector<glm::dvec2>> lit) {
		constexpr double			  kDrawnPastMm = 50.0; // what is drawn of a wall runs a little past it
		const std::vector<StandingRun::Piece>& pieces = run->pieces;
		const glm::dvec2			  up = turn.toGround(lift);
		const auto					  drawnOf = [up](const StandingRun::Piece& piece) {
			   return Box{.low = glm::min(piece.low, piece.low + up), .high = glm::max(piece.high, piece.high + up)}.grown(kDrawnPastMm);
		};
		const bool isFirst = covers.empty();
		if (isFirst) {
			std::ranges::transform(pieces, std::back_inserter(covers), [this](const StandingRun::Piece& piece) {
				return anyIn(piece.walls, walls) ? Cover::Seen : Cover::None;
			});
		}
		std::vector<Box> seenDrawn;
		for (std::size_t piece = 0; piece < pieces.size(); ++piece) {
			if (covers[piece] == Cover::Seen) {
				seenDrawn.push_back(drawnOf(pieces[piece]));
			}
		}
		std::vector<std::pair<Box, std::vector<glm::dvec2>>> grounds;
		for (const std::vector<glm::dvec2>& ring : lit) {
			auto& [box, here] = grounds.emplace_back();
			for (const glm::dvec2 point : ring) {
				box.hold(here.emplace_back(turn.toGround(point - offsetMm)));
			}
		}
		bool isMore = isFirst;
		for (std::size_t piece = 0; piece < pieces.size(); ++piece) {
			if (covers[piece] != Cover::None) {
				continue;
			}
			const Box drawn = drawnOf(pieces[piece]);
			if (std::ranges::any_of(seenDrawn, [&drawn](const Box& other) { return drawn.meets(other); }) ||
				std::ranges::any_of(grounds, [&drawn](const auto& ground) { return drawn.meets(ground.first) && liesOver(drawn, ground.second); })) {
				covers[piece] = Cover::Dark;
				isMore = true;
			}
		}
		return isMore;
	}

	double StandingWalls::Wall::alongOf(glm::dvec2 point) const {
		return glm::dot(point, axis);
	}

	glm::dvec2 StandingWalls::Wall::place(double along, double across) const {
		return axis * along + leftOf(axis) * across;
	}

	bool StandingWalls::isAnyOf(std::size_t wall, std::span<const construction::SegmentId> some) const {
		return anyIn(walls[wall].ids, some);
	}

	StandingWalls::StandingWalls(std::span<const SeenRun> seen) {
		for (const SeenRun& run : seen) {
			std::vector<std::optional<std::size_t>> wallOf(run.run->pieces.size());
			for (std::size_t index = 0; index < run.run->pieces.size(); ++index) {
				if (run.covers[index] == SeenRun::Cover::None) {
					continue;
				}
				const StandingRun::Piece& piece = run.run->pieces[index];
				wallOf[index] = walls.size();
				Wall& wall = walls.emplace_back();
				wall.ids = piece.walls;
				wall.axis = run.turn.toView(piece.axis);
				wall.isBand = piece.isBand;
				wall.isSeen = run.covers[index] == SeenRun::Cover::Seen;
				Box alongIt;
				for (const geometry::Vec2i64& corner : piece.ring) {
					const glm::dvec2 point = run.place(toDouble(corner));
					alongIt.hold({wall.alongOf(point), glm::dot(point, leftOf(wall.axis))});
				}
				wall.low = alongIt.low;
				wall.high = alongIt.high;
			}
			for (const StandingRun::Joint& joint : run.run->joints) {
				// No light runs on into a wall nobody sees.
				if (run.covers[joint.first] == SeenRun::Cover::Seen && run.covers[joint.second] == SeenRun::Cover::Seen) {
					joints.push_back({.first = *wallOf[joint.first], .second = *wallOf[joint.second], .at = run.place(joint.at)});
				}
			}
		}
		findNearby(seen);
		std::size_t wall = 0;
		for (const SeenRun& run : seen) {
			for (std::size_t index = 0; index < run.run->pieces.size(); ++index) {
				if (run.covers[index] == SeenRun::Cover::None) {
					continue;
				}
				const StandingRun::Piece& piece = run.run->pieces[index];
				walls[wall].firstReading = allReadings.size();
				measure(walls[wall], run, piece.openings);
				for (const StandingRun::Face& face : piece.faces) {
					addFace(wall, run, face);
				}
				walls[wall].lastReading = allReadings.size();
				addTop(wall, run, piece.top);
				++wall;
			}
		}
		std::ranges::sort(allDoors);
	}

	// The footprints near each seen wall, those of walls that are not covered among them.
	void StandingWalls::findNearby(std::span<const SeenRun> seen) {
		constexpr double kNearMm = kWallGroundMm + 2.0 * kWallGroundClearMm;
		const auto		 boxOf = [](const SeenRun& run, const geometry::Ring& ring) {
			  Box box;
			  std::ranges::for_each(ring, [&](const geometry::Vec2i64& corner) { box.hold(run.place(toDouble(corner))); });
			  return box;
		};
		struct SeenWall {
			std::size_t			  wall = 0;
			const geometry::Ring* ring = nullptr;
			Box					  reach;
		};
		std::vector<SeenWall> seenWalls;
		std::size_t			  wall = 0;
		for (const SeenRun& run : seen) {
			for (std::size_t index = 0; index < run.run->pieces.size(); ++index) {
				if (run.covers[index] == SeenRun::Cover::Seen) {
					const geometry::Ring& ring = run.run->pieces[index].ring;
					seenWalls.push_back({.wall = wall, .ring = &ring, .reach = boxOf(run, ring).grown(kNearMm)});
				}
				wall += run.covers[index] != SeenRun::Cover::None ? 1 : 0;
			}
		}
		for (const SeenRun& run : seen) {
			const auto add = [&](const geometry::Ring& ring) {
				const Box				 box = boxOf(run, ring);
				std::vector<std::size_t> beside;
				for (const SeenWall& other : seenWalls) {
					if (other.ring != &ring && other.reach.meets(box)) {
						beside.push_back(other.wall);
					}
				}
				if (beside.empty()) {
					return;
				}
				std::vector<Side> sides;
				for (std::size_t corner = 0; corner < ring.size(); ++corner) {
					const glm::dvec2 from = run.place(toDouble(ring[corner]));
					const glm::dvec2 to = run.place(toDouble(ring[(corner + 1) % ring.size()]));
					if (glm::distance(from, to) > kOneCornerMm) {
						sides.push_back({.from = from, .outward = -leftOf(glm::normalize(to - from))});
					}
				}
				if (sides.empty()) {
					return;
				}
				for (const std::size_t other : beside) {
					walls[other].nearby.push_back(footprints.size());
				}
				footprints.push_back(std::move(sides));
			};
			std::ranges::for_each(run.run->pieces, add, &StandingRun::Piece::ring);
			std::ranges::for_each(run.run->closures, add);
		}
	}

	std::size_t StandingWalls::readBeside(const Wall& wall, glm::dvec2 onSide, glm::dvec2 outward, double least, double most) {
		const glm::dvec2					   along = leftOf(outward);
		std::vector<std::pair<double, double>> taken;
		const auto							   isTaken = [&taken](double at) {
			return std::ranges::any_of(taken, [at](const auto& stretch) { return at > stretch.first && at < stretch.second; });
		};
		double off = kWallGroundMm;
		double at = 0.0;
		for (; off > kWallGroundClearMm; off *= 0.5) {
			const glm::dvec2 ground = onSide + outward * off;
			taken.clear();
			for (const std::size_t other : wall.nearby) {
				double from = std::numeric_limits<double>::lowest();
				double to = std::numeric_limits<double>::max();
				for (const Side& side : footprints[other]) {
					const double past = glm::dot(ground - side.from, side.outward) - kWallGroundClearMm;
					const double pace = glm::dot(along, side.outward);
					if (std::abs(pace) < 1e-9) {
						to = past < 0.0 ? to : from;
					} else if (pace > 0.0) {
						to = std::min(to, -past / pace);
					} else {
						from = std::max(from, -past / pace);
					}
				}
				if (from < to) {
					taken.emplace_back(from, to);
				}
			}
			std::optional<double> clear;
			const auto			  offer = [&](double place) {
				   if (place >= least && place <= most && (!clear.has_value() || std::abs(place) < std::abs(*clear)) && !isTaken(place)) {
					   clear = place;
				   }
			};
			offer(0.0);
			for (const auto& [from, to] : taken) {
				offer(from);
				offer(to);
			}
			if (clear.has_value()) {
				at = *clear;
				break;
			}
		}
		const glm::dvec2 size = wall.high - wall.low;
		allReadings.push_back(
			{.ground = onSide + along * at + outward * off, .outward = outward, .thicknessMm = std::min(size.x, size.y), .offMm = off}
		);
		return allReadings.size() - 1;
	}

	void StandingWalls::measure(Wall& wall, const SeenRun& run, std::span<const WallOpening> openings) {
		// A wall nobody sees has one reading that no colonist takes.
		const std::size_t unread = allReadings.size();
		if (!wall.isSeen) {
			allReadings.emplace_back();
			openings = {};
		}
		// A stretch ends where a door or window does.
		std::vector<double> ends{wall.low.x, wall.high.x};
		for (const WallOpening& opening : openings) {
			const auto [from, to] = std::minmax({wall.alongOf(run.place(opening.from)), wall.alongOf(run.place(opening.to))});
			wall.openings.push_back({.from = from, .to = to, .sill = opening.sill, .head = opening.head, .door = opening.door});
			if (opening.door != construction::kInvalidOpening) {
				allDoors.push_back(opening.door);
			}
			ends.push_back(from);
			ends.push_back(to);
		}
		std::ranges::sort(ends);
		const auto addStation = [&](double along) {
			Station station{.along = along, .readings = {unread, unread}};
			if (wall.isBand && wall.isSeen) {
				// The way along a side is to the left of its outward: with the axis on the low side, against it on the high.
				const double toLow = wall.low.x - along;
				const double toHigh = wall.high.x - along;
				station.readings = {
					readBeside(wall, wall.place(along, wall.low.y), -leftOf(wall.axis), toLow, toHigh),
					readBeside(wall, wall.place(along, wall.high.y), leftOf(wall.axis), -toHigh, -toLow)
				};
			}
			wall.stations.push_back(station);
		};
		addStation(ends.front());
		for (std::size_t next = 1; next < ends.size(); ++next) {
			const double from = ends[next - 1];
			const double length = ends[next] - from;
			if (length <= 0.0) {
				continue;
			}
			const auto stretches = static_cast<int>(std::ceil(length / kWallStretchMm));
			for (int stretch = 1; stretch <= stretches; ++stretch) {
				addStation(from + length * static_cast<double>(stretch) / static_cast<double>(stretches));
			}
		}
	}

	// Cuts what stands on a wall at its stations, its first and last stretches running on past its ends: `take` is given each
	// stretch by the station it ends at.
	template <typename Take>
	void StandingWalls::cutAtStations(const Wall& wall, const StandingPolygon& whole, Take&& take) {
		const auto alongIt = [&wall](const StandingCorner& corner) { return wall.alongOf(corner.ground); };
		for (std::size_t next = 1; next < wall.stations.size(); ++next) {
			const double from = next == 1 ? -kEverywhere : wall.stations[next - 1].along;
			const double to = next + 1 == wall.stations.size() ? kEverywhere : wall.stations[next].along;
			if (StandingPolygon part = between(whole, from, to, alongIt); !part.empty()) {
				take(next, std::move(part));
			}
		}
	}

	void StandingWalls::addPart(std::vector<Part>& to, Part part, const StandingPolygon& polygon) {
		if (polygon.size() < 3) {
			return;
		}
		const Wall&	 wall = walls[part.wall];
		const double from = wall.stations[part.station - 1].along;
		const double length = wall.stations[part.station].along - from;
		part.first = corners.size();
		for (const StandingCorner& corner : polygon) {
			corners.push_back({.stands = corner, .share = std::clamp((wall.alongOf(corner.ground) - from) / length, 0.0, 1.0)});
		}
		part.last = corners.size();
		to.push_back(part);
	}

	void StandingWalls::addFace(std::size_t index, const SeenRun& run, const StandingRun::Face& face) {
		Wall&			 wall = walls[index];
		const glm::dvec2 from = run.place(face.from);
		const glm::dvec2 to = run.place(face.to);
		const glm::dvec2 outward = run.turn.toView(face.outward);
		const bool		 isLong = wall.isBand && isAlong(leftOf(outward), wall.axis);
		const std::size_t side = glm::dot(outward, leftOf(wall.axis)) > 0.0 ? 1 : 0;
		std::size_t		  one = wall.firstReading;
		std::size_t		  station = 1;
		if (!isLong && wall.isSeen) {
			// Read a little past its ends too, along the face it is of: a stretch a few millimetres long in an inner corner has no
			// clear ground of its own. No farther, where what stands beside it is not near the wall.
			const double reach = glm::distance(from, to) * 0.5 + kWallGroundMm;
			one = readBeside(wall, (from + to) * 0.5, outward, -std::min(face.back, reach), std::min(face.on, reach));
			wall.shortSides.push_back({.reading = one, .from = wall.alongOf(from), .to = wall.alongOf(to)});
			while (station + 1 < wall.stations.size() && wall.stations[station].along < wall.alongOf((from + to) * 0.5)) {
				++station;
			}
		}
		if (isLong && wall.isSeen) {
			one = wall.stations.front().readings[side];
		}
		// A side with a wall against all of it is in a gap too narrow to see into.
		const bool isInGap = allReadings[one].offMm <= kWallGroundClearMm;
		const auto raiseOf = [](const StandingCorner& corner) { return corner.raise; };
		for (const StandingPolygon& polygon : face.polygons) {
			StandingPolygon placed = polygon;
			for (StandingCorner& corner : placed) {
				corner.ground = run.place(corner.ground);
			}
			if (!isLong) {
				addPart(faces, {.wall = index, .station = station, .stands = (from + to) * 0.5, .outward = outward, .insetMm = face.insetMm, .isInGap = isInGap, .before = {one, one}, .after = {one, one}}, placed);
				continue;
			}
			cutAtStations(wall, placed, [&](std::size_t next, StandingPolygon part) {
				const Station& before = wall.stations[next - 1];
				const Station& after = wall.stations[next];
				const double   middle = (before.along + after.along) * 0.5;
				const Part	   whole{
						.wall = index,
						.station = next,
						.stands = wall.place(middle, side == 0 ? wall.low.y : wall.high.y),
						.outward = outward,
						.insetMm = face.insetMm,
						.isInGap = isInGap,
						.before = {before.readings[side], before.readings[side]},
						.after = {after.readings[side], after.readings[side]}
				};
				const auto opening = std::ranges::find_if(wall.openings, [middle](const OpeningAlong& cut) { return middle > cut.from && middle < cut.to; });
				if (opening == wall.openings.end()) {
					addPart(faces, whole, part);
					return;
				}
				Part through = whole;
				through.door = opening->door;
				through.before[1] = before.readings[1 - side];
				through.after[1] = after.readings[1 - side];
				addPart(faces, whole, between(part, -kEverywhere, opening->sill, raiseOf));
				addPart(faces, through, between(part, opening->sill, opening->head, raiseOf));
				addPart(faces, whole, between(part, opening->head, kEverywhere, raiseOf));
			});
		}
	}

	void StandingWalls::addTop(std::size_t index, const SeenRun& run, std::span<const StandingPolygon> polygons) {
		for (StandingPolygon polygon : polygons) {
			for (StandingCorner& corner : polygon) {
				corner.ground = run.place(corner.ground);
			}
			if (!walls[index].isSeen) {
				addPart(tops, {.wall = index}, polygon);
				continue;
			}
			cutAtStations(walls[index], polygon, [&](std::size_t next, const StandingPolygon& part) {
				addPart(tops, {.wall = index, .station = next}, part);
			});
		}
	}

	// How dark a wall's top is at each of its stations.
	struct StandingWalls::Tops {
		const Wall&			wall;
		std::vector<double> darkness;

		[[nodiscard]] double at(double along) const {
			for (std::size_t next = 1; next < darkness.size(); ++next) {
				if (along <= wall.stations[next].along) {
					const double before = wall.stations[next - 1].along;
					const double share = std::clamp((along - before) / (wall.stations[next].along - before), 0.0, 1.0);
					return darkness[next - 1] + share * (darkness[next] - darkness[next - 1]);
				}
			}
			return darkness.back();
		}
		// No darker than `value` between `first` and `last`, fading away from there.
		void lightFrom(double first, double last, double value) {
			for (std::size_t index = 0; index < darkness.size(); ++index) {
				const double along = wall.stations[index].along;
				const double off = std::abs(along - std::clamp(along, std::min(first, last), std::max(first, last)));
				darkness[index] = std::min(darkness[index], value + off / kWallTopFadeMm);
			}
		}
	};

	void StandingWalls::append(
		std::span<const double> darkness, std::span<const construction::OpeningId> openDoors, glm::dvec2 lift, std::vector<ValueTriangle>& out
	) const {
		std::vector<Tops> topsOf;
		topsOf.reserve(walls.size());
		for (const Wall& wall : walls) {
			Tops& top = topsOf.emplace_back(Tops{.wall = wall, .darkness = std::vector<double>(wall.stations.size(), 1.0)});
			for (std::size_t index = 0; wall.isBand && index < wall.stations.size(); ++index) {
				const auto& [low, high] = wall.stations[index].readings;
				top.darkness[index] = std::min(darkness[low], darkness[high]);
			}
			for (const ShortSide& side : wall.shortSides) {
				top.lightFrom(side.from, side.to, darkness[side.reading]);
			}
		}
		// Light runs on from a wall through its junction into the next wall.
		constexpr int kWallsInAFade = 3;
		for (int pass = 0; pass < kWallsInAFade; ++pass) {
			for (const StandingRun::Joint& joint : joints) {
				const double first = walls[joint.first].within(joint.at);
				const double second = walls[joint.second].within(joint.at);
				const double value = std::min(topsOf[joint.first].at(first), topsOf[joint.second].at(second));
				topsOf[joint.first].lightFrom(first, first, value);
				topsOf[joint.second].lightFrom(second, second, value);
			}
		}

		thread_local ClipPolygon polygon;
		const auto				 appendPart = [&](const Part& part, double before, double after) {
			  polygon.points.clear();
			  polygon.values.clear();
			  for (std::size_t index = part.first; index < part.last; ++index) {
				  const Corner&	   corner = corners[index];
				  const glm::dvec2 point = corner.stands.ground + lift * corner.stands.raise;
				  if (polygon.points.empty() || (point != polygon.points.back() && (index + 1 < part.last || point != polygon.points.front()))) {
					  polygon.points.push_back(point);
					  polygon.values.push_back(static_cast<float>(glm::mix(before, after, corner.share)));
				  }
			  }
			  const std::size_t count = polygon.points.size();
			  if (count < 3) {
				  return;
			  }
			  // Each corner goes out by both its sides, so that a sharp one goes no farther than a square one.
			  const auto grown = [&](std::size_t corner) {
				  const glm::dvec2 here = polygon.points[corner];
				  const glm::dvec2 arriving = glm::normalize(here - polygon.points[(corner + count - 1) % count]);
				  const glm::dvec2 leaving = glm::normalize(polygon.points[(corner + 1) % count] - here);
				  return here - leftOf(arriving + leaving) * kSeamOverMm;
			  };
			  const glm::dvec2 first = grown(0);
			  glm::dvec2	   previous = grown(1);
			  for (std::size_t corner = 2; corner < count; ++corner) {
				  const glm::dvec2 next = grown(corner);
				  appendTriangle(first, polygon.values[0], previous, polygon.values[corner - 1], next, polygon.values[corner], out);
				  previous = next;
			  }
		};
		// Nothing stands in front of a top, which is as high as any wall, and the nearer face is painted over the farther.
		thread_local std::vector<std::pair<double, std::size_t>> shown;
		shown.clear();
		for (std::size_t index = 0; index < faces.size(); ++index) {
			if (glm::dot(lift, faces[index].outward) < faces[index].insetMm) {
				shown.emplace_back(-glm::dot(faces[index].stands, lift), index);
			}
		}
		std::ranges::sort(shown);
		for (const auto& [nearness, index] : shown) {
			const Part&		  part = faces[index];
			const bool		  isShut = part.door != construction::kInvalidOpening && !std::ranges::binary_search(openDoors, part.door);
			const std::size_t other = isShut ? 0 : 1;
			double			  before = std::min(darkness[part.before[0]], darkness[part.before[other]]);
			double			  after = std::min(darkness[part.after[0]], darkness[part.after[other]]);
			if (part.isInGap) {
				const Tops& top = topsOf[part.wall];
				before = top.darkness[part.station - 1];
				after = top.darkness[part.station];
			}
			appendPart(part, before, after);
			// A lit one runs over the edge of the lit ground at its foot.
			for (std::size_t corner = part.first; corner < part.last; ++corner) {
				const Corner& from = corners[corner];
				const Corner& to = corners[corner + 1 < part.last ? corner + 1 : part.first];
				const double  fromValue = glm::mix(before, after, from.share);
				const double  toValue = glm::mix(before, after, to.share);
				if (from.stands.raise <= 0.0 && to.stands.raise <= 0.0 && std::min(fromValue, toValue) < 1.0) {
					const glm::dvec2 fromOver = from.stands.ground + part.outward * (kFootOverMm * (1.0 - fromValue));
					const glm::dvec2 toOver = to.stands.ground + part.outward * (kFootOverMm * (1.0 - toValue));
					appendTriangle(from.stands.ground, static_cast<float>(fromValue), to.stands.ground, static_cast<float>(toValue), toOver, static_cast<float>(toValue), out);
					appendTriangle(from.stands.ground, static_cast<float>(fromValue), toOver, static_cast<float>(toValue), fromOver, static_cast<float>(fromValue), out);
				}
			}
		}
		for (const Part& part : tops) {
			appendPart(part, topsOf[part.wall].darkness[part.station - 1], topsOf[part.wall].darkness[part.station]);
		}
	}

	std::uint32_t followedCorner(const vision::SightBody& body, std::uint32_t buildCorner, int litTurn, glm::dvec2 eyeMm) {
		const std::size_t count = body.edges.size();
		std::uint32_t corner = buildCorner;
		std::uint32_t came = buildCorner;
		for (std::size_t step = 0; step < count; ++step) {
			const glm::dvec2 vertex = toDouble(body.edges[corner].a);
			const glm::dvec2 next = toDouble(body.edges[corner].b);
			const glm::dvec2 previous = toDouble(body.edges[body.previousEdge[corner]].a);
			const auto		 side = [&](glm::dvec2 neighbour) {
				  const double turn = crossOf(vertex - eyeMm, neighbour - eyeMm);
				  return turn > 0.0 ? 1 : (turn < 0.0 ? -1 : 0);
			};
			const bool nextLit = side(next) == litTurn;
			const bool previousLit = side(previous) == litTurn;
			if (!nextLit && !previousLit) {
				return corner;
			}
			const std::uint32_t after = vision::nextEdgeOf(body, corner);
			std::uint32_t		onward = corner;
			if (nextLit && after != came) {
				onward = after;
			} else if (previousLit && body.previousEdge[corner] != came) {
				onward = body.previousEdge[corner];
			} else {
				return corner;
			}
			came = corner;
			corner = onward;
		}
		return buildCorner;
	}

} // namespace worldview
