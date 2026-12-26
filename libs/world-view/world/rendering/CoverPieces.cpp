#include "CoverPieces.h"

#include <predicates/Predicates.h>

#include <glm/common.hpp>
#include <glm/geometric.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <map>
#include <numbers>

namespace worldview {

	namespace {

		constexpr double kDegree = std::numbers::pi / 180.0;
		// The band's far arc is drawn in steps no wider than this, so its chords stay well past the far reach.
		constexpr double kBandArcStep = 30.0 * kDegree;

		glm::dvec2 toDouble(const geometry::Vec2i64& point) {
			return {static_cast<double>(point.x), static_cast<double>(point.y)};
		}

		double crossOf(glm::dvec2 first, glm::dvec2 second) {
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

		// Two footprints this near meet: their corners are rounded to the millimetre.
		constexpr double kWallsMeetMm = 20.0;

		// Two corners of a footprint this near are one, rounded twice.
		constexpr double kOneCornerMm = 3.0;

		// How far a lit side runs over the lit ground at its foot: their edges are rounded to the millimetre apart.
		constexpr double kFootOverMm = 2.0;

		// How far on along itself a wall runs over the next it joins, whose edge is rounded apart from its own.
		constexpr double kJoinOverMm = 6.0;

		// What a side runs over at its foot: nothing where it is dark.
		std::array<glm::dvec2, 4> overFoot(glm::dvec2 from, glm::dvec2 to, glm::dvec2 outward, double fromValue, double toValue) {
			return {from, to, to + outward * (kFootOverMm * (1.0 - toValue)), from + outward * (kFootOverMm * (1.0 - fromValue))};
		}

		glm::dvec2 whereLinesMeet(glm::dvec2 first, glm::dvec2 firstAlong, glm::dvec2 second, glm::dvec2 secondAlong) {
			const double facing = crossOf(firstAlong, secondAlong);
			return std::abs(facing) < 1e-6 ? second : first + firstAlong * (crossOf(second - first, secondAlong) / facing);
		}

		// Moves the end of a stretch of a wall, from the foot up, over the wall past it, on along the stretch and as far for all
		// its pieces, so that they keep the corners they share. Where the wall runs nearly up the screen that is hardly across
		// its end, and the foot moves straight across it too: only ground lies past that.
		void moveOverJoin(glm::dvec2& foot, glm::dvec2& top, glm::dvec2 beforeFoot) {
			const glm::dvec2 across = leftOf(glm::normalize(top - foot));
			const glm::dvec2 along = glm::normalize(foot - beforeFoot) * kJoinOverMm;
			const double	 facing = glm::dot(along, across);
			foot += along + across * std::copysign(std::max(kFootOverMm - std::abs(facing), 0.0), facing);
			top += along;
		}

		// Four corners of a wall's drawn side or top, and how near the viewer the stretch of wall it is of stands.
		struct WallQuad {
			double					  nearness = 0.0;
			std::array<glm::dvec2, 4> corners{};
			std::array<double, 4>	  values{};
		};

	} // namespace

	std::vector<cedar::TessellatedMesh> valueMeshes(std::span<const ValueTriangle> pieces, glm::dvec2 anchorMm) {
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
					const glm::dvec2 metres = (pieces[piece].points[corner] - anchorMm) / 1000.0;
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

	void appendShadowBand(const ShadowBand& band, double farMm, std::vector<ValueTriangle>& out) {
		if (band.cornerDistance <= 0.0) {
			return;
		}
		const double turn = static_cast<double>(band.litTurn);
		// The band: a fan at the apex from its lit line round through the ray to its shadow line, its arc's
		// chords held past `farMm`.
		const double litEdge = turn * band.litAngle;
		const double shadowEdge = -turn * band.shadowAngle;
		const double sweep = litEdge - shadowEdge;
		const auto	 arcSteps = std::max(1, static_cast<int>(std::ceil(std::abs(sweep) / kBandArcStep)));
		const double arcReach = farMm / std::cos(std::abs(sweep) / static_cast<double>(arcSteps) / 2.0);
		glm::dvec2	 previous = band.apex + arcReach * turned(band.ray, litEdge);
		for (int step = 1; step <= arcSteps; ++step) {
			const glm::dvec2 next =
				band.apex + arcReach * turned(band.ray, litEdge - sweep * static_cast<double>(step) / static_cast<double>(arcSteps));
			appendTriangle(band.apex, 1.0F, previous, 1.0F, next, 1.0F, out);
			previous = next;
		}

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
		for (const ShadowBand& band : bands) {
			const glm::dvec2 offset = point - band.apex;
			const double	 onward = glm::dot(offset, band.ray);
			// Short of its corner a band only covers what his walk uncovers of the body that casts it.
			if (band.cornerDistance <= 0.0 || onward <= 0.0) {
				continue;
			}
			const double angle = static_cast<double>(band.litTurn) * std::atan2(crossOf(band.ray, offset), onward);
			if (angle < -band.shadowAngle || angle >= band.litAngle + band.finAngle) {
				continue;
			}
			darkness = std::max(darkness, angle <= band.litAngle ? 1.0 : 1.0 - (angle - band.litAngle) / band.finAngle);
		}
		return darkness;
	}

	double WallReading::hiddenFrom(glm::dvec2 eye) const {
		const double behind = glm::dot(ground - eye, outward) - offMm;
		return std::clamp((behind - thicknessMm) / kWallTurnedMm, 0.0, 1.0);
	}

	glm::dvec2 StandingWalls::Side::along() const {
		return glm::normalize(to - from);
	}

	double StandingWalls::Wall::alongOf(glm::dvec2 point) const {
		return glm::dot(point, axis);
	}

	glm::dvec2 StandingWalls::Wall::place(double along, double across) const {
		return axis * along + leftOf(axis) * across;
	}

	bool StandingWalls::Wall::isAcross(const Side& side) const {
		// Over the thickness of a wall the rounding of its corners to the millimetre turns its end by up to 0.02.
		return std::abs(glm::dot(side.along(), axis)) < 0.05;
	}

	StandingWalls::StandingWalls(std::span<const SeenWall> seen)
		: walls(seen.size()) {
		for (std::size_t index = 0; index < seen.size(); ++index) {
			const geometry::Ring& ring = seen[index].footprint;
			double				  turn = 0.0;
			for (std::size_t corner = 0; corner < ring.size(); ++corner) {
				turn += crossOf(toDouble(ring[corner]) - toDouble(ring[0]), toDouble(ring[(corner + 1) % ring.size()]) - toDouble(ring[0]));
			}
			for (std::size_t corner = 0; corner < ring.size(); ++corner) {
				Side side{.from = toDouble(ring[corner]), .to = toDouble(ring[(corner + 1) % ring.size()])};
				if (glm::distance(side.from, side.to) <= kOneCornerMm) {
					continue;
				}
				side.outward = leftOf(side.along()) * (turn > 0.0 ? -1.0 : 1.0);
				walls[index].sides.push_back(side);
			}
			if (walls[index].sides.size() < 3) {
				walls[index].sides.clear();
			}
		}
		std::vector<std::pair<glm::dvec2, glm::dvec2>> boxes;
		for (const Wall& wall : walls) {
			auto& [low, high] = boxes.emplace_back(glm::dvec2(std::numeric_limits<double>::max()), glm::dvec2(std::numeric_limits<double>::lowest()));
			for (const Side& side : wall.sides) {
				low = glm::min(low, side.from);
				high = glm::max(high, side.from);
			}
		}
		constexpr double kNearMm = kWallGroundMm + 2.0 * kWallGroundClearMm;
		for (std::size_t index = 0; index < walls.size(); ++index) {
			const auto& [low, high] = boxes[index];
			for (std::size_t other = 0; other < walls.size(); ++other) {
				if (other != index && boxes[other].first.x <= high.x + kNearMm && boxes[other].second.x >= low.x - kNearMm &&
					boxes[other].first.y <= high.y + kNearMm && boxes[other].second.y >= low.y - kNearMm) {
					walls[index].nearby.push_back(other);
				}
			}
			for (Side& side : walls[index].sides) {
				const glm::dvec2 at = side.middle();
				for (const std::size_t other : walls[index].nearby) {
					if (std::ranges::any_of(walls[other].sides, [&](const Side& near) {
							// Against it, not beside its end: a junction can have a side of its own no longer than that.
							const double onward = glm::dot(at - near.from, near.along());
							return glm::dot(side.outward, near.outward) < -0.9 && onward > 0.0 && onward < glm::distance(near.from, near.to) &&
								   std::abs(glm::dot(at - near.from, near.outward)) <= kWallsMeetMm;
						})) {
						side.against = other;
						joints.push_back({.first = index, .second = other, .at = at});
					}
				}
			}
		}
		for (Wall& wall : walls) {
			if (!wall.sides.empty()) {
				shape(wall);
			}
		}
		for (std::size_t index = 0; index < walls.size(); ++index) {
			walls[index].firstReading = allReadings.size();
			if (!walls[index].sides.empty()) {
				measure(walls[index], seen[index].openings);
			}
			walls[index].lastReading = allReadings.size();
		}
	}

	void StandingWalls::measureSteps(Wall& wall) {
		for (const Side& end : wall.sides) {
			if (!end.joined() || !walls[end.against].isBand) {
				continue;
			}
			const Wall& other = walls[end.against];
			const auto	facing = std::ranges::min_element(other.sides, {}, [&end](const Side& side) { return glm::dot(side.outward, end.outward); });
			Step step{
				.atHigh = glm::dot(end.outward, wall.axis) > 0.0,
				.against = end.against,
				.across = {glm::dot(facing->from, leftOf(wall.axis)), glm::dot(facing->to, leftOf(wall.axis))}
			};
			std::ranges::sort(step.across);
			const double along = step.atHigh ? wall.high.x : wall.low.x;
			const std::array outer{wall.low.y, wall.high.y};
			for (const std::size_t side : {std::size_t{0}, std::size_t{1}}) {
				const double out = std::abs(outer[side] - step.across[side]);
				if ((side == 0) == (outer[side] < step.across[side]) && out > kOneCornerMm) {
					step.readings[side] = readBeside(wall, wall.place(along, (outer[side] + step.across[side]) * 0.5), end.outward, -out * 0.5, out * 0.5);
				}
			}
			if (step.readings != std::array{kNoReading, kNoReading}) {
				wall.steps.push_back(step);
			}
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
				for (const Side& side : walls[other].sides) {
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

	void StandingWalls::shape(Wall& wall) {
		wall.axis = std::ranges::max_element(wall.sides, {}, [](const Side& side) { return glm::length(side.to - side.from); })->along();
		// A junction runs the way of the wall that goes on through it.
		const auto joinedAcross = std::ranges::count_if(wall.sides, [&](const Side& side) { return side.joined() && wall.isAcross(side); });
		if (std::ranges::count_if(wall.sides, &Side::joined) > 2 * joinedAcross) {
			wall.axis = leftOf(wall.axis);
		}
		wall.low = wall.high = {glm::dot(wall.sides[0].from, wall.axis), glm::dot(wall.sides[0].from, leftOf(wall.axis))};
		for (const Side& side : wall.sides) {
			const glm::dvec2 corner{glm::dot(side.from, wall.axis), glm::dot(side.from, leftOf(wall.axis))};
			wall.low = glm::min(wall.low, corner);
			wall.high = glm::max(wall.high, corner);
		}
		wall.isBand = wall.sides.size() == 4 && std::ranges::all_of(wall.sides, [&](const Side& side) { return !side.joined() || wall.isAcross(side); });
	}

	void StandingWalls::measure(Wall& wall, std::span<const WallOpening> openings) {
		if (wall.isBand) {
			measureSteps(wall);
		}

		for (Side& side : wall.sides) {
			if (!side.joined() && (!wall.isBand || wall.isAcross(side))) {
				const double half = glm::distance(side.from, side.to) * 0.5;
				side.reading = readBeside(wall, side.middle(), side.outward, -half, half);
			}
		}

		// A stretch ends where a door or window does.
		std::vector<double> ends{wall.low.x, wall.high.x};
		if (wall.isBand) {
			for (const WallOpening& opening : openings) {
				const auto [from, to] = std::minmax(wall.alongOf(opening.from), wall.alongOf(opening.to));
				const OpeningAlong cut{.from = std::max(from, wall.low.x), .to = std::min(to, wall.high.x), .sill = opening.sill, .head = opening.head};
				if (cut.to - cut.from > kWallsMeetMm) {
					wall.openings.push_back(cut);
					ends.push_back(cut.from);
					ends.push_back(cut.to);
				}
			}
			std::ranges::sort(ends);
		}
		const auto addStation = [&](double along) {
			Station station{.along = along};
			if (wall.isBand) {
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

	void StandingWalls::append(std::span<const double> darkness, glm::dvec2 lift, double taperFraction, std::vector<ValueTriangle>& out) const {
		std::vector<Tops> tops;
		tops.reserve(walls.size());
		for (const Wall& wall : walls) {
			Tops& top = tops.emplace_back(Tops{.wall = wall, .darkness = std::vector<double>(wall.stations.size(), 1.0)});
			for (std::size_t index = 0; wall.isBand && index < wall.stations.size(); ++index) {
				const auto& [low, high] = wall.stations[index].readings;
				top.darkness[index] = std::min(darkness[low], darkness[high]);
			}
			for (const Side& side : wall.sides) {
				if (side.reading != kNoReading) {
					top.lightFrom(wall.alongOf(side.from), wall.alongOf(side.to), darkness[side.reading]);
				}
			}
			for (const Step& step : wall.steps) {
				const double along = step.atHigh ? wall.high.x : wall.low.x;
				for (const std::size_t reading : step.readings) {
					if (reading != kNoReading) {
						top.lightFrom(along, along, darkness[reading]);
					}
				}
			}
		}
		// Light runs on from a wall through its junction into the next wall.
		constexpr int kWallsInAFade = 3;
		for (int pass = 0; pass < kWallsInAFade; ++pass) {
			for (const Joint& joint : joints) {
				const double first = walls[joint.first].alongOf(joint.at);
				const double second = walls[joint.second].alongOf(joint.at);
				const double value = std::min(tops[joint.first].at(first), tops[joint.second].at(second));
				tops[joint.first].lightFrom(first, first, value);
				tops[joint.second].lightFrom(second, second, value);
			}
		}

		thread_local std::vector<WallQuad> quads;
		quads.clear();
		const auto			  appendQuad = [&](glm::dvec2 stands, const std::array<glm::dvec2, 4>& corners, const std::array<double, 4>& values) {
			   quads.push_back({.nearness = -glm::dot(stands, lift), .corners = corners, .values = values});
		};
		const auto appendSide = [&](glm::dvec2 stands, const std::array<glm::dvec2, 4>& corners, glm::dvec2 outward, double value) {
			appendQuad(stands, corners, {value, value, value, value});
			if (value < 1.0) {
				appendQuad(stands, overFoot(corners[0], corners[1], outward, value, value), {value, value, value, value});
			}
		};
		// A side, its foot and then its top, shows where its top is drawn inward of its foot.
		const auto shows = [](const std::array<glm::dvec2, 4>& corners, glm::dvec2 outward) {
			return glm::dot(corners[3] - corners[0], outward) < 0.0;
		};
		// The end of a band's long side past the end of its foot: up to the end of its own top and to where that meets the next.
		const auto appendFaceEnd = [&](const Wall& band, glm::dvec2 stands, glm::dvec2 foot, glm::dvec2 ownTop, glm::dvec2 meet) {
			const double   along = band.alongOf(foot);
			const Station& end = std::abs(along - band.low.x) < std::abs(along - band.high.x) ? band.stations.front() : band.stations.back();
			const double   across = glm::dot(foot, leftOf(band.axis));
			const auto	   side = static_cast<std::size_t>(std::abs(across - band.high.y) < std::abs(across - band.low.y));
			const std::array corners{foot, foot, meet + lift, ownTop + lift};
			if (shows(corners, leftOf(band.axis) * (side == 0 ? -1.0 : 1.0))) {
				const double value = darkness[end.readings[side]];
				appendQuad(stands, corners, {value, value, value, value});
			}
		};
		for (std::size_t index = 0; index < walls.size(); ++index) {
			const Wall& wall = walls[index];
			if (wall.sides.empty()) {
				continue;
			}
			if (wall.isBand) {
				const double lean = taperFraction * wall.thickness();
				bool		 startJoined = false;
				bool		 endJoined = false;
				for (const Side& side : wall.sides) {
					if (side.joined()) {
						(glm::dot(side.outward, wall.axis) < 0.0 ? startJoined : endJoined) = true;
					}
				}
				// Where it stands out past a thinner wall its end leans in as its sides do.
				double startLean = 0.0;
				double endLean = 0.0;
				for (const Step& step : wall.steps) {
					const std::size_t last = wall.stations.size() - 1;
					const double	  room = step.atHigh ? wall.stations[last].along - wall.stations[last - 1].along : wall.stations[1].along - wall.stations[0].along;
					(step.atHigh ? endJoined : startJoined) = false;
					(step.atHigh ? endLean : startLean) = std::min(lean, room * 0.5);
				}
				const std::array sideAcross{wall.low.y, wall.high.y};
				const std::array topAcross{wall.low.y + lean, wall.high.y - lean};
				const auto		 top = [&](double along, std::size_t side) {
					  return wall.place(along, topAcross[side]) + lift;
				};
				const double middleAcross = (wall.low.y + wall.high.y) * 0.5;
				for (std::size_t next = 1; next < wall.stations.size(); ++next) {
					const Station&	 from = wall.stations[next - 1];
					const Station&	 to = wall.stations[next];
					const double	 middleAlong = (from.along + to.along) * 0.5;
					const glm::dvec2 stands = wall.place(middleAlong, middleAcross);
					const double	 topStart = from.along + (next == 1 ? startLean : 0.0);
					const double	 topEnd = to.along - (next + 1 == wall.stations.size() ? endLean : 0.0);
					const double	 topFrom = tops[index].darkness[next - 1];
					const double	 topTo = tops[index].darkness[next];
					// From start to end and back again; what is drawn of it.
					const auto appendStretch = [&](std::array<glm::dvec2, 4> part, double fromValue, double toValue) {
						if (startJoined && next == 1) {
							moveOverJoin(part[0], part[3], part[1]);
						}
						if (endJoined && next + 1 == wall.stations.size()) {
							moveOverJoin(part[1], part[2], part[0]);
						}
						appendQuad(stands, part, {fromValue, toValue, toValue, fromValue});
						return part;
					};
					appendStretch({top(topStart, 0), top(topEnd, 0), top(topEnd, 1), top(topStart, 1)}, topFrom, topTo);
					const auto opening = std::ranges::find_if(wall.openings, [middleAlong](const OpeningAlong& cut) {
						return middleAlong > cut.from && middleAlong < cut.to;
					});
					for (const std::size_t side : {std::size_t{0}, std::size_t{1}}) {
						const glm::dvec2 outward = leftOf(wall.axis) * (side == 0 ? -1.0 : 1.0);
						const std::array corners{
							wall.place(from.along, sideAcross[side]), wall.place(to.along, sideAcross[side]), top(topEnd, side), top(topStart, side)
						};
						if (!shows(corners, outward)) {
							continue;
						}
						const auto between = [&](double low, double high, double fromValue, double toValue) {
							if (high <= low) {
								return;
							}
							const std::array<glm::dvec2, 4> part = appendStretch(
								{glm::mix(corners[0], corners[3], low), glm::mix(corners[1], corners[2], low), glm::mix(corners[1], corners[2], high),
								 glm::mix(corners[0], corners[3], high)},
								fromValue,
								toValue
							);
							if (low <= 0.0 && std::min(fromValue, toValue) < 1.0) {
								appendQuad(stands, overFoot(part[0], part[1], outward, fromValue, toValue), {fromValue, toValue, toValue, fromValue});
							}
						};
						const double fromValue = darkness[from.readings[side]];
						const double toValue = darkness[to.readings[side]];
						if (opening == wall.openings.end()) {
							between(0.0, 1.0, fromValue, toValue);
							continue;
						}
						between(0.0, opening->sill, fromValue, toValue);
						between(
							opening->sill,
							opening->head,
							std::min(darkness[from.readings[0]], darkness[from.readings[1]]),
							std::min(darkness[to.readings[0]], darkness[to.readings[1]])
						);
						between(opening->head, 1.0, fromValue, toValue);
					}
				}
				for (const Step& step : wall.steps) {
					const Wall&		 thinner = walls[step.against];
					const double	 onward = step.atHigh ? 1.0 : -1.0;
					const double	 foot = step.atHigh ? wall.high.x : wall.low.x;
					const double	 back = foot - onward * (step.atHigh ? endLean : startLean);
					const double	 value = step.atHigh ? tops[index].darkness.back() : tops[index].darkness.front();
					const double	 thinnerLean = taperFraction * thinner.thickness();
					const std::array across{step.across[0] + thinnerLean, step.across[1] - thinnerLean};
					const glm::dvec2 stands = wall.place(foot, middleAcross);
					const double	 over = foot + onward * kJoinOverMm;
					// The thinner wall's top runs on into it to where its own begins.
					appendQuad(
						stands,
						{wall.place(back, across[0]) + lift, wall.place(over, across[0]) + lift, wall.place(over, across[1]) + lift, wall.place(back, across[1]) + lift},
						{value, value, value, value}
					);
					for (const std::size_t side : {std::size_t{0}, std::size_t{1}}) {
						if (step.readings[side] == kNoReading) {
							continue;
						}
						const glm::dvec2 inner = wall.place(foot, step.across[side]);
						const std::array corners{wall.place(foot, sideAcross[side]), inner, wall.place(back, across[side]) + lift, top(back, side)};
						if (shows(corners, wall.axis * onward)) {
							appendSide(stands, corners, wall.axis * onward, darkness[step.readings[side]]);
						}
						appendFaceEnd(thinner, stands, inner, wall.place(foot, across[side]), wall.place(back, across[side]));
					}
				}
				for (const Side& side : wall.sides) {
					if (side.reading == kNoReading) {
						continue;
					}
					const double	 along = wall.alongOf(side.middle());
					const std::array corners{wall.place(along, sideAcross[0]), wall.place(along, sideAcross[1]), top(along, 1), top(along, 0)};
					if (shows(corners, side.outward)) {
						const double value = darkness[side.reading];
						appendSide(side.middle(), corners, side.outward, value);
					}
				}
				continue;
			}

			// A junction's side leans in by the taper of the wall whose side it goes on from, or else of the thickest it joins,
			// and the inner corner between two walls goes in by each one's own.
			double thickest = 0.0;
			for (const Side& side : wall.sides) {
				if (side.joined() && walls[side.against].isBand) {
					thickest = std::max(thickest, taperFraction * walls[side.against].thickness());
				}
			}
			const auto taperOf = [&](std::size_t other) {
				return walls[other].isBand ? taperFraction * walls[other].thickness() : thickest;
			};
			const auto leanOf = [&](const Side& side) {
				for (const Side& end : wall.sides) {
					if (!end.joined() || !walls[end.against].isBand) {
						continue;
					}
					const Wall&		 band = walls[end.against];
					const glm::dvec2 across = leftOf(band.axis);
					for (const double face : {band.low.y, band.high.y}) {
						if (std::abs(glm::dot(side.from, across) - face) <= kOneCornerMm && std::abs(glm::dot(side.to, across) - face) <= kOneCornerMm) {
							return taperOf(end.against);
						}
					}
				}
				return thickest;
			};
			const glm::dvec2		middle = wall.middle();
			const std::size_t		count = wall.sides.size();
			std::vector<glm::dvec2> cap;
			std::vector<glm::dvec2> starts(count); // of each side's top
			std::vector<glm::dvec2> ends(count);
			for (std::size_t corner = 0; corner < count; ++corner) {
				const std::size_t before = (corner + count - 1) % count;
				const Side&		  arriving = wall.sides[before];
				const Side&		  leaving = wall.sides[corner];
				const auto		  inward = [&](const Side& side) {
					   return side.from - side.outward * leanOf(side);
				};
				const bool		 inner = arriving.joined() && leaving.joined();
				if (inner) {
					// Each wall's top lies in from its foot along its own end, and runs on square to that.
					const glm::dvec2 onArriving = leaving.from - arriving.along() * taperOf(arriving.against);
					const glm::dvec2 onLeaving = leaving.from + leaving.along() * taperOf(leaving.against);
					const glm::dvec2 meet = whereLinesMeet(onArriving, arriving.outward, onLeaving, leaving.outward);
					cap.push_back(onArriving);
					cap.push_back(meet);
					cap.push_back(onLeaving);
					// The faces of the two walls there run on past their ends to the line they meet in.
					for (const auto& [end, ownTop] : {std::pair{&arriving, onArriving}, std::pair{&leaving, onLeaving}}) {
						if (walls[end->against].isBand) {
							appendFaceEnd(walls[end->against], middle, leaving.from, ownTop, meet);
						}
					}
				} else if (!arriving.joined() && !leaving.joined()) {
					const glm::dvec2 meet = whereLinesMeet(inward(arriving), arriving.along(), inward(leaving), leaving.along());
					ends[before] = starts[corner] = meet;
					cap.push_back(meet);
				} else {
					// The wall's own top ends in from the corner by its own taper. A side that leans in by another's meets that
					// wall's side short of its end, where the wall's face then runs on to it.
					const Side&		 end = arriving.joined() ? arriving : leaving;
					const Side&		 side = arriving.joined() ? leaving : arriving;
					const glm::dvec2 across = arriving.joined() ? -arriving.along() : leaving.along();
					const glm::dvec2 ownTop = leaving.from + across * taperOf(end.against);
					const glm::dvec2 meet = whereLinesMeet(ownTop, end.outward, inward(side), side.along());
					const double	 into = -glm::dot(meet - ownTop, end.outward);
					const bool		 meetsShort = into > 0.0 && into < glm::distance(side.from, side.to);
					cap.push_back(ownTop);
					if (meetsShort) {
						cap.insert(arriving.joined() ? cap.end() : cap.end() - 1, meet);
						if (walls[end.against].isBand) {
							appendFaceEnd(walls[end.against], middle, leaving.from, ownTop, meet);
						}
					}
					(arriving.joined() ? starts[corner] : ends[before]) = meetsShort ? meet : ownTop;
				}
			}
			const auto topAt = [&](glm::dvec2 point) {
				  return tops[index].at(wall.alongOf(point));
			};
			for (std::size_t corner = 0; corner < cap.size(); ++corner) {
				const glm::dvec2 from = cap[corner];
				const glm::dvec2 to = cap[(corner + 1) % cap.size()];
				const double	 atMiddle = topAt(middle);
				appendQuad(middle, {middle + lift, from + lift, to + lift, middle + lift}, {atMiddle, topAt(from), topAt(to), atMiddle});
			}
			for (std::size_t corner = 0; corner < count; ++corner) {
				const Side& side = wall.sides[corner];
				if (side.reading == kNoReading) {
					continue;
				}
				const std::array corners{side.from, side.to, ends[corner] + lift, starts[corner] + lift};
				if (shows(corners, side.outward)) {
					const double value = darkness[side.reading];
					appendSide(middle, corners, side.outward, value);
				}
			}
		}

		std::ranges::stable_sort(quads, {}, &WallQuad::nearness);
		for (const auto& [nearness, corners, values] : quads) {
			const auto value = [&values](std::size_t corner) {
				return static_cast<float>(values[corner]);
			};
			appendTriangle(corners[0], value(0), corners[1], value(1), corners[2], value(2), out);
			if (corners[3] != corners[0]) {
				appendTriangle(corners[0], value(0), corners[2], value(2), corners[3], value(3), out);
			}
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
