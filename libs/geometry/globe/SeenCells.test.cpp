#include "SeenCells.h"

#include "../polygon/Polygon.h"
#include "../predicates/Predicates.h"
#include "../visibility/SightPolygon.h"
#include "SightReplay.test.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cstdint>
#include <iterator>
#include <map>
#include <random>
#include <vector>

using namespace geometry;
using namespace geometry::globe;
using namespace geometry::globe::testing;

namespace {

	bool holds(const std::vector<FlatTriangle>& triangles, const Vec2i64& point) {
		return std::ranges::any_of(triangles, [&](const FlatTriangle& triangle) {
			return pointInPolygon(point, Ring(triangle.begin(), triangle.end())) != PointInPolygon::Outside;
		});
	}

	// A crew's walk: discs that run into each other, a gap between them, and a long strip.
	struct Seen {
		Site	   site;
		Frame	   ground;
		SeenGround record;

		explicit Seen(const Site& site)
			: site(site),
			  ground(site.planet, placeAtLatitudeLongitude(site.planet, site.spot.latitude, site.spot.longitude)),
			  record(site.planet) {
			for (const Vec2i64& middle : {Vec2i64{-20'000, -20'000}, {25'000, -18'000}, {24'000, 26'000}, {-24'000, 24'000}, {70'000, 0}}) {
				add(middle, sightPolygon({0, 0}, 27'000));
			}
			add({0, 0}, {{-90'000, -60'000}, {90'000, -61'000}, {90'000, -58'000}, {-90'000, -57'000}});
		}

		void add(const Vec2i64& middle, const Ring& shape) { record.add(Frame(site.planet, ground.toPlace(middle)), std::array{shape}); }

		SpaceBox view(std::int64_t reach) const { return boxAt(site.planet, directionOf(ground.origin())).grown(reach); }

		// Whether a place is so near the edge that a millimetre decides.
		bool isByTheEdge(const Vec2i64& point, const std::vector<FlatEdge>& edges) const {
			return std::ranges::any_of(edges, [&](const FlatEdge& edge) {
				return withinDistanceOfSegment(point, edge.first, edge.second, 5);
			});
		}
	};

} // namespace

// What the cells cover, each in its own frame, is what the record holds, along the lines where two cells meet as well.
TEST(SeenCells, CoverWhatIsSeenAndNoMore) {
	std::mt19937_64 random(1'723);
	for (const Site& site : sites()) {
		SCOPED_TRACE(site.spot.latitude);
		const Seen			  seen(site);
		const SeenCells		  cells(site.planet, seen.record);
		std::vector<FlatEdge> edges;
		appendSeenEdges(seen.record, seen.ground, 200'000, edges);
		std::vector<FlatTriangle> whole;
		appendSeenTriangles(seen.record, site.planet, seen.ground, 200'000, whole);

		struct Drawn {
			Frame					  frame;
			std::vector<FlatTriangle> triangles;
		};
		std::vector<Drawn>	 drawn;
		std::vector<Vec2i64> spots;
		for (const SeenCell& cell : cells.near(seen.view(200'000))) {
			Drawn& piece = drawn.emplace_back(Drawn{cells.frame(cell), {}});
			cells.appendTriangles(cell, piece.triangles);
			std::int64_t farthest = 0;
			for (const FlatTriangle& triangle : piece.triangles) {
				for (const Vec2i64& corner : triangle) {
					farthest = std::max({farthest, std::abs(corner.x), std::abs(corner.y)});
				}
			}
			EXPECT_LE(farthest, SeenCells::kCellMillimeters);
			// Where the cuts are.
			for (std::size_t index = 0; index < piece.triangles.size(); index += 4) {
				const FlatTriangle& triangle = piece.triangles[index];
				spots.push_back(seen.ground.toMillimeters(piece.frame.toPlace(triangle[1])));
				spots.push_back(seen.ground.toMillimeters(
					piece.frame.toPlace(Vec2i64{(triangle[0].x + triangle[1].x) / 2, (triangle[0].y + triangle[1].y) / 2})
				));
			}
		}
		EXPECT_GT(drawn.size(), 20U);
		for (int count = 0; count < 1'000; ++count) {
			spots.push_back({wholeBetween(random, -110'000, 110'000), wholeBetween(random, -70'000, 70'000)});
		}
		int seenSpots = 0;
		int unseenSpots = 0;
		for (const Vec2i64& spot : spots) {
			if (seen.isByTheEdge(spot, edges)) {
				continue;
			}
			const Place place = seen.ground.toPlace(spot);
			const bool	isSeen = seen.record.holds(place);
			const bool	isDrawn =
				std::ranges::any_of(drawn, [&](const Drawn& piece) { return holds(piece.triangles, piece.frame.toMillimeters(place)); });
			ASSERT_EQ(isDrawn, isSeen) << spot.x << ", " << spot.y;
			ASSERT_EQ(holds(whole, spot), isSeen) << "in one frame: " << spot.x << ", " << spot.y;
			++(isSeen ? seenSpots : unseenSpots);
		}
		EXPECT_GT(seenSpots, 400);
		EXPECT_GT(unseenSpots, 200);
	}
}

// Every link of the record's edge is in some cell's, with the seen ground on its left.
TEST(SeenCells, EdgesHaveTheSeenGroundOnTheirLeft) {
	for (const Site& site : sites()) {
		SCOPED_TRACE(site.spot.latitude);
		const Seen			  seen(site);
		const SeenCells		  cells(site.planet, seen.record);
		std::vector<FlatEdge> inOne;
		appendSeenEdges(seen.record, seen.ground, 200'000, inOne);
		std::vector<std::pair<Place, Place>> given;
		int									 looked = 0;
		for (const SeenCell& cell : cells.near(seen.view(200'000))) {
			const Frame			  frame = cells.frame(cell);
			std::vector<FlatEdge> edges;
			cells.appendEdges(cell, 0, edges);
			for (const auto& [start, end] : edges) {
				given.emplace_back(frame.toPlace(start), frame.toPlace(end));
				const glm::dvec2 way(static_cast<double>(end.x - start.x), static_cast<double>(end.y - start.y));
				if (glm::length(way) < 500.0) {
					continue;
				}
				const glm::dvec2 middle = glm::dvec2(static_cast<double>(start.x), static_cast<double>(start.y)) + way * 0.5;
				const glm::dvec2 aside = glm::normalize(glm::dvec2(-way.y, way.x)) * 6.0;
				EXPECT_TRUE(seen.record.holds(frame.toPlace((middle + aside) / 1000.0)));
				EXPECT_FALSE(seen.record.holds(frame.toPlace((middle - aside) / 1000.0)));
				++looked;
			}
		}
		EXPECT_GT(looked, 100);
		for (const auto& [start, end] : inOne) {
			const auto isThere = [&](const std::pair<Place, Place>& edge) {
				return groundDistanceMeters(site.planet, edge.first, seen.ground.toPlace(start)) < 0.005 &&
					   groundDistanceMeters(site.planet, edge.second, seen.ground.toPlace(end)) < 0.005;
			};
			EXPECT_TRUE(std::ranges::any_of(given, isThere));
		}
	}
}

// A cell far from the shape that goes in keeps its edge and what it covers, so what was made from it can stay.
TEST(SeenCells, OnlyCellsByAChangeChange) {
	std::mt19937_64 random(1'724);
	for (const Site& site : sites()) {
		SCOPED_TRACE(site.spot.latitude);
		Seen			seen(site);
		const SeenCells cells(site.planet, seen.record);
		struct Before {
			std::vector<FlatEdge>	  edges;
			std::vector<FlatTriangle> triangles;
		};
		std::map<SeenCell, Before> before;
		for (const SeenCell& cell : cells.near(seen.view(200'000))) {
			Before& held = before[cell];
			cells.appendEdges(cell, 0, held.edges);
			cells.appendTriangles(cell, held.triangles);
		}
		const Vec2i64  middle{0, 0};
		const Ring	   shape = sightPolygon({0, 0}, 12'000);
		const Frame	   eye(site.planet, seen.ground.toPlace(middle));
		const SpaceBox changed = SeenShape(site.planet, eye, shape).box.grown(2);
		seen.add(middle, shape);
		int kept = 0;
		int moved = 0;
		for (const auto& [cell, held] : before) {
			std::vector<FlatEdge>	  edges;
			std::vector<FlatTriangle> triangles;
			cells.appendEdges(cell, 0, edges);
			cells.appendTriangles(cell, triangles);
			std::vector<FlatEdge> was = held.edges;
			std::ranges::sort(was);
			std::ranges::sort(edges);
			if (cells.box(cell).meets(changed)) {
				moved += was != edges ? 1 : 0;
				continue;
			}
			++kept;
			EXPECT_EQ(was, edges);
			for (int count = 0; count < 200; ++count) {
				const Vec2i64 spot{wholeBetween(random, -16'000, 16'000), wholeBetween(random, -16'000, 16'000)};
				const bool	  isByAnEdge = std::ranges::any_of(edges, [&](const FlatEdge& edge) {
					   return withinDistanceOfSegment(spot, edge.first, edge.second, 5);
				   });
				if (!isByAnEdge) {
					EXPECT_EQ(holds(held.triangles, spot), holds(triangles, spot));
				}
			}
		}
		EXPECT_GT(kept, 10);
		EXPECT_GT(moved, 0);
	}
}

TEST(SeenCells, NoneWhereNothingIsSeen) {
	for (const Site& site : sites()) {
		const Seen		seen(site);
		const SeenCells cells(site.planet, seen.record);
		EXPECT_TRUE(cells.near(boxAt(site.planet, directionOf(seen.ground.toPlace(Vec2i64{0, 600'000}))).grown(100'000)).empty());
		const std::vector<SeenCell> all = cells.near(seen.view(200'000));
		const std::vector<SeenCell> some = cells.near(seen.view(20'000));
		EXPECT_LT(some.size(), all.size());
		EXPECT_TRUE(std::ranges::includes(all, some));
	}
}
