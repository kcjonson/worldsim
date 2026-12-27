// The place gate for construction (docs/technical/world-coordinates.md section 10): one build, at places all round the
// planet and on the smallest one, drawn in its building's frame as the tools draw it, stores the same numbers and gives
// the same derived geometry to the millimetre. What a task reads through places is the same within their rounding.
// Two turned foundations meet at a seam, one walled whole and split by a partition with a door in it, the other walled
// on the three sides away from the seam, its wall ends closing against its neighbour's seam wall; a
// cut takes a corner off the second, and an extension is merged onto the first. The task side reads it too: each floor's
// and the cut's footprint, the floors' builder spots, and every wall's sides and whom it shuts in. Two such builds far
// apart in one store are two structures, each in its own frame, and each reads as the build alone does.

#include "BuilderSpots.h"
#include "ConstructionPoints.test.h"
#include "CourtyardFloor.test.h"
#include "ConstructionWorld.h"
#include "FloorShape.h"
#include "ConstructionValidator.h"
#include "OpeningGeometry.h"
#include "RoomDetection.h"
#include "SeamClosure.h"
#include "SnapEngine.h"
#include "SnapTestFixtures.h"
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

#include <ecs/PlaceRounding.test.h>

#include <core/Vec2i64.h>
#include <globe/StructureJoin.h>
#include <polygon/Polygon.h>
#include <polygon/Region.h>
#include <predicates/Predicates.h>

#include <algorithm>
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

		// Everything the build stores and derives, in the frame at its origin.
		struct Trace {
			std::vector<std::int64_t> values; // the same at every place
			std::vector<double>		  near;	  // read through places: metres, the same within their rounding
			std::size_t				  seamClosures = 0;
			std::size_t				  rooms = 0;
			std::size_t				  builderSpots = 0;
			std::size_t				  oneSidedWalls = 0;
			std::size_t				  shutIn = 0;

			void add(std::int64_t value) { values.push_back(value); }
			void addFlag(bool value) { add(static_cast<std::int64_t>(value)); }
			void addNear(double meters) { near.push_back(meters); }
			void addNear(const glm::vec2& meters) {
				addNear(static_cast<double>(meters.x));
				addNear(static_cast<double>(meters.y));
			}
			void addNear(const world::Frame& frame, const world::WorldPoint& point) { addNear(frame.meters(point)); }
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

		void expectSame(const Trace& there, const Trace& here) {
			ASSERT_EQ(there.values.size(), here.values.size());
			for (std::size_t index = 0; index < here.values.size(); ++index) {
				EXPECT_EQ(there.values[index], here.values[index]) << "value " << index << " of " << here.values.size();
			}
			ASSERT_EQ(there.near.size(), here.near.size());
			// Each of the two readings is off by the rounding, and they can be off opposite ways.
			const double allowed = 2.0 * static_cast<double>(ecs::test::kPlaceRoundingMeters);
			for (std::size_t index = 0; index < here.near.size(); ++index) {
				EXPECT_NEAR(there.near[index], here.near[index], allowed) << "reading " << index << " of " << here.near.size();
			}
		}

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

			// The two floors, their walls, and the door, built at `origin`.
			static Build build(ConstructionWorld& store, const world::WorldPoint& origin) {
				Build built;
				built.frame = world::Frame::at(origin);
				const world::Frame& frame = built.frame;
				const auto			point = [&frame](const Vec2i64& millimeters) { return frame.point(millimeters); };

				// Two squares meeting at a seam, one each side of the origin.
				const Ring		   westFloor{turned(-kSide, 0), turned(0, 0), turned(0, kSide), turned(-kSide, kSide)};
				const Ring		   eastFloor{turned(0, 0), turned(kSide, 0), turned(kSide, kSide), turned(0, kSide)};
				const CommitResult west = store.commitFoundation(frame, westFloor, "Wood");
				const CommitResult east = store.commitFoundation(frame, eastFloor, "Wood");
				built.statuses.push_back(static_cast<std::int64_t>(west.status));
				built.statuses.push_back(static_cast<std::int64_t>(east.status));
				built.west = west.id;
				built.east = east.id;
				store.setState(west.id, FoundationState::Built);
				store.setState(east.id, FoundationState::Built);

				const auto&	 registry = assets::ConstructionRegistry::Get();
				const double in = inset();
				const auto	 wall = [&](const Vec2i64& from, const Vec2i64& to, FoundationId host) {
					  const SegmentCommitResult result = store.commitSegment(frame, from, to, "Wood", "Standard", host, store.version());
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
					if (segment.structure == store.get(west.id)->structure) {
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

			// A cut across the east floor's north-east corner, judged as the tools judge it, in its building's
			// frame, and committed as the removal it places on the built floor.
			static void cut(ConstructionWorld& store, Build& built, Trace& trace) {
				const world::Frame&	  frame = built.frame;
				const Ring			  chain{turned(kSide * 0.75, 0), turned(kSide * 0.75, kSide * 0.25), turned(kSide, kSide * 0.25)};
				ASSERT_EQ(store.frameAt(frame.point(chain.front())), frame) << "the frame a tool works in there";
				const ConstructionValidator validator(assets::ConstructionRegistry::Get().constraints(), store, frame);
				const FoundationModifyResult result = validator.validateModify(built.east, chain, true, nullptr);
				trace.add(static_cast<std::int64_t>(result.validation.code));
				EXPECT_TRUE(result.ok()) << validationReason(result.validation.code);
				trace.add(result.piece.outer);
				trace.add(result.outline.outer);
				trace.add(static_cast<std::int64_t>(result.takenWalls.size()));
				const RemovalCommitResult removal = store.commitRemoval(built.east, frame, result.piece, result.outline);
				trace.add(static_cast<std::int64_t>(removal.status));
				EXPECT_TRUE(removal.ok());

				// An extension onto the west floor's north side, which commitExtension merges with the floor
				// (unionOfTouching).
				const CommitResult extension = store.commitExtension(
					built.west, frame, Ring{turned(-kSide, 0), turned(-kSide, -kSide * 0.5), turned(-kSide * 0.5, -kSide * 0.5), turned(-kSide * 0.5, 0)}
				);
				trace.add(static_cast<std::int64_t>(extension.status));
				EXPECT_TRUE(extension.ok()) << static_cast<int>(extension.status);

				// A wall point and a floor ring judged by the same validator.
				const assets::ThicknessPreset& thickness = *assets::ConstructionRegistry::Get().getThicknessPreset("Wood", "Standard");
				const Vec2i64 wallStart = turned(-kSide * 0.25, inset());
				const Vec2i64 wallEnd = turned(-kSide * 0.25, kSide * 0.5);
				trace.add(static_cast<std::int64_t>(validator.validateWallPoint({wallStart}, wallEnd, thickness, built.west).code));
				trace.add(static_cast<std::int64_t>(validator.validateRing(Ring{turned(-kSide * 0.5, kSide * 0.5), turned(kSide * 2, kSide * 0.5), turned(kSide * 2, kSide * 2), turned(-kSide * 0.5, kSide * 2)}, "Wood").code));
			}

			// Everything one build stores and derives, read where the game reads it and traced in its own frame's
			// millimetres. Pieces out of its frame's reach are another build's.
			static Trace trace(const ConstructionWorld& store, const Build& built, Trace trace) {
				const world::Frame& frame = built.frame;
				const auto			mine = [&frame](const world::WorldPoint& point) {
					 return world::distanceMeters(frame.origin(), point) < geometry::globe::kStructureReachMeters;
				};

				for (const std::int64_t status : built.statuses) {
					trace.add(status);
				}
				// What it stores.
				for (const Vertex& vertex : store.vertices()) {
					if (mine(vertex.point)) {
						trace.add(vertex.millimeters);
					}
				}
				for (const WallSegment& segment : store.segments()) {
					if (mine(store.getVertex(segment.v0)->point)) {
						trace.add(segment.lineStart);
						trace.add(segment.lineEnd);
						trace.add(built.foundationIndex(segment.hostFoundation));
					}
				}
				for (const Foundation& foundation : store.foundations()) {
					if (mine(foundation.ring.front())) {
						trace.add(foundation.ringMillimeters);
					}
				}
				for (const FloorRemoval& removal : store.removals()) {
					if (mine(removal.piece.front())) {
						trace.add(built.foundationIndex(removal.target));
						trace.add(removal.pieceMillimeters);
						trace.add(removal.outlineMillimeters);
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
					EXPECT_EQ(structure.frame, frame);
					for (const WallGraphShape& shape : wallGraphShapes(store, structure, 0.2)) {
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
					const std::vector<SeamClosure> closures = seamClosures(store, structure, SeamWalls::Built);
					trace.seamClosures += closures.size();
					for (const SeamClosure& closure : closures) {
						trace.add(closure.fill);
					}
					const std::vector<RoomFace> rooms = detectRooms(store, structure, closures, kInvalidSegment);
					trace.rooms += rooms.size();
					for (const RoomFace& room : rooms) {
						EXPECT_EQ(room.frame, frame);
						trace.add(room.ring);
						trace.add(room.representativePoint);
					}
					for (const FloorGroup& group : floorGroups(store, structure, 300)) {
						for (const FloorMember& member : group.members) {
							trace.add(member.ring);
							trace.add(member.floorDirection);
						}
						trace.add(group.origin);
					}
					std::vector<geometry::nav::NavInputPolygon> polygons;
					std::vector<geometry::nav::DoorPortal>		portals;
					nav::extractWalls(store, structure, registry, polygons, portals);
					nav::appendSeamClosures(store, structure, polygons);
					for (const geometry::nav::NavInputPolygon& polygon : polygons) {
						trace.add(polygon.ring);
					}
					for (const geometry::nav::DoorPortal& portal : portals) {
						trace.add(portal.a);
						trace.add(portal.b);
					}
				}
				trace.add(static_cast<std::int64_t>(structures));
				for (const Opening& opening : store.openings()) {
					const StructureGroup* structure = store.structureOfWall(opening.segment);
					if (structure != nullptr && mine(store.get(structure->foundations.front())->ring.front())) {
						trace.add(openingFootprint(store, structure->frame, opening));
					}
				}

				// What the task side reads: footprints, builder spots, and wall stands, each where its task reads it.
				const auto& constraints = registry.constraints();
				// None of the probes as near one edge as another, which a millimetre would decide.
				const auto	footprint = [&](const world::PointRing& ring) {
					 const ecs::FootprintBounds bounds{ring};
					 for (const world::WorldPoint& corner : bounds.ring) {
						 trace.addNear(frame, corner);
					 }
					 trace.addNear(frame, bounds.frame.point(bounds.lowest));
					 trace.addNear(frame, bounds.frame.point(bounds.highest));
					 trace.addNear(frame, bounds.interiorPoint());
					 for (const Vec2i64& probe : {turned(-1000, 2000), turned(kSide * 0.9, kSide * 0.17), turned(kSide * 0.45, kSide * 0.6), turned(-kSide * 0.45, kSide + 300)}) {
						 const world::WorldPoint at = frame.point(probe);
						 trace.addFlag(bounds.contains(at));
						 trace.addNear(frame, bounds.nearestOutside(at, 0.5F));
					 }
				};
				for (const Foundation& foundation : store.foundations()) {
					if (!mine(foundation.ring.front())) {
						continue;
					}
					footprint(foundation.ring);
					const std::vector<world::WorldPoint> spots =
						builderSpots(foundation.ring, 4, 0.5F, constraints.builderSpotMinSpacingMeters);
					trace.builderSpots += spots.size();
					for (std::size_t index = 0; index < spots.size(); ++index) {
						trace.addNear(frame, spots[index]);
						trace.addNear(static_cast<double>(builderSpotSlack(spots, index)));
						trace.addFlag(standServesBuilderSpot(spots, index, spots[index] + glm::vec2{0.3F, -0.2F}, &foundation.ring, constraints.builderSpotMinSpacingMeters));
					}
					// A lone spot is judged against the outline instead.
					const std::vector<world::WorldPoint> lone =
						builderSpots(foundation.ring, 1, 0.5F, constraints.builderSpotMinSpacingMeters);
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
						trace.addNear(frame, stand.midpoint);
						trace.addNear(stand.outward);
						trace.addNear(static_cast<double>(stand.halfLengthMeters));
						for (const world::WorldPoint& point : stand.standPoints(0.3F)) {
							trace.addNear(frame, point);
							trace.addFlag(stand.onSide(point));
							trace.addFlag(stand.shutIn(point));
							// From off the wall's middle, so none lies on the very limit of the reach.
							trace.addFlag(stand.serves(point, stand.standPoint(0.3F, 0.07F), 0.3F));
						}
					}
					for (const Vec2i64& probe : {turned(-kSide * 0.25, kSide * 0.5), turned(-kSide * 0.75, kSide * 0.5), turned(kSide * 0.5, kSide * 0.5), turned(0, -2000)}) {
						const bool shut = closure.shutsIn(frame.point(probe));
						trace.shutIn += shut ? 1 : 0;
						trace.addFlag(shut);
					}
				}

				// What the snap gives a pointer near the west floor's corner.
				const Vec2i64	 pointer = turned(-kSide, kSide) + Vec2i64{170, -130};
				const snap_test::WorldSnaps snapEngine(registry.snapping(), store, store.frameAt(frame.point(pointer)));
				const SnapResult snapped = snapEngine.snap({}, geometry::dequantize(pointer), SnapInput{});
				trace.add(static_cast<std::int64_t>(snapped.kind));
				trace.add(committedPoint(snapped));

				// What it answers at a point.
				for (const Vec2i64& probe : {turned(-1000, 2000), turned(-10, 2000), turned(10, 2000), turned(-kSide * 0.5, inset()), turned(40000, 40000)}) {
					trace.add(built.foundationIndex(store.foundationAt(frame.point(probe))));
					trace.add(static_cast<std::int64_t>(store.segmentAt(frame.point(probe), 200) != kInvalidSegment));
				}
				return trace;
			}

			// The build alone in a store of its own.
			static Trace runScenario(const world::WorldPoint& origin) {
				ConstructionWorld store;
				Trace			  traced;
				Build			  built = build(store, origin);
				cut(store, built, traced);
				return trace(store, built, traced);
			}
		};

	} // namespace

	TEST_F(ConstructionTranslationGateTest, TheSameBuildAtEveryPlaceIsTheSame) {
		const Trace here = runScenario(test::buildableAt(world::test::testPlace()));
		// The build did what it is here for.
		EXPECT_GE(here.seamClosures, 1U) << "no wall closed the seam";
		EXPECT_EQ(here.rooms, 3U) << "the rooms didn't form";
		EXPECT_EQ(here.builderSpots, 15U) << "each floor has its spots";
		EXPECT_GE(here.oneSidedWalls, 1U) << "no wall closes a room";
		EXPECT_GE(here.shutIn, 1U) << "no wall shuts anyone in";

		for (const world::test::TestPlace& place : world::test::kTestPlaces) {
			SCOPED_TRACE(place.name);
			expectSame(runScenario(test::buildableAt(place)), here);
			const world::WorldGrid::Scope smallPlanet{world::test::smallPlanet()};
			SCOPED_TRACE("on the smallest planet");
			expectSame(runScenario(test::buildableAt(place)), here);
		}
	}

	// Two builds far apart in one store, built in either order, are two structures, each in a frame at its own first
	// piece, and each commits and reads as the build does alone.
	TEST_F(ConstructionTranslationGateTest, TwoStructuresFarApartEachReadAsTheBuildAlone) {
		const world::WorldPoint landing = test::buildableAt(world::test::testPlace());
		const world::WorldPoint farOut = world::test::pointAt(&world::test::testPlace() == &world::test::kTestPlaces[4] ? world::test::kTestPlaces[2] : world::test::kTestPlaces[4]);
		const Trace				alone = runScenario(landing);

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
			expectSame(trace(store, first, firstCut), alone);
			expectSame(trace(store, second, secondCut), alone);
		}
	}

	// A structure holds what is within its reach of its frame's origin. A piece near it and past that is a structure of
	// its own, and one no frame at its own corner could hold is refused.
	TEST_F(ConstructionTranslationGateTest, APiecePastAStructuresReachIsAnother) {
		const world::Frame frame = world::Frame::at(world::test::origin());
		const auto		   at = [&frame](std::int64_t eastMillimeters) { return frame.point(Vec2i64{eastMillimeters, 0}); };
		const std::int64_t reach = 2'000'000;
		const auto		   wall = [&](ConstructionWorld& store, std::int64_t from, std::int64_t to) {
			return store.commitSegment(frame, {from, 0}, {to, 0}, "Wood", "Standard", kInvalidFoundation, 0).status;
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
		const world::Frame frame = world::Frame::at(world::test::origin());
		const auto		   square = [](std::int64_t west, std::int64_t side) {
			return Ring{{west, 0}, {west + side, 0}, {west + side, side}, {west, side}};
		};
		ConstructionWorld  store;
		const FoundationId west = store.commitFoundation(frame, square(0, 10'000), "Wood").id;
		const FoundationId east = construction::test::commitFoundation(store, frame.ring(square(700'000, 10'000)), "Wood").id;
		ASSERT_EQ(store.structures().size(), 2U) << "begun too far apart to be one";
		EXPECT_FALSE(store.structureOfFoundation(east)->frame == frame);
		const Ring westNumbers = store.get(west)->ringMillimeters;

		// A floor between them reaches both, and they are one from then on, in the older's frame.
		const FoundationId between = store.commitFoundation(frame, Ring{{10'000, 0}, {700'000, 0}, {700'000, 10'000}, {10'000, 10'000}}, "Wood").id;
		EXPECT_EQ(store.get(between)->structure, store.get(west)->structure);
		EXPECT_EQ(store.get(between)->ringMillimeters, (Ring{{10'000, 0}, {700'000, 0}, {700'000, 10'000}, {10'000, 10'000}}));
		ASSERT_EQ(store.structures().size(), 1U) << "two begun apart become one when they touch";
		EXPECT_EQ(store.get(west)->ringMillimeters, westNumbers);
		const Ring& eastNumbers = store.get(east)->ringMillimeters;
		ASSERT_EQ(eastNumbers.size(), 4U);
		for (std::size_t corner = 0; corner < 4; ++corner) {
			const Vec2i64 off = eastNumbers[corner] - square(700'000, 10'000)[corner];
			EXPECT_LE(std::max(std::abs(off.x), std::abs(off.y)), ecs::test::kPlaceRoundingMillimeters);
		}
		EXPECT_EQ(store.frameAt(frame.point(Vec2i64{705'000, 5'000})), frame) << "over the east floor";

		ASSERT_TRUE(store.removeFoundation(west));
		EXPECT_EQ(store.structures().front().frame, frame) << "its first piece gone, the frame stands";
		ASSERT_TRUE(store.removeFoundation(between));
		EXPECT_EQ(store.structures().size(), 1U);
	}

	// Holes go with the floor when its structure becomes part of an older one, its own and a pending removal's.
	TEST_F(ConstructionTranslationGateTest, AFloorKeepsItsHolesIntoAnotherStructuresFrame) {
		const world::Frame frame = world::Frame::at(test::buildableAt(world::test::testPlace()));
		const auto		   box = [](std::int64_t lowX, std::int64_t lowY, std::int64_t highX, std::int64_t highY, bool hole = false) {
			Ring ring = test::boxRing({lowX, lowY}, {highX, highY});
			if (hole) {
				std::ranges::reverse(ring);
			}
			return ring;
		};
		constexpr std::int64_t kEast = 700'000;
		const auto			   expectThere = [](const geometry::RegionRings& stored, const geometry::RegionPolygon& drawn) {
			ASSERT_EQ(stored.size(), 1 + drawn.holes.size());
			for (std::size_t ring = 0; ring < stored.size(); ++ring) {
				const Ring& corners = geometry::RegionRings(drawn)[ring];
				ASSERT_EQ(stored[ring].size(), corners.size());
				for (const Vec2i64& corner : corners) {
					EXPECT_TRUE(std::ranges::any_of(
						stored[ring],
						[&](const Vec2i64& point) {
							return std::max(std::abs(point.x - corner.x), std::abs(point.y - corner.y)) <=
								   ecs::test::kPlaceRoundingMillimeters;
						}
					)) << "ring "
					   << ring;
				}
				EXPECT_EQ(geometry::windingOrder(stored[ring]), geometry::windingOrder(corners));
			}
		};
		const auto expectPlaces = [](const world::Frame& stored, const std::vector<Ring>& holes, const std::vector<world::PointRing>& places
								  ) {
			ASSERT_EQ(places.size(), holes.size());
			for (std::size_t hole = 0; hole < holes.size(); ++hole) {
				EXPECT_EQ(places[hole], stored.ring(holes[hole]));
			}
		};
		const geometry::RegionPolygon floor{
			box(kEast, 0, kEast + 20'000, 10'000),
			{box(kEast + 3'000, 3'000, kEast + 6'000, 7'000, true), box(kEast + 14'000, 3'000, kEast + 17'000, 7'000, true)}
		};
		// Cut in two at 10 m, with a hole in the part that goes and one in what is left.
		const geometry::RegionPolygon piece{box(kEast + 10'000, 0, kEast + 20'000, 10'000), {floor.holes[1]}};
		const geometry::RegionPolygon outline{box(kEast, 0, kEast + 10'000, 10'000), {floor.holes[0]}};
		for (const bool removing : {false, true}) {
			SCOPED_TRACE(removing ? "with a removal pending" : "whole");
			ConstructionWorld  store;
			const FoundationId west = store.commitFoundation(frame, box(0, 0, 10'000, 10'000), "Wood").id;
			const world::Frame far = world::Frame::at(frame.point(floor.outer.front()));
			const auto		   there = [&](const geometry::RegionPolygon& region) {
				geometry::RegionPolygon moved{far.millimeters(frame.ring(region.outer)), {}};
				for (const Ring& hole : region.holes) {
					moved.holes.push_back(far.millimeters(frame.ring(hole)));
				}
				return moved;
			};
			const FoundationId east = store.commitFoundation(far, there(floor).outer, "Wood").id;
			ASSERT_EQ(store.reshapeFoundation(east, far, there(floor)), CommitStatus::Ok);
			ASSERT_EQ(store.structures().size(), 2U);
			RemovalId removal = kInvalidRemoval;
			if (removing) {
				store.setState(east, FoundationState::Built);
				const RemovalCommitResult order = store.commitRemoval(east, far, there(piece), there(outline));
				ASSERT_TRUE(order.ok()) << static_cast<int>(order.status);
				removal = order.id;
			}

			ASSERT_TRUE(store.commitFoundation(frame, box(10'000, 0, kEast, 10'000), "Wood").ok());
			ASSERT_EQ(store.structures().size(), 1U);
			const world::Frame& stored = store.structureFrame(store.get(west)->structure);
			ASSERT_EQ(stored, frame);
			const Foundation& moved = *store.get(east);
			EXPECT_EQ(moved.structure, store.get(west)->structure);
			expectThere(moved.region(), floor);
			expectPlaces(stored, moved.holesMillimeters, moved.holes);
			EXPECT_FALSE(store.isOnFoundation(east, frame.point(Vec2i64{kEast + 4'500, 5'000})));
			if (removing) {
				const FloorRemoval& order = *store.getRemoval(removal);
				EXPECT_EQ(order.structure, moved.structure);
				expectThere(order.pieceRegion(), piece);
				expectThere(order.outlineRegion(), outline);
				expectPlaces(stored, order.pieceHolesMillimeters, order.pieceHoles);
				expectPlaces(stored, order.outlineHolesMillimeters, order.outlineHoles);
				ASSERT_EQ(store.completeRemoval(removal), CommitStatus::Ok);
				expectThere(store.get(east)->region(), outline);
			}
		}
	}

} // namespace construction
