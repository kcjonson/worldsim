#include "ApexView.h"
#include "PatchableMesh.h"
#include "PlaceSamples.test.h"

#include <glm/geometric.hpp>

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <limits>
#include <numbers>
#include <random>
#include <utility>
#include <vector>

using namespace geometry;
using namespace geometry::globe;
using namespace geometry::globe::testing;

namespace {

	constexpr double kNothing = std::numeric_limits<double>::infinity();
	// A spot this near the side of a corner's wedge may count as in it or not.
	constexpr double kHairMillimeters = 1e-5;

	struct Wall {
		Place from;
		Place to;
	};

	// Every edge with a blocked face on one side only, for one way of saying what is blocked.
	template <typename Blocked>
	std::vector<Wall> wallsOf(const PatchableMesh& mesh, const Blocked& blocked) {
		std::vector<Wall> walls;
		for (std::size_t at = 0; at < mesh.triangles().size(); ++at) {
			const nav::NavTriangle& triangle = mesh.triangles()[at];
			for (std::size_t edge = 0; mesh.triangleLive(static_cast<std::int32_t>(at)) && edge < 3; ++edge) {
				const std::int32_t next = triangle.neighbor[edge];
				if (!blocked(triangle) && (next < 0 || blocked(mesh.triangles()[static_cast<std::size_t>(next)]))) {
					walls.push_back({mesh.vertices()[triangle.v[edge]], mesh.vertices()[triangle.v[(edge + 1) % 3]]});
				}
			}
		}
		return walls;
	}

	double cross(const glm::dvec2& one, const glm::dvec2& other) {
		return one.x * other.y - one.y * other.x;
	}

	// How near a corner any wall comes between the two sides of its triangle, measured on the plane that touches the ground
	// at the corner. It looks at every wall there is, and knows nothing of triangles.
	struct Gap {
		double least = kNothing; // counting what is a hair outside the sides
		double most = kNothing;	 // and not counting what is a hair inside
	};
	Gap measuredGap(const Planet& planet, const std::vector<Wall>& walls, const Place& corner, const Place& right, const Place& left) {
		const glm::dvec3 up = glm::normalize(glm::dvec3(corner.x, corner.y, corner.z));
		const glm::dvec3 east = glm::normalize(glm::cross(std::abs(up.x) < 0.5 ? glm::dvec3(1, 0, 0) : glm::dvec3(0, 1, 0), up));
		const glm::dvec3 north = glm::cross(up, east);
		const auto		 flat = [&](const Place& place) {
			  // From the corner in whole numbers, so that nothing is lost beside the size of the planet.
			  const glm::dvec3 off = glm::dvec3(place.x - corner.x, place.y - corner.y, place.z - corner.z);
			  const double	   scale = static_cast<double>(planet.radiusMillimeters()) / glm::dot(glm::dvec3(place.x, place.y, place.z), up);
			  return glm::dvec2(glm::dot(off, east), glm::dot(off, north)) * scale;
		};
		const glm::dvec2 rightSide = glm::normalize(flat(right));
		const glm::dvec2 leftSide = glm::normalize(flat(left));
		Gap				 gap;
		for (const Wall& wall : walls) {
			if (wall.from == corner || wall.to == corner) {
				continue;
			}
			const glm::dvec2 from = flat(wall.from);
			const glm::dvec2 way = flat(wall.to) - from;
			for (const double hair : {kHairMillimeters, -kHairMillimeters}) {
				double first = 0.0;
				double second = 1.0;
				for (const auto& [start, slope] :
					 {std::pair{cross(rightSide, from), cross(rightSide, way)}, std::pair{-cross(leftSide, from), -cross(leftSide, way)}}) {
					if (std::abs(slope) < 1e-12) {
						second = start < -hair ? -1.0 : second;
					} else if (slope > 0.0) {
						first = std::max(first, (-hair - start) / slope);
					} else {
						second = std::min(second, (-hair - start) / slope);
					}
				}
				if (first <= second) {
					const double nearest = std::clamp(-glm::dot(from, way) / glm::dot(way, way), first, second);
					double&		 bound = hair > 0.0 ? gap.least : gap.most;
					bound = std::min(bound, glm::length(from + way * nearest));
				}
			}
		}
		return gap;
	}

	struct Worst {
		double tooWide = -kNothing;
		double tooNarrow = -kNothing;
		int	   measured = 0;
		int	   open = 0;
	};

	// Of the ways round a corner that a walker could take: neither side of the triangle there is a wall.
	template <typename Blocked>
	void measureAmong(
		const Planet&				planet,
		const PatchableMesh&		mesh,
		std::int64_t				widest,
		const Blocked&				blocked,
		std::array<std::int64_t, 3> nav::NavTriangle::* widths,
		Worst&											worst
	) {
		const std::vector<Wall> walls = wallsOf(mesh, blocked);
		for (std::size_t at = 0; at < mesh.triangles().size(); ++at) {
			const nav::NavTriangle& triangle = mesh.triangles()[at];
			if (!mesh.triangleLive(static_cast<std::int32_t>(at)) || blocked(triangle)) {
				continue;
			}
			const auto shut = [&](std::size_t edge) {
				return triangle.neighbor[edge] < 0 || blocked(mesh.triangles()[static_cast<std::size_t>(triangle.neighbor[edge])]);
			};
			for (std::size_t apex = 0; apex < 3; ++apex) {
				if (shut(apex) || shut((apex + 2) % 3)) {
					continue;
				}
				const auto vertex = [&](std::size_t corner) -> const Place& {
					return mesh.vertices()[triangle.v[(apex + corner) % 3]];
				};
				const Gap		   gap = measuredGap(planet, walls, vertex(0), vertex(1), vertex(2));
				const std::int64_t stored = (triangle.*widths)[apex];
				const auto		   cap = static_cast<double>(widest);
				const double	   width = stored >= widest ? cap : static_cast<double>(stored);
				worst.tooWide = std::max(worst.tooWide, width - std::min(gap.most, cap));
				worst.tooNarrow = std::max(worst.tooNarrow, std::min(gap.least, cap) - width);
				++(stored >= widest ? worst.open : worst.measured);
			}
		}
	}

	void measure(const Planet& planet, const PatchableMesh& mesh, std::int64_t widest, Worst& worst) {
		const auto anyWall = [](const nav::NavTriangle& triangle) {
			return triangle.faceBlocker != nav::kNoBlocker;
		};
		const auto known = [](const nav::NavTriangle& triangle) {
			return triangle.faceBlocker != nav::kNoBlocker && triangle.faceBlocker < 0;
		};
		measureAmong(planet, mesh, widest, anyWall, &nav::NavTriangle::edgePairWallWidthMm, worst);
		measureAmong(planet, mesh, widest, known, &nav::NavTriangle::edgePairWidthMm, worst);
	}

	NavOutline outline(const Frame& frame, const std::vector<glm::dvec2>& corners, bool blocked, std::int64_t name) {
		NavOutline made{.ring = {}, .blocked = blocked, .provenanceId = name};
		for (const glm::dvec2& corner : corners) {
			made.ring.push_back(frame.toPlace(corner));
		}
		return made;
	}

	// Four pieces of ground with bare places along their borders, and on them thin walls and lumps down to a few
	// millimetres across, a third of them water.
	std::vector<NavOutline> scattered(const Frame& frame, std::mt19937_64& random, double size, int count) {
		std::vector<NavOutline> outlines;
		const double			half = size / 2;
		for (const glm::dvec2& corner : {glm::dvec2{-half, -half}, {0, -half}, {-half, 0}, {0, 0}}) {
			std::vector<glm::dvec2> ring;
			const std::array		sides{glm::dvec2{0, 0}, glm::dvec2{half, 0}, glm::dvec2{half, half}, glm::dvec2{0, half}};
			for (std::size_t side = 0; side < 4; ++side) {
				for (int piece = 0; piece < 5; ++piece) {
					ring.push_back(corner + sides[side] + (sides[(side + 1) % 4] - sides[side]) * (piece / 5.0));
				}
			}
			outlines.push_back(outline(frame, ring, false, 1));
		}
		for (int name = 2; name < count + 2; ++name) {
			const glm::dvec2		middle{between(random, -half, half), between(random, -half, half)};
			const double			turn = between(random, 0.0, 6.3);
			std::vector<glm::dvec2> ring;
			const bool				wall = random() % 2 == 0;
			const int				corners = wall ? 4 : 3 + static_cast<int>(random() % 5);
			const double			length = size * between(random, 0.02, wall ? 0.4 : 0.1);
			const double			thick = wall ? std::max(0.002, size * between(random, 0.0002, 0.02)) : length;
			for (int at = 0; at < corners; ++at) {
				const double	 angle = 2 * std::numbers::pi * (at + 0.5) / corners;
				const glm::dvec2 spot =
					glm::dvec2{std::cos(angle) * length, std::sin(angle) * thick} * (wall ? 1.0 : between(random, 0.5, 1.0));
				ring.push_back(
					middle +
					glm::dvec2{std::cos(turn) * spot.x - std::sin(turn) * spot.y, std::sin(turn) * spot.x + std::cos(turn) * spot.y}
				);
			}
			outlines.push_back(outline(frame, ring, true, random() % 3 == 0 ? -name : name));
		}
		return outlines;
	}

} // namespace

// A wrapped stamp would read the marks of searches long ago as this one's own.
TEST(GlobeCorridorWidths, SurviveTheStampWrapping) {
	const Planet		   planet(kEarthRadiusMillimeters);
	const Frame			   frame(planet, placeAtLatitudeLongitude(planet, 60.0, 40.0));
	std::mt19937_64		   random(7);
	constexpr std::int64_t kWidest = 2'000;
	PatchableMesh		   mesh(planet, {.maxClearanceMillimeters = kWidest, .componentOpenTags = {}});
	mesh.applyPatch({.adds = scattered(frame, random, 40.0, 50)});
	mesh.refreshWidths();
	const NavView	 read = mesh.view();
	nav::WidthSearch search;
	search.visited.growTo(mesh.triangles().size());
	for (std::int32_t triangle = 0; triangle < static_cast<std::int32_t>(mesh.triangles().size()); ++triangle) {
		for (int corner = 0; mesh.triangleLive(triangle) && corner < 3; ++corner) {
			const nav::NavTriangle& at = mesh.triangles()[static_cast<std::size_t>(triangle)];
			const ApexView			apex(read, at.v[static_cast<std::size_t>(corner)]);
			// About to wrap, with every triangle still marked by the search that had the number it wraps to.
			search.stamp = std::numeric_limits<std::uint32_t>::max();
			for (std::size_t slot = 0; slot < mesh.triangles().size(); ++slot) {
				search.visited[slot] = 1;
			}
			const nav::CorridorWidths widths = nav::corridor::storedWidths(AtApex{apex}, search, triangle, corner, kWidest);
			ASSERT_TRUE(nav::storesCorridorWidths(at, corner, widths)) << "triangle " << triangle << " corner " << corner;
		}
	}
}

// Too wide a width puts a walker through a wall, and too narrow shuts a gap it fits.
TEST(GlobeCorridorWidths, AreWhatAMeasurementGives) {
	std::mt19937_64			  random(5);
	constexpr std::int64_t	  kWidest = 2'000;
	const std::vector<Planet> all = planets();
	for (const auto& [size, count] :
		 {std::pair{0.03, 12}, std::pair{0.4, 25}, std::pair{6.0, 40}, std::pair{40.0, 50}, std::pair{40'000.0, 25}}) {
		Worst worst;
		for (std::size_t at = 0; at < kSpots.size(); ++at) {
			const Planet&			planet = all[at % all.size()];
			const Frame				frame(planet, placeAtLatitudeLongitude(planet, kSpots[at].latitude, kSpots[at].longitude));
			std::vector<NavOutline> outlines = scattered(frame, random, size, count);
			PatchableMesh			mesh(planet, {.maxClearanceMillimeters = kWidest, .componentOpenTags = {}});
			// The last few in patches of their own, one of them taken away again, for the widths a patch leaves to be brought
			// up to date.
			const PatchReport first = mesh.applyPatch({.adds = {outlines.begin(), outlines.end() - 3}});
			mesh.refreshWidths();
			for (std::size_t late = outlines.size() - 3; late < outlines.size(); ++late) {
				mesh.applyPatch({.adds = {outlines[late]}});
				mesh.refreshWidths();
			}
			mesh.applyPatch({.removes = {first.added.back()}});
			mesh.refreshWidths();
			ASSERT_EQ(mesh.validate(), "");
			measure(planet, mesh, kWidest, worst);
		}
		EXPECT_LE(worst.tooWide, 0.001) << size;
		EXPECT_LE(worst.tooNarrow, 1.001) << size; // widths are rounded down
		EXPECT_GT(size < 1'000.0 ? worst.measured : worst.open, 1'000) << size;
	}
}
