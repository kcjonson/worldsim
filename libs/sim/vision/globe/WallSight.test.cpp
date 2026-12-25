#include "WallSight.h"

#include "LaidGround.test.h"
#include "PlacedSight.h"

#include <construction/ConstructionPoints.test.h>

#include <assets/ConstructionRegistry.h>
#include <predicates/Predicates.h>
#include <visibility/Visibility.h>

#include <glm/geometric.hpp>
#include <glm/vec2.hpp>
#include <gtest/gtest.h>
#include <test-support/RepoRoot.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iterator>
#include <map>
#include <string>
#include <test-support/TempFolder.h>
#include <tuple>
#include <utility>
#include <vector>

using construction::ConstructionWorld;
using construction::FoundationState;
using construction::SegmentId;
using geometry::OccluderSegment;
using geometry::Ring;
using geometry::Vec2i64;
using geometry::globe::Frame;
using vision::BodyKind;
using vision::globe::BuiltWall;
using vision::globe::StructureOutline;
using vision::globe::WallSight;
using vision::globe::testing::kSpots;
using vision::globe::testing::LaidGround;
using vision::globe::testing::Spot;

namespace {

	constexpr std::int64_t kSightMm = 20'000;

	// Drawn in one frame, so that walls that meet are given the same end.
	SegmentId build(ConstructionWorld& world, Vec2i64 from, Vec2i64 to, const std::string& thickness = "Standard") {
		const auto made = world.commitSegment(
			construction::test::landingFrame(), from, to, "Wood", thickness, construction::kInvalidFoundation, world.version()
		);
		EXPECT_TRUE(made.ok());
		for (const SegmentId wall : made.createdSegments) {
			world.setSegmentState(wall, FoundationState::Built);
		}
		return made.id;
	}

	void
	open(ConstructionWorld& world, SegmentId wall, float along, const std::string& type, FoundationState state = FoundationState::Built) {
		const construction::OpeningId opening = world.addOpening(wall, along, type, "Wood", "Regular");
		ASSERT_NE(opening, construction::kInvalidOpening);
		world.setOpeningState(opening, state);
	}

	// Four walls round a floor from `low`, `size` across between their middles; the north one is the first.
	SegmentId buildRoom(ConstructionWorld& world, Vec2i64 low, std::int64_t size) {
		const Vec2i64	east{low.x + size, low.y};
		const Vec2i64	far{low.x + size, low.y + size};
		const Vec2i64	south{low.x, low.y + size};
		const SegmentId first = build(world, low, east);
		build(world, east, far);
		build(world, far, south);
		build(world, south, low);
		return first;
	}

	struct Scene {
		const char*								name;
		std::size_t								bodies; // one for each set of walls that meet
		std::size_t								openings;
		std::function<void(ConstructionWorld&)> make;
	};

	const std::vector<Scene>& scenes() {
		static const std::vector<Scene> all = {
			{"a wall", 1, 0, [](ConstructionWorld& world) { build(world, {0, 0}, {4'000, 0}); }},
			{"a corner, a T, and a lone wall", 3, 0,
			 [](ConstructionWorld& world) {
				 build(world, {0, 0}, {4'000, 0});
				 build(world, {4'000, 0}, {4'000, 3'000});
				 build(world, {8'000, 0}, {12'000, 0});
				 build(world, {10'000, 0}, {10'000, 3'000});
				 build(world, {16'000, 0}, {16'000, 3'000});
			 }},
			{"a room with a door and a window", 1, 2,
			 [](ConstructionWorld& world) {
				 const SegmentId north = buildRoom(world, {0, 0}, 6'000);
				 open(world, north, 0.25F, "Door");
				 open(world, north, 0.75F, "Window");
			 }},
			{"a room turned, its door not built yet", 1, 1,
			 [](ConstructionWorld& world) {
				 const SegmentId north = build(world, {0, 0}, {3'464, 2'000});
				 build(world, {3'464, 2'000}, {1'464, 5'464});
				 const SegmentId south = build(world, {1'464, 5'464}, {-2'000, 3'464});
				 build(world, {-2'000, 3'464}, {0, 0});
				 open(world, north, 0.5F, "Door", FoundationState::Blueprint);
				 open(world, south, 0.5F, "Door");
			 }},
			// The outer faces of the first are on its foundation's edge, and so are the second's, so that the two are one line. The
			// third's walls stand in from the edge, a porch between.
			{"rooms on foundations that touch", 3, 1,
			 [](ConstructionWorld& world) {
				 const SegmentId north = buildRoom(world, {100, 100}, 3'800);
				 open(world, north, 0.5F, "Door");
				 buildRoom(world, {4'100, 100}, 3'800);
				 buildRoom(world, {8'600, 600}, 3'000);
			 }},
			{"a stub, and a wall not built yet", 2, 0,
			 [](ConstructionWorld& world) {
				 build(world, {0, 0}, {500, 0});
				 build(world, {5'000, 0}, {7'000, 0});
				 world.commitSegment(
					 construction::test::at({0, 4'000}),
					 construction::test::at({4'000, 4'000}),
					 "Wood",
					 "Standard",
					 construction::kInvalidFoundation,
					 world.version()
				 );
			 }},
			{"walls round a piece too short for its corners", 1, 0,
			 [](ConstructionWorld& world) {
				 build(world, {0, 500}, {1'000, 0}, "Heavy");
				 build(world, {1'000, 0}, {1'050, 0}, "Heavy");
				 build(world, {1'050, 0}, {2'050, 500}, "Heavy");
			 }},
			{"walls that cross and aren't joined", 2, 0, [](ConstructionWorld& world) {
				 build(world, {0, 0}, {3'970, 487});
				 build(world, {988, 159}, {4'958, 646}, "Heavy");
			 }},
		};
		return all;
	}

	StructureOutline outlineOf(const LaidGround& ground, const ConstructionWorld& world) {
		std::vector<BuiltWall> walls;
		for (const construction::WallSegment& wall : world.segments()) {
			if (wall.state == FoundationState::Built) {
				walls.push_back(
					{wall.id,
					 construction::test::millimeters(world.getVertex(wall.v0)->point),
					 construction::test::millimeters(world.getVertex(wall.v1)->point)}
				);
			}
		}
		return vision::globe::structureOutline(
			ground.planet,
			ground.frame,
			world,
			walls,
			construction::openingGapsBySegment(world, {.builtOnly = true}),
			construction::openingGapsBySegment(world, {})
		);
	}

	class RoundWallSight : public ::testing::TestWithParam<Spot> {
	  protected:
		void SetUp() override {
			assets::ConstructionRegistry::Get().clear();
			ASSERT_TRUE(assets::ConstructionRegistry::Get().load((test_support::repoRoot() / "assets/config/construction").string()));
		}
		void TearDown() override { assets::ConstructionRegistry::Get().clear(); }

		static StructureOutline::Edge edge(Vec2i64 from, Vec2i64 to, SegmentId wall = 1) { return {from, to, wall}; }

		static std::vector<StructureOutline::Edge> block(Vec2i64 low, Vec2i64 high, SegmentId wall = 1) {
			return {
				edge(low, {high.x, low.y}, wall),
				edge({high.x, low.y}, high, wall),
				edge(high, {low.x, high.y}, wall),
				edge({low.x, high.y}, low, wall)
			};
		}

		// How far what is seen reaches along each ray, in the ground's millimetres.
		Ring lookFrom(const Frame& eye, std::int64_t reach = kSightMm) const {
			return geometry::computeVisibilityPolygon({0, 0}, reach, bodies.facing(eye, reach).edges);
		}

		bool sees(Vec2i64 from, Vec2i64 to) const {
			const Frame eye = ground.eyeAt(from);
			return geometry::pointInPolygon(eye.toMillimeters(ground.at(to)), lookFrom(eye)) != geometry::PointInPolygon::Outside;
		}

		LaidGround					 ground{GetParam()};
		geometry::globe::SightBodies bodies{ground.planet};
		WallSight					 walls{ground.planet, bodies};
	};

} // namespace

// Body by body and edge by edge, to the millimetre the ground is laid to, they are the structure's outline: the wall each edge is
// of, the edge before it, the faces, the size, and the kind.
TEST_P(RoundWallSight, WallsAreTheirOutlines) {
	const Frame& frame = ground.frame;
	const auto	 isNear = [&](const Vec2i64& first, const Vec2i64& second) {
		  const Vec2i64 off = first - second;
		  return std::max(std::abs(off.x), std::abs(off.y)) <= 1;
	};
	for (const Scene& scene : scenes()) {
		SCOPED_TRACE(scene.name);
		ConstructionWorld world;
		scene.make(world);
		StructureOutline outline = outlineOf(ground, world);
		outline.joins.clear();
		walls.set(1, frame, outline);
		std::size_t edgeCount = 0;
		for (const auto& graph : outline.graphs) {
			edgeCount += graph.size();
		}
		EXPECT_EQ(walls.edgeCount(), edgeCount);

		const std::vector<std::int32_t> ids = walls.within(frame, 100'000);
		ASSERT_EQ(ids.size(), scene.bodies);
		ASSERT_EQ(outline.graphs.size(), scene.bodies);
		for (const std::int32_t id : ids) {
			const vision::SightBody body = walls.sightBody(id, frame);
			const auto				graph = std::ranges::find_if(outline.graphs, [&](const auto& candidate) {
				 return isNear(candidate.front().from, body.edges.front().a) && isNear(candidate.front().to, body.edges.front().b);
			 });
			ASSERT_NE(graph, outline.graphs.end());
			ASSERT_EQ(body.edges.size(), graph->size());
			Ring	corners;
			Vec2i64 sum{0, 0};
			for (std::size_t edge = 0; edge < body.edges.size(); ++edge) {
				EXPECT_TRUE(isNear(body.edges[edge].a, (*graph)[edge].from) && isNear(body.edges[edge].b, (*graph)[edge].to));
				EXPECT_EQ(body.edges[body.previousEdge[edge]].b, body.edges[edge].a) << "a corner two edges share comes apart";
				EXPECT_EQ((*graph)[body.previousEdge[edge]].to, (*graph)[edge].from);
				corners.push_back((*graph)[edge].from);
				sum = sum + (*graph)[edge].from;
			}
			EXPECT_TRUE(isNear(body.centre, vision::meanOf(sum, static_cast<std::int64_t>(corners.size()))));
			EXPECT_EQ(body.diameterMm, vision::wholeSquareRoot(vision::diameterSquared(corners)));
			const std::int64_t least = vision::SightTunables{}.wallOpaqueLeastDiameterMm;
			EXPECT_EQ(body.kind, body.diameterMm >= least ? BodyKind::Opaque : BodyKind::Soft);

			std::vector<OccluderSegment> asLaid;
			for (const StructureOutline::Edge& edge : *graph) {
				asLaid.push_back({edge.from, edge.to});
			}
			const std::vector<vision::Face> faces =
				body.kind == BodyKind::Opaque ? vision::facesOf(asLaid, body.previousEdge) : std::vector<vision::Face>{};
			ASSERT_EQ(body.faces.size(), faces.size());
			for (std::size_t face = 0; face < faces.size(); ++face) {
				EXPECT_TRUE(isNear(body.faces[face].from, faces[face].from) && isNear(body.faces[face].to, faces[face].to));
			}
		}

		// Near one end, what memory keeps: each edge in reach with its wall, a wall's together, and each opening.
		const Vec2i64					 middle{200, 1'500};
		constexpr std::int64_t			 kReach = 3'000;
		const Frame						 eye = ground.eyeAt(middle);
		std::vector<vision::SightBody>	 near;
		std::map<SegmentId, std::size_t> laidEdges;
		std::map<SegmentId, std::size_t> toldEdges;
		for (const std::int32_t id : walls.within(eye, kReach)) {
			near.push_back(walls.sightBody(id, eye));
		}
		for (const auto& graph : outline.graphs) {
			for (const StructureOutline::Edge& edge : graph) {
				if (geometry::withinDistanceOfSegment(middle, edge.from, edge.to, kReach)) {
					++laidEdges[edge.wall];
				}
			}
		}
		const std::vector<WallSight::WallEdge> edges = walls.wallEdges(near, kReach);
		EXPECT_TRUE(std::ranges::is_sorted(edges, {}, &WallSight::WallEdge::wall));
		for (const WallSight::WallEdge& edge : edges) {
			++toldEdges[edge.wall];
		}
		EXPECT_EQ(toldEdges, laidEdges);

		const std::vector<WallSight::OpeningSeen> openings = walls.openingsWithin(frame, 100'000);
		ASSERT_EQ(openings.size(), scene.openings);
		for (const StructureOutline::Opening& opening : outline.openings) {
			const auto found = std::ranges::find(openings, opening.id, &WallSight::OpeningSeen::id);
			ASSERT_NE(found, openings.end());
			EXPECT_TRUE(isNear(found->left.a, opening.left.start) && isNear(found->left.b, opening.left.end));
			EXPECT_TRUE(isNear(found->right.a, opening.right.start) && isNear(found->right.b, opening.right.end));
		}
	}
}

// Looks from all round and inside: a spot is seen when the straight line to it crosses no wall that stops sight. A spot where that
// changes within 40 mm is passed over.
TEST_P(RoundWallSight, LooksEndAtTheWalls) {
	int compared = 0;
	int hidden = 0;
	for (const Scene& scene : scenes()) {
		SCOPED_TRACE(scene.name);
		ConstructionWorld world;
		scene.make(world);
		StructureOutline outline = outlineOf(ground, world);
		walls.set(1, ground.frame, outline);
		std::vector<std::vector<StructureOutline::Edge>> solids;
		for (const auto& graph : outline.graphs) {
			Ring corners;
			std::ranges::transform(graph, std::back_inserter(corners), &StructureOutline::Edge::from);
			if (vision::wholeSquareRoot(vision::diameterSquared(corners)) >= vision::SightTunables{}.wallOpaqueLeastDiameterMm) {
				solids.push_back(graph);
			}
		}
		const auto isOnTheLeft = [](const Vec2i64& from, const Vec2i64& to, const Vec2i64& point) {
			return geometry::cross(to - from, point - from).toDouble() > 0.0;
		};
		const auto isInside = [&](const Vec2i64& point) {
			return std::ranges::any_of(solids, [&](const auto& solid) {
				bool isIn = false;
				for (const StructureOutline::Edge& edge : solid) {
					if ((edge.from.y > point.y) != (edge.to.y > point.y)) {
						isIn = isIn != (isOnTheLeft(edge.from, edge.to, point) == (edge.to.y > edge.from.y));
					}
				}
				return isIn;
			});
		};
		const auto isOpenTo = [&](const Vec2i64& from, const Vec2i64& to) {
			return std::ranges::none_of(solids, [&](const auto& solid) {
				return std::ranges::any_of(solid, [&](const StructureOutline::Edge& edge) {
					return isOnTheLeft(from, to, edge.from) != isOnTheLeft(from, to, edge.to) &&
						   isOnTheLeft(edge.from, edge.to, from) != isOnTheLeft(edge.from, edge.to, to);
				});
			});
		};
		for (std::int64_t x = -1'370; x < 9'000; x += 1'700) {
			for (std::int64_t y = -1'130; y < 7'000; y += 1'700) {
				const Vec2i64 at{x, y};
				const Frame	  eye = ground.eyeAt(at);
				// Close by an edge, a millimetre turns the line past its end a long way.
				if (std::ranges::any_of(solids, [&](const auto& solid) {
						return std::ranges::any_of(solid, [&](const auto& edge) {
							return geometry::withinDistanceOfSegment(at, edge.from, edge.to, 100);
						});
					})) {
					continue;
				}
				EXPECT_EQ(bodies.insideSolid(eye.origin()), isInside(at)) << x << ", " << y;
				if (isInside(at)) {
					continue;
				}
				const Ring look = lookFrom(eye);
				for (std::int64_t targetX = -3'000; targetX < 14'000; targetX += 331) {
					for (std::int64_t targetY = -3'000; targetY < 9'000; targetY += 347) {
						const Vec2i64 target{targetX, targetY};
						const bool	  isOpen = isOpenTo(at, target);
						if (std::ranges::any_of(std::vector<Vec2i64>{{40, 0}, {0, 40}, {-40, 0}, {0, -40}}, [&](const Vec2i64& off) {
								return isOpenTo(at, target + off) != isOpen;
							})) {
							continue;
						}
						const bool isSeen =
							geometry::pointInPolygon(eye.toMillimeters(ground.at(target)), look) != geometry::PointInPolygon::Outside;
						ASSERT_EQ(isSeen, isOpen) << "from " << x << ", " << y << " to " << targetX << ", " << targetY;
						++compared;
						hidden += isSeen ? 0 : 1;
					}
				}
			}
		}
	}
	EXPECT_GT(compared, 100'000);
	EXPECT_GT(hidden, 20'000);
}

// Nothing outside a shut room is seen from in it, by any crack at a corner, wherever the eye is.
TEST_P(RoundWallSight, AShutRoomIsShut) {
	ConstructionWorld world;
	buildRoom(world, {100, 100}, 3'800);
	buildRoom(world, {4'100, 100}, 3'800);
	walls.set(1, ground.frame, outlineOf(ground, world));
	for (std::int64_t x = 250; x < 3'800; x += 317) {
		for (std::int64_t y = 250; y < 3'800; y += 331) {
			const Frame eye = ground.eyeAt({x, y});
			for (const Vec2i64& corner : lookFrom(eye)) {
				const Vec2i64 at = ground.backFrom(eye, corner);
				ASSERT_TRUE(at.x >= 198 && at.y >= 198 && at.x <= 3'802 && at.y <= 3'802) << "sees " << at.x << ", " << at.y;
			}
		}
	}
}

// Two walls end to end, of one structure and not joined, with a slit of a few millimetres: the piece over it is opaque, however
// small, and is no wall's to remember.
TEST_P(RoundWallSight, APieceThatJoinsShutsTheSlit) {
	StructureOutline outline;
	outline.graphs = {block({-6'000, -100}, {-3, 100}, 7), block({3, -100}, {6'000, 100}, 8)};
	walls.set(1, ground.frame, outline);
	const auto seesThrough = [&] {
		const Frame eye = ground.eyeAt({0, 2'000});
		return std::ranges::any_of(lookFrom(eye, 5'000), [&](const Vec2i64& corner) { return ground.backFrom(eye, corner).y < -110; });
	};
	EXPECT_TRUE(seesThrough());
	outline.joins = {{{-50, -90}, {50, -90}, {50, 90}, {-50, 90}}};
	walls.set(1, ground.frame, outline);
	EXPECT_FALSE(seesThrough());
	walls.setOpaqueLeastDiameterMm(5'000);
	EXPECT_FALSE(seesThrough());

	const Frame					   eye = ground.eyeAt({0, 2'000});
	std::vector<vision::SightBody> near;
	for (const std::int32_t id : walls.within(eye, 5'000)) {
		near.push_back(walls.sightBody(id, eye));
		EXPECT_EQ(near.back().kind, BodyKind::Opaque);
	}
	EXPECT_EQ(near.size(), 3U);
	for (const WallSight::WallEdge& edge : walls.wallEdges(near, 5'000)) {
		EXPECT_TRUE(edge.wall == 7 || edge.wall == 8);
	}
}

// A wall's end built up against the side of another with no corner of theirs shared, at many slants. What is past it isn't seen
// along the other's side, which it is without the pieces. (An eye right on a side can see into that wall.) And a building whose walls all
// meet has none.
TEST_P(RoundWallSight, WallsThatOnlyTouchAreShut) {
	int		  leaksWithout = 0;
	int		  leaksWith = 0;
	const int kSlants = 24;
	for (int slant = 0; slant < kSlants; ++slant) {
		const double	 turn = 0.05 + 0.25 * slant;
		const glm::dvec2 along(std::cos(turn), std::sin(turn));
		const glm::dvec2 across(-along.y, along.x);
		const auto		 spot = [&](double far, double out) {
			  const glm::dvec2 at = along * far + across * out;
			  return Vec2i64{std::llround(at.x), std::llround(at.y)};
		};
		ConstructionWorld world;
		build(world, spot(-5'000.0, 0.0), spot(5'137.0, 0.0));
		const std::int64_t half = construction::halfThicknessMm(world.segments().front());
		const auto		   side = static_cast<double>(half);
		build(world, spot(0.0, side), spot(0.0, 4'000.0));
		StructureOutline outline = outlineOf(ground, world);
		ASSERT_EQ(outline.graphs.size(), 2U);
		ASSERT_FALSE(outline.joins.empty());
		const auto leaks = [&] {
			int count = 0;
			for (const double back : {700.0, 1'300.0, 1'900.0}) {
				for (double out = side; out < side + 4.0; ++out) {
					const Frame eye = ground.eyeAt(spot(-back, out));
					if (bodies.insideSolid(eye.origin())) {
						continue;
					}
					count += std::ranges::any_of(lookFrom(eye, 3'000), [&](const Vec2i64& corner) {
						const Vec2i64	 seen = ground.backFrom(eye, corner);
						const glm::dvec2 at(static_cast<double>(seen.x), static_cast<double>(seen.y));
						return glm::dot(at, along) > side + 50.0 && glm::dot(at, across) > side - 5.0;
					});
				}
			}
			return count;
		};
		walls.set(1, ground.frame, outline);
		leaksWith += leaks();
		outline.joins.clear();
		walls.set(1, ground.frame, outline);
		leaksWithout += leaks();
	}
	EXPECT_EQ(leaksWith, 0);
	EXPECT_GT(leaksWithout, 0);

	ConstructionWorld room;
	buildRoom(room, {0, 0}, 6'000);
	EXPECT_TRUE(outlineOf(ground, room).joins.empty());
}

// Structures come, change, and go, each by itself; what isn't walls stands among them and isn't told as one.
TEST_P(RoundWallSight, StructuresComeChangeAndGo) {
	vision::globe::PlacedSight placed(ground.planet, bodies);
	const auto				   lay = [&](Vec2i64 low, Vec2i64 high) {
		StructureOutline outline;
		outline.graphs = {block(low, high)};
		outline.openings = {{.id = static_cast<construction::OpeningId>(low.x), .left = {low, high}, .right = {low, high}}};
		return outline;
	};
	const auto openingsNear = [&] {
		std::vector<construction::OpeningId> ids;
		for (const WallSight::OpeningSeen& opening : walls.openingsWithin(ground.frame, 15'000)) {
			ids.push_back(opening.id);
		}
		return ids;
	};
	const Vec2i64 behindFirst{2'000, -3'000};
	const Vec2i64 behindSecond{12'000, -3'000};
	walls.set(1, ground.frame, lay({1'000, -200}, {3'000, 0}));
	const std::vector<Ring> trunk = {{{-500, -500}, {500, -500}, {500, 500}, {-500, 500}}};
	placed.add({ground.at({6'000, -1'000}), 1}, trunk, "Trunk", 0);
	walls.set(2, ground.frame, lay({11'000, -200}, {13'000, 0}));
	EXPECT_FALSE(sees({2'000, 3'000}, behindFirst));
	EXPECT_FALSE(sees({12'000, 3'000}, behindSecond));
	EXPECT_FALSE(sees({6'000, 3'000}, {6'000, -3'000}));
	EXPECT_EQ(walls.within(ground.frame, 15'000).size(), 2U);
	EXPECT_EQ(openingsNear(), (std::vector<construction::OpeningId>{1'000, 11'000}));

	const std::uint64_t before = walls.generation();
	walls.set(1, ground.frame, lay({1'000, -200}, {3'000, 0}));
	walls.remove(3);
	EXPECT_EQ(walls.generation(), before) << "nothing changed";
	walls.set(1, ground.frame, lay({1'100, -1'200}, {3'000, -1'000}));
	EXPECT_GT(walls.generation(), before);
	EXPECT_TRUE(sees({2'000, 3'000}, {2'000, -500})) << "where the wall stood";
	EXPECT_FALSE(sees({2'000, 3'000}, behindFirst));
	EXPECT_EQ(openingsNear(), (std::vector<construction::OpeningId>{1'100, 11'000}));

	walls.remove(1);
	EXPECT_TRUE(sees({2'000, 3'000}, behindFirst));
	EXPECT_FALSE(sees({12'000, 3'000}, behindSecond));
	EXPECT_FALSE(sees({6'000, 3'000}, {6'000, -3'000}));
	EXPECT_EQ(walls.edgeCount(), 4U);
	EXPECT_EQ(openingsNear(), std::vector<construction::OpeningId>{11'000});
	// The same shape at another spot is another wall.
	const Frame moved = ground.eyeAt({-10'000, 0});
	walls.set(2, moved, lay({11'000, -200}, {13'000, 0}));
	EXPECT_TRUE(sees({12'000, 3'000}, behindSecond));
	EXPECT_TRUE(bodies.insideSolid(moved.toPlace(Vec2i64{12'000, -100})));
}

// A wall too small to stop sight isn't in a look, though it is there to be told of; the least size decides anew.
TEST_P(RoundWallSight, TheLeastOpaqueSizeDecides) {
	StructureOutline outline;
	outline.graphs = {block({0, -100}, {500, 100})};
	walls.set(1, ground.frame, outline);
	const auto kind = [&] {
		return walls.sightBody(walls.within(ground.frame, 1'000).front(), ground.frame).kind;
	};
	EXPECT_EQ(kind(), BodyKind::Soft);
	EXPECT_TRUE(sees({250, 1'500}, {250, -1'500}));
	EXPECT_FALSE(bodies.insideSolid(ground.at({250, 0})));
	const std::uint64_t before = walls.generation();
	walls.setOpaqueLeastDiameterMm(500);
	EXPECT_GT(walls.generation(), before);
	EXPECT_EQ(kind(), BodyKind::Opaque);
	EXPECT_FALSE(sees({250, 1'500}, {250, -1'500}));
	EXPECT_TRUE(bodies.insideSolid(ground.at({250, 0})));
}

TEST_P(RoundWallSight, OnlyWhatIsInReachIsGiven) {
	StructureOutline outline;
	outline.graphs = {block({0, -100}, {4'000, 100})};
	outline.openings = {{.id = 5, .left = {{1'000, 103}, {2'000, 103}}, .right = {{1'000, -103}, {2'000, -103}}}};
	walls.set(1, ground.frame, outline);
	const Frame eye = ground.eyeAt({1'500, 1'103});
	EXPECT_EQ(walls.within(eye, 1'005).size(), 1U);
	EXPECT_TRUE(walls.within(eye, 1'000).empty());
	EXPECT_EQ(walls.openingsWithin(eye, 1'002).size(), 1U);
	EXPECT_TRUE(walls.openingsWithin(eye, 998).empty());
	const Frame behind = ground.eyeAt({1'500, -1'103});
	EXPECT_EQ(walls.openingsWithin(behind, 1'002).size(), 1U);
	EXPECT_TRUE(walls.openingsWithin(behind, 998).empty());
	const std::vector<vision::SightBody> near = {walls.sightBody(walls.within(eye, 1'005).front(), eye)};
	EXPECT_EQ(walls.wallEdges(near, 1'005).size(), 1U);
	EXPECT_EQ(walls.wallEdges(near, 1'300).size(), 2U);
}

// A built opening that sight doesn't pass leaves its wall whole.
TEST_P(RoundWallSight, AnOpaqueOpeningLeavesTheWallWhole) {
	std::ifstream	  shipped(test_support::repoRoot() / "assets/config/construction/materials.xml");
	std::string		  materials((std::istreambuf_iterator<char>(shipped)), std::istreambuf_iterator<char>());
	const std::size_t end = materials.find("</Opening>");
	ASSERT_NE(end, std::string::npos);
	materials.insert(end, R"(<Type name="Shutter"><material>Wood</material><widthMeters>0.6</widthMeters><pathable>false</pathable>
		<transparentToSight>false</transparentToSight><costItems>2.0</costItems><workUnits>40.0</workUnits>
		<sillMeters>0</sillMeters><headMeters>2.0</headMeters></Type>)");
	const test_support::TempFolder folder("wall-sight");
	const std::filesystem::path	   path = folder.path() / "materials.xml";
	std::ofstream(path) << materials;
	assets::ConstructionRegistry::Get().clear();
	ASSERT_TRUE(assets::ConstructionRegistry::Get().loadMaterials(path.string()));

	ConstructionWorld world;
	const SegmentId	  wall = build(world, {0, 0}, {4'000, 0});
	open(world, wall, 0.5F, "Shutter");
	walls.set(1, ground.frame, outlineOf(ground, world));
	EXPECT_EQ(walls.edgeCount(), 4U);
	EXPECT_EQ(walls.openingsWithin(ground.frame, 10'000).size(), 1U);
	EXPECT_FALSE(sees({2'000, 3'000}, {2'000, -3'000}));
}

INSTANTIATE_TEST_SUITE_P(Spots, RoundWallSight, ::testing::ValuesIn(kSpots), [](const auto& spot) { return std::string(spot.param.name); });
