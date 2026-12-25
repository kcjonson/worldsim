// One scene at every test place gives the same sight, the same seen area, and the same memory: a colonist lands, walks past a
// built wall's free end and two placed bodies that nav hands vision (one opaque, one soft), and sees a still mover and a placed
// thing to remember.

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
#include <construction/ConstructionWorld.h>

#include <world/coordinates/WorldPoint.h>
#include <world/coordinates/WorldPointTestSupport.h>
#include <world/globe/MadeUpGround.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include <gtest/gtest.h>
#include <test-support/RepoRoot.h>

namespace ecs {
	namespace {

		// Padded by nav's 50 mm, the body is 1.5 m square, opaque, and the trunk 0.5 m, soft.
		constexpr const char* kTallBodyDefName = "Test_SceneTallBody";
		constexpr const char* kTrunkDefName = "Test_SceneTrunk";
		constexpr const char* kTargetDefName = "Test_SceneTarget";
		constexpr const char* kMoverDefName = "Test_SceneMover";
		constexpr float		  kLandingMeters = 30.0F;

		constexpr glm::dvec2 kTallBody{6.0, 2.5};
		constexpr glm::dvec2 kTrunk{-4.0, -3.5};
		constexpr glm::dvec2 kTarget{-9.0, 6.0};
		constexpr glm::dvec2 kStillMover{3.0, -8.0};
		constexpr glm::dvec2 kWallNorth{1.0, 1.0};
		constexpr glm::dvec2 kWallSouth{1.0, 7.0};
		constexpr glm::dvec2 kWalkFrom{-14.0, 3.0};
		constexpr glm::dvec2 kWalkTo{14.0, 4.5};
		constexpr int		 kWalkSteps = 140;

		// Spots a metre and a bit apart over 100 m by 100 m.
		constexpr int	 kSpotsAcross = 81;
		constexpr double kSpotMeters = 1.23;

		// What was told of each spot at one time, each asked again a little north, east, south, and west of it.
		enum class Told : std::uint8_t { No, Yes, ByTheEdge };

		// By a pole a side of his sight's 64 lies up to 36 mm from where it does here, and his builds are at spots a millimetre off.
		constexpr double kEdgeMeters = 0.06;
		// So near a pole that north turns within a walk, what is thinned on one side is told of its neighbours too for a while.
		double visibleEdgeMeters(const world::test::TestPlace& place) {
			return std::abs(place.latitude) > 89.9 ? 0.8 : kEdgeMeters;
		}

		struct Seen {
			std::vector<std::vector<Told>>	   visible; // every tenth step
			std::vector<Told>				   seen;
			std::map<std::string, std::size_t> remembered;
			std::size_t						   sightings = 0;
			std::size_t						   opaqueBodiesMost = 0;
			std::size_t						   softBodiesMost = 0;
			std::size_t						   wallBodiesMost = 0;
		};

		template <typename Ask>
		std::vector<Told> askEverywhere(const world::test::TestPoints& at, double edge, const Ask& ask) {
			std::vector<Told> told;
			for (int row = 0; row < kSpotsAcross; ++row) {
				for (int column = 0; column < kSpotsAcross; ++column) {
					const double x = (column - kSpotsAcross / 2) * kSpotMeters;
					const double y = (row - kSpotsAcross / 2) * kSpotMeters;
					const bool	 isIn = ask(at(x, y));
					bool		 isClear = true;
					for (const glm::dvec2& off : {glm::dvec2(0.0, -edge), glm::dvec2(edge, 0.0), glm::dvec2(0.0, edge), glm::dvec2(-edge, 0.0)}) {
						isClear = isClear && ask(at(x + off.x, y + off.y)) == isIn;
					}
					told.push_back(!isClear ? Told::ByTheEdge : isIn ? Told::Yes : Told::No);
				}
			}
			return told;
		}

		Seen playScene(const world::test::TestPlace& place) {
			const world::test::TestPoints at{world::test::pointAt(place)};
			const auto					  point = [&](const glm::dvec2& meters) { return at(meters.x, meters.y); };

			world::globe::test_support::MadeUpGround ground(world::WorldGrid::active().planet());
			ground.stand(at.origin.place(), 150.0);
			placeEveryChunk(ground.keeper());

			assets::PlacementExecutor									   executor(assets::AssetRegistry::Get());
			std::unordered_map<world::ChunkCoordinate, assets::AsyncChunkPlacementResult> placed;
			for (const auto& [defName, where] : {std::pair{kTallBodyDefName, kTallBody}, {kTrunkDefName, kTrunk}, {kTargetDefName, kTarget}}) {
				assets::PlacedEntity entity;
				entity.defName = defName;
				entity.offset = assets::ChunkOffset::of(point(where));
				const world::ChunkCoordinate chunk = point(where).chunk();
				placed.try_emplace(chunk, assets::AsyncChunkPlacementResult{.coord = chunk}).first->second.spatialIndex.insert(entity);
			}
			for (auto& [chunk, result] : placed) {
				executor.storeChunkResult(std::move(result));
			}
			placeNothingElsewhere(executor, world::test::chunksAround(at.origin.chunk(), 2));

			construction::ConstructionWorld			construction;
			const construction::SegmentCommitResult wall = construction.commitSegment(
				point(kWallNorth), point(kWallSouth), "Wood", "Standard", construction::kInvalidFoundation, construction.version()
			);
			EXPECT_TRUE(wall.ok());
			for (const construction::SegmentId id : wall.createdSegments) {
				construction.setSegmentState(id, construction::FoundationState::Built);
			}

			World world;
			world.registerSystem<TimeSystem>(testPlanetClock());
			VisionSystem&			vision = world.registerSystem<VisionSystem>();
			NavigationSystem&		nav = world.registerSystem<NavigationSystem>();
			PlayerVisibilitySystem& visibility = world.registerSystem<PlayerVisibilitySystem>();
			vision.setUpdateInterval(1);
			vision.setPlacementData(&executor);
			vision.setGround(&ground.keeper());
			vision.setConstructionWorld(&construction);
			visibility.setConstructionWorld(&construction);
			nav.setGround(&ground.keeper());
			nav.setPlacementData(&executor);
			nav.setConstructionWorld(&construction);

			const EntityID colonist = world.createEntity();
			setPosition(world, colonist, point(kWalkFrom));
			world.addComponent<Colonist>(colonist, Colonist{"Walker"});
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

			Seen told;
			for (int step = 0; step <= kWalkSteps; ++step) {
				setPosition(world, colonist, point(kWalkFrom + (kWalkTo - kWalkFrom) * (static_cast<double>(step) / kWalkSteps)));
				nav.finishPendingBuilds();
				world.update(0.016F);
				if (const std::optional<VisionSystem::SightBodies> bodies = vision.sightBodies(colonist); bodies.has_value()) {
					const auto count = [&](vision::SightBody::Source source, vision::BodyKind kind) {
						return static_cast<std::size_t>(std::ranges::count_if(*bodies->bodies, [&](const vision::SightBody& body) {
							return body.source == source && body.kind == kind;
						}));
					};
					told.wallBodiesMost = std::max(told.wallBodiesMost, count(vision::SightBody::Source::Wall, vision::BodyKind::Opaque));
					told.opaqueBodiesMost = std::max(told.opaqueBodiesMost, count(vision::SightBody::Source::Placed, vision::BodyKind::Opaque));
					told.softBodiesMost = std::max(told.softBodiesMost, count(vision::SightBody::Source::Placed, vision::BodyKind::Soft));
				}
				if (step % 10 == 0) {
					told.visible.push_back(askEverywhere(at, visibleEdgeMeters(place), [&](const world::WorldPoint& spot) { return visibility.isVisible(spot); }));
				}
			}
			const Memory& memory = *world.getComponent<Memory>(colonist);
			for (const auto& [key, known] : memory.knownWorldEntities) {
				++told.remembered[assets::AssetRegistry::Get().getDefName(known.defNameId)];
			}
			told.sightings = memory.knownDynamicEntities.size();

			world.destroyEntity(colonist);
			const auto until = std::chrono::steady_clock::now() + std::chrono::seconds(60);
			while ((visibility.seenArea().shapesPending() > 0 || visibility.seenArea().sweepsWaiting() > 0) && std::chrono::steady_clock::now() < until) {
				world.update(0.016F);
			}
			EXPECT_EQ(visibility.seenArea().shapesPending(), 0U);
			told.seen = askEverywhere(at, kEdgeMeters, [&](const world::WorldPoint& spot) { return visibility.isSeen(spot); });
			return told;
		}

		// Told otherwise in neither, but by an edge in one.
		std::size_t apart(const std::vector<Told>& first, const std::vector<Told>& second) {
			std::size_t count = 0;
			for (std::size_t spot = 0; spot < first.size(); ++spot) {
				count += first[spot] != second[spot] && first[spot] != Told::ByTheEdge && second[spot] != Told::ByTheEdge ? 1 : 0;
			}
			return count;
		}

		class SightAtEveryPlace : public ::testing::Test {
		  protected:
			void SetUp() override {
				assets::ConstructionRegistry::Get().clear();
				ASSERT_TRUE(assets::ConstructionRegistry::Get().load((test_support::repoRoot() / "assets" / "config" / "construction").string()));
				assets::AssetRegistry& registry = assets::AssetRegistry::Get();
				registry.clearDefinitions();
				for (const auto& [defName, halfExtent] : {std::pair{kTallBodyDefName, 0.7F}, {kTrunkDefName, 0.2F}}) {
					assets::AssetDefinition definition;
					definition.defName = defName;
					definition.setCollision(0, {.type = assets::CollisionShapeType::Rect, .halfExtentsMeters = {halfExtent, halfExtent}});
					definition.capabilities.carryable = assets::CarryableCapability{.quantity = 1};
					registry.registerTestDefinition(definition);
				}
				registry.registerSyntheticDefinition(
					kTargetDefName, static_cast<std::uint16_t>(1U << static_cast<std::size_t>(assets::CapabilityType::Edible))
				);
				registry.registerSyntheticDefinition(kMoverDefName, 0);
			}
			void TearDown() override {
				assets::AssetRegistry::Get().clearDefinitions();
				assets::ConstructionRegistry::Get().clear();
			}
		};

	} // namespace

	TEST_F(SightAtEveryPlace, TheSameSceneIsSeenTheSame) {
		std::optional<Seen> first;
		for (const world::test::TestPlace& place : world::test::kTestPlaces) {
			SCOPED_TRACE(place.name);
			const Seen told = playScene(place);
			EXPECT_GE(told.wallBodiesMost, 1U) << "construction's wall never reached sight";
			EXPECT_EQ(told.opaqueBodiesMost, 1U) << "nav never handed sight the opaque body";
			EXPECT_EQ(told.softBodiesMost, 1U) << "nav never handed sight the trunk";
			EXPECT_EQ(
				told.remembered, (std::map<std::string, std::size_t>{{kTallBodyDefName, 1}, {kTrunkDefName, 1}, {kTargetDefName, 1}})
			);
			EXPECT_EQ(told.sightings, 1U) << "the still mover";
			EXPECT_GT(std::ranges::count(told.seen, Told::Yes), 1000);
			EXPECT_GT(std::ranges::count(told.seen, Told::No), 1000);
			if (!first.has_value()) {
				first = told;
				continue;
			}
			EXPECT_EQ(apart(told.seen, first->seen), 0U);
			for (std::size_t step = 0; step < told.visible.size(); ++step) {
				EXPECT_EQ(apart(told.visible[step], first->visible[step]), 0U) << "step " << 10 * step;
			}
		}
	}

} // namespace ecs
