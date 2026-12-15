// The translation gate for construction (docs/technical/world-coordinates.md section 10, section 13 step 12): one
// build, shifted by whole chunks near and far on the landing-laid sheet and across the small wrapping sheet's seam,
// gives the same stored points and the same derived geometry, read in a frame at its shifted origin. Two turned
// foundations meet at a seam, one walled whole and split by a partition with a door in it, the other walled on the
// three sides away from the seam, its wall ends closing against its neighbour's seam wall.

#include "ConstructionWorld.h"
#include "FloorShape.h"
#include "OpeningGeometry.h"
#include "RoomDetection.h"
#include "SeamClosure.h"
#include "WallShape.h"

#include <assets/ConstructionRegistry.h>
#include <nav/NavInputBuilder.h>

#include <world/chunk/ChunkCoordinate.h>
#include <world/coordinates/Frame.h>
#include <world/coordinates/WorldGrid.h>
#include <world/coordinates/WorldPoint.h>
#include <world/coordinates/WorldPointTestSupport.h>

#include <core/Vec2i64.h>
#include <polygon/Polygon.h>

#include <cmath>
#include <cstdint>
#include <filesystem>
#include <numbers>
#include <vector>

#include <gtest/gtest.h>
#include <test-support/RepoRoot.h>

namespace construction {
	namespace {

		using geometry::Ring;
		using geometry::Vec2i64;

		// A turn the foundations stand at, so no edge is on an axis, and their side.
		constexpr double kTurnDegrees = 20.0;
		constexpr double kSide = 4000.0;

		// A point `along` and `across` millimetres in the pair's turned axes, to the millimetre.
		Vec2i64 turned(double along, double across) {
			const double radians = kTurnDegrees * std::numbers::pi / 180.0;
			return {
				geometry::roundHalfUp(along * std::cos(radians) - across * std::sin(radians)),
				geometry::roundHalfUp(along * std::sin(radians) + across * std::cos(radians))
			};
		}

		// Everything the build stores and derives, in the frame at its origin, as integers.
		struct Trace {
			std::vector<std::int64_t> values;
			std::size_t				  seamClosures = 0;
			std::size_t				  rooms = 0;

			void add(std::int64_t value) { values.push_back(value); }
			void add(const Vec2i64& point) {
				add(point.x);
				add(point.y);
			}
			void add(const Ring& ring) {
				add(static_cast<std::int64_t>(ring.size()));
				for (const Vec2i64& point : ring) {
					add(point);
				}
			}
		};

		class ConstructionTranslationGateTest : public ::testing::Test {
		  protected:
			void SetUp() override {
				assets::ConstructionRegistry::Get().clear();
				const std::filesystem::path folder = test_support::repoRoot() / "assets" / "config" / "construction";
				ASSERT_TRUE(assets::ConstructionRegistry::Get().load(folder.string()));
			}
			void TearDown() override { assets::ConstructionRegistry::Get().clear(); }

			static Trace runScenario(world::ChunkCoordinate originChunk) {
				const world::Frame frame = world::Frame::at(world::test::origin(originChunk));
				const auto		   point = [&frame](const Vec2i64& millimeters) { return frame.point(millimeters); };
				const auto		   ring = [&frame](const Ring& millimeters) { return frame.ring(millimeters); };
				Trace			   trace;
				ConstructionWorld  store;

				// Two squares meeting at a seam, the west one astride the origin, so the build is astride the seam
				// meridian when the origin is at chunk column 0.
				const Ring westFloor{turned(-kSide, 0), turned(0, 0), turned(0, kSide), turned(-kSide, kSide)};
				const Ring eastFloor{turned(0, 0), turned(kSide, 0), turned(kSide, kSide), turned(0, kSide)};
				const CommitResult west = store.commitFoundation(ring(westFloor), "Wood");
				const CommitResult east = store.commitFoundation(ring(eastFloor), "Wood");
				trace.add(static_cast<std::int64_t>(west.status));
				trace.add(static_cast<std::int64_t>(east.status));
				store.setState(west.id, FoundationState::Built);
				store.setState(east.id, FoundationState::Built);

				const auto& registry = assets::ConstructionRegistry::Get();
				const double inset = static_cast<double>(registry.getThicknessPreset("Wood", "Standard")->halfThicknessMm + 2);
				const auto	 wall = [&](const Vec2i64& from, const Vec2i64& to, FoundationId host) {
					  const SegmentCommitResult result = store.commitSegment(point(from), point(to), "Wood", "Standard", host, store.version());
					  trace.add(static_cast<std::int64_t>(result.status));
					  return result;
				};
				// The west square walled whole, the east on the three sides away from the seam, whose ends close
				// against the west's seam wall.
				const Vec2i64 westCorners[4]{
					turned(-kSide + inset, inset), turned(-inset, inset), turned(-inset, kSide - inset), turned(-kSide + inset, kSide - inset)
				};
				for (std::size_t side = 0; side < 4; ++side) {
					wall(westCorners[side], westCorners[(side + 1) % 4], west.id);
				}
				wall(turned(inset, inset), turned(kSide - inset, inset), east.id);
				wall(turned(kSide - inset, inset), turned(kSide - inset, kSide - inset), east.id);
				wall(turned(kSide - inset, kSide - inset), turned(inset, kSide - inset), east.id);
				// A partition across the west room, splitting its south and north walls.
				wall(turned(-kSide * 0.5, inset), turned(-kSide * 0.5, kSide - inset), west.id);
				for (const WallSegment& segment : store.segments()) {
					store.setSegmentState(segment.id, FoundationState::Built);
				}
				// A door in the west room's south wall, west of the partition.
				const SegmentId doorWall = store.segmentAt(point(turned(-kSide * 0.75, inset)), 50);
				trace.add(static_cast<std::int64_t>(doorWall != kInvalidSegment));
				const OpeningId door = store.addOpening(doorWall, 0.5F, "Door", "Wood", registry.defaultOpeningThickness());
				store.setOpeningState(door, FoundationState::Built);

				// What it stores.
				for (const Vertex& vertex : store.vertices()) {
					trace.add(frame.millimeters(vertex.point));
				}
				for (const WallSegment& segment : store.segments()) {
					trace.add(static_cast<std::int64_t>(segment.id));
					trace.add(frame.millimeters(segment.lineStart));
					trace.add(frame.millimeters(segment.lineEnd));
				}
				for (const Foundation& foundation : store.foundations()) {
					trace.add(frame.millimeters(foundation.ring));
				}

				// What it derives.
				for (const WallGraphShape& shape : wallGraphShapes(store, frame, 0.2)) {
					for (const geometry::OutlineEdge& edge : shape.footprint) {
						trace.add(edge.from);
						trace.add(edge.to);
					}
					for (const std::int64_t taper : shape.taperMm) {
						trace.add(taper);
					}
					trace.add(shape.origin);
					EXPECT_EQ(frame.point(shape.origin), shape.originPoint);
				}
				const std::vector<SeamClosure> closures = seamClosures(store, frame, SeamWalls::Built);
				trace.seamClosures = closures.size();
				for (const SeamClosure& closure : closures) {
					trace.add(closure.fill);
				}
				const std::vector<RoomFace> rooms = detectRooms(store, frame, closures, kInvalidSegment);
				trace.rooms = rooms.size();
				for (const RoomFace& room : rooms) {
					trace.add(room.ring);
					trace.add(room.representativePoint);
				}
				for (const FloorGroup& group : floorGroups(store, frame, 300)) {
					for (const FloorMember& member : group.members) {
						trace.add(member.ring);
						trace.add(member.floorDirection);
					}
					trace.add(group.origin);
				}
				for (const Opening& opening : store.openings()) {
					trace.add(openingFootprint(store, frame, opening));
				}
				std::vector<geometry::nav::NavInputPolygon> polygons;
				std::vector<geometry::nav::DoorPortal>		portals;
				nav::extractWalls(store, frame, registry, polygons, portals);
				nav::appendSeamClosures(store, frame, polygons);
				for (const geometry::nav::NavInputPolygon& polygon : polygons) {
					trace.add(polygon.ring);
				}
				for (const geometry::nav::DoorPortal& portal : portals) {
					trace.add(portal.a);
					trace.add(portal.b);
				}

				// What it answers at a point.
				for (const Vec2i64& probe : {turned(-1000, 2000), turned(0, 2000), turned(-kSide * 0.5, inset), turned(40000, 40000)}) {
					trace.add(static_cast<std::int64_t>(store.foundationAt(point(probe))));
					trace.add(static_cast<std::int64_t>(store.segmentAt(point(probe), 200)));
				}
				return trace;
			}
		};

	} // namespace

	TEST_F(ConstructionTranslationGateTest, WholeChunkShiftsGiveTheSameBuild) {
		Trace base;
		{
			SCOPED_TRACE("landing-laid sheet, by the landing");
			base = runScenario({3, 2});
		}
		// The build did what it is here for.
		EXPECT_GE(base.seamClosures, 1U) << "no wall closed the seam";
		EXPECT_EQ(base.rooms, 3U) << "the rooms didn't form";

		const auto expectSame = [&](const char* where, world::ChunkCoordinate origin) {
			SCOPED_TRACE(where);
			const Trace shifted = runScenario(origin);
			EXPECT_EQ(shifted.values, base.values);
		};
		expectSame("landing-laid sheet, a few chunks over", {8, -2});
		expectSame("landing-laid sheet, 3,000 km east and 1,000 km south", {6003, -1998});

		const world::WorldGrid::Scope smallSheet{world::test::smallWrappingSheet()};
		expectSame("small wrapping sheet", {5, 3});
		expectSame("small wrapping sheet, astride the seam meridian", {0, -2});
	}

} // namespace construction
