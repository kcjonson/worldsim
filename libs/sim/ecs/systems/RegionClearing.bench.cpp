// What clearing the ground of building sites and doorways costs at a poll: ConstructionSystem::update, the 30 updates from
// one poll to the next, alone. 8 m square foundation sites that wait for their ground, trees 2 m apart over and round
// them with grass between, and loose piles and 50 crates elsewhere, 60 m away and more. The marks are placed by a poll
// nobody times.
//
// BM_ClearingPoll: range(0) sites, range(1) piles, range(2) what happens before each timed poll:
// - 0: nothing.
// - 1: a tree on a site is felled.
// - 2: nothing, with one of the piles in a built door's doorway, which has the door asked about every pile and crate.
// The run fails if a site holds no mark, or with the doorway if its pile has none.

#include "ConstructionSystem.h"
#include "DoorSystem.h"
#include "MarkSystem.h"
#include "TimeSystem.h"

#include "../EntityPosition.h"
#include "../GoalTaskRegistry.h"
#include "../ItemCounts.test.h"
#include "../LandingPoints.test.h"
#include "../ShippedConfig.test.h"
#include "../TestPlanetClock.test.h"
#include "../World.h"
#include "../components/Appearance.h"
#include "../components/Packaged.h"
#include "../components/Structure.h"
#include "../components/StructureBlueprint.h"

#include <assets/AssetRegistry.h>
#include <assets/ConstructionRegistry.h>
#include <assets/placement/PlacementExecutor.h>
#include <construction/ConstructionPoints.test.h>
#include <construction/ConstructionWorld.h>
#include <test-support/RepoRoot.h>
#include <world/coordinates/WorldGrid.h>
#include <world/globe/MadeUpGround.h>

#include <benchmark/benchmark.h>

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

namespace {

	using namespace ecs;
	using ecs::test::kLanding;

	constexpr const char* kTree = "BenchClearing_Tree";
	constexpr const char* kGrass = "BenchClearing_Grass";
	constexpr const char* kStone = "BenchClearing_Stone";
	constexpr const char* kShelf = "BenchClearing_Shelf";

	constexpr float			kSiteMeters = 8.0F;
	constexpr float			kSitesApartMeters = 12.0F;
	constexpr int			kSitesInARow = 5;
	constexpr float			kTreesApartMeters = 2.0F;
	constexpr float			kPlacedMeters = 45.0F;
	constexpr int			kCrates = 50;
	constexpr glm::vec2		kDoorAt{4.0F, -8.0F};
	constexpr int			kUpdatesAPoll = 30;
	constexpr std::size_t	kPolls = 200;
	constexpr std::size_t	kTreesFelled = 12; // fewer than stand on one site

	enum class Before : std::uint8_t { Nothing, TreeFelled, PileInADoorway };

	void registerDefinitions() {
		auto& registry = assets::AssetRegistry::Get();
		registry.clearDefinitions();
		assets::AssetDefinition tree;
		tree.defName = kTree;
		tree.capabilities.harvestable = assets::HarvestableCapability{};
		tree.capabilities.harvestable->yieldDefName = kStone;
		tree.capabilities.harvestable->destructive = true;
		tree.capabilities.harvestable->orderKind = "chop";
		tree.setCollisionAllClasses({.type = assets::CollisionShapeType::Rect, .halfExtentsMeters = {0.2F, 0.2F}});
		registry.registerTestDefinition(std::move(tree));
		assets::AssetDefinition grass;
		grass.defName = kGrass;
		grass.role = assets::AssetRole::Groundcover;
		registry.registerTestDefinition(std::move(grass));
		assets::AssetDefinition stone;
		stone.defName = kStone;
		stone.capabilities.carryable = assets::CarryableCapability{1};
		stone.itemProperties = assets::ItemProperties{};
		stone.itemProperties->stackSize = 40;
		registry.registerTestDefinition(std::move(stone));
		assets::AssetDefinition shelf;
		shelf.defName = kShelf;
		registry.registerTestDefinition(std::move(shelf));
	}

	class Colony {
	  public:
		Colony(int siteCount, int piles, Before before) {
			GoalTaskRegistry::Get().clear();
			registerDefinitions();
			assets::ConstructionRegistry::Get().clear();
			isLoaded = assets::ConstructionRegistry::Get().load((test_support::repoRoot() / "assets" / "config" / "construction").string());

			world.registerSystem<TimeSystem>(testPlanetClock());
			marks = &world.registerSystem<MarkSystem>();
			marks->setPlacementData(&executor);
			marks->setEntries(&ecs::testing::shippedEntries());
			doors = &world.registerSystem<DoorSystem>();
			doors->setConstructionWorld(&topology);
			construction = &world.registerSystem<ConstructionSystem>();
			construction->setConstructionWorld(&topology);
			construction->setPlacementData(&executor, &land.keeper());

			placeForest();
			for (int index = 0; index < siteCount; ++index) {
				addSite(glm::vec2(static_cast<float>(index % kSitesInARow), static_cast<float>(index / kSitesInARow)) * kSitesApartMeters);
			}
			addDoor();
			for (int index = 0; index < piles; ++index) {
				const bool isInDoorway = index == piles / 2 && before == Before::PileInADoorway;
				addPile(isInDoorway ? kDoorAt : elsewhere(index));
			}
			for (int index = 0; index < kCrates; ++index) {
				const EntityID crate = world.createEntity();
				setPosition(world, crate, kLanding + elsewhere(-1 - index));
				world.addComponent<Appearance>(crate, Appearance{kShelf});
				world.addComponent<Packaged>(crate, Packaged{});
			}
			doors->update(1.0F / 60.0F);
			poll();
		}

		~Colony() {
			GoalTaskRegistry::Get().clear();
			assets::AssetRegistry::Get().clearDefinitions();
			assets::ConstructionRegistry::Get().clear();
		}
		Colony(const Colony&) = delete;
		Colony& operator=(const Colony&) = delete;

		void poll() {
			for (int update = 0; update < kUpdatesAPoll; ++update) {
				construction->update(0.0F);
			}
		}

		/// One that stands on the last site.
		void fellATree() {
			const world::WorldPoint at = kLanding + treesOnTheLastSite.back();
			treesOnTheLastSite.pop_back();
			executor.removeEntity(at.chunk(), at, kTree);
		}

		[[nodiscard]] const char* problem(Before before) const {
			if (!isLoaded) {
				return "the construction config failed to load";
			}
			const MarkRegistry& registry = marks->registry();
			if (std::ranges::any_of(sites, [&](EntityID site) { return registry.regionMarkCount(site) == 0; })) {
				return "a site holds no mark";
			}
			return registry.regionMarkCount(door) != (before == Before::PileInADoorway ? 1U : 0U) ? "the doorway's marks are wrong" : nullptr;
		}

	  private:
		/// In rows 1 m apart north of the forest.
		static glm::vec2 elsewhere(int index) {
			constexpr int kInARow = 50;
			const int	  row = index < 0 ? -1 : index / kInARow;
			const int	  column = index < 0 ? -1 - index : index % kInARow;
			return {static_cast<float>(column), -60.0F - static_cast<float>(row)};
		}

		void placeForest() {
			const glm::vec2 middle{28.0F, 10.0F};
			std::vector<assets::AsyncChunkPlacementResult> results;
			std::vector<world::ChunkCoordinate>			   around;
			world::WorldGrid::active().chunksNear(kLanding + middle, kPlacedMeters, around);
			for (const world::ChunkCoordinate& chunk : around) {
				results.emplace_back().coord = chunk;
			}
			const auto stand = [&results](const char* defName, glm::vec2 position) {
				const world::WorldPoint at = kLanding + position;
				const auto				result = std::ranges::find(results, at.chunk(), &assets::AsyncChunkPlacementResult::coord);
				if (result != results.end()) {
					result->spatialIndex.insert({.defName = defName, .offset = assets::ChunkOffset::of(at)});
				}
			};
			for (float y = -4.0F; y < 26.0F; y += kTreesApartMeters) {
				for (float x = -4.0F; x < 62.0F; x += kTreesApartMeters) {
					stand(kTree, {x + 1.0F, y + 1.0F});
				}
			}
			for (float y = -4.0F; y < 26.0F; y += 1.0F) {
				for (float x = -4.0F; x < 62.0F; x += 1.0F) {
					stand(kGrass, {x + 0.4F, y + 0.4F});
				}
			}
			world::globe::GroundKeeper& ground = land.keeper();
			land.stand((kLanding + middle).place(), kPlacedMeters * 2.0F);
			for (std::size_t index = 0; index < around.size(); ++index) {
				executor.storeChunkResult(std::move(results[index]));
				ground.markPlaced(around[index], ground.version(around[index]));
			}
		}

		void addSite(glm::vec2 at) {
			const auto corner = geometry::quantize({at.x, at.y});
			const auto side = static_cast<std::int64_t>(kSiteMeters * 1000.0F);
			const auto floor = topology.commitFoundation(
				construction::test::landingFrame(),
				{corner, {corner.x + side, corner.y}, {corner.x + side, corner.y + side}, {corner.x, corner.y + side}},
				"Wood"
			);
			const EntityID site = world.createEntity();
			setPosition(world, site, kLanding + at + glm::vec2(kSiteMeters / 2.0F));
			world.addComponent<Structure>(site, Structure{StructureKind::Foundation, floor.id});
			world.addComponent<StructureBlueprint>(
				site, StructureBlueprint{.phase = StructureBlueprint::BuildPhase::Clearing, .required = {{kStone, 10}}, .workTotal = 50.0F}
			);
			sites.push_back(site);
			treesOnTheLastSite.clear();
			for (float y = 1.0F; y < kSiteMeters; y += kTreesApartMeters) {
				for (float x = 1.0F; x < kSiteMeters; x += kTreesApartMeters) {
					treesOnTheLastSite.push_back(at + glm::vec2(x, y));
				}
			}
		}

		void addDoor() {
			const auto y = static_cast<std::int64_t>(kDoorAt.y * 1000.0F);
			const auto wall = topology.commitSegment(
				construction::test::landingFrame(), {0, y}, {8000, y}, "Wood", "Standard", construction::kInvalidFoundation, topology.version()
			);
			topology.setSegmentState(wall.id, construction::FoundationState::Built);
			const construction::OpeningId opening = topology.addOpening(wall.id, 0.5F, "Door", "Wood", "Regular");
			topology.setOpeningState(opening, construction::FoundationState::Built);
			door = world.createEntity();
			topology.setOpeningEntity(opening, door);
			setPosition(world, door, kLanding + kDoorAt);
			world.addComponent<Structure>(door, Structure{StructureKind::Opening, opening});
			world.addComponent<StructureBlueprint>(door, StructureBlueprint{.phase = StructureBlueprint::BuildPhase::Complete});
		}

		void addPile(glm::vec2 at) {
			const EntityID pile = world.createEntity();
			setPosition(world, pile, kLanding + at);
			world.addComponent<Appearance>(pile, Appearance{kStone});
			makeLoosePile(world, pile, assets::AssetRegistry::Get().getDefNameId(kStone), kLanding + at, 5);
		}

		world::globe::test_support::MadeUpGround land{world::WorldGrid::active().planet()};
		construction::ConstructionWorld			 topology;
		assets::PlacementExecutor				 executor{assets::AssetRegistry::Get()};
		World									 world;
		MarkSystem*								 marks = nullptr;
		DoorSystem*								 doors = nullptr;
		ConstructionSystem*						 construction = nullptr;
		std::vector<EntityID>					 sites;
		std::vector<glm::vec2>					 treesOnTheLastSite;
		EntityID								 door = kInvalidEntity;
		bool									 isLoaded = false;
	};

	void BM_ClearingPoll(benchmark::State& state) {
		const auto before = static_cast<Before>(state.range(2));
		for (auto iteration : state) {
			Colony				colony(static_cast<int>(state.range(0)), static_cast<int>(state.range(1)), before);
			std::vector<double> pollUs(before == Before::TreeFelled ? kTreesFelled : kPolls);
			for (double& micros : pollUs) {
				if (before == Before::TreeFelled) {
					colony.fellATree();
				}
				const auto start = std::chrono::steady_clock::now();
				colony.poll();
				micros = std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - start).count();
			}
			if (const char* problem = colony.problem(before)) {
				state.SkipWithError(problem);
				break;
			}
			std::ranges::sort(pollUs);
			state.counters["medianUs"] = pollUs[pollUs.size() / 2];
			state.counters["leastUs"] = pollUs.front();
			state.counters["mostUs"] = pollUs.back();
			benchmark::DoNotOptimize(iteration);
		}
	}

} // namespace

BENCHMARK(BM_ClearingPoll)
	->ArgsProduct({{1, 10}, {0, 200, 2000}, {0, 1}})
	->Args({1, 2000, 2})
	->Args({10, 2000, 2})
	->ArgNames({"sites", "piles", "before"})
	->Iterations(1)
	->Unit(benchmark::kMillisecond);
