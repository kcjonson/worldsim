#include "SightBodies.h"

#include "../offset/WallOffset.h"
#include "../polygon/Polygon.h"
#include "../visibility/ForestDepth.h"
#include "../visibility/SightPolygon.h"
#include "../visibility/Visibility.h"
#include "SightReplay.test.h"
#include "StructureJoin.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <iterator>
#include <numbers>
#include <random>
#include <span>
#include <utility>
#include <vector>

using namespace geometry;
using namespace geometry::globe;
using namespace geometry::globe::testing;

namespace {

	constexpr std::int64_t kSight = 30'000;

	Vec2i64 turned(double x, double y, double angle) {
		return {std::llround(x * std::cos(angle) - y * std::sin(angle)), std::llround(x * std::sin(angle) + y * std::cos(angle))};
	}

	// Walls as a structure keeps them, and the openings in them that sight goes through.
	struct Walls {
		std::vector<WallSegment>		  segments;
		std::vector<std::vector<WallGap>> openings;
		std::vector<std::size_t>		  shut; // those whose openings have a leaf in them

		void add(const Vec2i64& from, const Vec2i64& to, std::int64_t halfThickness = 100, std::vector<WallGap> gaps = {}) {
			segments.push_back({from, to, halfThickness});
			openings.push_back(std::move(gaps));
		}

		// One body for each connected graph.
		std::vector<SightBody> bodies(const Frame& frame) const {
			std::vector<SightBody> out;
			for (const std::vector<std::size_t>& graph : connectedWallGraphs(segments)) {
				std::vector<WallSegment>		  members;
				std::vector<std::vector<WallGap>> gaps;
				for (const std::size_t wall : graph) {
					members.push_back(segments[wall]);
					gaps.push_back(openings[wall]);
				}
				SightBody& body = out.emplace_back();
				for (const OutlineEdge& edge :
					 wallPiecesAndOutline(members, gaps, resolveWallBands(members, kDefaultMiterLimit, gaps)).outline) {
					body.edges.push_back({frame.toPlace(edge.from), frame.toPlace(edge.to)});
				}
			}
			return out;
		}

		// The leaves, 5 mm into the wall at each end.
		std::vector<SightBody> leaves(const Frame& frame, std::int32_t letInto) const {
			std::vector<SightBody> out;
			for (const std::size_t wall : shut) {
				const WallSegment& segment = segments[wall];
				const Vec2i64	   way = segment.b - segment.a;
				const double	   length = std::sqrt(dot(way, way).toDouble());
				const auto		   at = [&](std::int64_t along) {
					return segment.a + Vec2i64{
										   std::llround(static_cast<double>(way.x) * static_cast<double>(along) / length),
										   std::llround(static_cast<double>(way.y) * static_cast<double>(along) / length)
									   };
				};
				for (const WallGap& gap : openings[wall]) {
					const Ring ring = band(at(gap.fromMm - 5), at(gap.toMm + 5), segment.halfThicknessMm);
					SightBody& leaf = out.emplace_back();
					leaf.letInto = letInto;
					for (std::size_t corner = 0; corner < ring.size(); ++corner) {
						leaf.edges.push_back({frame.toPlace(ring[corner]), frame.toPlace(ring[(corner + 1) % ring.size()])});
					}
				}
			}
			return out;
		}
	};

	// Rooms 3 to 7 m across, some with doors or windows in their walls and every other one of those shut, at any angle.
	Walls house(std::mt19937_64& random) {
		Walls					  walls;
		const double			  angle = random() % 4 == 0 ? 0.0 : between(random, 0.0, 2.0 * std::numbers::pi);
		std::vector<std::int64_t> across{0};
		std::vector<std::int64_t> down{0};
		for (std::uint64_t left = 1 + random() % 3; left > 0; --left) {
			across.push_back(across.back() + wholeBetween(random, 3'000, 7'000));
		}
		for (std::uint64_t left = 1 + random() % 2; left > 0; --left) {
			down.push_back(down.back() + wholeBetween(random, 3'000, 7'000));
		}
		const auto wall = [&](std::int64_t fromX, std::int64_t fromY, std::int64_t toX, std::int64_t toY) {
			std::vector<WallGap> gaps;
			if (random() % 2 == 0) {
				const std::int64_t start = wholeBetween(random, 500, toX - fromX + toY - fromY - 1'500);
				gaps.push_back({start, start + 900});
				if (walls.segments.size() % 2 == 0) {
					walls.shut.push_back(walls.segments.size());
				}
			}
			const auto corner = [&](std::int64_t x, std::int64_t y) {
				return turned(static_cast<double>(x), static_cast<double>(y), angle);
			};
			walls.add(corner(fromX, fromY), corner(toX, toY), 100, std::move(gaps));
		};
		for (std::size_t column = 0; column < across.size(); ++column) {
			for (std::size_t row = 0; row < down.size(); ++row) {
				if (row + 1 < down.size()) {
					wall(across[column], down[row], across[column], down[row + 1]);
				}
				if (column + 1 < across.size()) {
					wall(across[column], down[row], across[column + 1], down[row]);
				}
			}
		}
		return walls;
	}

	SightBody trunk(const Frame& frame, const Vec2i64& middle, double radius, bool isOpaque) {
		std::vector<Place> corners;
		for (int corner = 0; corner < 8; ++corner) {
			corners.push_back(frame.toPlace(middle + turned(radius, 0.0, corner * std::numbers::pi / 4.0)));
		}
		SightBody body{.isOpaque = isOpaque};
		for (std::size_t corner = 0; corner < corners.size(); ++corner) {
			body.edges.push_back({corners[corner], corners[(corner + 1) % corners.size()]});
		}
		return body;
	}

	// Every edge of the opaque bodies in the eye's frame, whichever way it faces and however far.
	std::vector<OccluderSegment> everyEdge(const Frame& eye, const std::vector<SightBody>& bodies) {
		std::vector<OccluderSegment> edges;
		for (const SightBody& body : bodies) {
			for (const Segment& line : body.edges) {
				const OccluderSegment edge{eye.toMillimeters(line.start), eye.toMillimeters(line.end)};
				if (body.isOpaque && edge.a != edge.b) {
					edges.push_back(edge);
				}
			}
		}
		return edges;
	}

	bool isNear(const std::vector<OccluderSegment>& edges, const Vec2i64& point, std::int64_t millimeters) {
		return std::ranges::any_of(edges, [&](const OccluderSegment& edge) {
			return withinDistanceOfSegment(point, edge.a, edge.b, millimeters);
		});
	}

} // namespace

// Houses that stand apart and that run into each other, and trunks. Whether a place is seen is asked of the places
// themselves: whether the line there meets any edge. No eye is on a wall, and no line passes within 5 mm of a corner.
TEST(SightBodies, SeesWhatNothingStandsInFrontOf) {
	std::mt19937_64 random(1'664);
	int				seen = 0;
	int				hidden = 0;
	int				looks = 0;
	int				backsHidden = 0;
	std::int64_t	edgesInReach = 0;
	std::int64_t	edgesGiven = 0;
	double			worst = 0.0;
	for (int round = 0; round < 2; ++round) {
		for (const Site& site : sites()) {
			const Frame			   ground(site.planet, placeAtLatitudeLongitude(site.planet, site.spot.latitude, site.spot.longitude));
			std::vector<SightBody> standing;
			std::vector<Vec2i64>   middles;
			const std::int64_t	   spread = std::min<std::int64_t>(site.spread, 15'000);
			for (int count = 0; count < 3; ++count) {
				const Vec2i64 at{wholeBetween(random, -spread, spread), wholeBetween(random, -spread, spread)};
				Walls		  walls = house(random);
				for (WallSegment& wall : walls.segments) {
					wall.a = wall.a + at;
					wall.b = wall.b + at;
					middles.push_back(wall.a + turned(1'200.0, 0.0, between(random, 0.0, 6.28)));
				}
				const auto			   housed = static_cast<std::int32_t>(standing.size()); // the ids are handed out in order
				std::vector<SightBody> graphs = walls.bodies(ground);
				ASSERT_EQ(graphs.size(), 1U);
				standing.push_back(std::move(graphs.front()));
				std::ranges::move(walls.leaves(ground, housed), std::back_inserter(standing));
			}
			for (int count = 0; count < 7; ++count) {
				standing.push_back(trunk(
					ground,
					{wholeBetween(random, -25'000, 25'000), wholeBetween(random, -25'000, 25'000)},
					count % 2 == 0 ? 400.0 : 150.0,
					count % 2 == 0
				));
			}
			SightBodies bodies(site.planet);
			for (const SightBody& body : standing) {
				bodies.add(body);
			}
			for (const Vec2i64& middle : middles) {
				const Frame						   eye(site.planet, ground.toPlace(middle));
				const std::vector<OccluderSegment> all = everyEdge(eye, standing);
				if (isNear(all, {0, 0}, 5)) {
					continue;
				}
				const SightBodies::Occluders occluders = bodies.facing(eye, kSight);
				const Ring					 look = computeVisibilityPolygon({0, 0}, kSight, occluders.edges);
				++looks;
				backsHidden += occluders.backsHidden ? 1 : 0;
				edgesGiven += static_cast<std::int64_t>(occluders.edges.size());
				edgesInReach += std::ranges::count_if(all, [](const OccluderSegment& edge) {
					return withinDistanceOfSegment({0, 0}, edge.a, edge.b, kSight);
				});
				worst = std::max(worst, Reaches::areaBetween(look, computeVisibilityPolygon({0, 0}, kSight, all), kSight));

				for (int count = 0; count < 60; ++count) {
					// Half of them just past a corner, which is where a line is nearly stopped.
					Vec2i64 target{wholeBetween(random, -21'000, 21'000), wholeBetween(random, -21'000, 21'000)};
					if (count % 2 == 0) {
						const Vec2i64& corner = all[random() % all.size()].a;
						const double   farther = between(random, 1.05, 1.6);
						target = {
							std::llround(static_cast<double>(corner.x) * farther) + wholeBetween(random, -20, 20),
							std::llround(static_cast<double>(corner.y) * farther) + wholeBetween(random, -20, 20)
						};
					}
					if (!withinDistanceOfSegment(target, {0, 0}, {0, 0}, sightInradius(kSight) - 5) || isNear(all, target, 5) ||
						std::ranges::any_of(all, [&](const OccluderSegment& edge) {
							return withinDistanceOfSegment(edge.a, {0, 0}, target, 5);
						})) {
						continue;
					}
					const Segment line{eye.origin(), eye.toPlace(target)};
					const bool	  isStopped = std::ranges::any_of(standing, [&](const SightBody& body) {
						return body.isOpaque && std::ranges::any_of(body.edges, [&](const Segment& edge) {
							return intersectSegments(site.planet, line, edge).relation != SegmentRelation::Disjoint;
						});
					});
					ASSERT_EQ(pointInPolygon(target, look) == PointInPolygon::Outside, isStopped)
						<< "latitude " << site.spot.latitude << ", (" << target.x << ", " << target.y << ")";
					++(isStopped ? hidden : seen);
				}
			}
		}
	}
	EXPECT_GT(seen, 1'000);
	EXPECT_GT(hidden, 1'000);
	EXPECT_GT(backsHidden, looks / 4);
	// The faces left out move what is seen by the rounding of a corner.
	EXPECT_LT(worst, 2.0 * kSight * std::numbers::pi);
	std::printf(
		"[sight bodies] %d looks, %d with back faces left out, %.1f edges in reach and %.1f given; %d targets seen and %d hidden; "
		"at most %.0f mm2 from the look at every face\n",
		looks,
		backsHidden,
		static_cast<double>(edgesInReach) / looks,
		static_cast<double>(edgesGiven) / looks,
		seen,
		hidden,
		worst
	);
}

// Where the faces that look away are needed.
TEST(SightBodies, KeepsBackFacesWhereTheyCount) {
	struct Case {
		Walls		 walls;
		Vec2i64		 eye;
		std::int64_t sight;
	};
	std::vector<Case> cases;
	{
		Case& along = cases.emplace_back(Case{{}, {1467, 595}, 10'000}); // a third of a millimetre off a lone wall's face
		along.walls.add({0, 0}, {3000, 1000});
	}
	{
		Case& two = cases.emplace_back(Case{{}, {-2708, 30284}, 30'500}); // two graphs that overlap
		two.walls.add({0, 0}, {3970, 487});
		two.walls.add({988, 159}, {4958, 646}, 150);
	}
	{
		Case& one = cases.emplace_back(cases.back()); // the same as one graph
		one.walls.add({0, 0}, {0, -3000});
		one.walls.add({0, -3000}, {4958, -3000});
		one.walls.add({4958, -3000}, {4958, 646});
	}
	for (const Site& site : sites()) {
		const Frame ground(site.planet, placeAtLatitudeLongitude(site.planet, site.spot.latitude, site.spot.longitude));
		for (const Case& at : cases) {
			SightBodies					 bodies(site.planet);
			const std::vector<SightBody> standing = at.walls.bodies(ground);
			for (const SightBody& body : standing) {
				bodies.add(body);
			}
			const Frame					 eye(site.planet, ground.toPlace(at.eye));
			const SightBodies::Occluders occluders = bodies.facing(eye, at.sight);
			EXPECT_FALSE(occluders.backsHidden);
			EXPECT_LT(
				Reaches::areaBetween(
					computeVisibilityPolygon({0, 0}, at.sight, occluders.edges),
					computeVisibilityPolygon({0, 0}, at.sight, everyEdge(eye, standing)),
					static_cast<double>(at.sight)
				),
				1.0
			);
		}
	}
}

// Two walls of one structure that touch without a shared corner, a thick one's end against a thin one's. Rounded in the
// eye's frame the ends can part by a millimetre. The structure joined to itself closes that.
TEST(SightBodies, WallsThatOnlyTouchAreJoined) {
	std::mt19937_64 random(21);
	int				looks = 0;
	int				leaksUnjoined = 0;
	for (const Site& site : sites()) {
		const Frame ground(site.planet, placeAtLatitudeLongitude(site.planet, site.spot.latitude, site.spot.longitude));
		for (int count = 0; count < 20; ++count) {
			const double angle = between(random, 0.0, 6.28);
			const Ring	 thin = band(turned(-9'000.0, 0.0, angle), {0, 0}, 100);
			const Ring	 thick = band({0, 0}, turned(9'000.0, 0.0, angle), 150);
			SightBodies	 bodies(site.planet);
			const auto	 add = [&](const std::vector<Place>& corners) {
				  SightBody body{.isOpaque = true};
				  for (std::size_t corner = 0; corner < corners.size(); ++corner) {
					  body.edges.push_back({corners[corner], corners[(corner + 1) % corners.size()]});
				  }
				  bodies.add(body);
			};
			for (const Ring* ring : {&thin, &thick}) {
				std::vector<Place> corners;
				for (const Vec2i64& corner : *ring) {
					corners.push_back(ground.toPlace(corner));
				}
				add(corners);
			}
			std::vector<Frame> eyes;
			for (int spot = 0; spot < 20; ++spot) {
				eyes.emplace_back(site.planet, ground.toPlace(turned(between(random, -6.0, 6.0), between(random, 400.0, 6'000.0), angle)));
			}
			const auto leaks = [&] {
				int out = 0;
				for (const Frame& eye : eyes) {
					const Ring look = computeVisibilityPolygon({0, 0}, kSight, bodies.facing(eye, kSight).edges);
					out += std::ranges::any_of(look, [&](const Vec2i64& corner) {
						const glm::dvec2 seen = ground.toMeters(eye.toPlace(corner));
						const double	 across = seen.y * std::cos(angle) - seen.x * std::sin(angle);
						const double	 along = seen.x * std::cos(angle) + seen.y * std::sin(angle);
						return across < -0.2 && std::abs(along) < 5.0;
					});
				}
				return out;
			};
			looks += static_cast<int>(eyes.size());
			leaksUnjoined += leaks();
			for (const JoinPiece& piece :
				 joinPieces(site.planet, {ground, std::span(&thin, 1)}, {ground, std::span(&thick, 1)})) {
				add(piece.corners);
			}
			EXPECT_EQ(leaks(), 0);
		}
	}
	std::printf("[sight bodies] %d looks at walls that only touch; %d leak unjoined\n", looks, leaksUnjoined);
}

// A leaf overlaps the wall it is let into, and a look in reach of it goes without the faces that look away as it does with no
// leaf there. Anything else that runs into either still counts.
TEST(SightBodies, ALeafInItsWallKeepsBackFacesHidden) {
	Walls walls;
	walls.add({-4000, 0}, {4000, 0}, 100, {{3550, 4450}});
	walls.shut = {0};
	for (const Site& site : sites()) {
		const Frame		   ground(site.planet, placeAtLatitudeLongitude(site.planet, site.spot.latitude, site.spot.longitude));
		SightBodies		   bodies(site.planet);
		const std::int32_t wall = bodies.add(walls.bodies(ground).front());
		const SightBody	   shape = walls.leaves(ground, wall).front();
		const std::int32_t leaf = bodies.add(shape);
		const Frame		   eye(site.planet, ground.toPlace(Vec2i64{700, 3000}));
		const Vec2i64	   behind = eye.toMillimeters(ground.toPlace(Vec2i64{-200, -1000}));
		const auto		   seesBehind = [&](std::span<const std::int32_t> leftOut) {
			const Ring look = computeVisibilityPolygon({0, 0}, kSight, bodies.facing(eye, kSight, leftOut).edges);
			return pointInPolygon(behind, look) != PointInPolygon::Outside;
		};
		EXPECT_TRUE(bodies.facing(eye, kSight).backsHidden);
		EXPECT_FALSE(seesBehind({}));
		EXPECT_TRUE(seesBehind(std::array{leaf}));
		EXPECT_TRUE(bodies.insideSolid(ground.origin()));
		EXPECT_FALSE(bodies.insideSolid(ground.origin(), std::array{leaf}));

		const std::int32_t post = bodies.add(trunk(ground, {0, 0}, 300.0, true));
		EXPECT_FALSE(bodies.facing(eye, kSight).backsHidden) << "a post through the leaf";
		bodies.remove(post);
		EXPECT_TRUE(bodies.facing(eye, kSight).backsHidden);
		bodies.remove(leaf);
		EXPECT_TRUE(seesBehind({}));

		SightBody loose = shape;
		loose.letInto.reset();
		bodies.add(loose);
		EXPECT_FALSE(bodies.facing(eye, kSight).backsHidden) << "one that isn't let into the wall";
	}
}

TEST(SightBodies, SolidIsTheWallAndNotTheRoom) {
	Walls walls;
	walls.add({0, 0}, {4000, 0}, 100, {{1500, 2500}});
	walls.add({4000, 0}, {4000, 4000});
	walls.add({4000, 4000}, {0, 4000});
	walls.add({0, 4000}, {0, 0});
	for (const Site& site : sites()) {
		const Frame ground(site.planet, placeAtLatitudeLongitude(site.planet, site.spot.latitude, site.spot.longitude));
		SightBodies bodies(site.planet);
		for (const SightBody& body : walls.bodies(ground)) {
			bodies.add(body);
			for (const Segment& edge : body.edges) {
				EXPECT_TRUE(bodies.insideSolid(edge.start)) << "a corner is on the edge";
			}
		}
		const auto isSolid = [&](const Vec2i64& point) {
			return bodies.insideSolid(ground.toPlace(point));
		};
		EXPECT_TRUE(isSolid({1000, 0}));
		EXPECT_TRUE(isSolid({1000, 97}));
		EXPECT_TRUE(isSolid({0, 0}));
		EXPECT_TRUE(isSolid({4000, 4000}));
		EXPECT_FALSE(isSolid({2000, 0})) << "the doorway";
		EXPECT_FALSE(isSolid({1000, 103}));
		EXPECT_FALSE(isSolid({2000, 2000})) << "the room's floor";
		EXPECT_FALSE(isSolid({-3000, 2000}));
		EXPECT_FALSE(bodies.facing(Frame(site.planet, ground.toPlace(Vec2i64{1000, 0})), kSight).backsHidden) << "an eye in the wall";
	}
}

// Bodies come and go, and what is left is as if the others had never been there.
TEST(SightBodies, ComeAndGo) {
	const Site&		site = sites()[2];
	const Frame		ground(site.planet, placeAtLatitudeLongitude(site.planet, site.spot.latitude, site.spot.longitude));
	const SightBody wide = trunk(ground, {3'000, 0}, 500.0, true);
	const SightBody touching = trunk(ground, {3'900, 0}, 500.0, true);
	const SightBody thin = trunk(ground, {2'800, 100}, 150.0, false);
	SightBodies		bodies(site.planet);
	const auto		look = [&] {
		 return bodies.facing(ground, kSight);
	};

	EXPECT_TRUE(look().edges.empty());
	EXPECT_FALSE(look().backsHidden);
	const std::int32_t thinId = bodies.add(thin);
	EXPECT_TRUE(look().edges.empty()) << "a thin body stops nothing";
	const std::int32_t wideId = bodies.add(wide);
	const std::size_t  alone = look().edges.size();
	EXPECT_TRUE(look().backsHidden);
	EXPECT_LT(alone, wide.edges.size());
	EXPECT_EQ(bodies.within(ground, 2'600), std::vector<std::int32_t>{wideId});
	EXPECT_EQ(bodies.within(ground, kSight).size(), 2U);
	EXPECT_TRUE(bodies.within(ground, 1'000).empty());

	const std::int32_t touchingId = bodies.add(touching);
	EXPECT_FALSE(look().backsHidden) << "the two run into each other";
	EXPECT_EQ(look().edges.size(), wide.edges.size() + touching.edges.size());
	bodies.remove(touchingId);
	EXPECT_TRUE(look().backsHidden);
	EXPECT_EQ(look().edges.size(), alone);
	bodies.remove(wideId);
	bodies.remove(thinId);
	EXPECT_TRUE(look().edges.empty());
	EXPECT_TRUE(bodies.within(ground, kSight).empty());
}

// What a colony of houses costs a look: the walls near it, not every wall there is.
TEST(SightBodies, ReadsWhatIsNear) {
	std::mt19937_64 random(3);
	const Site&		site = sites()[5];
	const Frame		ground(site.planet, placeAtLatitudeLongitude(site.planet, site.spot.latitude, site.spot.longitude));
	SightBodies		bodies(site.planet);
	std::int64_t	edges = 0;
	for (std::int64_t row = 0; row < 8; ++row) {
		for (std::int64_t column = 0; column < 8; ++column) {
			Walls walls = house(random);
			for (WallSegment& wall : walls.segments) {
				wall.a = wall.a + Vec2i64{column * 40'000, row * 40'000};
				wall.b = wall.b + Vec2i64{column * 40'000, row * 40'000};
			}
			for (const SightBody& body : walls.bodies(ground)) {
				edges += static_cast<std::int64_t>(body.edges.size());
				bodies.add(body);
			}
		}
	}
	std::int64_t compared = 0;
	std::int64_t given = 0;
	int			 backsKept = 0;
	for (int count = 0; count < 200; ++count) {
		const Frame eye(site.planet, ground.toPlace(Vec2i64{wholeBetween(random, 0, 280'000), wholeBetween(random, 0, 280'000)}));
		const SightBodies::Occluders occluders = bodies.facing(eye, kSight);
		compared += occluders.boxesCompared;
		given += static_cast<std::int64_t>(occluders.edges.size());
		// The houses touch nowhere, so only an eye in a wall or in line with a face needs the faces that look away.
		const bool isInLine = std::ranges::any_of(occluders.edges, [](const OccluderSegment& edge) {
			return withinDistanceOfSegment({0, 0}, edge.a - (edge.b - edge.a) * 40, edge.b + (edge.b - edge.a) * 40, 2);
		});
		EXPECT_TRUE(occluders.edges.empty() || occluders.backsHidden || isInLine || bodies.insideSolid(eye.origin()));
		backsKept += !occluders.edges.empty() && !occluders.backsHidden ? 1 : 0;
	}
	std::printf(
		"[sight bodies] %lld edges standing; a look compares %.0f boxes and gives %.0f edges; %d of 200 with back faces\n",
		static_cast<long long>(edges),
		static_cast<double>(compared) / 200.0,
		static_cast<double>(given) / 200.0,
		backsKept
	);
	EXPECT_LT(compared / 200, edges / 5);
}

// Sight through a forest, side by side of the sight polygon, against the same trunks on flat ground turned the same way.
TEST(SightOnPlaces, ForestThinsItAlike) {
	std::mt19937_64		 random(9);
	const ForestTunables tunables;
	std::int64_t		 worst = 0;
	int					 shortened = 0;
	for (int round = 0; round < 4; ++round) {
		for (const Site& site : sites()) {
			std::vector<OccluderSegment> trunks; // their middles, twice
			for (int count = 0; count < 150; ++count) {
				const Vec2i64 middle{wholeBetween(random, -kSight, kSight), wholeBetween(random, -kSight, kSight)};
				trunks.push_back({middle, middle});
			}
			const LaidLook		laid(site, {0, 0}, trunks, random);
			std::vector<ForestBody> flat;
			std::vector<ForestBody> round;
			for (std::size_t at = 0; at < trunks.size(); ++at) {
				const std::int64_t width = forestWidthFactor(wholeBetween(random, 600, 4'000), tunables);
				flat.push_back({.centre = laid.turned[at].a, .widthFactor = width});
				round.push_back({.centre = laid.edges[at].a, .widthFactor = width});
			}
			const SightSideValues flatDepth = forestLimitedDepth(forestRawDepth({0, 0}, kSight, flat, tunables), kSight, tunables);
			const SightSideValues roundDepth = forestLimitedDepth(forestRawDepth({0, 0}, kSight, round, tunables), kSight, tunables);
			for (std::size_t side = 0; side < kSightSides; ++side) {
				worst = std::max(worst, std::abs(flatDepth[side] - roundDepth[side]));
				shortened += flatDepth[side] > 0 ? 1 : 0;
			}
		}
	}
	EXPECT_GT(shortened, 1'000);
	EXPECT_LE(worst, 20);
	std::printf("[sight on places] through forest, a side's range differs by at most %lld mm\n", static_cast<long long>(worst));
}
