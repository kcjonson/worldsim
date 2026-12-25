#include "SeenCells.h"

#include "../polygon/Polygon.h"
#include "../predicates/Predicates.h"
#include "../visibility/SightPolygon.h"
#include "SightReplay.test.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <map>
#include <random>
#include <tuple>
#include <utility>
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

	double lengthOf(const FlatEdge& edge) {
		return distanceToSegment(edge.second, edge.first, edge.first);
	}

	constexpr std::int64_t kRounding = 3;

	// Whether an edge is part of another that runs the same way.
	bool liesAlong(const FlatEdge& part, const FlatEdge& whole) {
		return withinDistanceOfSegment(part.first, whole.first, whole.second, kRounding) &&
			   withinDistanceOfSegment(part.second, whole.first, whole.second, kRounding) &&
			   dot(part.second - part.first, whole.second - whole.first).sign() > 0;
	}

	// Whether one edge has all of another, spot by spot. A link cut elsewhere is rounded anew, and where it crosses the side of a
	// cell slips by that and a little more.
	constexpr std::int64_t kSlip = 5;
	bool				   holdsAll(const std::vector<FlatEdge>& edges, const std::vector<FlatEdge>& others) {
		  return std::ranges::all_of(others, [&](const FlatEdge& other) {
			  const Vec2i64		 way = other.second - other.first;
			  const std::int64_t steps = std::llround(lengthOf(other)) / 200 + 1;
			  for (std::int64_t step = 0; step <= steps; ++step) {
				  const Vec2i64 spot = other.first + Vec2i64{way.x * step / steps, way.y * step / steps};
				  if (std::ranges::none_of(edges, [&](const FlatEdge& edge) {
						  return withinDistanceOfSegment(spot, edge.first, edge.second, kSlip);
					  })) {
					  return false;
				  }
			  }
			  return true;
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

// The record's edge is in the cells' once over, each piece of it ending where the next cell's begins, with the seen ground on
// its left.
TEST(SeenCells, EdgesMeetAndHaveTheSeenGroundOnTheirLeft) {
	for (const Site& site : sites()) {
		SCOPED_TRACE(site.spot.latitude);
		const Seen			  seen(site);
		const SeenCells		  cells(site.planet, seen.record);
		std::vector<FlatEdge> inOne;
		appendSeenEdges(seen.record, seen.ground, 200'000, inOne);
		std::vector<FlatEdge> given;
		int					  looked = 0;
		for (const SeenCell& cell : cells.near(seen.view(200'000))) {
			const Frame			  frame = cells.frame(cell);
			std::vector<FlatEdge> edges;
			cells.appendEdges(cell, 0, edges);
			for (const auto& [start, end] : edges) {
				EXPECT_LE(std::max({std::abs(start.x), std::abs(start.y), std::abs(end.x), std::abs(end.y)}), SeenCells::kCellMillimeters);
				given.emplace_back(seen.ground.toMillimeters(frame.toPlace(start)), seen.ground.toMillimeters(frame.toPlace(end)));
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
		int cuts = 0;
		for (const FlatEdge& link : inOne) {
			const double						   length = lengthOf(link);
			std::vector<std::pair<double, double>> parts;
			for (const FlatEdge& piece : given) {
				if (liesAlong(piece, link)) {
					parts.emplace_back(
						distanceToSegment(piece.first, link.first, link.first), distanceToSegment(piece.second, link.first, link.first)
					);
				}
			}
			std::ranges::sort(parts);
			double reached = 0.0;
			for (const auto& [from, to] : parts) {
				EXPECT_NEAR(from, reached, 4.0);
				reached = to;
			}
			EXPECT_NEAR(reached, length, 4.0);
			cuts += static_cast<int>(parts.size()) - 1;
		}
		EXPECT_GT(cuts, 10);
	}
}

// Along the equator or the line between two faces of the cube two cells share the whole of an edge, and one of them has it.
TEST(SeenCells, AnEdgeBetweenTwoCellsIsInOneOfThem) {
	const Planet planet(kEarthRadiusMillimeters / 10);
	const auto	 at = [&](double latitude, double longitude) {
		  return placeAtLatitudeLongitude(planet, latitude, longitude);
	};
	constexpr double kStep = 0.0002; // of a degree: some 2 m
	for (const auto& [latitude, longitude, isAlongTheEquator] :
		 {std::tuple{0.0, 10.0, true},
		  {0.0, 100.0, true},
		  {0.0, -170.0, true},
		  {10.0, 45.0, false},
		  {10.0, 135.0, false},
		  {10.0, -45.0, false},
		  {10.0, -135.0, false}}) {
		SCOPED_TRACE(longitude);
		SeenGround	record(planet);
		const Frame frame(planet, at(latitude, longitude));
		const auto	corner = [&](double along, double across) {
			 return frame.toMillimeters(
				 isAlongTheEquator ? at(across * kStep, longitude + along * kStep) : at(latitude + along * kStep, longitude + across * kStep)
			 );
		};
		Ring shape{corner(0.0, 0.0), corner(1.0, 0.0), corner(1.0, 1.0), corner(0.0, 1.0)};
		if (cross(shape[1] - shape[0], shape[2] - shape[0]).sign() < 0) {
			std::ranges::reverse(shape);
		}
		record.add(frame, std::array{shape});
		const SeenCells cells(planet, record);
		double			length = 0.0;
		for (const SeenCell& cell : cells.near(boxAt(planet, directionOf(frame.origin())).grown(10'000))) {
			std::vector<FlatEdge> edges;
			cells.appendEdges(cell, 0, edges);
			for (const FlatEdge& edge : edges) {
				length += lengthOf(edge);
			}
		}
		double round = 0.0;
		for (std::size_t side = 0; side < shape.size(); ++side) {
			round += lengthOf({shape[side], shape[(side + 1) % shape.size()]});
		}
		EXPECT_NEAR(length, round, 10.0);
	}
}

// The margin is measured on the ground, and holds what the next cells have there.
TEST(SeenCells, EdgesRoundACellAreThoseOfItsNeighbours) {
	constexpr std::int64_t kMargin = 2'000;
	for (const Site& site : sites()) {
		SCOPED_TRACE(site.spot.latitude);
		const Seen					seen(site);
		const SeenCells				cells(site.planet, seen.record);
		const std::vector<SeenCell> all = cells.near(seen.view(200'000));
		int							beyond = 0;
		for (const SeenCell& cell : all) {
			const Frame			  frame = cells.frame(cell);
			std::vector<FlatEdge> own;
			std::vector<FlatEdge> wide;
			cells.appendEdges(cell, 0, own);
			cells.appendEdges(cell, kMargin, wide);
			for (const FlatEdge& edge : wide) {
				for (const Vec2i64& end : {edge.first, edge.second}) {
					const SpaceBox spot = boxAt(site.planet, directionOf(frame.toPlace(end)));
					EXPECT_TRUE(cells.box(cell).grown(2 * kMargin).meets(spot));
				}
			}
			for (const SeenCell& other : all) {
				if (other == cell || !cells.box(cell).grown(kMargin).meets(cells.box(other))) {
					continue;
				}
				const Frame			  otherFrame = cells.frame(other);
				std::vector<FlatEdge> theirs;
				cells.appendEdges(other, 0, theirs);
				for (const FlatEdge& edge : theirs) {
					for (const Vec2i64& end : {edge.first, edge.second}) {
						const Vec2i64 spot = frame.toMillimeters(otherFrame.toPlace(end));
						const auto	  isWithin = [&](const std::vector<FlatEdge>& edges, std::int64_t reach) {
							   return std::ranges::any_of(edges, [&](const FlatEdge& one) {
								   return withinDistanceOfSegment(spot, one.first, one.second, reach);
							   });
						};
						if (isWithin(own, kMargin - 5)) {
							EXPECT_TRUE(isWithin(wide, 3));
							beyond += isWithin(own, 3) ? 0 : 1;
						}
					}
				}
			}
		}
		EXPECT_GT(beyond, 10);
	}
}

// A cell away from what goes in keeps its edge and what it covers, so what was made from it can stay, even where a link of its
// edge is cut short far outside it.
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
		int kept = 0;
		int moved = 0;
		int cutShort = 0;
		// Between the crew's discs, then on the long strip, and at its end.
		for (const Vec2i64& middle : {Vec2i64{0, 0}, {2'000, -59'000}, {80'000, -58'000}, {-88'000, -61'000}}) {
			std::map<SeenCell, Before> before;
			for (const SeenCell& cell : cells.near(seen.view(200'000))) {
				Before& held = before[cell];
				cells.appendEdges(cell, 0, held.edges);
				cells.appendTriangles(cell, held.triangles);
			}
			const std::vector<Segment> linksBefore = seen.record.mesh().meshEdgesNear(seen.view(200'000));
			const Ring				   shape = sightPolygon({0, 0}, middle == Vec2i64{0, 0} ? 12'000 : 5'000);
			const Frame				   eye(site.planet, seen.ground.toPlace(middle));
			const SpaceBox			   changed = SeenShape(site.planet, eye, shape).box.grown(2);
			seen.add(middle, shape);
			const std::vector<Segment> linksAfter = seen.record.mesh().meshEdgesNear(seen.view(200'000));
			for (const auto& [cell, held] : before) {
				std::vector<FlatEdge>	  edges;
				std::vector<FlatTriangle> triangles;
				cells.appendEdges(cell, 0, edges);
				cells.appendTriangles(cell, triangles);
				const bool isSame = holdsAll(edges, held.edges) && holdsAll(held.edges, edges);
				if (cells.box(cell).meets(changed)) {
					moved += isSame ? 0 : 1;
					continue;
				}
				++kept;
				EXPECT_TRUE(isSame);
				cutShort += std::ranges::any_of(linksBefore, [&](const Segment& link) {
					return boxRound(site.planet, std::array{link.start, link.end}).meets(cells.box(cell)) &&
						   std::ranges::none_of(linksAfter, [&](const Segment& now) {
							   return now.start == link.start && now.end == link.end;
						   });
				});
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
		}
		EXPECT_GT(kept, 40);
		EXPECT_GT(moved, 0);
		EXPECT_GT(cutShort, 2);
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
