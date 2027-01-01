#include "WalkCheck.h"

#include <globe/Cutting.h>
#include <globe/Frame.h>
#include <nav/NavInputBuilder.h>
#include <nav/NavMesh.h>

#include <glm/geometric.hpp>
#include <glm/vec2.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <limits>
#include <optional>
#include <utility>

namespace prototype {

	using geometry::globe::Frame;
	using geometry::globe::KindMesh;
	using geometry::globe::Place;

	namespace {

		// Corners are rounded to millimetres, and each bend of a way with them.
		constexpr double kRoundingMeters = 0.01;

		double across(const glm::dvec2& one, const glm::dvec2& other) {
			return one.x * other.y - one.y * other.x;
		}

		double distanceTo(const glm::dvec2& from, const glm::dvec2& to, const glm::dvec2& spot) {
			const glm::dvec2 line = to - from;
			const double	 along = std::clamp(glm::dot(spot - from, line) / std::max(glm::dot(line, line), 1.0e-12), 0.0, 1.0);
			return glm::length(from + line * along - spot);
		}

		bool cross(const glm::dvec2& from, const glm::dvec2& to, const glm::dvec2& first, const glm::dvec2& second) {
			const double one = across(to - from, first - from);
			const double other = across(to - from, second - from);
			const double third = across(second - first, from - first);
			const double fourth = across(second - first, to - first);
			return one * other < 0.0 && third * fourth < 0.0;
		}

		double distanceTo(const glm::dvec2& from, const glm::dvec2& to, const std::array<glm::dvec2, 3>& triangle) {
			double least = std::numeric_limits<double>::infinity();
			bool   isInside = true;
			for (std::size_t at = 0; at < 3; ++at) {
				const glm::dvec2& corner = triangle[at];
				const glm::dvec2& next = triangle[(at + 1) % 3];
				if (cross(from, to, corner, next)) {
					return 0.0;
				}
				least = std::min({least, distanceTo(from, to, corner), distanceTo(corner, next, from), distanceTo(corner, next, to)});
				isInside = isInside && across(next - corner, from - corner) * across(triangle[(at + 2) % 3] - corner, next - corner) <= 0.0;
			}
			return isInside ? 0.0 : least;
		}

		double distanceTo(const glm::dvec2& from, const glm::dvec2& to, const std::vector<glm::dvec2>& ring) {
			double least = std::numeric_limits<double>::infinity();
			bool   isInside = false;
			for (std::size_t at = 0; at < ring.size(); ++at) {
				const glm::dvec2& corner = ring[at];
				const glm::dvec2& next = ring[(at + 1) % ring.size()];
				if (cross(from, to, corner, next)) {
					return 0.0;
				}
				least = std::min({least, distanceTo(from, to, corner), distanceTo(corner, next, from), distanceTo(corner, next, to)});
				if ((corner.y > from.y) != (next.y > from.y) &&
					corner.x + (next.x - corner.x) * (from.y - corner.y) / (next.y - corner.y) > from.x) {
					isInside = !isInside;
				}
			}
			return isInside ? 0.0 : least;
		}

		struct Side {
			glm::dvec2 from;
			glm::dvec2 to;
		};
		struct Body {
			std::vector<Side>  sides; // of a ring, or one stretch of water's edge
			std::vector<Place> corners;
		};

		glm::dvec2 nearestOn(const Side& side, const glm::dvec2& spot) {
			const glm::dvec2 line = side.to - side.from;
			return side.from + line * std::clamp(glm::dot(spot - side.from, line) / std::max(glm::dot(line, line), 1.0e-12), 0.0, 1.0);
		}

		// The shortest line between two, or none where they cross.
		std::optional<Side> nearestBetween(const Side& one, const Side& other) {
			if (cross(one.from, one.to, other.from, other.to)) {
				return std::nullopt;
			}
			return std::ranges::min(
				std::array{
					Side{one.from, nearestOn(other, one.from)}, Side{one.to, nearestOn(other, one.to)}, Side{nearestOn(one, other.from), other.from},
					Side{nearestOn(one, other.to), other.to}
				},
				{}, [](const Side& each) { return glm::length(each.to - each.from); }
			);
		}

	} // namespace

	std::vector<Gap> gapsOn(
		const KindMesh& sparse, const KindMesh& detailed, const std::vector<const geometry::globe::NavOutline*>& solids,
		const std::vector<Place>& waypoints, std::int64_t radiusMillimeters
	) {
		const double	 width = 2.0 * static_cast<double>(radiusMillimeters) / 1000.0;
		std::vector<Gap> gaps;
		if (waypoints.size() < 2) {
			return gaps;
		}
		// One frame for all of it, so that a bend is on the same side of a line for both its legs.
		const Frame				frame(detailed.globe(), waypoints.front());
		std::vector<glm::dvec2> way;
		for (const Place& place : waypoints) {
			way.push_back(frame.toMeters(place));
		}
		std::vector<Body> rings;
		for (const geometry::globe::NavOutline* solid : solids) {
			Body& ring = rings.emplace_back();
			ring.corners = solid->ring;
			for (std::size_t at = 0; at < solid->ring.size(); ++at) {
				ring.sides.push_back({frame.toMeters(solid->ring[at]), frame.toMeters(solid->ring[(at + 1) % solid->ring.size()])});
			}
		}
		for (std::size_t leg = 1; leg < way.size(); ++leg) {
			const glm::dvec2& from = way[leg - 1];
			const glm::dvec2& to = way[leg];
			const auto		  metersTo = [&](const Side& side) {
				   return cross(from, to, side.from, side.to)
							  ? 0.0
							  : std::min(
									{distanceTo(from, to, side.from), distanceTo(from, to, side.to), distanceTo(side.from, side.to, from),
									 distanceTo(side.from, side.to, to)}
								);
			};
			std::vector<const Body*> near;
			for (const Body& ring : rings) {
				if (std::ranges::any_of(ring.sides, [&](const Side& side) { return metersTo(side) < width; })) {
					near.push_back(&ring);
				}
			}
			const std::size_t solidCount = near.size();
			std::vector<Body> edges;
			const auto		  box = boxRound(detailed.globe(), std::array{waypoints[leg - 1], waypoints[leg]}).grown(2 * radiusMillimeters + 1);
			for (const KindMesh* mesh : {&sparse, &detailed}) {
				const auto isWater = [&](std::int32_t triangle) {
					return triangle >= 0 && mesh->triangleLive(triangle) &&
						   mesh->triangles()[static_cast<std::size_t>(triangle)].faceBlocker == nav::kProvenanceWater;
				};
				for (const std::int32_t triangle : mesh->trianglesNear(box)) {
					if (!isWater(triangle)) {
						continue;
					}
					const auto& at = mesh->triangles()[static_cast<std::size_t>(triangle)];
					for (std::size_t edge = 0; edge < 3; ++edge) {
						std::vector<Place> corners{mesh->vertices()[at.v[edge]], mesh->vertices()[at.v[(edge + 1) % 3]]};
						std::ranges::sort(corners);
						const Side side{frame.toMeters(corners[0]), frame.toMeters(corners[1])};
						// Both meshes may have it.
						if (!isWater(at.neighbor[edge]) && metersTo(side) < width &&
							std::ranges::find(edges, corners, &Body::corners) == edges.end()) {
							edges.push_back({.sides = {side}, .corners = std::move(corners)});
						}
					}
				}
			}
			for (const Body& edge : edges) {
				near.push_back(&edge);
			}
			// Side by side, since two things can be too close in more than one place, and one that is bent with itself.
			const auto gapBetween = [&](const Side& first, const Side& second) -> std::optional<Gap> {
				const auto line = nearestBetween(first, second);
				if (!line) {
					return std::nullopt;
				}
				const glm::dvec2 across = line->to - line->from;
				const double	 meters = glm::length(across);
				if (meters < kRoundingMeters || meters >= width - kRoundingMeters) {
					return std::nullopt;
				}
				const double before = prototype::across(across, from - line->from);
				const double after = prototype::across(across, to - line->from);
				if ((before < 0.0) == (after < 0.0)) {
					return std::nullopt;
				}
				const glm::dvec2 spot = from + (to - from) * (before / (before - after));
				const double	 share = glm::dot(spot - line->from, across) / (meters * meters);
				const double	 fromEnd = std::min(glm::length(spot - way.front()), glm::length(spot - way.back()));
				if (share <= 0.0 || share >= 1.0 || fromEnd <= kRoundingMeters) {
					return std::nullopt;
				}
				return Gap{
					.one = frame.toPlace(line->from),
					.other = frame.toPlace(line->to),
					.spot = frame.toPlace(spot),
					.meters = meters,
					.metersFromEnd = fromEnd,
					.leg = leg,
					.waters = 0,
					.between = {}
				};
			};
			const auto narrowest = [&](const Body& one, const Body& other) {
				std::optional<Gap> least;
				for (const Side& first : one.sides) {
					if (metersTo(first) >= width) {
						continue;
					}
					for (const Side& second : other.sides) {
						auto gap = gapBetween(first, second);
						if (gap && (!least || gap->meters < least->meters)) {
							least = std::move(gap);
						}
					}
				}
				return least;
			};
			for (std::size_t one = 0; one < near.size(); ++one) {
				for (std::size_t other = one; other < near.size(); ++other) {
					auto gap = narrowest(*near[one], *near[other]);
					if (!gap) {
						continue;
					}
					gap->waters = (one >= solidCount ? 1 : 0) + (other >= solidCount ? 1 : 0);
					gap->between = {near[one]->corners, near[other]->corners};
					std::ranges::sort(gap->between);
					if (std::ranges::find(gaps, gap->between, &Gap::between) == gaps.end()) {
						gaps.push_back(std::move(*gap));
					}
				}
			}
		}
		return gaps;
	}

	double metersBetween(const glm::dvec2& from, const glm::dvec2& to, const std::vector<glm::dvec2>& ring) {
		return distanceTo(from, to, ring);
	}

	Walk walkOver(
		const KindMesh& mesh, const std::vector<Place>& waypoints, std::int64_t radiusMillimeters, bool keepsToDetailed
	) {
		const double radius = static_cast<double>(radiusMillimeters) / 1000.0;
		const auto	 text = [](std::size_t leg, const char* what, double meters) {
			  char out[120];
			  std::snprintf(out, sizeof out, "leg %zu %s, at %.3f m", leg, what, meters);
			  return std::string(out);
		};
		Walk walk{.gaps = {}, .fault = {}, .nearestMeters = radius};
		for (std::size_t leg = 1; leg < waypoints.size(); ++leg) {
			const Frame		 frame(mesh.globe(), waypoints[leg - 1]);
			const glm::dvec2 from(0.0);
			const glm::dvec2 to = frame.toMeters(waypoints[leg]);
			const auto		 box = boxRound(mesh.globe(), std::array{waypoints[leg - 1], waypoints[leg]}).grown(radiusMillimeters + 1);
			for (const std::int32_t triangle : mesh.trianglesNear(box)) {
				if (!mesh.triangleLive(triangle) || geometry::nav::truthTraversable(mesh.triangles()[static_cast<std::size_t>(triangle)])) {
					continue;
				}
				std::array<glm::dvec2, 3> corners{};
				for (std::size_t at = 0; at < 3; ++at) {
					corners[at] = frame.toMeters(mesh.vertices()[mesh.triangles()[static_cast<std::size_t>(triangle)].v[at]]);
				}
				walk.nearestMeters = std::min(walk.nearestMeters, distanceTo(from, to, corners));
				if (walk.nearestMeters < kRoundingMeters) {
					walk.fault = text(leg, "touches something solid", walk.nearestMeters);
					return walk;
				}
			}
			const double length = glm::length(to);
			for (double along = 0.0; along <= length; along += 0.25) {
				const glm::dvec2 spot = to * (length > 0.0 ? along / length : 0.0);
				const auto		 isGround = [&](const glm::dvec2& at) {
					  const Place place = frame.toPlace(at);
					  return (keepsToDetailed ? mesh.locateDetailed(place) : mesh.locate(place)) >= 0;
				};
				const auto isNearGround = [&](const glm::dvec2& off) { return isGround(spot + off * kRoundingMeters); };
				if (!isGround(spot) && !isNearGround({1.0, 0.0}) && !isNearGround({-1.0, 0.0}) && !isNearGround({0.0, 1.0}) &&
					!isNearGround({0.0, -1.0})) {
					walk.fault = text(leg, "is off the ground it may use", along);
					return walk;
				}
			}
		}
		walk.isTight = walk.nearestMeters < radius - kRoundingMeters;
		return walk;
	}

	Walk walkOverBoth(
		const KindMesh& sparse, const KindMesh& detailed, const std::vector<const geometry::globe::NavOutline*>& solids,
		const std::vector<Place>& waypoints, std::int64_t radiusMillimeters
	) {
		const double radius = static_cast<double>(radiusMillimeters) / 1000.0;
		const auto	 fault = [](std::size_t leg, const char* what, double meters) {
			  char out[120];
			  std::snprintf(out, sizeof out, "leg %zu %s, at %.3f m", leg, what, meters);
			  return std::string(out);
		};
		Walk walk{.gaps = gapsOn(sparse, detailed, solids, waypoints, radiusMillimeters), .fault = {}, .nearestMeters = radius};
		for (std::size_t leg = 1; leg < waypoints.size(); ++leg) {
			const Frame		 frame(detailed.globe(), waypoints[leg - 1]);
			const glm::dvec2 from(0.0);
			const glm::dvec2 to = frame.toMeters(waypoints[leg]);
			const auto		 box = boxRound(detailed.globe(), std::array{waypoints[leg - 1], waypoints[leg]}).grown(radiusMillimeters + 1);
			for (const KindMesh* mesh : {&sparse, &detailed}) {
				for (const std::int32_t triangle : mesh->trianglesNear(box)) {
					const auto& at = mesh->triangles()[static_cast<std::size_t>(triangle)];
					if (!mesh->triangleLive(triangle) || geometry::nav::truthTraversable(at)) {
						continue;
					}
					std::array<glm::dvec2, 3> corners{};
					for (std::size_t corner = 0; corner < 3; ++corner) {
						corners[corner] = frame.toMeters(mesh->vertices()[at.v[corner]]);
					}
					walk.nearestMeters = std::min(walk.nearestMeters, distanceTo(from, to, corners));
				}
			}
			struct Ring {
				std::vector<glm::dvec2> corners;
				std::array<double, 2>	byEnd{}; // how near each end of the whole way is
			};
			std::vector<Ring> rings;
			const std::array  ends{frame.toMeters(waypoints.front()), frame.toMeters(waypoints.back())};
			for (const geometry::globe::NavOutline* solid : solids) {
				if (!boxRound(detailed.globe(), solid->ring).meets(box)) {
					continue;
				}
				std::vector<glm::dvec2> ring;
				for (const Place& corner : solid->ring) {
					ring.push_back(frame.toMeters(corner));
				}
				if (solid->provenanceId <= 0) {
					walk.nearestMeters = std::min(walk.nearestMeters, distanceTo(from, to, ring));
				}
				const std::array byEnd{distanceTo(ends[0], ends[0], ring), distanceTo(ends[1], ends[1], ring)};
				rings.push_back({.corners = std::move(ring), .byEnd = byEnd});
			}
			if (walk.nearestMeters < kRoundingMeters) {
				walk.fault = fault(leg, "touches something solid", walk.nearestMeters);
				return walk;
			}
			constexpr double kStepMeters = 0.25;
			const double	 length = glm::length(to);
			const int		 steps = std::max(1, static_cast<int>(std::ceil(length / kStepMeters)));
			std::vector<double> shares;
			for (int step = 0; step <= steps; ++step) {
				shares.push_back(static_cast<double>(step) / steps);
			}
			// And where it comes within his width of an end, or leaves it.
			for (const glm::dvec2& end : ends) {
				const double middle = glm::dot(end, to) / std::max(length * length, 1.0e-12);
				const double aside = glm::length(end - to * middle);
				if (length > 0.0 && aside < 2.0 * radius) {
					const double half = std::sqrt(4.0 * radius * radius - aside * aside) / length;
					for (const double share : {middle - half, middle + half}) {
						if (share > 0.0 && share < 1.0) {
							shares.push_back(share);
						}
					}
				}
			}
			std::ranges::sort(shares);
			glm::dvec2 before = from;
			bool	   wasOff = false;
			for (std::size_t step = 0; step < shares.size(); ++step) {
				const glm::dvec2 spot = to * shares[step];
				const double	 along = length * shares[step];
				const glm::dvec2 between = (before + spot) * 0.5;
				const auto		 isOn = [&](const KindMesh& mesh) {
					  const auto holds = [&](const glm::dvec2& off) { return mesh.locate(frame.toPlace(spot + off * kRoundingMeters)) >= 0; };
					  return holds({0.0, 0.0}) || holds({1.0, 0.0}) || holds({-1.0, 0.0}) || holds({0.0, 1.0}) || holds({0.0, -1.0});
				};
				const bool isOff = !isOn(detailed);
				if (isOff && !isOn(sparse)) {
					walk.fault = fault(leg, "is off the ground of both meshes", along);
					return walk;
				}
				// All of the stretch since the last look: a wall is thin enough to be clipped between two.
				for (const Ring& ring : rings) {
					const double nearest = isOff || wasOff ? distanceTo(before, spot, ring.corners) : radius;
					if (nearest < kRoundingMeters) {
						walk.fault = fault(leg, "goes through something solid off detailed ground", along);
						return walk;
					}
					double allowed = radius;
					for (std::size_t end = 0; end < ends.size(); ++end) {
						allowed = glm::length(between - ends[end]) < 2.0 * radius ? std::min(allowed, ring.byEnd[end]) : allowed;
					}
					if (isOff && (wasOff || step == 0) && nearest < allowed - kRoundingMeters) {
						walk.fault = fault(leg, "comes too near something solid off detailed ground", nearest);
						return walk;
					}
				}
				before = spot;
				wasOff = isOff;
			}
		}
		walk.isTight = walk.nearestMeters < radius - kRoundingMeters;
		return walk;
	}

} // namespace prototype
