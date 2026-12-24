#include "WaterDepth.h"

#include "WindowSpots.h"

#include <globe/Frame.h>

#include <glm/common.hpp>
#include <glm/geometric.hpp>
#include <glm/vec2.hpp>
#include <glm/vector_relational.hpp>

#include <algorithm>
#include <cmath>
#include <limits>
#include <set>
#include <utility>

namespace world::globe {

	using geometry::globe::GroundPatch;
	using geometry::globe::Place;

	namespace {

		// Ground inside a patch. Its lines are the shortest ways from corner to corner, so two patches with a line in common end
		// at the same spots, whatever other line runs over them.
		class PatchGround {
		  public:
			PatchGround(double radius, const GroundPatch& patch)
				: middle(spotOf(radius, patch.loops.front().front())) {
				const glm::dvec3 up = middle / radius;
				const glm::dvec3 axis = std::abs(up.z) < 0.7 ? glm::dvec3(0.0, 0.0, 1.0) : glm::dvec3(1.0, 0.0, 0.0);
				east = glm::normalize(glm::cross(axis, up));
				north = glm::cross(up, east);
				for (const std::vector<Place>& loop : patch.loops) {
					for (std::size_t i = 0; i < loop.size(); ++i) {
						const glm::dvec3 from = spotOf(radius, loop[i]);
						const glm::dvec3 to = spotOf(radius, loop[(i + 1) % loop.size()]);
						sides.push_back({.from = from, .to = to, .left = glm::cross(from, to - from)});
						flats.emplace_back(flat(from), flat(to));
						low = glm::min(low, flats.back().first);
						high = glm::max(high, flats.back().first);
						reach = std::max(reach, glm::length(from - middle));
					}
				}
			}

			static glm::dvec3 spotOf(double radius, const Place& place) { return glm::normalize(glm::dvec3(directionOf(place))) * radius; }

			bool mayMeet(const PatchGround& other) const { return glm::length(other.middle - middle) <= other.reach + reach; }

			// Adds the parts of a line that are inside, as shares of the way along it.
			void addCovered(const glm::dvec3& from, const glm::dvec3& to, std::vector<glm::dvec2>& covered) const {
				const glm::dvec2 start = flat(from);
				const glm::dvec2 end = flat(to);
				if (glm::any(glm::lessThan(glm::max(start, end), low)) || glm::any(glm::greaterThan(glm::min(start, end), high))) {
					return;
				}
				const glm::dvec3	left = glm::cross(from, to - from);
				std::vector<double> cuts = {0.0, 1.0};
				for (const Side& side : sides) {
					const double atStart = glm::dot(side.left, from - side.from);
					const double atEnd = glm::dot(side.left, to - side.from);
					if ((atStart > 0.0) != (atEnd > 0.0) &&
						(glm::dot(left, side.from - from) > 0.0) != (glm::dot(left, side.to - from) > 0.0)) {
						cuts.push_back(atStart / (atStart - atEnd));
					}
				}
				std::ranges::sort(cuts);
				for (std::size_t i = 0; i + 1 < cuts.size(); ++i) {
					if (cuts[i] < cuts[i + 1] && has(flat(glm::mix(from, to, 0.5 * (cuts[i] + cuts[i + 1]))))) {
						covered.emplace_back(cuts[i], cuts[i + 1]);
					}
				}
			}

		  private:
			struct Side {
				glm::dvec3 from{0.0};
				glm::dvec3 to{0.0};
				glm::dvec3 left{0.0}; // of the plane through both and the planet's centre
			};

			// Seen from the planet's centre, where a shortest way is a straight line.
			glm::dvec2 flat(const glm::dvec3& spot) const {
				return glm::dvec2(glm::dot(spot, east), glm::dot(spot, north)) / glm::dot(spot, middle);
			}

			bool has(const glm::dvec2& at) const {
				bool inside = false;
				for (const auto& [from, to] : flats) {
					if ((from.x > at.x) != (to.x > at.x) && at.y < from.y + (to.y - from.y) * (at.x - from.x) / (to.x - from.x)) {
						inside = !inside;
					}
				}
				return inside;
			}

			glm::dvec3									   middle; // its first corner
			glm::dvec3									   east{0.0};
			glm::dvec3									   north{0.0};
			double										   reach = 0.0;
			std::vector<Side>							   sides;
			std::vector<std::pair<glm::dvec2, glm::dvec2>> flats; // the same
			glm::dvec2									   low{std::numeric_limits<double>::max()};
			glm::dvec2									   high{std::numeric_limits<double>::lowest()};
		};

		// One line of a patch's outline.
		struct Link {
			Place		from;
			Place		to;
			std::size_t patch = 0;
		};

		// All of them but those that two patches have in common, which run both ways: there the water goes on.
		std::vector<Link> outlinesOf(std::span<const GroundPatch> water) {
			std::vector<Link>				  links;
			std::set<std::pair<Place, Place>> known;
			for (std::size_t patch = 0; patch < water.size(); ++patch) {
				for (const std::vector<Place>& loop : water[patch].loops) {
					for (std::size_t i = 0; i < loop.size(); ++i) {
						links.push_back({.from = loop[i], .to = loop[(i + 1) % loop.size()], .patch = patch});
						known.emplace(links.back().from, links.back().to);
					}
				}
			}
			std::erase_if(links, [&](const Link& link) { return known.contains({link.to, link.from}); });
			return links;
		}

		// Part of a link with water on its left alone, by shares of the way along it.
		struct Shore {
			glm::dvec3 from{0.0};
			glm::dvec3 along{0.0};
			double	   first = 0.0;
			double	   last = 1.0;
		};

		// What is left of the links without what lies in other patches. A wide river comes over itself in a bend, and a stream
		// begins well inside one.
		std::vector<Shore> shoresOf(double radius, std::span<const GroundPatch> water, const std::vector<Link>& links) {
			constexpr double kShortestMeters = 0.001; // a hair is left between two patches side by side, and is no shore

			std::vector<PatchGround> patches;
			patches.reserve(water.size());
			for (const GroundPatch& patch : water) {
				patches.emplace_back(radius, patch);
			}

			std::vector<Shore>		 out;
			std::vector<std::size_t> beside; // the patches near the link's own
			std::size_t				 besideOf = water.size();
			std::vector<glm::dvec2>	 covered;
			for (const Link& link : links) {
				if (link.patch != besideOf) {
					besideOf = link.patch;
					beside.clear();
					for (std::size_t other = 0; other < patches.size(); ++other) {
						if (other != link.patch && patches[other].mayMeet(patches[link.patch])) {
							beside.push_back(other);
						}
					}
				}
				const glm::dvec3 from = PatchGround::spotOf(radius, link.from);
				const glm::dvec3 to = PatchGround::spotOf(radius, link.to);
				covered.clear();
				for (const std::size_t other : beside) {
					patches[other].addCovered(from, to, covered);
				}
				std::ranges::sort(covered, {}, [](const glm::dvec2& part) { return std::pair(part.x, part.y); });
				covered.emplace_back(1.0, 1.0);
				const double least = kShortestMeters / glm::length(to - from);
				double		 first = 0.0;
				for (const glm::dvec2& part : covered) {
					if (part.x - first > least || (first == 0.0 && part.x == 1.0)) {
						out.push_back({.from = from, .along = to - from, .first = first, .last = part.x});
					}
					first = std::max(first, part.y);
				}
			}
			return out;
		}

		// The nearest line so far to each point of the window, and which side of it the point is on.
		struct Nearest {
			float distance = kWaterDepthReach;
			float facing = 0.0F;
			bool  known = false;
			bool  inside = false;
		};

		void
		measure(const GroundMesh& mesh, const MeshWindow& window, const Shore& shore, WindowSpots& spots, std::vector<Nearest>& nearest) {
			constexpr double  kSquaredReach = static_cast<double>(kWaterDepthReach) * static_cast<double>(kWaterDepthReach);
			const double	  radius = mesh.rows().radiusMeters();
			const glm::dvec3& from = shore.from;
			const glm::dvec3& along = shore.along;
			const double	  length = glm::length(along);
			const double	  squaredLength = length * length;
			// The line goes straight through the ground, and what counts is the spot above it, higher by so much of the radius
			// times the shares of the way to either end.
			const double	 rise = squaredLength / (2.0 * radius * radius);
			const glm::dvec3 leftward = glm::cross(from, along) / (radius * length);
			const RoughSpot	 start = roughSpot(radius, from);
			const double	 reach = static_cast<double>(kWaterDepthReach) + length + 1.0;
			const auto		 southRow = std::max(static_cast<std::int64_t>(std::floor(start.northMeters - reach)), window.firstRow());
			const auto		 northRow = std::min(static_cast<std::int64_t>(std::ceil(start.northMeters + reach)), window.lastRow());
			for (std::int64_t number = southRow; number <= northRow; ++number) {
				const auto isAsked = [](std::size_t) {
					return true;
				};
				spots.eachNear(number, start, reach, isAsked, [&](std::size_t point, const glm::dvec3& spot) {
					const glm::dvec3 out = spot - from;
					const double	 share = std::clamp(glm::dot(out, along) / squaredLength, shore.first, shore.last);
					const glm::dvec3 under = along * share;
					const glm::dvec3 gap = out - under - (from + under) * (rise * share * (1.0 - share));
					const double	 squared = glm::dot(gap, gap);
					if (squared >= kSquaredReach) {
						return;
					}
					const auto distance = static_cast<float>(std::sqrt(squared));
					if (distance >= kWaterDepthReach) {
						return;
					}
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
		}

		// Whether a place is in any patch, by the lines crossed going south from it: patches all run round the same way.
		bool
		isInside(const geometry::globe::Frame& frame, const std::vector<std::pair<glm::dvec2, glm::dvec2>>& links, const Place& place) {
			const glm::dvec2 at = frame.toMeters(place);
			int				 around = 0;
			for (const auto& [from, to] : links) {
				if ((from.x > at.x) != (to.x > at.x) && at.y < from.y + (to.y - from.y) * (at.x - from.x) / (to.x - from.x)) {
					around += from.x > at.x ? 1 : -1;
				}
			}
			return around != 0;
		}

	} // namespace

	std::vector<float> waterDepth(const GroundMesh& mesh, const MeshWindow& window, std::span<const GroundPatch> water) {
		std::vector<float> out;
		if (water.empty()) {
			return out;
		}
		const std::int64_t			 middleRow = (window.firstRow() + window.lastRow()) / 2;
		const MeshWindow::Run&		 middle = window.run(middleRow);
		const geometry::globe::Frame frame(mesh.planet(), mesh.place({.row = middleRow, .index = middle.first + middle.count / 2}));

		const std::vector<Link>						   links = outlinesOf(water);
		std::vector<std::pair<glm::dvec2, glm::dvec2>> flat;
		flat.reserve(links.size());
		for (const Link& link : links) {
			flat.emplace_back(frame.toMeters(link.from), frame.toMeters(link.to));
		}
		WindowSpots			 spots(mesh, window);
		std::vector<Nearest> nearest(window.size());
		for (const Shore& shore : shoresOf(mesh.rows().radiusMeters(), water, links)) {
			measure(mesh, window, shore, spots, nearest);
		}

		out.reserve(window.size());
		for (std::int64_t row = window.firstRow(); row <= window.lastRow(); ++row) {
			const MeshWindow::Run& run = window.run(row);
			bool				   inside = isInside(frame, flat, mesh.place({.row = row, .index = run.first}));
			for (std::int64_t i = 0; i < run.count; ++i) {
				// Points a metre apart can't be either side of a shore that neither is near.
				const Nearest& best = nearest[run.offset + static_cast<std::size_t>(i)];
				inside = best.known ? best.inside : inside;
				out.push_back(inside ? best.distance : -best.distance);
			}
		}
		return out;
	}

} // namespace world::globe
