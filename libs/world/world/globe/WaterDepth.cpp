#include "WaterDepth.h"

#include "WindowSpots.h"

#include <globe/Frame.h>

#include <algorithm>
#include <cmath>
#include <map>
#include <numeric>
#include <utility>

#include <glm/geometric.hpp>

namespace world::globe {

	using geometry::globe::GroundPatch;
	using geometry::globe::Place;

	namespace {

		struct Link {
			Place		from;
			Place		to;
			std::size_t patch = 0;
		};

		// The outlines of the patches, those with a line in common made one: what lies between them runs both ways, and goes.
		std::vector<std::vector<Link>> joinedOutlines(std::span<const GroundPatch> water) {
			std::vector<Link>							   links;
			std::map<std::pair<Place, Place>, std::size_t> byEnds;
			for (std::size_t patch = 0; patch < water.size(); ++patch) {
				for (const std::vector<Place>& loop : water[patch].loops) {
					for (std::size_t i = 0; i < loop.size(); ++i) {
						const Link link{.from = loop[i], .to = loop[(i + 1) % loop.size()], .patch = patch};
						byEnds.emplace(std::pair(link.from, link.to), links.size());
						links.push_back(link);
					}
				}
			}
			std::vector<std::size_t> group(water.size());
			std::iota(group.begin(), group.end(), std::size_t{0});
			const auto root = [&](std::size_t patch) {
				while (group[patch] != patch) {
					patch = group[patch];
				}
				return patch;
			};
			std::vector<bool> between(links.size(), false);
			for (std::size_t i = 0; i < links.size(); ++i) {
				const auto other = byEnds.find({links[i].to, links[i].from});
				if (other != byEnds.end()) {
					between[i] = true;
					const std::size_t first = root(links[i].patch);
					const std::size_t second = root(links[other->second].patch);
					group[std::max(first, second)] = std::min(first, second);
				}
			}
			std::vector<std::vector<Link>> out(water.size());
			for (std::size_t i = 0; i < links.size(); ++i) {
				if (!between[i]) {
					out[root(links[i].patch)].push_back(links[i]);
				}
			}
			std::erase_if(out, [](const std::vector<Link>& outline) { return outline.empty(); });
			return out;
		}

		// The nearest line so far to each point of the window, and which side of it the point is on.
		struct Nearest {
			float distance = kWaterDepthReach;
			float facing = 0.0F;
			bool  known = false;
			bool  inside = false;
		};

		// Whether any point is within reach of the line.
		bool
		measure(const GroundMesh& mesh, const MeshWindow& window, const Link& link, WindowSpots& spots, std::vector<Nearest>& nearest) {
			constexpr double  kSquaredReach = static_cast<double>(kWaterDepthReach) * static_cast<double>(kWaterDepthReach);
			bool			  isNear = false;
			const RowLattice& rows = mesh.rows();
			const double	  radius = rows.radiusMeters();
			const glm::dvec3  from = glm::normalize(glm::dvec3(directionOf(link.from))) * radius;
			const glm::dvec3  to = glm::normalize(glm::dvec3(directionOf(link.to))) * radius;
			const glm::dvec3  along = to - from;
			const double	  length = glm::length(along);
			const double	  squaredLength = length * length;
			const glm::dvec3  leftward = glm::cross(from, along) / (radius * length);
			const RoughSpot	  start = roughSpot(radius, from);
			const double	  reach = static_cast<double>(kWaterDepthReach) + length + 1.0;
			const auto		  southRow = std::max(static_cast<std::int64_t>(std::floor(start.northMeters - reach)), window.firstRow());
			const auto		  northRow = std::min(static_cast<std::int64_t>(std::ceil(start.northMeters + reach)), window.lastRow());
			for (std::int64_t number = southRow; number <= northRow; ++number) {
				const auto isAsked = [](std::size_t) {
					return true;
				};
				spots.eachNear(number, start, reach, isAsked, [&](std::size_t point, const glm::dvec3& spot) {
					const glm::dvec3 out = spot - from;
					const double	 share = std::clamp(glm::dot(out, along) / squaredLength, 0.0, 1.0);
					const glm::dvec3 gap = out - along * share;
					const double	 squared = glm::dot(gap, gap);
					if (squared >= kSquaredReach) {
						return;
					}
					const auto distance = static_cast<float>(std::sqrt(squared));
					if (distance >= kWaterDepthReach) {
						return;
					}
					isNear = true;
					// Where two lines meet, the corner is as near by both, and the one the point is more square to knows the side.
					Nearest& best = nearest[point];
					if (distance >= best.distance + 1.0e-5F) {
						return;
					}
					const double left = glm::dot(leftward, out);
					const float	 facing = distance > 0.0F ? static_cast<float>(std::abs(left)) / distance : 1.0F;
					if (distance < best.distance - 1.0e-5F || (distance < best.distance + 1.0e-5F && facing > best.facing)) {
						best = {.distance = best.distance, .facing = facing, .known = true, .inside = left > 0.0};
					}
					best.distance = std::min(distance, best.distance); // whichever line came first
				});
			}
			return isNear;
		}

		// Whether a place is inside, by the lines crossed going south from it.
		bool
		isInside(const geometry::globe::Frame& frame, const std::vector<std::pair<glm::dvec2, glm::dvec2>>& outline, const Place& place) {
			const glm::dvec2 at = frame.toMeters(place);
			bool			 inside = false;
			for (const auto& [from, to] : outline) {
				if ((from.x > at.x) != (to.x > at.x) && at.y < from.y + (to.y - from.y) * (at.x - from.x) / (to.x - from.x)) {
					inside = !inside;
				}
			}
			return inside;
		}

	} // namespace

	std::vector<float> waterDepth(const GroundMesh& mesh, const MeshWindow& window, std::span<const GroundPatch> water) {
		std::vector<float> out;
		if (water.empty()) {
			return out;
		}
		out.assign(window.size(), -kWaterDepthReach);
		const std::int64_t			 middleRow = (window.firstRow() + window.lastRow()) / 2;
		const MeshWindow::Run&		 middle = window.run(middleRow);
		const geometry::globe::Frame frame(mesh.planet(), mesh.place({.row = middleRow, .index = middle.first + middle.count / 2}));
		WindowSpots					 spots(mesh, window);
		std::vector<Nearest>		 nearest(window.size());
		for (const std::vector<Link>& outline : joinedOutlines(water)) {
			bool										   isNear = false;
			std::vector<std::pair<glm::dvec2, glm::dvec2>> flat;
			for (const Link& link : outline) {
				isNear = measure(mesh, window, link, spots, nearest) || isNear;
				flat.emplace_back(frame.toMeters(link.from), frame.toMeters(link.to));
			}
			if (!isNear) {
				// All of the window is on one side of it.
				if (isInside(frame, flat, frame.origin())) {
					std::ranges::fill(out, kWaterDepthReach);
				}
				continue;
			}
			for (std::int64_t row = window.firstRow(); row <= window.lastRow(); ++row) {
				const MeshWindow::Run& run = window.run(row);
				bool				   inside = isInside(frame, flat, mesh.place({.row = row, .index = run.first}));
				for (std::int64_t i = 0; i < run.count; ++i) {
					// Points a metre apart can't be either side of a shore that neither is near.
					const std::size_t number = run.offset + static_cast<std::size_t>(i);
					const Nearest&	  best = nearest[number];
					inside = best.known ? best.inside : inside;
					out[number] = std::max(out[number], inside ? best.distance : -best.distance);
				}
			}
			std::ranges::fill(nearest, Nearest{});
		}
		return out;
	}

} // namespace world::globe
