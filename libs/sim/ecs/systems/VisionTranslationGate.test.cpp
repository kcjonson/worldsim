// The translation gate for player visibility (docs/technical/world-coordinates.md section 10, section 13 step 14):
// one scenario on flat synthetic ground, shifted by whole chunks near and far (to 10,000 km) on the Earth-sized main sheet and astride
// the small wrapping sheet's seam and its half-width line, gives bit-identical sight, seen record, and remembered places measured from its
// shifted origin. A colonist lands, walks past a built wall's free end and two placed bodies nav hands vision (one
// opaque, one soft), and sees a still mover and a placed thing to remember; then what he saw is committed. The
// cover renderer's inputs (the record's triangles, seen boxes, changed boxes, and edges) are traced with the rest.
// A second part holds the shore sight remembers to the chunk's own stored shore points, worked out by integers,
// since generation grows each place its own pond.

#include "NavigationSystem.h"
#include "PlacedNothing.test.h"
#include "PlayerVisibilitySystem.h"
#include "TimeSystem.h"
#include "VisionSystem.h"

#include "../ColonyMembership.h"
#include "../World.h"
#include "../components/AgentRadius.h"
#include "../components/Appearance.h"
#include "../components/Colonist.h"
#include "../components/Location.h"
#include "../components/Memory.h"

#include <ecs/EntityPosition.h>
#include <ecs/TestPlanetClock.test.h>

#include <assets/AssetDefinition.h>
#include <assets/AssetRegistry.h>
#include <assets/ConstructionRegistry.h>
#include <assets/placement/PlacementExecutor.h>
#include <assets/placement/SpatialIndex.h>
#include <construction/ConstructionWorld.h>

#include <vision/SeenArea.h>
#include <vision/SightPoints.h>
#include <visibility/SightPolygon.h>

#include <world/chunk/Chunk.h>
#include <world/chunk/ChunkCoordinate.h>
#include <world/chunk/ChunkManager.h>
#include <world/chunk/SyntheticWorldSampler.h>
#include <world/coordinates/Frame.h>
#include <world/coordinates/WorldGrid.h>
#include <world/coordinates/WorldPoint.h>
#include <world/coordinates/WorldPointTestSupport.h>

#include <core/Vec2i64.h>

#include <glm/vec2.hpp>

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstdint>
#include <memory>
#include <numbers>
#include <numeric>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

#include <gtest/gtest.h>
#include <test-support/RepoRoot.h>

namespace ecs {
	namespace {

		using geometry::Vec2i64;

		// Procedural, so tall (sight-softening.md 2.2): padded by nav's 50 mm, the body is 1.5 m square, opaque, and the trunk
		// 0.5 m, soft.
		constexpr const char* kTallBodyDefName = "Test_GateTallBody";
		constexpr const char* kTrunkDefName = "Test_GateTrunk";
		// Remembered, and nothing to sight or nav.
		constexpr const char* kTargetDefName = "Test_GateTarget";
		constexpr const char* kMoverDefName = "Test_GateMover";
		constexpr float		  kLandingMeters = 30.0F;

		// The scenario, in metres from its origin, a chunk's north-west corner. It reaches west and north of that
		// corner, so it lies across chunk edges, and across the seam meridian when the origin is in column 0.
		constexpr glm::vec2 kTallBody{6.0F, 2.5F};
		constexpr glm::vec2 kTrunk{-4.0F, -3.5F};
		constexpr glm::vec2 kTarget{-9.0F, 6.0F};
		constexpr glm::vec2 kStillMover{3.0F, -8.0F};
		constexpr glm::vec2 kWallNorth{1.0F, 1.0F};
		constexpr glm::vec2 kWallSouth{1.0F, 7.0F};
		constexpr glm::vec2 kWalkFrom{-14.0F, 3.0F};
		constexpr glm::vec2 kWalkTo{14.0F, 4.5F};
		constexpr int		kWalkSteps = 140;
		constexpr glm::dvec2 kShuffleFrom{-0.15, 3.0};
		constexpr double	 kShuffleStepMeters = 0.03;
		constexpr int		 kShuffleSteps = 10;

		// Everything vision and the record hold, each as bits measured from the scenario's origin.
		struct Trace {
			std::vector<std::int64_t>  sight;	 // per frame: path, centre, radius, polygon, bodies
			std::vector<std::int64_t>  record;	 // the committed triangles, then the seen boxes, edges, and changed boxes
			std::vector<std::uint64_t> remembered; // sorted (def, offset) of world entities, then sightings
			std::size_t				   polygonFrames = 0;
			std::size_t				   opaqueBodiesMost = 0;
			std::size_t				   softBodiesMost = 0;
			std::size_t				   wallBodiesMost = 0;
			std::size_t				   shadowEdges = 0;
			std::size_t				   drawnFrames = 0;
			std::size_t				   triangles = 0;
			std::size_t				   worldEntities = 0;
			std::size_t				   sightings = 0;
		};

		void push(std::vector<std::int64_t>& out, const Vec2i64& relative) {
			out.push_back(relative.x);
			out.push_back(relative.y);
		}

		void pushBits(std::vector<std::int64_t>& out, const glm::dvec2& offset) {
			out.push_back(std::bit_cast<std::int64_t>(offset.x));
			out.push_back(std::bit_cast<std::int64_t>(offset.y));
		}

		Trace runScenario(world::ChunkCoordinate originChunk) {
			const world::test::TestPoints at{world::test::origin(originChunk)};
			const auto					  point = [&](glm::vec2 meters) { return at(meters.x, meters.y); };
			const world::WorldPoint		  origin = at(0.0, 0.0);
			const Vec2i64				  originMm = vision::millimetersOf(origin);
			const auto					  relative = [&](const Vec2i64& mm) { return vision::nearestCopy(mm, originMm) - originMm; };

			assets::AssetRegistry&				registry = assets::AssetRegistry::Get();
			assets::PlacementExecutor			executor(registry);
			{
				std::vector<assets::AsyncChunkPlacementResult> results;
				for (const auto& [defName, where] : {std::pair{kTallBodyDefName, kTallBody}, std::pair{kTrunkDefName, kTrunk}, std::pair{kTargetDefName, kTarget}}) {
					const world::WorldPoint		 placed = point(where);
					const world::ChunkCoordinate coord = placed.chunk();
					auto found = std::ranges::find_if(results, [&](const assets::AsyncChunkPlacementResult& result) { return result.coord == coord; });
					if (found == results.end()) {
						results.push_back(assets::AsyncChunkPlacementResult{.coord = coord, .grid = world::WorldGrid::active()});
						found = std::prev(results.end());
					}
					assets::PlacedEntity entity;
					entity.defName = defName;
					entity.offset = assets::ChunkOffset::of(placed);
					found->spatialIndex.insert(entity);
				}
				for (assets::AsyncChunkPlacementResult& result : results) {
					executor.storeChunkResult(std::move(result));
				}
			}
			placeNothingElsewhere(executor, world::test::chunksAround(originChunk, 2));
			world::ChunkManager chunks(std::make_unique<world::SyntheticWorldSampler>(7, world::SyntheticMap{}));
			chunks.setLoadRadius(1);
			chunks.setUnloadRadius(2);
			chunks.update(origin);
			chunks.finishPendingGeneration();
			placeEveryChunk(chunks);

			construction::ConstructionWorld construction;
			const construction::SegmentCommitResult wall =
				construction.commitSegment(point(kWallNorth), point(kWallSouth), "Wood", "Standard", construction::kInvalidFoundation, construction.version());
			EXPECT_TRUE(wall.ok());
			for (const construction::SegmentId id : wall.createdSegments) {
				construction.setSegmentState(id, construction::FoundationState::Built);
			}

			World					world;
			world.registerSystem<TimeSystem>(testPlanetClock());
			VisionSystem&			vision = world.registerSystem<VisionSystem>();
			NavigationSystem&		nav = world.registerSystem<NavigationSystem>();
			PlayerVisibilitySystem& visibility = world.registerSystem<PlayerVisibilitySystem>();
			vision.setUpdateInterval(1);
			vision.setPlacementData(&executor);
			vision.setChunkManager(&chunks);
			vision.setConstructionWorld(&construction);
			visibility.setConstructionWorld(&construction);
			nav.setChunkManager(&chunks);
			nav.setPlacementData(&executor);
			nav.setConstructionWorld(&construction);

			const EntityID colonist = world.createEntity();
			setPosition(world, colonist, point(kWalkFrom));
			world.addComponent<Colonist>(colonist, Colonist{"Gate"});
			joinColony(world, colonist);
			world.addComponent<Memory>(colonist, Memory{});
			world.getComponent<Memory>(colonist)->owner = colonist;
			world.addComponent<AgentRadius>(colonist, AgentRadius{});

			const EntityID still = world.createEntity();
			setPosition(world, still, point(kStillMover));
			world.addComponent<Appearance>(still, Appearance{.defName = kMoverDefName});
			world.addComponent<AgentRadius>(still, AgentRadius{});

			visibility.revealLanding(point(kWalkFrom), kLandingMeters);
			nav.finishPendingBuilds();
			vision.rememberArea(colonist, point(kWalkFrom), kLandingMeters);

			Trace trace;
			const auto traceSight = [&]() {
				const std::optional<VisionSystem::SightShape> shape = vision.sightShape(colonist);
				EXPECT_TRUE(shape.has_value());
				if (!shape.has_value()) {
					return;
				}
				trace.sight.push_back(static_cast<std::int64_t>(shape->path));
				pushBits(trace.sight, world::offsetExact(origin, shape->center));
				trace.sight.push_back(std::bit_cast<std::int32_t>(shape->radius));
				// What a build holds is traced raw, less its eye with no lift, so a shape or body in another copy shows.
				const Vec2i64 eye = vision::millimetersOf(shape->center);
				if (shape->polygon != nullptr) {
					++trace.polygonFrames;
					for (const Vec2i64& vertex : *shape->polygon) {
						push(trace.sight, vertex - eye);
					}
				}
				if (shape->ranges != nullptr) {
					trace.sight.insert(trace.sight.end(), shape->ranges->begin(), shape->ranges->end());
				}
				if (const std::optional<VisionSystem::SightBodies> bodies = vision.sightBodies(colonist); bodies.has_value() && bodies->bodies != nullptr) {
					std::size_t opaque = 0;
					std::size_t soft = 0;
					std::size_t walls = 0;
					push(trace.sight, relative(bodies->eyeCentre));
					push(trace.sight, bodies->eyeCentre - eye);
					// Which body comes first follows the places' fixed order, which the seam cuts: read them west to east.
					std::vector<std::uint32_t> westToEast(bodies->bodies->size());
					std::iota(westToEast.begin(), westToEast.end(), 0U);
					std::ranges::sort(westToEast, {}, [&](std::uint32_t body) {
						const Vec2i64 first = (*bodies->bodies)[body].edges.front().a - eye;
						return std::pair{first.x, first.y};
					});
					for (const std::uint32_t index : westToEast) {
						const vision::SightBody& body = (*bodies->bodies)[index];
						trace.sight.push_back(static_cast<std::int64_t>(body.source));
						trace.sight.push_back(static_cast<std::int64_t>(body.kind));
						for (const geometry::OccluderSegment& edge : body.edges) {
							push(trace.sight, edge.a - eye);
							push(trace.sight, edge.b - eye);
						}
						walls += body.source == vision::SightBody::Source::Wall ? 1 : 0;
						opaque += body.source == vision::SightBody::Source::Placed && body.kind == vision::BodyKind::Opaque ? 1 : 0;
						soft += body.source == vision::SightBody::Source::Placed && body.kind == vision::BodyKind::Soft ? 1 : 0;
					}
					trace.opaqueBodiesMost = std::max(trace.opaqueBodiesMost, opaque);
					trace.softBodiesMost = std::max(trace.softBodiesMost, soft);
					trace.wallBodiesMost = std::max(trace.wallBodiesMost, walls);
					if (bodies->shadowEdges != nullptr) {
						trace.shadowEdges += bodies->shadowEdges->size();
						std::vector<std::array<std::int64_t, 3>> shadows;
						for (const vision::ShadowEdge& edge : *bodies->shadowEdges) {
							shadows.push_back({std::ranges::find(westToEast, edge.body) - westToEast.begin(), edge.corner, edge.litTurn});
						}
						std::ranges::sort(shadows);
						for (const std::array<std::int64_t, 3>& shadow : shadows) {
							trace.sight.insert(trace.sight.end(), shadow.begin(), shadow.end());
						}
					}
				}
				// The ground drawn bright, less where he stands, with no lift.
				if (const PlayerVisibilitySystem::DrawnShape* drawn = visibility.drawnVisible(colonist); drawn != nullptr) {
					++trace.drawnFrames;
					const Vec2i64 standing = vision::millimetersOf(world.getComponent<Location>(colonist)->point);
					for (const Vec2i64& vertex : drawn->outline) {
						push(trace.sight, vertex - standing);
					}
					trace.sight.insert(trace.sight.end(), drawn->rim.begin(), drawn->rim.end());
				}
			};

			for (int step = 0; step <= kWalkSteps; ++step) {
				const float fraction = static_cast<float>(step) / static_cast<float>(kWalkSteps);
				setPosition(world, colonist, at(kWalkFrom.x + ((kWalkTo.x - kWalkFrom.x) * fraction), kWalkFrom.y + ((kWalkTo.y - kWalkFrom.y) * fraction)));
				nav.finishPendingBuilds();
				world.update(0.016F);
				traceSight();
			}
			// Then he shuffles across the origin's meridian in steps too short to rebuild his sight, so he stands past the
			// line while his build is still short of it.
			for (int step = 0; step <= kShuffleSteps; ++step) {
				setPosition(world, colonist, at(kShuffleFrom.x + (kShuffleStepMeters * step), kShuffleFrom.y));
				nav.finishPendingBuilds();
				world.update(0.016F);
				traceSight();
			}
			// Remembered places: the placed and ECS things he saw, and the still mover's sighting. The keys name places
			// absolutely, so they are read by what they hold, in sorted order.
			{
				const Memory&											  memory = *world.getComponent<Memory>(colonist);
				std::vector<std::tuple<std::uint32_t, std::uint64_t, std::uint64_t>> places;
				for (const auto& [key, known] : memory.knownWorldEntities) {
					const glm::dvec2 offset = world::offsetExact(origin, known.position);
					places.emplace_back(known.defNameId, std::bit_cast<std::uint64_t>(offset.x), std::bit_cast<std::uint64_t>(offset.y));
				}
				std::ranges::sort(places);
				for (const auto& [definition, x, y] : places) {
					trace.remembered.insert(trace.remembered.end(), {definition, x, y});
				}
				trace.worldEntities = places.size();
				for (const auto& [entity, sighting] : memory.knownDynamicEntities) {
					const glm::dvec2 offset = world::offsetExact(origin, sighting.lastKnownPosition);
					trace.remembered.insert(trace.remembered.end(), {sighting.defNameId, std::bit_cast<std::uint64_t>(offset.x), std::bit_cast<std::uint64_t>(offset.y)});
				}
				trace.sightings = memory.knownDynamicEntities.size();
			}

			// He stops: his leg ends and the budget commits everything pending.
			world.destroyEntity(colonist);
			for (int frame = 0; frame < 5000 && (visibility.seenArea().shapesPending() > 0 || visibility.seenArea().sweepsWaiting() > 0); ++frame) {
				world.update(0.016F);
			}
			EXPECT_EQ(visibility.seenArea().shapesPending(), 0U);

			std::vector<vision::SeenArea::Triangle> triangles;
			visibility.seenArea().appendTriangles(triangles);
			trace.triangles = triangles.size();
			for (const vision::SeenArea::Triangle& triangle : triangles) {
				for (const Vec2i64& corner : triangle.corners) {
					push(trace.record, relative(corner));
				}
			}
			const world::WorldPoint low = at(-60.0, -60.0);
			const glm::dvec2		size{120.0};
			std::vector<PlayerVisibilitySystem::SeenBox> boxes;
			visibility.appendSeenBoxes(low, size, boxes);
			for (const PlayerVisibilitySystem::SeenBox& box : boxes) {
				pushBits(trace.record, world::offsetExact(origin, box.low));
				pushBits(trace.record, box.size);
			}
			std::vector<std::pair<Vec2i64, Vec2i64>> edges;
			visibility.appendSeenEdges(low, size, edges);
			for (const auto& [from, to] : edges) {
				push(trace.record, relative(from));
				push(trace.record, relative(to));
			}
			std::vector<vision::SeenArea::Box> changed;
			visibility.takeChangedBoxes(changed);
			for (const vision::SeenArea::Box& box : changed) {
				push(trace.record, relative(box.low));
				push(trace.record, relative(box.high));
			}
			trace.record.push_back(visibility.isSeen(point(kWalkTo)) ? 1 : 0);
			trace.record.push_back(visibility.isSeen(at(40.0, 40.0)) ? 1 : 0);
			return trace;
		}

		// A pond grown round the chunk's corner plus (40, 40) m: generation's shore noise follows the planet, so each
		// place has its own, and what sight remembers of it is held to the chunk's stored shore points, which are in
		// the chunk's frame, put on the sheet by integers. The synthetic sampler lays the pond in the chunk's
		// numbering, its column times the chunk's width: the corner's sheet millimetres as the point stores them.
		// The pond at `pondMeters` and the eye at `eyeMeters`, both from the chunk's corner; an eye west of it stands in the
		// chunk to its west, looking across the line between them.
		void expectShoreAsStored(world::ChunkCoordinate chunk, glm::dvec2 pondMeters = {40.0, 40.0}, glm::dvec2 eyeMeters = {40.0, 20.0}) {
			const world::Frame	   frame = world::Frame::atCorner(chunk);
			const world::WorldPoint corner = world::WorldPoint::fromCorner(chunk);
			const Vec2i64			cornerMm = corner.millimeters();
			const worldgen::PondNetwork2D::Pond pond{
				.cx = static_cast<double>(cornerMm.x) / 1000.0 + pondMeters.x,
				.cy = static_cast<double>(cornerMm.y) / 1000.0 + pondMeters.y,
				.radius = 12.0F,
				.phaseA = 0.0F,
				.phaseB = 0.0F,
				.depth = 120
			};
			world::ChunkManager chunks(std::make_unique<world::SyntheticWorldSampler>(11U, world::SyntheticMap{.pond = pond}));
			chunks.setLoadRadius(0);
			chunks.update(corner + pondMeters);
			chunks.finishPendingGeneration();
			placeEveryChunk(chunks);
			const world::Chunk* generated = chunks.getChunk(corner.chunk());
			ASSERT_NE(generated, nullptr);
			const std::vector<Vec2i64>& shore = generated->terrainPolygons().shorePoints;
			ASSERT_GT(shore.size(), 50U) << "the pond's shore";

			World		  world;
			world.registerSystem<TimeSystem>(testPlanetClock());
			VisionSystem& vision = world.registerSystem<VisionSystem>();
			vision.setUpdateInterval(1);
			vision.setChunkManager(&chunks);
			const world::WorldPoint eye = corner + eyeMeters;
			const EntityID			observer = world.createEntity();
			setPosition(world, observer, eye);
			world.addComponent<Memory>(observer, Memory{});
			world.getComponent<Memory>(observer)->owner = observer;
			world.update(0.016F);

			const std::uint32_t shoreId = assets::AssetRegistry::Get().getDefNameId("Terrain_Shore");
			ASSERT_NE(shoreId, 0U);
			const Memory&						  memory = *world.getComponent<Memory>(observer);
			const std::int64_t					  sightMm = std::llround(static_cast<double>(memory.sightRadius) * 1000.0);
			// Sight is bounded by the sides of a polygon whose corners lie on its radius (geometry::kSightSides), and its
			// radius test is a float one: a point between the sides' nearest reach, less a millimetre, and a millimetre
			// past the radius may go either way.
			const auto sidesReachMm = static_cast<std::int64_t>(
				std::floor(static_cast<double>(sightMm) * std::cos(std::numbers::pi / static_cast<double>(geometry::kSightSides)))
			) - 1;
			std::vector<std::pair<std::int64_t, std::int64_t>> expected;
			std::vector<std::pair<std::int64_t, std::int64_t>> onTheRim;
			const Vec2i64									   eyeInChunk{std::llround(eyeMeters.x * 1000.0), std::llround(eyeMeters.y * 1000.0)};
			for (const Vec2i64& stored : shore) {
				const Vec2i64			apart = stored - eyeInChunk;
				const std::int64_t		squared = (apart.x * apart.x) + (apart.y * apart.y);
				const world::WorldPoint place = frame.point(stored);
				if (squared <= sidesReachMm * sidesReachMm) {
					expected.emplace_back(place.millimeters().x, place.millimeters().y);
				} else if (squared <= (sightMm + 1) * (sightMm + 1)) {
					onTheRim.emplace_back(place.millimeters().x, place.millimeters().y);
				}
			}
			std::vector<std::pair<std::int64_t, std::int64_t>> remembered;
			for (const auto& [key, known] : memory.knownWorldEntities) {
				if (known.defNameId == shoreId) {
					const std::pair<std::int64_t, std::int64_t> place{known.position.millimeters().x, known.position.millimeters().y};
					if (std::ranges::find(onTheRim, place) == onTheRim.end()) {
						remembered.push_back(place);
					}
				}
			}
			std::ranges::sort(expected);
			std::ranges::sort(remembered);
			EXPECT_GT(expected.size(), 10U) << "the shore in sight";
			EXPECT_EQ(remembered, expected);
		}

		class VisionTranslationGateTest : public ::testing::Test {
		  protected:
			void SetUp() override {
				assets::ConstructionRegistry::Get().clear();
				ASSERT_TRUE(assets::ConstructionRegistry::Get().load((test_support::repoRoot() / "assets" / "config" / "construction").string()));
				assets::AssetRegistry& registry = assets::AssetRegistry::Get();
				registry.clearDefinitions();
				const auto body = [&](const char* defName, float halfExtent) {
					assets::AssetDefinition definition;
					definition.defName = defName;
					definition.setCollision(0, {.type = assets::CollisionShapeType::Rect, .halfExtentsMeters = {halfExtent, halfExtent}});
					definition.capabilities.carryable = assets::CarryableCapability{.quantity = 1};
					registry.registerTestDefinition(definition);
				};
				body(kTallBodyDefName, 0.7F);
				body(kTrunkDefName, 0.2F);
				registry.registerSyntheticDefinition(kTargetDefName, static_cast<std::uint16_t>(1U << static_cast<std::size_t>(assets::CapabilityType::Edible)));
				registry.registerSyntheticDefinition(kMoverDefName, 0);
			}
			void TearDown() override {
				assets::AssetRegistry::Get().clearDefinitions();
				assets::ConstructionRegistry::Get().clear();
			}
		};

	} // namespace

	TEST_F(VisionTranslationGateTest, WholeChunkShiftsGiveTheSameSightAndRecord) {
		Trace base;
		{
			SCOPED_TRACE("Earth-sized main sheet, by the sheet's zero");
			base = runScenario(world::test::chunkAt(3, 2));
		}

		// The scenario did what it is here for: the wall and the opaque body put him on the polygon path, nav handed
		// vision both placed bodies by kind, the record holds ground, and he remembered the placed things, the ECS
		// target, and the still mover.
		EXPECT_GT(base.polygonFrames, 20U) << "the wall and the opaque body never cut his sight";
		EXPECT_GE(base.wallBodiesMost, 1U) << "construction's wall never reached sight";
		EXPECT_GE(base.opaqueBodiesMost, 1U) << "nav never handed sight the opaque body";
		EXPECT_GE(base.softBodiesMost, 1U) << "nav never handed sight the trunk";
		EXPECT_GT(base.shadowEdges, 0U) << "no shadow edge was ever tagged";
		EXPECT_GT(base.drawnFrames, 20U) << "nothing was drawn bright";
		EXPECT_GT(base.triangles, 50U) << "nothing committed to the record";
		EXPECT_EQ(base.worldEntities, 3U) << "the tall body, the trunk, and the target";
		EXPECT_EQ(base.sightings, 1U) << "the still mover";

		const auto expectSame = [&](const char* where, world::ChunkCoordinate origin) {
			SCOPED_TRACE(where);
			const Trace shifted = runScenario(origin);
			EXPECT_EQ(shifted.sight, base.sight);
			EXPECT_EQ(shifted.record, base.record);
			EXPECT_EQ(shifted.remembered, base.remembered);
		};
		expectSame("Earth-sized main sheet, a few chunks over", world::test::chunkAt(8, -2));
		expectSame("Earth-sized main sheet, 3,000 km east and 1,000 km north", world::test::chunkAt(6003, -1998));
		expectSame("Earth-sized main sheet, just over 10,000 km east", world::test::chunkAt(19532, 0));

		const world::WorldGrid::Scope smallSheet{world::test::smallWrappingSheet()};
		expectSame("small wrapping sheet", world::test::chunkAt(5, 3));
		expectSame("small wrapping sheet, astride the seam meridian", world::test::chunkAt(0, -2));
		expectSame("small wrapping sheet, astride the half-width line", world::test::chunkAt(world::test::kSmallSheetColumns / 2, -2));
		expectSame("small wrapping sheet, the origin in the last column", world::test::chunkAt(world::test::kSmallSheetColumns - 1, -2));
	}

	TEST_F(VisionTranslationGateTest, RememberedShoreIsTheChunksStoredShore) {
		{
			SCOPED_TRACE("by the landing");
			expectShoreAsStored(world::test::chunkAt(0, 0));
		}
		{
			SCOPED_TRACE("3,000 km east and 1,000 km north");
			expectShoreAsStored(world::test::chunkAt(6003, -1998));
		}
		{
			SCOPED_TRACE("just over 10,000 km east");
			expectShoreAsStored(world::test::chunkAt(19532, 0));
		}
		const world::WorldGrid::Scope smallSheet{world::test::smallWrappingSheet()};
		{
			SCOPED_TRACE("small wrapping sheet, the last column");
			expectShoreAsStored(world::test::chunkAt(world::test::kSmallSheetColumns - 1, -2));
		}
		{
			SCOPED_TRACE("small wrapping sheet, the column east of the half-width line");
			expectShoreAsStored(world::test::chunkAt(world::test::kSmallSheetColumns / 2, -2));
		}
		SCOPED_TRACE("small wrapping sheet, a metre west of the seam looking east across it");
		expectShoreAsStored(world::test::chunkAt(0, -2), {16.0, 30.0}, {-1.0, 30.0});
	}

} // namespace ecs
