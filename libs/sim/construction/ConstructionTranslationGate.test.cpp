// The translation gate for construction (docs/technical/world-coordinates.md section 10, section 13 step 12): one
// build, shifted by whole chunks near and far (to 10,000 km) on the Earth-sized main sheet and across the small wrapping sheet's seam,
// gives the same stored points and the same derived geometry, each read in the frame the game reads it in (its
// structure's, the validator's at the chain's first point, the snap's at the pointer) and compared in a frame at the
// shifted origin. Two turned foundations meet at a seam, one walled whole and split by a partition with a door in it,
// the other walled on the three sides away from the seam, its wall ends closing against its neighbour's seam wall; a
// cut takes a corner off the second, and an extension is merged onto the first. The task side reads it too: each floor's
// and the cut's footprint, the floors' builder spots, and every wall's sides and whom it shuts in. Two such builds far
// apart in one store are two structures, each its own frame, and each reads as the build alone does.

#include "BuilderSpots.h"
#include "ConstructionWorld.h"
#include "FloorShape.h"
#include "ConstructionValidator.h"
#include "OpeningGeometry.h"
#include "RoomDetection.h"
#include "SeamClosure.h"
#include "SnapEngine.h"
#include "StructureFrame.h"
#include "WallShape.h"
#include "WallSides.h"
#include "WallStand.h"

#include <assets/ConstructionRegistry.h>
#include <ecs/GoalTaskRegistry.h>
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
			std::size_t				  builderSpots = 0;
			std::size_t				  oneSidedWalls = 0;
			std::size_t				  shutIn = 0;

			void add(std::int64_t value) { values.push_back(value); }
			void addFlag(bool value) { add(static_cast<std::int64_t>(value)); }
			// A point to the nanometre, measured from `frame`'s origin: what a task holds is not on the millimetre lattice.
			void add(const world::Frame& frame, const world::WorldPoint& point) {
				const glm::dvec2 meters = world::offsetExact(frame.point(Vec2i64{0, 0}), point);
				add(std::llround(meters.x * 1.0e9));
				add(std::llround(meters.y * 1.0e9));
			}
			// A direction to the micro-unit.
			void add(const glm::vec2& direction) {
				add(std::llround(static_cast<double>(direction.x) * 1.0e6));
				add(std::llround(static_cast<double>(direction.y) * 1.0e6));
			}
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

		// One build's pieces, by id, so a trace names them by their place in the build whatever ids the store gave.
		struct Build {
			world::Frame			  frame = world::Frame::at(world::test::origin());
			FoundationId			  west = kInvalidFoundation;
			FoundationId			  east = kInvalidFoundation;
			std::vector<std::int64_t> statuses;

			[[nodiscard]] std::int64_t foundationIndex(FoundationId id) const {
				return id == west ? 1 : id == east ? 2 : id == kInvalidFoundation ? 0 : 3;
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

			static double inset() {
				return static_cast<double>(assets::ConstructionRegistry::Get().getThicknessPreset("Wood", "Standard")->halfThicknessMm + 2);
			}

			// The two floors, their walls, and the door, built at `originChunk`'s corner.
			static Build build(ConstructionWorld& store, world::ChunkCoordinate originChunk) {
				Build built;
				built.frame = world::Frame::at(world::test::origin(originChunk));
				const world::Frame& frame = built.frame;
				const auto			point = [&frame](const Vec2i64& millimeters) { return frame.point(millimeters); };

				// Two squares meeting at a seam, the west one astride the origin, so the build is astride the seam
				// meridian when the origin is at chunk column 0.
				const Ring		   westFloor{turned(-kSide, 0), turned(0, 0), turned(0, kSide), turned(-kSide, kSide)};
				const Ring		   eastFloor{turned(0, 0), turned(kSide, 0), turned(kSide, kSide), turned(0, kSide)};
				const CommitResult west = store.commitFoundation(frame.ring(westFloor), "Wood");
				const CommitResult east = store.commitFoundation(frame.ring(eastFloor), "Wood");
				built.statuses.push_back(static_cast<std::int64_t>(west.status));
				built.statuses.push_back(static_cast<std::int64_t>(east.status));
				built.west = west.id;
				built.east = east.id;
				store.setState(west.id, FoundationState::Built);
				store.setState(east.id, FoundationState::Built);

				const auto&	 registry = assets::ConstructionRegistry::Get();
				const double in = inset();
			
				const auto	 wall = [&](const Vec2i64& from, const Vec2i64& to, FoundationId host) {
					  const SegmentCommitResult result = store.commitSegment(point(from), point(to), "Wood", "Standard", host, store.version());
					  built.statuses.push_back(static_cast<std::int64_t>(result.status));
				};
				// The west square walled whole, the east on the three sides away from the seam, whose ends close
				// against the west's seam wall.
				const Vec2i64 westCorners[4]{turned(-kSide + in, in), turned(-in, in), turned(-in, kSide - in), turned(-kSide + in, kSide - in)};
				for (std::size_t side = 0; side < 4; ++side) {
					wall(westCorners[side], westCorners[(side + 1) % 4], west.id);
				}
				wall(turned(in, in), turned(kSide - in, in), east.id);
				wall(turned(kSide - in, in), turned(kSide - in, kSide - in), east.id);
				wall(turned(kSide - in, kSide - in), turned(in, kSide - in), east.id);
				// A partition across the west room, splitting its south and north walls.
				wall(turned(-kSide * 0.5, in), turned(-kSide * 0.5, kSide - in), west.id);
				for (const WallSegment& segment : store.segments()) {
					if (frame.reaches(store.getVertex(segment.v0)->point)) {
						store.setSegmentState(segment.id, FoundationState::Built);
					}
				}
				// A door in the west room's north wall, west of the partition.
				const SegmentId doorWall = store.segmentAt(point(turned(-kSide * 0.75, in)), 50);
				built.statuses.push_back(static_cast<std::int64_t>(doorWall != kInvalidSegment));
				const OpeningId door = store.addOpening(doorWall, 0.5F, "Door", "Wood", registry.defaultOpeningThickness());
				store.setOpeningState(door, FoundationState::Built);
				return built;
			}

			// A cut across the east floor's north-east corner, judged as the tools judge it, in a frame at the chain's
			// first point, and committed as the removal it places on the built floor.
			static void cut(ConstructionWorld& store, Build& built, Trace& trace) {
				const world::Frame&	  frame = built.frame;
				const world::PointRing chain = frame.ring(Ring{turned(kSide * 0.75, 0), turned(kSide * 0.75, kSide * 0.25), turned(kSide, kSide * 0.25)});
				const world::Frame	  judged = world::Frame::at(chain.front());
				const ConstructionValidator validator(assets::ConstructionRegistry::Get().constraints(), store, judged);
				const FoundationModifyResult result = validator.validateModify(built.east, judged.millimeters(chain), true, nullptr);
				trace.add(static_cast<std::int64_t>(result.validation.code));
				EXPECT_TRUE(result.ok()) << validationReason(result.validation.code);
				trace.add(frame.millimeters(judged.ring(result.piece)));
				trace.add(frame.millimeters(judged.ring(result.outline)));
				trace.add(static_cast<std::int64_t>(result.takenWalls.size()));
				const RemovalCommitResult removal = store.commitRemoval(built.east, judged.ring(result.piece), judged.ring(result.outline));
				trace.add(static_cast<std::int64_t>(removal.status));
				EXPECT_TRUE(removal.ok());

				// An extension onto the west floor's north side, which commitExtension merges with the floor
				// (unionOfTouching) in the extension's frame.
				const CommitResult extension = store.commitExtension(
					built.west, frame.ring(Ring{turned(-kSide, 0), turned(-kSide, -kSide * 0.5), turned(-kSide * 0.5, -kSide * 0.5), turned(-kSide * 0.5, 0)})
				);
				trace.add(static_cast<std::int64_t>(extension.status));
				EXPECT_TRUE(extension.ok()) << static_cast<int>(extension.status);

				// A wall point and a floor ring judged by the same validator.
				const assets::ThicknessPreset& thickness = *assets::ConstructionRegistry::Get().getThicknessPreset("Wood", "Standard");
				const Vec2i64 wallStart = judged.millimeters(frame.point(turned(-kSide * 0.25, inset())));
				const Vec2i64 wallEnd = judged.millimeters(frame.point(turned(-kSide * 0.25, kSide * 0.5)));
				trace.add(static_cast<std::int64_t>(validator.validateWallPoint({wallStart}, wallEnd, thickness, built.west).code));
				trace.add(static_cast<std::int64_t>(validator.validateRing(judged.millimeters(frame.ring(Ring{turned(-kSide * 0.5, kSide * 0.5), turned(kSide * 2, kSide * 0.5), turned(kSide * 2, kSide * 2), turned(-kSide * 0.5, kSide * 2)})), "Wood").code));
			}

			// Everything one build stores and derives, read where the game reads it and traced in its own frame's
			// millimetres. Pieces out of its frame's reach are another build's.
			static Trace trace(const ConstructionWorld& store, const Build& built, Trace trace) {
				const world::Frame& frame = built.frame;
				const auto			mine = [&frame](const world::WorldPoint& point) { return frame.reaches(point); };
				const auto			here = [&frame](const world::Frame& from, const Vec2i64& millimeters) { return frame.millimeters(from.point(millimeters)); };
				const auto			hereRing = [&frame](const world::Frame& from, const Ring& millimeters) { return frame.millimeters(from.ring(millimeters)); };

				for (const std::int64_t status : built.statuses) {
					trace.add(status);
				}
				// What it stores.
				for (const Vertex& vertex : store.vertices()) {
					if (mine(vertex.point)) {
						trace.add(frame.millimeters(vertex.point));
					}
				}
				for (const WallSegment& segment : store.segments()) {
					if (mine(store.getVertex(segment.v0)->point)) {
						const std::optional<WallInFrame> wall = inFrame(frame, store, segment);
						trace.add(wall->lineStart);
						trace.add(wall->lineEnd);
						trace.add(built.foundationIndex(segment.hostFoundation));
					}
				}
				for (const Foundation& foundation : store.foundations()) {
					if (mine(foundation.ring.front())) {
						trace.add(frame.millimeters(foundation.ring));
					}
				}
				for (const FloorRemoval& removal : store.removals()) {
					if (mine(removal.piece.front())) {
						trace.add(built.foundationIndex(removal.target));
						trace.add(frame.millimeters(removal.piece));
						trace.add(frame.millimeters(removal.outline));
						trace.add(static_cast<std::int64_t>(std::lround(store.removalAreaSquareMeters(removal.id) * 1000.0F)));
					}
				}

				// What it derives, structure by structure, each in its own frame.
				const auto& registry = assets::ConstructionRegistry::Get();
				std::size_t structures = 0;
				for (const StructureGroup& structure : store.structures()) {
					const world::WorldPoint first = store.get(structure.foundations.front())->ring.front();
					if (!mine(first)) {
						continue;
					}
					++structures;
					const world::Frame& at = structure.frame;
					trace.add(frame.millimeters(first));
					for (const WallGraphShape& shape : wallGraphShapes(store, structure, 0.2)) {
						for (const geometry::OutlineEdge& edge : shape.footprint) {
							trace.add(here(at, edge.from));
							trace.add(here(at, edge.to));
						}
						for (const std::int64_t taper : shape.taperMm) {
							trace.add(taper);
						}
						trace.add(here(at, shape.origin));
						EXPECT_EQ(at.point(shape.origin), shape.originPoint);
					}
					const std::vector<SeamClosure> closures = seamClosures(store, structure, SeamWalls::Built);
					trace.seamClosures += closures.size();
					for (const SeamClosure& closure : closures) {
						trace.add(hereRing(at, closure.fill));
					}
					const std::vector<RoomFace> rooms = detectRooms(store, structure, closures, kInvalidSegment);
					trace.rooms += rooms.size();
					for (const RoomFace& room : rooms) {
						EXPECT_EQ(room.frame, at);
						trace.add(hereRing(room.frame, room.ring));
						trace.add(here(room.frame, room.representativePoint));
					}
					for (const FloorGroup& group : floorGroups(store, structure, 300)) {
						for (const FloorMember& member : group.members) {
							trace.add(hereRing(at, member.ring));
							trace.add(member.floorDirection);
						}
						trace.add(here(at, group.origin));
					}
					std::vector<geometry::nav::NavInputPolygon> polygons;
					std::vector<geometry::nav::DoorPortal>		portals;
					nav::extractWalls(store, structure, registry, polygons, portals);
					nav::appendSeamClosures(store, structure, polygons);
					for (const geometry::nav::NavInputPolygon& polygon : polygons) {
						trace.add(hereRing(at, polygon.ring));
					}
					for (const geometry::nav::DoorPortal& portal : portals) {
						trace.add(here(at, portal.a));
						trace.add(here(at, portal.b));
					}
				}
				trace.add(static_cast<std::int64_t>(structures));
				for (const Opening& opening : store.openings()) {
					const StructureGroup* structure = store.structureOfWall(opening.segment);
					if (structure != nullptr && mine(store.get(structure->foundations.front())->ring.front())) {
						trace.add(hereRing(structure->frame, openingFootprint(store, structure->frame, opening)));
					}
				}

				// What the task side reads: footprints, builder spots, and wall stands, each where its task reads it.
				const auto& constraints = registry.constraints();
				const auto	footprint = [&](const world::PointRing& ring) {
					 const ecs::FootprintBounds bounds{ring};
					 trace.add(frame.millimeters(bounds.ring));
					 trace.add(frame, bounds.frame.point(bounds.lowest));
					 trace.add(frame, bounds.frame.point(bounds.highest));
					 trace.add(frame, bounds.interiorPoint());
					 for (const Vec2i64& probe : {turned(-1000, 2000), turned(kSide * 0.9, kSide * 0.1), turned(kSide * 0.5, kSide * 0.5), turned(-kSide * 0.5, kSide + 300)}) {
						 const world::WorldPoint at = frame.point(probe);
						 trace.addFlag(bounds.contains(at));
						 trace.add(frame, bounds.nearestOutside(at, 0.5F));
					 }
				};
				for (const Foundation& foundation : store.foundations()) {
					if (!mine(foundation.ring.front())) {
						continue;
					}
					footprint(foundation.ring);
					const std::vector<world::WorldPoint> spots = builderSpots(foundation.ring, 4, 0.5F);
					trace.builderSpots += spots.size();
					for (std::size_t index = 0; index < spots.size(); ++index) {
						trace.add(frame, spots[index]);
						trace.add(std::llround(static_cast<double>(builderSpotSlack(spots, index)) * 1.0e6));
						trace.addFlag(standServesBuilderSpot(spots, index, spots[index] + glm::vec2{0.3F, -0.2F}, &foundation.ring, constraints.builderSpotMinSpacingMeters));
					}
					// A lone spot is judged against the outline instead.
					const std::vector<world::WorldPoint> lone = builderSpots(foundation.ring, 1, 0.5F);
					trace.builderSpots += lone.size();
					for (const glm::vec2 step : {glm::vec2{0.0F, 0.0F}, glm::vec2{3.0F, 0.0F}, glm::vec2{0.0F, -6.0F}, glm::vec2{-40.0F, 0.0F}}) {
						trace.addFlag(standServesBuilderSpot(lone, 0, lone.front() + step, &foundation.ring, constraints.builderSpotMinSpacingMeters));
					}
				}
				for (const FloorRemoval& removal : store.removals()) {
					if (mine(removal.piece.front())) {
						footprint(removal.piece);
					}
				}
				for (const WallSegment& segment : store.segments()) {
					if (!mine(store.getVertex(segment.v0)->point)) {
						continue;
					}
					const WallClosure closure(store, segment.id);
					trace.add(static_cast<std::int64_t>(closure.stands().size()));
					trace.oneSidedWalls += closure.stands().size() == 1 ? 1 : 0;
					for (const WallStand& stand : closure.stands()) {
						trace.add(frame, stand.midpoint);
						trace.add(stand.outward);
						trace.add(std::llround(static_cast<double>(stand.halfLengthMeters) * 1.0e6));
						for (const world::WorldPoint& point : stand.standPoints(0.3F)) {
							trace.add(frame, point);
							trace.addFlag(stand.onSide(point));
							trace.addFlag(stand.shutIn(point));
							trace.addFlag(stand.serves(point, stand.standPoint(0.3F), 0.3F));
						}
					}
					for (const Vec2i64& probe : {turned(-kSide * 0.25, kSide * 0.5), turned(-kSide * 0.75, kSide * 0.5), turned(kSide * 0.5, kSide * 0.5), turned(0, -2000)}) {
						const bool shut = closure.shutsIn(frame.point(probe));
						trace.shutIn += shut ? 1 : 0;
						trace.addFlag(shut);
					}
				}

				// What the snap gives a pointer near the west floor's corner, in a frame at the pointer.
				const world::WorldPoint pointer = frame.point(turned(-kSide, kSide) + Vec2i64{170, -130});
				const world::Frame		pointed = world::Frame::at(pointer);
				const SnapEngine		snapEngine(registry.snapping(), store, pointed);
				const SnapResult		snapped = snapEngine.snap({}, pointed.meters(pointer), SnapInput{});
				trace.add(static_cast<std::int64_t>(snapped.kind));
				trace.add(here(pointed, committedPoint(snapped)));

				// What it answers at a point.
				for (const Vec2i64& probe : {turned(-1000, 2000), turned(0, 2000), turned(-kSide * 0.5, inset()), turned(40000, 40000)}) {
					trace.add(built.foundationIndex(store.foundationAt(frame.point(probe))));
					trace.add(static_cast<std::int64_t>(store.segmentAt(frame.point(probe), 200) != kInvalidSegment));
				}
				return trace;
			}

			// The build alone in a store of its own.
			static Trace runScenario(world::ChunkCoordinate originChunk) {
				ConstructionWorld store;
				Trace			  traced;
				Build			  built = build(store, originChunk);
				cut(store, built, traced);
				return trace(store, built, traced);
			}
		};

	} // namespace

	TEST_F(ConstructionTranslationGateTest, WholeChunkShiftsGiveTheSameBuild) {
		Trace base;
		{
			SCOPED_TRACE("Earth-sized main sheet, by the sheet's zero");
			base = runScenario({world::Sheet::Main, 3, 2});
		}
		// The build did what it is here for.
		EXPECT_GE(base.seamClosures, 1U) << "no wall closed the seam";
		EXPECT_EQ(base.rooms, 3U) << "the rooms didn't form";
		EXPECT_EQ(base.builderSpots, 15U) << "each floor has its spots";
		EXPECT_GE(base.oneSidedWalls, 1U) << "no wall closes a room";
		EXPECT_GE(base.shutIn, 1U) << "no wall shuts anyone in";

		const auto expectSame = [&](const char* where, world::ChunkCoordinate origin) {
			SCOPED_TRACE(where);
			const Trace shifted = runScenario(origin);
			EXPECT_EQ(shifted.values, base.values);
		};
		expectSame("Earth-sized main sheet, a few chunks over", {world::Sheet::Main, 8, -2});
		expectSame("Earth-sized main sheet, 3,000 km east and 1,000 km north", {world::Sheet::Main, 6003, -1998});
		expectSame("Earth-sized main sheet, just over 10,000 km east", {world::Sheet::Main, 19532, 0});

		const world::WorldGrid::Scope smallSheet{world::test::smallWrappingSheet()};
		expectSame("small wrapping sheet", {world::Sheet::Main, 5, 3});
		expectSame("small wrapping sheet, astride the seam meridian", {world::Sheet::Main, 0, -2});
	}

	// Two builds far apart in one store, built in either order, are two structures, each in a frame at its own first
	// piece, and each commits and reads as the build does alone.
	TEST_F(ConstructionTranslationGateTest, TwoStructuresFarApartEachReadAsTheBuildAlone) {
		const world::ChunkCoordinate landing{world::Sheet::Main, 3, 2};
		const world::ChunkCoordinate farOut{world::Sheet::Main, 3 + 1172, 2 - 40}; // about 600 km east and 20 km north
		const Trace					 alone = runScenario(landing);

		for (const bool landingFirst : {true, false}) {
			SCOPED_TRACE(landingFirst ? "landing built first" : "the far build first");
			ConstructionWorld store;
			Build			  first = build(store, landingFirst ? landing : farOut);
			Build			  second = build(store, landingFirst ? farOut : landing);
			Trace			  firstCut;
			Trace			  secondCut;
			cut(store, first, firstCut);
			cut(store, second, secondCut);
			ASSERT_EQ(store.structures().size(), 2U);
			EXPECT_EQ(trace(store, first, firstCut).values, alone.values);
			EXPECT_EQ(trace(store, second, secondCut).values, alone.values);
		}
	}

	// A structure holds what is within its reach of its frame's origin. A piece near it and past that is a structure of
	// its own, and one no frame at its own corner could hold is refused.
	TEST_F(ConstructionTranslationGateTest, APiecePastAStructuresReachIsAnother) {
		const world::Frame frame = world::Frame::at(world::test::origin({world::Sheet::Main, 3, 2}));
		const auto		   at = [&frame](std::int64_t eastMillimeters) { return frame.point(Vec2i64{eastMillimeters, 0}); };
		const std::int64_t reach = 2'000'000;
		const auto		   wall = [&](ConstructionWorld& store, std::int64_t from, std::int64_t to) {
			return store.commitSegment(at(from), at(to), "Wood", "Standard", kInvalidFoundation, 0).status;
		};
		ConstructionWorld store;
		EXPECT_EQ(wall(store, 0, reach + 1), SegmentStatus::StructureTooLarge);
		EXPECT_TRUE(store.structures().empty());
		ASSERT_EQ(wall(store, 0, reach), SegmentStatus::Ok);
		ASSERT_EQ(store.structures().size(), 1U);
		ASSERT_EQ(wall(store, reach, reach + 10'000), SegmentStatus::Ok) << "goes on from the first wall's end";
		ASSERT_EQ(store.structures().size(), 2U);
		EXPECT_EQ(store.structures().back().frame, world::Frame::at(at(reach)));
		EXPECT_EQ(store.vertices().size(), 4U) << "walls on no foundation, as only a test places them, share no vertex across structures";
	}

	// A structure keeps its frame and its numbers whatever is built near it later, the oldest of those that come to touch
	// the same, and goes when its last piece does.
	TEST_F(ConstructionTranslationGateTest, AStructureKeepsItsFrameForItsWholeLife) {
		const world::Frame frame = world::Frame::at(world::test::origin({world::Sheet::Main, 3, 2}));
		const auto		   square = [](std::int64_t west, std::int64_t side) {
			return Ring{{west, 0}, {west + side, 0}, {west + side, side}, {west, side}};
		};
		ConstructionWorld  store;
		const FoundationId west = store.commitFoundation(frame, square(0, 10'000), "Wood").id;
		const FoundationId east = store.commitFoundation(frame.ring(square(700'000, 10'000)), "Wood").id;
		ASSERT_EQ(store.structures().size(), 2U) << "begun too far apart to be one";
		EXPECT_FALSE(store.structureOfFoundation(east)->frame == frame);
		const Ring westNumbers = store.get(west)->ringMillimeters;

		// A floor between them reaches both, and they are one from then on, in the older's frame.
		const FoundationId between = store.commitFoundation(frame, Ring{{10'000, 0}, {700'000, 0}, {700'000, 10'000}, {10'000, 10'000}}, "Wood").id;
		EXPECT_EQ(store.get(between)->structure, store.get(west)->structure);
		EXPECT_EQ(store.get(between)->ringMillimeters, (Ring{{10'000, 0}, {700'000, 0}, {700'000, 10'000}, {10'000, 10'000}}));
		ASSERT_EQ(store.structures().size(), 1U) << "two begun apart become one when they touch";
		EXPECT_EQ(store.get(west)->ringMillimeters, westNumbers);
		EXPECT_EQ(store.get(east)->ringMillimeters, square(700'000, 10'000));
		EXPECT_EQ(store.frameAt(frame.point(Vec2i64{705'000, 5'000})), frame) << "over the east floor";

		ASSERT_TRUE(store.removeFoundation(west));
		EXPECT_EQ(store.structures().front().frame, frame) << "its first piece gone, the frame stands";
		ASSERT_TRUE(store.removeFoundation(between));
		EXPECT_EQ(store.structures().size(), 1U);
	}

} // namespace construction
