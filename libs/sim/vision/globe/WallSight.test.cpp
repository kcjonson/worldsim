#include "WallSight.h"

#include "LaidGround.test.h"
#include "PlacedSight.h"

#include <construction/ConstructionPoints.test.h>
#include <construction/OpaqueOpenings.test.h>

#include <assets/ConstructionRegistry.h>
#include <predicates/Predicates.h>
#include <visibility/Visibility.h>

#include <glm/geometric.hpp>
#include <glm/vec2.hpp>
#include <gtest/gtest.h>
#include <test-support/RepoRoot.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <functional>
#include <iterator>
#include <map>
#include <string>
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

	const auto everyDoor = [](construction::OpeningId) {
		return true;
	};
	const auto noDoor = [](construction::OpeningId) {
		return false;
	};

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

	Ring box(std::int64_t west, std::int64_t north, std::int64_t east, std::int64_t south) {
		return {{west, north}, {east, north}, {east, south}, {west, south}};
	}

	// The same in axes turned so that `along` is the way east points.
	Ring turnedBox(glm::dvec2 along, glm::dvec2 origin, double west, double north, double east, double south) {
		along = glm::normalize(along);
		const glm::dvec2 across(-along.y, along.x);
		Ring			 ring;
		for (const glm::dvec2 corner :
			 {glm::dvec2(west, north), glm::dvec2(east, north), glm::dvec2(east, south), glm::dvec2(west, south)}) {
			const glm::dvec2 at = origin + along * corner.x + across * corner.y;
			ring.push_back({std::llround(at.x), std::llround(at.y)});
		}
		return ring;
	}

	struct Scene {
		const char*								name;
		std::size_t								bodies; // one for each set of walls that meet
		std::size_t								openings;
		std::vector<Ring>						solids; // convex, together all of the walls that stops sight, worked out by hand
		std::function<void(ConstructionWorld&)> make;
	};

	const std::vector<Scene>& scenes() {
		static const std::vector<Scene> all = {
			{"a wall",
			 1,
			 0,
			 {box(0, -100, 4'000, 100)},
			 [](ConstructionWorld& world) {
				 build(world, {0, 0}, {4'000, 0});
			 }},
			{"a corner, a T, and a lone wall",
			 3,
			 0,
			 {box(0, -100, 4'100, 100),
			  box(3'900, -100, 4'100, 3'000),
			  box(8'000, -100, 12'000, 100),
			  box(9'900, 0, 10'100, 3'000),
			  box(15'900, 0, 16'100, 3'000)},
			 [](ConstructionWorld& world) {
				 build(world, {0, 0}, {4'000, 0});
				 build(world, {4'000, 0}, {4'000, 3'000});
				 build(world, {8'000, 0}, {12'000, 0});
				 build(world, {10'000, 0}, {10'000, 3'000});
				 build(world, {16'000, 0}, {16'000, 3'000});
			 }},
			{"a room with a door and a window",
			 1,
			 2,
			 // The door is 900 wide and the window 600, each about its share of the wall.
			 {box(-100, -100, 1'050, 100),
			  box(1'950, -100, 4'200, 100),
			  box(4'800, -100, 6'100, 100),
			  box(5'900, -100, 6'100, 6'100),
			  box(-100, 5'900, 6'100, 6'100),
			  box(-100, -100, 100, 6'100)},
			 [](ConstructionWorld& world) {
				 const SegmentId north = buildRoom(world, {0, 0}, 6'000);
				 open(world, north, 0.25F, "Door");
				 open(world, north, 0.75F, "Window");
			 }},
			{"a room turned, its door not built yet",
			 1,
			 1,
			 {turnedBox({3'464.0, 2'000.0}, {}, -100.0, -100.0, 4'100.0, 100.0),
			  turnedBox({3'464.0, 2'000.0}, {}, 3'900.0, -100.0, 4'100.0, 4'100.0),
			  turnedBox({3'464.0, 2'000.0}, {}, -100.0, 3'900.0, 1'550.0, 4'100.0),
			  turnedBox({3'464.0, 2'000.0}, {}, 2'450.0, 3'900.0, 4'100.0, 4'100.0),
			  turnedBox({3'464.0, 2'000.0}, {}, -100.0, -100.0, 100.0, 4'100.0)},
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
			{"rooms on foundations that touch",
			 3,
			 1,
			 {box(0, 0, 1'550, 200),
			  box(2'450, 0, 4'000, 200),
			  box(3'800, 0, 4'000, 4'000),
			  box(0, 3'800, 4'000, 4'000),
			  box(0, 0, 200, 4'000),
			  box(4'000, 0, 8'000, 200),
			  box(7'800, 0, 8'000, 4'000),
			  box(4'000, 3'800, 8'000, 4'000),
			  box(4'000, 0, 4'200, 4'000),
			  box(8'500, 500, 11'700, 700),
			  box(11'500, 500, 11'700, 3'700),
			  box(8'500, 3'500, 11'700, 3'700),
			  box(8'500, 500, 8'700, 3'700)},
			 [](ConstructionWorld& world) {
				 const SegmentId north = buildRoom(world, {100, 100}, 3'800);
				 open(world, north, 0.5F, "Door");
				 buildRoom(world, {4'100, 100}, 3'800);
				 buildRoom(world, {8'600, 600}, 3'000);
			 }},
			{"a stub, and a wall not built yet",
			 2,
			 0,
			 {box(5'000, -100, 7'000, 100)}, // the stub is too small
			 [](ConstructionWorld& world) {
				 build(world, {0, 0}, {500, 0});
				 build(world, {5'000, 0}, {7'000, 0});
				 world.commitSegment(
					 construction::test::landingFrame(), {0, 4'000},
					 {4'000, 4'000},
					 "Wood",
					 "Standard",
					 construction::kInvalidFoundation,
					 world.version()
				 );
			 }},
			{"walls round a piece too short for its corners",
			 1,
			 0,
			 // Each thick wall over its own length, the triangles at the two bends, and where the offset faces meet outside them.
			 {turnedBox({1'000.0, -500.0}, {0.0, 500.0}, 0.0, -150.0, 1'118.0, 150.0),
			  box(1'000, -150, 1'050, 150),
			  turnedBox({1'000.0, 500.0}, {1'050.0, 0.0}, 0.0, -150.0, 1'118.0, 150.0),
			  {{1'000, 0}, {933, -134}, {965, -150}, {1'000, -150}},
			  {{1'050, 0}, {1'050, -150}, {1'085, -150}, {1'117, -134}}},
			 [](ConstructionWorld& world) {
				 build(world, {0, 500}, {1'000, 0}, "Heavy");
				 build(world, {1'000, 0}, {1'050, 0}, "Heavy");
				 build(world, {1'050, 0}, {2'050, 500}, "Heavy");
			 }},
			{"walls that cross and aren't joined",
			 2,
			 0,
			 {turnedBox({3'970.0, 487.0}, {}, 0.0, -100.0, 3'999.8, 100.0),
			  turnedBox({3'970.0, 487.0}, {988.0, 159.0}, 0.0, -150.0, 3'999.8, 150.0)},
			 [](ConstructionWorld& world) {
				 build(world, {0, 0}, {3'970, 487});
				 build(world, {988, 159}, {4'958, 646}, "Heavy");
			 }},
		};
		return all;
	}

	// In `frame`, on ground laid with the tests' millimetres.
	StructureOutline
	outlineOf(const LaidGround& ground, const Frame& frame, const ConstructionWorld& world, vision::globe::WallGraphOutlines& known) {
		const auto placed = [&](construction::VertexId vertex) {
			return frame.toMillimeters(ground.at(construction::test::millimeters(world.getVertex(vertex)->point)));
		};
		std::vector<BuiltWall> walls;
		for (const construction::WallSegment& wall : world.segments()) {
			if (wall.state == FoundationState::Built) {
				walls.push_back({wall.id, placed(wall.v0), placed(wall.v1)});
			}
		}
		return vision::globe::structureOutline(
			ground.planet,
			frame,
			world,
			walls,
			construction::openingGapsBySegment(world, {.builtOnly = true}),
			construction::openingGapsBySegment(world, {}),
			known
		);
	}
	StructureOutline outlineOf(const LaidGround& ground, const Frame& frame, const ConstructionWorld& world) {
		vision::globe::WallGraphOutlines none;
		return outlineOf(ground, frame, world, none);
	}
	StructureOutline outlineOf(const LaidGround& ground, const ConstructionWorld& world) {
		return outlineOf(ground, ground.frame, world);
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

		struct Compared {
			int spots = 0;
			int hidden = 0;
		};
		// Looks from a grid of eyes at a grid of spots: a spot is seen when the straight line to it crosses none of `solids`. A spot
		// where that changes within 40 mm is passed over.
		void compareLooks(const std::vector<Ring>& solids, const Ring& eyes, Vec2i64 low, Vec2i64 high, Compared& compared) const {
			const auto isOnTheLeft = [](const Vec2i64& from, const Vec2i64& to, const Vec2i64& point) {
				return geometry::cross(to - from, point - from).toDouble() > 0.0;
			};
			const auto anySide = [&](const auto& test) {
				return std::ranges::any_of(solids, [&](const Ring& solid) {
					for (std::size_t corner = 0; corner < solid.size(); ++corner) {
						if (test(solid[corner], solid[(corner + 1) % solid.size()])) {
							return true;
						}
					}
					return false;
				});
			};
			const auto isOpenTo = [&](const Vec2i64& from, const Vec2i64& to) {
				return !anySide([&](const Vec2i64& start, const Vec2i64& end) {
					return isOnTheLeft(from, to, start) != isOnTheLeft(from, to, end) &&
						   isOnTheLeft(start, end, from) != isOnTheLeft(start, end, to);
				});
			};
			for (const Vec2i64& at : eyes) {
				// Close by an edge, a millimetre turns the line past its end a long way.
				if (anySide([&](const Vec2i64& start, const Vec2i64& end) { return geometry::withinDistanceOfSegment(at, start, end, 100); }
					)) {
					continue;
				}
				const Frame eye = ground.eyeAt(at);
				const bool	isInside = std::ranges::any_of(solids, [&](const Ring& solid) {
					 return geometry::pointInPolygon(at, solid) != geometry::PointInPolygon::Outside;
				 });
				EXPECT_EQ(bodies.insideSolid(eye.origin()), isInside) << at.x << ", " << at.y;
				if (isInside) {
					continue;
				}
				const Ring look = lookFrom(eye);
				for (std::int64_t x = low.x; x < high.x; x += 331) {
					for (std::int64_t y = low.y; y < high.y; y += 347) {
						const Vec2i64 target{x, y};
						const bool	  isOpen = isOpenTo(at, target);
						if (std::ranges::any_of(std::vector<Vec2i64>{{40, 0}, {0, 40}, {-40, 0}, {0, -40}}, [&](const Vec2i64& off) {
								return isOpenTo(at, target + off) != isOpen;
							})) {
							continue;
						}
						const bool isSeen =
							geometry::pointInPolygon(eye.toMillimeters(ground.at(target)), look) != geometry::PointInPolygon::Outside;
						ASSERT_EQ(isSeen, isOpen) << "from " << at.x << ", " << at.y << " to " << x << ", " << y;
						++compared.spots;
						compared.hidden += isSeen ? 0 : 1;
					}
				}
			}
		}

		LaidGround					 ground{GetParam()};
		geometry::globe::SightBodies bodies{ground.planet};
		WallSight					 walls{ground.planet, bodies};
	};

} // namespace

// A wall with a window in it, 600 wide in the middle of its 4 m, is one body of two blocks, and its window has a face 3 mm off
// each side of it.
TEST_P(RoundWallSight, AWallWithAWindowIsTwoBlocks) {
	ConstructionWorld world;
	const SegmentId	  wall = build(world, {0, 0}, {4'000, 0});
	open(world, wall, 0.5F, "Window");
	walls.set(1, ground.frame, outlineOf(ground, world));
	const std::vector<std::int32_t> ids = walls.within(ground.frame, 10'000);
	ASSERT_EQ(ids.size(), 1U);
	const vision::SightBody body = walls.sightBody(ids.front(), ground.frame);
	EXPECT_EQ(body.kind, BodyKind::Opaque);
	EXPECT_EQ(body.diameterMm, 4'004) << "corner to corner";
	EXPECT_EQ(body.centre, (Vec2i64{2'000, 0}));
	EXPECT_EQ(body.faces.size(), 8U);
	Ring corners;
	std::ranges::transform(body.edges, std::back_inserter(corners), &OccluderSegment::a);
	for (const Vec2i64& corner :
		 Ring{{0, -100}, {1'700, -100}, {1'700, 100}, {0, 100}, {2'300, -100}, {4'000, -100}, {4'000, 100}, {2'300, 100}}) {
		EXPECT_TRUE(std::ranges::any_of(
			corners, [&](const Vec2i64& at) { return std::abs(at.x - corner.x) <= 1 && std::abs(at.y - corner.y) <= 1; }
		)) << corner.x
		   << ", " << corner.y;
	}
	EXPECT_EQ(corners.size(), 8U);

	const std::vector<WallSight::OpeningSeen> openings = walls.openingsWithin(ground.frame, 10'000);
	ASSERT_EQ(openings.size(), 1U);
	for (const auto& [face, side] : {std::pair{openings.front().left, 103}, {openings.front().right, -103}}) {
		EXPECT_NEAR(static_cast<double>(std::min(face.a.x, face.b.x)), 1'700.0, 1.0);
		EXPECT_NEAR(static_cast<double>(std::max(face.a.x, face.b.x)), 2'300.0, 1.0);
		EXPECT_NEAR(static_cast<double>(face.a.y), side, 1.0);
		EXPECT_NEAR(static_cast<double>(face.b.y), side, 1.0);
	}
}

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
		walls.setOpenDoors(everyDoor);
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

// Looks from all round and inside end at the walls worked out by hand.
TEST_P(RoundWallSight, LooksEndAtTheWalls) {
	Compared compared;
	Ring	 eyes;
	for (std::int64_t x = -1'370; x < 9'000; x += 1'700) {
		for (std::int64_t y = -1'130; y < 7'000; y += 1'700) {
			eyes.push_back({x, y});
		}
	}
	for (const Scene& scene : scenes()) {
		SCOPED_TRACE(scene.name);
		ConstructionWorld world;
		scene.make(world);
		walls.set(1, ground.frame, outlineOf(ground, world));
		walls.setOpenDoors(everyDoor);
		compareLooks(scene.solids, eyes, {-3'000, -3'000}, {14'000, 9'000}, compared);
	}
	EXPECT_GT(compared.spots, 100'000);
	EXPECT_GT(compared.hidden, 20'000);
}

// Nine houses 1 m apart, each a structure begun at its own corner with a frame of its own, every other one with a door, and each
// with a wall across it that only touches the sides. No look leaves a shut half of a house, and one down the lanes between
// them, or out by a door, ends where the walls drawn on one flat plan say.
TEST_P(RoundWallSight, HousesOfTheirOwnFramesStandAsOneTown) {
	constexpr std::int64_t kHouse = 4'000;
	constexpr std::int64_t kPitch = 5'200;
	std::vector<Ring>	   solids;
	std::vector<Vec2i64>   shut;
	Ring				   eyes;
	for (std::int64_t row = 0; row < 3; ++row) {
		for (std::int64_t column = 0; column < 3; ++column) {
			const Vec2i64	  low{column * kPitch, row * kPitch};
			ConstructionWorld house;
			const SegmentId	  north = buildRoom(house, low, kHouse);
			build(house, {low.x + 100, low.y + 2'000}, {low.x + 3'900, low.y + 2'000});
			const bool hasDoor = (row + column) % 2 == 0;
			if (hasDoor) {
				open(house, north, 0.5F, "Door");
				solids.push_back(box(low.x - 100, low.y - 100, low.x + 1'550, low.y + 100));
				solids.push_back(box(low.x + 2'450, low.y - 100, low.x + 4'100, low.y + 100));
			} else {
				shut.push_back(low);
				solids.push_back(box(low.x - 100, low.y - 100, low.x + 4'100, low.y + 100));
			}
			solids.push_back(box(low.x + 3'900, low.y - 100, low.x + 4'100, low.y + 4'100));
			solids.push_back(box(low.x - 100, low.y + 3'900, low.x + 4'100, low.y + 4'100));
			solids.push_back(box(low.x - 100, low.y - 100, low.x + 100, low.y + 4'100));
			solids.push_back(box(low.x + 100, low.y + 1'900, low.x + 3'900, low.y + 2'100));
			const Frame own = ground.eyeAt(low);
			walls.set(static_cast<WallSight::StructureKey>(row * 3 + column), own, outlineOf(ground, own, house));
			eyes.push_back(low + Vec2i64{1'730, 1'090});
			eyes.push_back(low + Vec2i64{4'610, 1'870});
			eyes.push_back(low + Vec2i64{1'130, 4'580});
			eyes.push_back(low + Vec2i64{4'630, 4'590});
		}
	}
	walls.setOpenDoors(everyDoor);
	Compared compared;
	compareLooks(solids, eyes, {-2'000, -2'000}, {16'500, 16'500}, compared);
	EXPECT_GT(compared.spots, 50'000);
	EXPECT_GT(compared.hidden, 20'000);

	for (const Vec2i64& low : shut) {
		for (const Vec2i64& half : {Vec2i64{100, 100}, Vec2i64{100, 2'100}}) {
			for (std::int64_t x = 40; x < 3'800; x += 411) {
				for (std::int64_t y = 40; y < 1'800; y += 283) {
					const Frame eye = ground.eyeAt(low + half + Vec2i64{x, y});
					for (const Vec2i64& corner : lookFrom(eye)) {
						const Vec2i64 at = ground.backFrom(eye, corner) - low - half;
						ASSERT_TRUE(at.x >= -3 && at.y >= -3 && at.x <= 3'803 && at.y <= 1'803) << "sees " << at.x << ", " << at.y;
					}
				}
			}
		}
	}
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

// However one set of walls changes, the outline worked out with what is known of the last is that worked out from nothing.
TEST_P(RoundWallSight, AChangeWorksOutWhatChanged) {
	ConstructionWorld				 world;
	vision::globe::WallGraphOutlines known;
	const auto						 expectWhole = [&](std::size_t graphs) {
		  const StructureOutline outline = outlineOf(ground, ground.frame, world, known);
		  EXPECT_EQ(outline, outlineOf(ground, world));
		  EXPECT_EQ(known.size(), graphs);
		  walls.set(1, ground.frame, outline);
		  geometry::globe::SightBodies freshBodies{ground.planet};
		  WallSight					   fresh{ground.planet, freshBodies};
		  fresh.set(1, ground.frame, outline);
		  EXPECT_EQ(walls.edgeCount(), fresh.edgeCount());
		  EXPECT_EQ(walls.openingsWithin(ground.frame, 20'000).size(), fresh.openingsWithin(ground.frame, 20'000).size());
		  for (const Vec2i64& spot : Ring{{2'000, 1'500}, {6'000, 3'000}, {2'000, -2'000}}) {
			  const Frame eye = ground.eyeAt(spot);
			  EXPECT_EQ(bodies.facing(eye, 20'000).edges.size(), freshBodies.facing(eye, 20'000).edges.size());
			  EXPECT_EQ(lookFrom(eye), geometry::computeVisibilityPolygon({0, 0}, kSightMm, freshBodies.facing(eye, kSightMm).edges));
		  }
	};
	const SegmentId north = buildRoom(world, {100, 100}, 3'800);
	expectWhole(1);
	buildRoom(world, {8'100, 100}, 3'800);
	expectWhole(2);
	const construction::OpeningId door = world.addOpening(north, 0.5F, "Door", "Wood", "Regular");
	expectWhole(2);
	world.setOpeningState(door, FoundationState::Built);
	expectWhole(2);
	EXPECT_EQ(outlineOf(ground, ground.frame, world, known).openings.size(), 1U);
	build(world, {3'900, 2'000}, {8'100, 2'000});
	expectWhole(1);
	world.setSegmentState(north, FoundationState::Blueprint);
	expectWhole(1);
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
	ASSERT_TRUE(construction::test::loadWithOpaqueOpenings());
	ConstructionWorld world;
	const SegmentId	  wall = build(world, {0, 0}, {4'000, 0});
	open(world, wall, 0.5F, "Shutter");
	walls.set(1, ground.frame, outlineOf(ground, world));
	walls.setOpenDoors(everyDoor);
	EXPECT_EQ(walls.edgeCount(), 4U);
	ASSERT_EQ(walls.openingsWithin(ground.frame, 10'000).size(), 1U);
	EXPECT_FALSE(walls.openingsWithin(ground.frame, 10'000).front().hasLeaf);
	EXPECT_FALSE(sees({2'000, 3'000}, {2'000, -3'000}));
}

// A door is shut until it is said to be open, and only its leaf comes and goes.
TEST_P(RoundWallSight, ADoorOpensAndShuts) {
	ASSERT_TRUE(construction::test::loadWithOpaqueOpenings());
	ConstructionWorld world;
	const SegmentId	  wall = build(world, {0, 0}, {8'000, 0});
	open(world, wall, 0.25F, "SolidDoor");
	open(world, wall, 0.75F, "SolidDoor");
	walls.set(1, ground.frame, outlineOf(ground, world));
	const Frame eye = ground.eyeAt({4'000, 3'000});
	const auto	doors = walls.openingsWithin(eye, kSightMm);
	ASSERT_EQ(doors.size(), 2U);
	const construction::OpeningId first = doors.front().id;
	const std::uint64_t			  before = walls.generation();
	const auto					  isSeenBehind = [&](std::int64_t along) {
		 return sees({along, 3'000}, {along, -3'000});
	};
	const auto isShut = [&](std::size_t index) {
		return walls.openingsWithin(eye, kSightMm)[index].isShut;
	};
	EXPECT_TRUE(doors.front().hasLeaf);
	EXPECT_TRUE(isShut(0) && isShut(1));
	EXPECT_FALSE(isSeenBehind(2'000));
	EXPECT_FALSE(isSeenBehind(6'000));
	EXPECT_EQ(walls.within(eye, kSightMm).size(), 3U) << "the wall and two leaves";

	// A leaf is no wall's to remember, and is opaque however small.
	walls.setOpaqueLeastDiameterMm(5'000);
	std::vector<vision::SightBody> near;
	for (const std::int32_t id : walls.within(eye, kSightMm)) {
		near.push_back(walls.sightBody(id, eye));
		EXPECT_EQ(near.back().kind, BodyKind::Opaque);
	}
	EXPECT_EQ(walls.wallEdges(near, kSightMm).size(), 12U);
	walls.setOpaqueLeastDiameterMm(vision::SightTunables{}.wallOpaqueLeastDiameterMm);
	const std::uint64_t standing = walls.generation();
	EXPECT_GT(standing, before) << "the least size is no door's";

	// Left out of one look, the door is open to that look alone.
	const std::vector<std::int32_t> leaf = walls.leavesOf(std::array{first});
	ASSERT_EQ(leaf.size(), 1U);
	const Ring withoutLeaf = geometry::computeVisibilityPolygon({0, 0}, kSightMm, bodies.facing(eye, kSightMm, leaf).edges);
	EXPECT_NE(withoutLeaf, lookFrom(eye));

	int asked = 0;
	walls.setOpenDoors([&](construction::OpeningId door) {
		++asked;
		return door == first;
	});
	EXPECT_EQ(asked, 2);
	EXPECT_FALSE(isShut(0));
	EXPECT_TRUE(isShut(1));
	EXPECT_TRUE(isSeenBehind(2'000));
	EXPECT_FALSE(isSeenBehind(6'000));
	EXPECT_EQ(lookFrom(eye), withoutLeaf);
	EXPECT_TRUE(walls.leavesOf(std::array{first}).empty());
	EXPECT_FALSE(bodies.insideSolid(ground.at({2'000, 0})));

	walls.setOpenDoors(noDoor);
	EXPECT_FALSE(isSeenBehind(2'000));
	EXPECT_TRUE(bodies.insideSolid(ground.at({2'000, 0})));
	EXPECT_EQ(walls.generation(), standing);

	// One door by itself, and in another structure once its wall is there, whichever of the two changes first.
	walls.setDoorOpen(first, true);
	EXPECT_FALSE(isShut(0));
	EXPECT_TRUE(isShut(1));
	EXPECT_EQ(lookFrom(eye), withoutLeaf);
	walls.setDoorOpen(first, false);
	EXPECT_FALSE(isSeenBehind(2'000));
	walls.setDoorOpen(first + 1'000, true);
	walls.set(2, ground.frame, outlineOf(ground, world));
	walls.remove(1);
	walls.setDoorOpen(first, true);
	EXPECT_FALSE(isShut(0));
	EXPECT_EQ(lookFrom(eye), withoutLeaf);
	EXPECT_TRUE(walls.leavesOf(std::array{first}).empty());
	walls.remove(2);
	walls.setDoorOpen(first, false);
	EXPECT_TRUE(bodies.within(eye, kSightMm).empty());
	walls.set(1, ground.frame, outlineOf(ground, world));

	// With an open door its leaf isn't there to be taken, and with a shut one it goes with its wall.
	walls.setOpenDoors([&](construction::OpeningId door) { return door == first; });
	walls.remove(1);
	EXPECT_EQ(walls.edgeCount(), 0U);
	EXPECT_TRUE(bodies.within(eye, kSightMm).empty());
}

// No line slips between a shut leaf and its jambs, for a wall of any thickness, at any slant, from right by the wall or far off, and
// in line with a jamb. The door leaves the looks near it as short as the wall does alone.
TEST_P(RoundWallSight, NothingIsSeenPastAShutDoor) {
	ASSERT_TRUE(construction::test::loadWithOpaqueOpenings());
	constexpr int kSlants = 24;
	int			  looks = 0;
	int			  openLooks = 0;
	for (const std::string& thickness : std::vector<std::string>{"Light", "Standard", "Heavy"}) {
		for (int slant = 0; slant < kSlants; ++slant) {
			SCOPED_TRACE(thickness + ", slant " + std::to_string(slant));
			const double	 turn = 0.05 + 0.25 * slant;
			const glm::dvec2 along(std::cos(turn), std::sin(turn));
			const glm::dvec2 across(-along.y, along.x);
			const auto		 spot = [&](double far, double out) {
				  const glm::dvec2 at = along * far + across * out;
				  return Vec2i64{std::llround(at.x), std::llround(at.y)};
			};
			ConstructionWorld world;
			const SegmentId	  wall = build(world, spot(-4'000.0, 0.0), spot(4'000.0, 0.0), thickness);
			const auto		  side = static_cast<double>(construction::halfThicknessMm(*world.getSegment(wall)));
			open(world, wall, 0.5F, "SolidDoor");
			walls.set(1, ground.frame, outlineOf(ground, world));
			for (const double facing : {1.0, -1.0}) {
				const auto seesPast = [&](const Frame& eye) {
					return std::ranges::any_of(lookFrom(eye), [&](const Vec2i64& corner) {
						const Vec2i64	 seen = ground.backFrom(eye, corner);
						const glm::dvec2 at(static_cast<double>(seen.x), static_cast<double>(seen.y));
						return std::abs(glm::dot(at, along)) < 3'950.0 && glm::dot(at, across) * facing < side - 5.0;
					});
				};
				for (const double out : {4.0, 40.0, 400.0, 2'500.0, 9'000.0}) {
					for (const double far : {-2'900.0, -700.0, -452.0, -450.0, -447.0, -130.0, 10.0, 455.0, 1'600.0}) {
						EXPECT_FALSE(seesPast(ground.eyeAt(spot(far, facing * (side + out))))) << "from " << far << ", " << out << " off";
						++looks;
					}
				}
				const Frame before = ground.eyeAt(spot(200.0, facing * 2'500.0));
				EXPECT_TRUE(bodies.facing(before, kSightMm).backsHidden);
				walls.setOpenDoors(everyDoor);
				openLooks += seesPast(before) ? 1 : 0;
				walls.setOpenDoors(noDoor);
			}
		}
	}
	EXPECT_EQ(looks, 3 * kSlants * 2 * 5 * 9);
	EXPECT_EQ(openLooks, 3 * kSlants * 2) << "an open door is seen through";
}

// A wall that changes leaves the doors in its structure as they are, open or shut, and the leaves of the others in their places.
TEST_P(RoundWallSight, AChangedWallLeavesTheOtherDoorsBe) {
	ASSERT_TRUE(construction::test::loadWithOpaqueOpenings());
	ConstructionWorld world;
	const SegmentId	  changing = build(world, {0, 0}, {8'000, 0});
	const SegmentId	  other = build(world, {0, -5'000}, {8'000, -5'000});
	open(world, changing, 0.5F, "SolidDoor");
	open(world, other, 0.25F, "SolidDoor");
	open(world, other, 0.75F, "SolidDoor");
	walls.set(1, ground.frame, outlineOf(ground, world));
	const Frame eye = ground.eyeAt({4'000, 3'000});
	const auto	doors = walls.openingsWithin(eye, kSightMm);
	ASSERT_EQ(doors.size(), 3U);
	const auto isShut = [&] {
		std::vector<bool> out;
		for (const auto& door : walls.openingsWithin(eye, kSightMm)) {
			out.push_back(door.isShut);
		}
		return out;
	};
	walls.setOpenDoors([&](construction::OpeningId door) { return door != doors[2].id; });
	ASSERT_EQ(isShut(), (std::vector<bool>{false, false, true}));
	const std::vector<std::int32_t> leafBefore = walls.leavesOf(std::array{doors[2].id});

	build(world, {8'000, 0}, {8'000, 3'000});
	walls.set(1, ground.frame, outlineOf(ground, world));
	EXPECT_EQ(isShut(), (std::vector<bool>{false, false, true}));
	EXPECT_EQ(walls.leavesOf(std::array{doors[2].id}), leafBefore);

	walls.setOpenDoors(noDoor);
	const Ring kept = lookFrom(eye);
	walls.remove(1);
	EXPECT_EQ(walls.edgeCount(), 0U);
	walls.set(1, ground.frame, outlineOf(ground, world));
	EXPECT_EQ(lookFrom(eye), kept) << "as when it is put in afresh";
}

// A short wall with a shut door in it that turns soft, and hard again, by the least size of an opaque one: its leaf stops sight whole
// all the while.
TEST_P(RoundWallSight, AShutDoorOutlastsItsWallTurningSoft) {
	ASSERT_TRUE(construction::test::loadWithOpaqueOpenings());
	ConstructionWorld world;
	open(world, build(world, {0, 0}, {1'800, 0}), 0.5F, "SolidDoor");
	walls.set(1, ground.frame, outlineOf(ground, world));
	const Frame ahead = ground.eyeAt({900, 3'000});
	const Ring	hard = lookFrom(ahead);
	const auto	isHiddenBehindTheLeaf = [&] {
		 for (const std::int64_t along : {500, 700, 900, 1'100, 1'300}) {
			 for (const std::int64_t eye : {-1'500, 500, 900, 1'300, 3'300}) {
				 // The spot on the far side in line with one inside the leaf.
				 if (sees({eye, 1'000}, {(2 * along) - eye, -1'000})) {
					 return false;
				 }
			 }
		 }
		 return true;
	};
	EXPECT_TRUE(isHiddenBehindTheLeaf());
	walls.setOpaqueLeastDiameterMm(5'000);
	EXPECT_TRUE(isHiddenBehindTheLeaf());
	EXPECT_EQ(bodies.facing(ahead, kSightMm).edges.size(), 1U) << "the leaf alone, closed";
	walls.setOpaqueLeastDiameterMm(vision::SightTunables{}.wallOpaqueLeastDiameterMm);
	EXPECT_TRUE(isHiddenBehindTheLeaf());
	EXPECT_EQ(lookFrom(ahead), hard);
	EXPECT_EQ(bodies.facing(ahead, kSightMm).edges.size(), 3U);
}

// A look asks by the bodies it has worked out already, and is given the same edges as by their places.
TEST_P(RoundWallSight, EdgesOfWorkedOutBodiesAreTheSame) {
	ASSERT_TRUE(construction::test::loadWithOpaqueOpenings());
	ConstructionWorld world;
	const SegmentId	  front = build(world, {0, 0}, {8'000, 0});
	build(world, {8'000, 0}, {8'000, 6'000});
	open(world, front, 0.3F, "SolidDoor");
	open(world, front, 0.7F, "SolidDoor");
	walls.set(1, ground.frame, outlineOf(ground, world));
	const auto doors = walls.openingsWithin(ground.eyeAt({4'000, 3'000}), kSightMm);
	ASSERT_EQ(doors.size(), 2U);
	const auto check = [&](const std::string& when) {
		SCOPED_TRACE(when);
		int withoutBacks = 0;
		for (const Vec2i64 at : {Vec2i64{4'000, 3'000}, {2'400, 300}, {2'400, 0}, {4'000, 0}, {-3'000, 20}, {9'000, -4'000}, {20'000, 9'000}}) {
			const Frame					   eye = ground.eyeAt(at);
			std::vector<vision::SightBody> near;
			for (const std::int32_t id : walls.within(eye, kSightMm)) {
				near.push_back(walls.sightBody(id, eye));
			}
			std::vector<geometry::globe::SightBodies::Flat> flat;
			for (const vision::SightBody& body : near) {
				if (body.kind == BodyKind::Opaque) {
					flat.push_back({static_cast<std::int32_t>(body.id), body.edges});
				}
			}
			auto	   byPlaces = bodies.facing(eye, kSightMm);
			auto	   byFlat = bodies.facing(eye, kSightMm, flat);
			const auto ends = [](const geometry::OccluderSegment& edge) { return std::pair(edge.a, edge.b); };
			std::ranges::sort(byPlaces.edges, {}, ends);
			std::ranges::sort(byFlat.edges, {}, ends);
			EXPECT_TRUE(std::ranges::equal(byPlaces.edges, byFlat.edges, {}, ends, ends)) << at.x << ", " << at.y;
			EXPECT_EQ(byPlaces.backsHidden, byFlat.backsHidden) << at.x << ", " << at.y;
			withoutBacks += byFlat.backsHidden ? 1 : 0;
		}
		EXPECT_GT(withoutBacks, 0);
	};
	check("both shut");
	walls.setOpenDoors([&](construction::OpeningId door) { return door == doors.front().id; });
	check("one open");
}

// Shut, a door is plain wall to a look: its own face and the wall on either side, with neither its ends nor the jambs they are in.
TEST_P(RoundWallSight, AShutDoorHidesItsJambs) {
	ASSERT_TRUE(construction::test::loadWithOpaqueOpenings());
	for (int slant = 0; slant < 12; ++slant) {
		SCOPED_TRACE(slant);
		const double	  turn = 0.05 + 0.5 * slant;
		const auto		  along = [turn](double far) { return Vec2i64{std::llround(far * std::cos(turn)), std::llround(far * std::sin(turn))}; };
		ConstructionWorld world;
		const SegmentId	  wall = build(world, along(-4'000.0), along(4'000.0));
		const Frame		  eye = ground.eyeAt({std::llround(-3'000.0 * std::sin(turn)), std::llround(3'000.0 * std::cos(turn))});
		const auto		  edgesMet = [&] { return bodies.facing(eye, kSightMm).edges.size(); };
		open(world, wall, 0.5F, "SolidDoor");
		walls.set(1, ground.frame, outlineOf(ground, world));
		EXPECT_EQ(edgesMet(), 3U);
		walls.setOpenDoors(everyDoor);
		EXPECT_EQ(edgesMet(), 4U) << "both jambs are seen";
		walls.setOpenDoors(noDoor);
		EXPECT_EQ(edgesMet(), 3U);
	}
}

INSTANTIATE_TEST_SUITE_P(Spots, RoundWallSight, ::testing::ValuesIn(kSpots), [](const auto& spot) { return std::string(spot.param.name); });
