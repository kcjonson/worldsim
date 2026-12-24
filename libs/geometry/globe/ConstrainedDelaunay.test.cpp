#include "ConstrainedDelaunay.h"
#include "Cutting.h"
#include "PlacePredicates.h"
#include "PlaceSamples.test.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <random>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

using namespace geometry;
using namespace geometry::globe;
using namespace geometry::globe::testing;

namespace {

	struct Drawing {
		std::vector<Place>						  places;
		std::vector<std::array<std::uint32_t, 2>> constraints;
	};

	// Random lines, and some that share ends, fan out, or lie one over another, cut where they cross.
	Drawing drawingAt(const Planet& planet, const Place& middle, double spanMeters, std::mt19937_64& random) {
		const Frame		   frame(planet, middle);
		std::vector<Place> ends{middle};
		for (int count = 0; count < 24; ++count) {
			ends.push_back(placeNear(frame, random, spanMeters));
		}
		std::vector<GroundLine> lines;
		for (std::int64_t line = 0; line < 22; ++line) {
			lines.push_back({ends[random() % ends.size()], ends[random() % ends.size()], line});
		}
		const CutLines	   cut = cutLines(planet, lines);
		std::vector<Place> places = ends;
		for (const CutLink& link : cut.links) {
			places.push_back(link.from);
			places.push_back(link.to);
		}
		std::ranges::sort(places);
		places.erase(std::ranges::unique(places).begin(), places.end());
		// An end no line used can lie on a link by chance, which would split it.
		std::erase_if(places, [&](const Place& place) {
			const auto overlaps = [&](const CutLink& link, const Place& end) {
				return place != end &&
					   intersectSegments(planet, {link.from, link.to}, {place, end}).relation == SegmentRelation::CollinearOverlap;
			};
			return std::ranges::any_of(cut.links, [&](const CutLink& link) {
				return place != link.from && place != link.to && overlaps(link, link.from) && overlaps(link, link.to);
			});
		});
		const auto indexOf = [&places](const Place& place) {
			return static_cast<std::uint32_t>(std::ranges::lower_bound(places, place) - places.begin());
		};
		Drawing drawing;
		for (const CutLink& link : cut.links) {
			drawing.constraints.push_back({indexOf(link.from), indexOf(link.to)});
		}
		drawing.places = std::move(places);
		return drawing;
	}

	// What is wrong with it, or nothing. Every triangle runs the right way round, every edge has its other side but the
	// frame's four, and there are as many triangles as that many places make, so they cover the frame once.
	std::string violation(const PlaceTriangulation& mesh, const std::vector<std::array<std::uint32_t, 2>>& constraints) {
		const std::vector<Place>& places = mesh.vertices;
		if (mesh.triangles.size() != 2 * static_cast<std::size_t>(mesh.frameStart) + 2) {
			return "wrong number of triangles";
		}
		std::vector<int> sides(constraints.size(), 0);
		int				 open = 0;
		for (std::size_t index = 0; index < mesh.triangles.size(); ++index) {
			const CdtTriangle& triangle = mesh.triangles[index];
			if (sideOf(places[triangle.v[0]], places[triangle.v[1]], places[triangle.v[2]]) != Side::Left) {
				return "a triangle runs the wrong way round";
			}
			for (std::size_t edge = 0; edge < 3; ++edge) {
				const std::uint32_t from = triangle.v[edge];
				const std::uint32_t to = triangle.v[(edge + 1) % 3];
				const std::int32_t	tag = triangle.constraint[edge];
				if (tag >= 0) {
					const auto& ends = constraints[static_cast<std::size_t>(tag)];
					if (std::minmax(from, to) != std::minmax(ends[0], ends[1])) {
						return "an edge has another line's tag";
					}
					++sides[static_cast<std::size_t>(tag)];
				}
				if (triangle.neighbor[edge] < 0) {
					++open;
					continue;
				}
				const CdtTriangle& other = mesh.triangles[static_cast<std::size_t>(triangle.neighbor[edge])];
				std::size_t		   back = 0;
				while (back < 3 && (other.v[back] != to || other.v[(back + 1) % 3] != from)) {
					++back;
				}
				if (back == 3 || other.neighbor[back] != static_cast<std::int32_t>(index) || other.constraint[back] != tag) {
					return "the two sides of an edge disagree";
				}
				if (tag < 0 &&
					inCircle(places[triangle.v[0]], places[triangle.v[1]], places[triangle.v[2]], places[other.v[(back + 2) % 3]]) ==
						InCircle::Inside) {
					return "an edge fails the circle test";
				}
			}
		}
		if (open != 4) {
			return "an edge has no other side";
		}
		return std::ranges::all_of(sides, [](int count) { return count == 2; }) ? "" : "a line is missing";
	}

} // namespace

TEST(GlobeConstrainedDelaunay, CutLinesOnEveryKindOfGround) {
	std::mt19937_64	   random(1);
	CdtWorkspace	   workspace;
	PlaceTriangulation mesh;
	int				   otherDiagonal = 0;
	for (const Planet& planet : planets()) {
		for (const Spot& spot : kSpots) {
			const Place middle = placeAtLatitudeLongitude(planet, spot.latitude, spot.longitude);
			for (const double span : {0.05, 3.0, 700.0, 90'000.0}) {
				const Drawing drawing = drawingAt(planet, middle, span, random);
				buildConstrainedDelaunay(planet, drawing.places, drawing.constraints, workspace, mesh);
				ASSERT_EQ(violation(mesh, drawing.constraints), "") << planet.radiusMillimeters() << " " << spot.latitude << " " << span;
				const auto corner = [&mesh](std::uint32_t index) {
					return mesh.vertices[mesh.frameStart + index];
				};
				otherDiagonal += inCircle(corner(0), corner(1), corner(2), corner(3)) == InCircle::Inside ? 1 : 0;
			}
		}
	}
	EXPECT_GT(otherDiagonal, 0) << "no frame needed the diagonal a flat one doesn't use";
}

// One face's places, near enough to its edge that the frame round them reaches onto the next face.
TEST(GlobeConstrainedDelaunay, PlacesByACubesEdge) {
	const Planet			 planet(kEarthRadiusMillimeters);
	const std::int64_t		 radius = planet.radiusMillimeters();
	const std::vector<Place> places{{radius, radius - 90, -40}, {radius, radius - 5000, 0}, {radius, radius - 90, 40}};
	CdtWorkspace			 workspace;
	PlaceTriangulation		 mesh;
	buildConstrainedDelaunay(planet, places, {}, workspace, mesh);
	EXPECT_EQ(violation(mesh, {}), "");
	EXPECT_TRUE(std::ranges::any_of(mesh.vertices, [radius](const Place& corner) { return corner.x != radius; }));
}

TEST(GlobeConstrainedDelaunay, PlacesTooFarApartAreRefused) {
	const Planet	   planet(kEarthRadiusMillimeters);
	CdtWorkspace	   workspace;
	PlaceTriangulation mesh;
	const Place		   here = placeAtLatitudeLongitude(planet, 0.0, 0.0);
	EXPECT_NO_THROW(buildConstrainedDelaunay(planet, {here, placeAtLatitudeLongitude(planet, 0.0, 44.0)}, {}, workspace, mesh));
	EXPECT_THROW(
		buildConstrainedDelaunay(planet, {here, placeAtLatitudeLongitude(planet, 0.0, 46.0)}, {}, workspace, mesh), std::invalid_argument
	);
}
