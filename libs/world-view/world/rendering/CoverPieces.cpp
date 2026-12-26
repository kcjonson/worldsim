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

		// A side of a footprint.
		struct WallSide {
			glm::dvec2 from{0.0};
			glm::dvec2 to{0.0};
			glm::dvec2 outward{0.0};
			bool	   joined = false;
			double	   darkness = 1.0; // of the ground beside its middle

			[[nodiscard]] glm::dvec2 middle() const { return (from + to) * 0.5; }
			[[nodiscard]] glm::dvec2 along() const { return glm::normalize(to - from); }
		};

		// A convex footprint and how dark it is drawn, measured along its axis.
		struct StandingWall {
			struct Station {
				double				  along = 0.0;
				std::array<double, 2> sideDarkness{}; // of the sides at `low` and `high`
				double				  topDarkness = 1.0;
			};
			std::vector<WallSide> sides;
			glm::dvec2			  axis{1.0, 0.0};
			glm::dvec2			  low{0.0}; // along the axis and across it
			glm::dvec2			  high{0.0};
			// A band, joined at its ends alone, or a junction.
			bool				 isBand = false;
			std::vector<Station> stations;

			[[nodiscard]] double	 alongOf(glm::dvec2 point) const { return glm::dot(point, axis); }
			[[nodiscard]] glm::dvec2 place(double along, double across) const { return axis * along + leftOf(axis) * across; }
			[[nodiscard]] bool		 isAcross(const WallSide& side) const { return std::abs(glm::dot(side.along(), axis)) < 0.01; }
			[[nodiscard]] double	 topAt(double along) const {
				for (std::size_t next = 1; next < stations.size(); ++next) {
					if (along <= stations[next].along) {
						const Station& before = stations[next - 1];
						const double   share = std::clamp((along - before.along) / (stations[next].along - before.along), 0.0, 1.0);
						return before.topDarkness + share * (stations[next].topDarkness - before.topDarkness);
					}
				}
				return stations.back().topDarkness;
			}
			// The top no darker than `darkness` between `first` and `last`, fading away from there.
			void lightTopFrom(double first, double last, double darkness) {
				for (Station& station : stations) {
					const double off = std::abs(station.along - std::clamp(station.along, std::min(first, last), std::max(first, last)));
					station.topDarkness = std::min(station.topDarkness, darkness + off / kWallTopFadeMm);
				}
			}
			void lightTopAt(glm::dvec2 point, double darkness) { lightTopFrom(alongOf(point), alongOf(point), darkness); }
		};

		glm::dvec2 whereLinesMeet(glm::dvec2 first, glm::dvec2 firstAlong, glm::dvec2 second, glm::dvec2 secondAlong) {
			const double facing = crossOf(firstAlong, secondAlong);
			return std::abs(facing) < 1e-6 ? second : first + firstAlong * (crossOf(second - first, secondAlong) / facing);
		}

		void appendQuad(const std::array<glm::dvec2, 4>& corners, const std::array<double, 4>& values, std::vector<ValueTriangle>& out) {
			if (std::ranges::all_of(values, [](double value) { return value >= 1.0; })) {
				return;
			}
			const auto value = [&values](std::size_t corner) {
				return static_cast<float>(values[corner]);
			};
			appendTriangle(corners[0], value(0), corners[1], value(1), corners[2], value(2), out);
			appendTriangle(corners[0], value(0), corners[2], value(2), corners[3], value(3), out);
		}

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

	void appendSeenWalls(
		std::span<const geometry::Ring> footprints, const DrawnGround& ground, glm::dvec2 lift, double taperFraction, std::vector<ValueTriangle>& out
	) {
		std::vector<StandingWall> walls(footprints.size());
		for (std::size_t index = 0; index < footprints.size(); ++index) {
			const geometry::Ring& ring = footprints[index];
			glm::dvec2			  middle{0.0};
			for (const geometry::Vec2i64& corner : ring) {
				middle += toDouble(corner) / static_cast<double>(ring.size());
			}
			for (std::size_t corner = 0; corner < ring.size(); ++corner) {
				WallSide side{.from = toDouble(ring[corner]), .to = toDouble(ring[(corner + 1) % ring.size()])};
				if (side.from == side.to) {
					continue;
				}
				side.outward = leftOf(side.along());
				if (glm::dot(side.middle() - middle, side.outward) < 0.0) {
					side.outward = -side.outward;
				}
				walls[index].sides.push_back(side);
			}
			if (walls[index].sides.size() < 3) {
				walls[index].sides.clear();
			}
		}

		struct Joint {
			std::size_t first = 0;
			std::size_t second = 0;
			glm::dvec2	at{0.0};
		};
		std::vector<Joint> joints;
		for (std::size_t index = 0; index < walls.size(); ++index) {
			for (WallSide& side : walls[index].sides) {
				const glm::dvec2 at = side.middle();
				for (std::size_t other = 0; other < walls.size(); ++other) {
					if (other != index && std::ranges::any_of(walls[other].sides, [at](const WallSide& near) {
							return distanceToSegment(at, near.from, near.to) <= kWallsMeetMm;
						})) {
						side.joined = true;
						joints.push_back({.first = index, .second = other, .at = at});
					}
				}
				if (!side.joined) {
					side.darkness = ground.darknessAt(at + side.outward * kWallGroundMm);
				}
			}
		}

		for (StandingWall& wall : walls) {
			if (wall.sides.empty()) {
				continue;
			}
			wall.axis = std::ranges::max_element(wall.sides, {}, [](const WallSide& side) { return glm::length(side.to - side.from); })->along();
			// A junction runs the way of the wall that goes on through it.
			const auto joinedAcross = std::ranges::count_if(wall.sides, [&](const WallSide& side) { return side.joined && wall.isAcross(side); });
			if (std::ranges::count(wall.sides, true, &WallSide::joined) > 2 * joinedAcross) {
				wall.axis = leftOf(wall.axis);
			}
			wall.low = wall.high = {glm::dot(wall.sides[0].from, wall.axis), glm::dot(wall.sides[0].from, leftOf(wall.axis))};
			for (const WallSide& side : wall.sides) {
				const glm::dvec2 corner{glm::dot(side.from, wall.axis), glm::dot(side.from, leftOf(wall.axis))};
				wall.low = glm::min(wall.low, corner);
				wall.high = glm::max(wall.high, corner);
			}
			wall.isBand = wall.sides.size() == 4 &&
						  std::ranges::all_of(wall.sides, [&](const WallSide& side) { return !side.joined || wall.isAcross(side); });

			const double length = wall.high.x - wall.low.x;
			const auto	 stretches = static_cast<int>(std::max(1.0, std::ceil(length / kWallStretchMm)));
			for (int stretch = 0; stretch <= stretches; ++stretch) {
				StandingWall::Station station{.along = wall.low.x + length * static_cast<double>(stretch) / static_cast<double>(stretches)};
				if (wall.isBand) {
					station.sideDarkness = {
						ground.darknessAt(wall.place(station.along, wall.low.y - kWallGroundMm)),
						ground.darknessAt(wall.place(station.along, wall.high.y + kWallGroundMm))
					};
					station.topDarkness = std::min(station.sideDarkness[0], station.sideDarkness[1]);
				}
				wall.stations.push_back(station);
			}
			for (const WallSide& side : wall.sides) {
				if (!side.joined && (!wall.isBand || wall.isAcross(side))) {
					wall.lightTopFrom(wall.alongOf(side.from), wall.alongOf(side.to), side.darkness);
				}
			}
		}

		// Light runs on from a wall through its junction into the next wall.
		constexpr int kWallsInAFade = 3;
		for (int pass = 0; pass < kWallsInAFade; ++pass) {
			for (const Joint& joint : joints) {
				StandingWall& first = walls[joint.first];
				StandingWall& second = walls[joint.second];
				const double  darkness = std::min(first.topAt(first.alongOf(joint.at)), second.topAt(second.alongOf(joint.at)));
				first.lightTopAt(joint.at, darkness);
				second.lightTopAt(joint.at, darkness);
			}
		}

		// A side shows where its top is drawn inward of its foot.
		const auto appendSide = [&](glm::dvec2 outward, const std::array<glm::dvec2, 4>& corners, double from, double to) {
			if (glm::dot(corners[3] - corners[0], outward) < 0.0) {
				appendQuad(corners, {from, to, to, from}, out);
			}
		};
		for (std::size_t index = 0; index < walls.size(); ++index) {
			const StandingWall& wall = walls[index];
			if (wall.isBand) {
				const double lean = taperFraction * (wall.high.y - wall.low.y);
				double		 topStart = wall.low.x;
				double		 topEnd = wall.high.x;
				for (const WallSide& side : wall.sides) {
					if (wall.isAcross(side) && !side.joined) {
						(glm::dot(side.outward, wall.axis) < 0.0 ? topStart : topEnd) += glm::dot(side.outward, wall.axis) < 0.0 ? lean : -lean;
					}
				}
				const std::array sideAcross{wall.low.y, wall.high.y};
				const std::array topAcross{wall.low.y + lean, wall.high.y - lean};
				const auto		 top = [&](double along, std::size_t side) {
					  return wall.place(std::clamp(along, topStart, topEnd), topAcross[side]) + lift;
				};
				for (std::size_t next = 1; next < wall.stations.size(); ++next) {
					const StandingWall::Station& from = wall.stations[next - 1];
					const StandingWall::Station& to = wall.stations[next];
					appendQuad(
						{top(from.along, 0), top(to.along, 0), top(to.along, 1), top(from.along, 1)},
						{from.topDarkness, to.topDarkness, to.topDarkness, from.topDarkness},
						out
					);
					for (const std::size_t side : {std::size_t{0}, std::size_t{1}}) {
						appendSide(
							leftOf(wall.axis) * (side == 0 ? -1.0 : 1.0),
							{wall.place(from.along, sideAcross[side]), wall.place(to.along, sideAcross[side]), top(to.along, side), top(from.along, side)},
							from.sideDarkness[side],
							to.sideDarkness[side]
						);
					}
				}
				for (const WallSide& side : wall.sides) {
					if (wall.isAcross(side) && !side.joined) {
						const double along = wall.alongOf(side.middle());
						appendSide(
							side.outward,
							{wall.place(along, sideAcross[0]), wall.place(along, sideAcross[1]), top(along, 1), top(along, 0)},
							side.darkness,
							side.darkness
						);
					}
				}
				continue;
			}
			if (wall.sides.empty()) {
				continue;
			}

			// A junction's sides lean in by the taper of the walls it joins, and the inner corner between two of them goes in
			// by both.
			double lean = 0.0;
			for (const Joint& joint : joints) {
				if (joint.first == index && walls[joint.second].isBand) {
					lean = std::max(lean, taperFraction * (walls[joint.second].high.y - walls[joint.second].low.y));
				}
			}
			const std::size_t		count = wall.sides.size();
			std::vector<glm::dvec2> cap;
			std::vector<glm::dvec2> starts(count); // of each side's top
			std::vector<glm::dvec2> ends(count);
			for (std::size_t corner = 0; corner < count; ++corner) {
				const std::size_t before = (corner + count - 1) % count;
				const WallSide&	  arriving = wall.sides[before];
				const WallSide&	  leaving = wall.sides[corner];
				const auto		  inward = [&](const WallSide& side) {
					   return side.from - side.outward * lean;
				};
				const bool		 inner = arriving.joined && leaving.joined;
				const glm::dvec2 meet = whereLinesMeet(
					arriving.joined && !inner ? arriving.from : inward(arriving),
					arriving.along(),
					leaving.joined && !inner ? leaving.from : inward(leaving),
					leaving.along()
				);
				ends[before] = starts[corner] = meet;
				if (inner) {
					cap.push_back(whereLinesMeet(arriving.from, arriving.along(), inward(leaving), leaving.along()));
					cap.push_back(meet);
					cap.push_back(whereLinesMeet(inward(arriving), arriving.along(), leaving.from, leaving.along()));
				} else {
					cap.push_back(meet);
				}
			}
			const glm::dvec2 middle = wall.place((wall.low.x + wall.high.x) * 0.5, (wall.low.y + wall.high.y) * 0.5);
			const auto		 topDarkness = [&](glm::dvec2 point) {
				  return wall.topAt(wall.alongOf(point));
			};
			const bool topIsLit = std::ranges::any_of(wall.stations, [](const StandingWall::Station& station) { return station.topDarkness < 1.0; });
			for (std::size_t corner = 0; topIsLit && corner < cap.size(); ++corner) {
				const glm::dvec2 from = cap[corner];
				const glm::dvec2 to = cap[(corner + 1) % cap.size()];
				appendTriangle(
					middle + lift,
					static_cast<float>(topDarkness(middle)),
					from + lift,
					static_cast<float>(topDarkness(from)),
					to + lift,
					static_cast<float>(topDarkness(to)),
					out
				);
			}
			for (std::size_t corner = 0; corner < count; ++corner) {
				const WallSide& side = wall.sides[corner];
				if (!side.joined) {
					appendSide(side.outward, {side.from, side.to, ends[corner] + lift, starts[corner] + lift}, side.darkness, side.darkness);
				}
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
