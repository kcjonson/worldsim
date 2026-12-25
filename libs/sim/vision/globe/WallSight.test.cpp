#include "WallSight.h"

#include "../GeometryIndex.h"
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

	SegmentId build(ConstructionWorld& world, Vec2i64 from, Vec2i64 to, const std::string& thickness = "Standard") {
		const auto made = world.commitSegment(
			construction::test::at(from), construction::test::at(to), "Wood", thickness, construction::kInvalidFoundation, world.version()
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
		std::function<void(ConstructionWorld&)> make;
	};

	const std::vector<Scene>& scenes() {
		static const std::vector<Scene> all = {
			{"a wall", [](ConstructionWorld& world) { build(world, {0, 0}, {4'000, 0}); }},
			{"a corner, a T, and a lone wall",
			 [](ConstructionWorld& world) {
				 build(world, {0, 0}, {4'000, 0});
				 build(world, {4'000, 0}, {4'000, 3'000});
				 build(world, {8'000, 0}, {12'000, 0});
				 build(world, {10'000, 0}, {10'000, 3'000});
				 build(world, {16'000, 0}, {16'000, 3'000});
			 }},
			{"a room with a door and a window",
			 [](ConstructionWorld& world) {
				 const SegmentId north = buildRoom(world, {0, 0}, 6'000);
				 open(world, north, 0.25F, "Door");
				 open(world, north, 0.75F, "Window");
			 }},
			{"a room turned, its door not built yet",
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
			 [](ConstructionWorld& world) {
				 const SegmentId north = buildRoom(world, {100, 100}, 3'800);
				 open(world, north, 0.5F, "Door");
				 buildRoom(world, {4'100, 100}, 3'800);
				 buildRoom(world, {8'600, 600}, 3'000);
			 }},
			{"a stub, and a wall not built yet",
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
			{"walls round a piece too short for its corners",
			 [](ConstructionWorld& world) {
				 build(world, {0, 500}, {1'000, 0}, "Heavy");
				 build(world, {1'000, 0}, {1'050, 0}, "Heavy");
				 build(world, {1'050, 0}, {2'050, 500}, "Heavy");
			 }},
			{"walls that cross and aren't joined", [](ConstructionWorld& world) {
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

// Body by body and edge by edge, to the millimetre the ground is laid to: the wall each edge is of, the edge before it, the
// faces, the size, and the kind.
TEST_P(RoundWallSight, WallsAreTheFlatOnes) {
	const Frame& frame = ground.frame;
	const auto	 isNear = [&](const Vec2i64& first, const Vec2i64& second) {
		  const Vec2i64 off = first - second;
		  return std::max(std::abs(off.x), std::abs(off.y)) <= 1;
	};
	for (const Scene& scene : scenes()) {
		SCOPED_TRACE(scene.name);
		ConstructionWorld world;
		scene.make(world);
		ecs::GeometryIndex flat;
		flat.setConstructionWorld(&world);
		flat.rebuildIfStale();
		StructureOutline outline = outlineOf(ground, world);
		outline.joins.clear(); // the flat ones have none
		walls.set(1, frame, std::move(outline));
		EXPECT_EQ(walls.edgeCount(), flat.occluderCount());

		const std::vector<std::int32_t> ids = walls.within(frame, 100'000);
		ASSERT_EQ(ids.size(), flat.bodies().size());
		for (std::size_t index = 0; index < ids.size(); ++index) {
			const vision::SightBody body = walls.sightBody(ids[index], frame);
			const auto				same = std::ranges::find_if(flat.bodies(), [&](const auto& candidate) {
				 return isNear(candidate.edges.front().a, body.edges.front().a) && isNear(candidate.edges.front().b, body.edges.front().b);
			 });
			ASSERT_NE(same, flat.bodies().end());
			const ecs::GeometryIndex::WallBody& asFlat = *same;
			EXPECT_EQ(body.kind, asFlat.kind);
			EXPECT_EQ(body.diameterMm, asFlat.diameterMm);
			EXPECT_EQ(body.previousEdge, asFlat.previousEdge);
			EXPECT_TRUE(isNear(body.centre, asFlat.centre));
			ASSERT_EQ(body.edges.size(), asFlat.edges.size());
			for (std::size_t edge = 0; edge < body.edges.size(); ++edge) {
				EXPECT_TRUE(isNear(body.edges[edge].a, asFlat.edges[edge].a) && isNear(body.edges[edge].b, asFlat.edges[edge].b));
				EXPECT_EQ(body.edges[body.previousEdge[edge]].b, body.edges[edge].a) << "a corner two edges share comes apart";
			}
			ASSERT_EQ(body.faces.size(), body.kind == BodyKind::Opaque ? asFlat.faces.size() : 0U);
			for (std::size_t face = 0; face < body.faces.size(); ++face) {
				EXPECT_TRUE(isNear(body.faces[face].from, asFlat.faces[face].from) && isNear(body.faces[face].to, asFlat.faces[face].to));
			}
		}

		// Near one end, what memory keeps: each edge in reach with its wall, a wall's together, and each opening.
		const Vec2i64					 middle{200, 1'500};
		constexpr std::int64_t			 kReach = 3'000;
		const Frame						 eye = ground.eyeAt(middle);
		std::vector<vision::SightBody>	 near;
		std::map<SegmentId, std::size_t> flatEdges;
		std::map<SegmentId, std::size_t> roundEdges;
		for (const std::int32_t id : walls.within(eye, kReach)) {
			near.push_back(walls.sightBody(id, eye));
		}
		for (const auto& occluder : flat.occluders()) {
			flatEdges[occluder.source] += geometry::withinDistanceOfSegment(middle, occluder.seg.a, occluder.seg.b, kReach) ? 1 : 0;
		}
		std::erase_if(flatEdges, [](const auto& entry) { return entry.second == 0; });
		const std::vector<WallSight::WallEdge> edges = walls.wallEdges(near, kReach);
		EXPECT_TRUE(std::ranges::is_sorted(edges, {}, &WallSight::WallEdge::wall));
		for (const WallSight::WallEdge& edge : edges) {
			++roundEdges[edge.wall];
		}
		EXPECT_EQ(roundEdges, flatEdges);

		const std::vector<WallSight::OpeningSeen> openings = walls.openingsWithin(frame, 100'000);
		ASSERT_EQ(openings.size(), flat.builtOpenings().size());
		for (const auto& opening : flat.builtOpenings()) {
			const auto found = std::ranges::find(openings, opening.openingId, &WallSight::OpeningSeen::id);
			ASSERT_NE(found, openings.end());
			EXPECT_TRUE(isNear(found->left.a, opening.leftFace.start) && isNear(found->left.b, opening.leftFace.end));
			EXPECT_TRUE(isNear(found->right.a, opening.rightFace.start) && isNear(found->right.b, opening.rightFace.end));
		}
	}
}

// Looks from all round and inside: no spot 40 mm clear of what the flat eye can and can't see is told otherwise.
TEST_P(RoundWallSight, LooksSeeWhatTheFlatOnesSee) {
	int compared = 0;
	int hidden = 0;
	for (const Scene& scene : scenes()) {
		SCOPED_TRACE(scene.name);
		ConstructionWorld world;
		scene.make(world);
		ecs::GeometryIndex flat;
		flat.setConstructionWorld(&world);
		flat.rebuildIfStale();
		walls.set(1, ground.frame, outlineOf(ground, world));
		std::vector<OccluderSegment> occluders;
		for (std::int64_t x = -1'370; x < 9'000; x += 1'700) {
			for (std::int64_t y = -1'130; y < 7'000; y += 1'700) {
				const Vec2i64 at{x, y};
				const Frame	  eye = ground.eyeAt(at);
				EXPECT_EQ(bodies.insideSolid(eye.origin()), flat.insideSolid(at)) << x << ", " << y;
				// Close by an edge, a millimetre turns the line past its end a long way.
				if (flat.insideSolid(at) || std::ranges::any_of(flat.occluders(), [&](const auto& occluder) {
						return geometry::withinDistanceOfSegment(at, occluder.seg.a, occluder.seg.b, 100);
					})) {
					continue;
				}
				flat.queryFacingOccluders(at, kSightMm, occluders);
				const Ring asFlat = geometry::computeVisibilityPolygon(at, kSightMm, occluders);
				const Ring asRound = lookFrom(eye);
				for (std::int64_t targetX = -3'000; targetX < 14'000; targetX += 331) {
					for (std::int64_t targetY = -3'000; targetY < 9'000; targetY += 347) {
						const Vec2i64 target{targetX, targetY};
						bool		  isClear = true;
						for (std::size_t corner = 0; corner < asFlat.size() && isClear; ++corner) {
							isClear = !geometry::withinDistanceOfSegment(target, asFlat[corner], asFlat[(corner + 1) % asFlat.size()], 40);
						}
						if (!isClear) {
							continue;
						}
						const bool isSeen = geometry::pointInPolygon(target, asFlat) != geometry::PointInPolygon::Outside;
						const bool isSeenRound =
							geometry::pointInPolygon(eye.toMillimeters(ground.at(target)), asRound) != geometry::PointInPolygon::Outside;
						ASSERT_EQ(isSeenRound, isSeen) << "from " << x << ", " << y << " to " << targetX << ", " << targetY;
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
