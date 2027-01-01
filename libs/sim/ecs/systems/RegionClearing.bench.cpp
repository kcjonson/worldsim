// What clearing the ground of building sites and doorways costs at a poll: ConstructionSystem::update, the updates from
// one poll to the next, alone. 8 m square foundation sites that wait for their ground, trees 2 m apart over and round
// them with grass between, and loose piles and 50 crates elsewhere, 60 m away and more. The marks are placed by a poll
// nobody times.
//
// BM_ClearingPoll: range(0) sites, range(1) piles, range(2) what happens before each timed poll:
// - 0: nothing.
// - 1: a tree on a site is felled.
// - 2: nothing, with one of the piles in a built door's doorway, which has the door asked about every pile and crate.
// The run fails if a site holds no mark, or with the doorway if its pile has none.
//
// BM_FieldClearing: one field in thick growth, driven alone, a round at a time. range(0) its square metres, range(1) the
// loose piles, one in ten of them on it, range(2) the corners of its outline, range(3) the plants spawned as entities, one
// in ten of them on it. Grass 0.7 m apart, trees 2 m, bushes 3 m, small stones 4 m, with a nav mesh over
// it, and 20 storage containers that take none of it. It tells how many of each stand or lie on the field, and fails
// unless every one but the grass holds a mark. A look at a tile reads what is placed there and matches its marks only where
// something changed; of each tile the best and the middle of 8 rounds are taken, and the dearest's told, in microseconds.
// An update of the game looks at up to three (ConstructionSystem::kTilesPerUpdate), of which only the last may be read or
// have spots found:
// - still: with nothing changed.
// - far: with a tree felled 30 m off the field before the round, as happens wherever anybody fells.
// - near: with a tree on the field felled before it.
// - spots: with ground to set each loose thing down on found again.
// - first: with every mark made and every spot found, as when the field is new.
// The run fails too if a tree far off has any of the field read again, or one on it none.
// And of a round where nothing changed:
// - whole: its tiles together.
// - list: where every pile and crate lies noted down, which falls in the poll before the round.

#include "ConstructionSystem.h"
#include "DoorSystem.h"
#include "MarkSystem.h"
#include "NavigationSystem.h"
#include "RegionClearing.h"
#include "TimeSystem.h"

#include "../EntityPosition.h"
#include "../GoalTaskRegistry.h"
#include "../ItemCounts.test.h"
#include "../LandingPoints.test.h"
#include "../ShippedConfig.test.h"
#include "../TestPlanetClock.test.h"
#include "../World.h"
#include "../components/AgentRadius.h"
#include "../components/Appearance.h"
#include "../components/Inventory.h"
#include "../components/Memory.h"
#include "../components/StorageConfiguration.h"
#include "../components/Packaged.h"
#include "../components/Structure.h"
#include "../components/StructureBlueprint.h"

#include <assets/AssetRegistry.h>
#include <assets/ConstructionRegistry.h>
#include <assets/placement/PlacementExecutor.h>
#include <construction/ConstructionPoints.test.h>
#include <construction/ConstructionWorld.h>
#include <fields/FieldStore.h>
#include <test-support/RepoRoot.h>
#include <world/coordinates/WorldGrid.h>
#include <world/globe/MadeUpGround.h>

#include <benchmark/benchmark.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <iterator>
#include <map>
#include <numeric>
#include <span>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>
#include <ticks/Tick.h>

namespace {

	using namespace ecs;
	using ecs::test::kLanding;

	constexpr const char* kTree = "BenchClearing_Tree";
	constexpr const char* kBush = "BenchClearing_Bush";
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
	constexpr std::uint32_t	kUpdatesAPoll = ConstructionSystem::kPassUpdates;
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
		assets::AssetDefinition bush = tree;
		bush.defName = kBush;
		bush.capabilities.harvestable->orderKind = "harvest";
		registry.registerTestDefinition(std::move(tree));
		registry.registerTestDefinition(std::move(bush));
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

	struct Standing {
		const char* defName;
		glm::vec2	position;
	};

	/// Place the chunks within `reach` metres of `middle`, with `things` on them.
	void placeGround(
		world::globe::test_support::MadeUpGround& land, assets::PlacementExecutor& executor, glm::vec2 middle, float reach,
		std::span<const Standing> things
	) {
		std::vector<assets::AsyncChunkPlacementResult> results;
		std::vector<world::ChunkCoordinate>			   around;
		world::WorldGrid::active().chunksNear(kLanding + middle, reach, around);
		for (const world::ChunkCoordinate& chunk : around) {
			results.emplace_back().coord = chunk;
		}
		for (const Standing& each : things) {
			const world::WorldPoint at = kLanding + each.position;
			const auto				result = std::ranges::find(results, at.chunk(), &assets::AsyncChunkPlacementResult::coord);
			if (result != results.end()) {
				result->spatialIndex.insert({.defName = each.defName, .offset = assets::ChunkOffset::of(at)});
			}
		}
		world::globe::GroundKeeper& ground = land.keeper();
		land.stand((kLanding + middle).place(), reach * 2.0F);
		for (std::size_t index = 0; index < around.size(); ++index) {
			executor.storeChunkResult(std::move(results[index]));
			ground.markPlaced(around[index], ground.version(around[index]));
		}
	}

	/// `defName` every `apart` metres from `low` to `high`, `shift` off the corner.
	void standInRows(std::vector<Standing>& things, const char* defName, glm::vec2 low, glm::vec2 high, float apart, float shift) {
		for (float y = low.y + shift; y < high.y; y += apart) {
			for (float x = low.x + shift; x < high.x; x += apart) {
				things.push_back({defName, {x, y}});
			}
		}
	}

	EntityID addPile(World& world, glm::vec2 at) {
		const EntityID pile = world.createEntity();
		setPosition(world, pile, kLanding + at);
		world.addComponent<Appearance>(pile, Appearance{kStone});
		makeLoosePile(world, pile, assets::AssetRegistry::Get().getDefNameId(kStone), kLanding + at, 5);
		return pile;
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
				addPile(world, isInDoorway ? kDoorAt : elsewhere(index));
			}
			for (int index = 0; index < kCrates; ++index) {
				const EntityID crate = world.createEntity();
				setPosition(world, crate, kLanding + elsewhere(-1 - index));
				world.addComponent<Appearance>(crate, Appearance{kShelf});
				world.addComponent<Packaged>(crate, Packaged{});
			}
			doors->update(ticks::kSeconds);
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
			for (std::uint32_t update = 0; update < kUpdatesAPoll; ++update) {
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
			std::vector<Standing> things;
			standInRows(things, kTree, {-4.0F, -4.0F}, {61.0F, 26.0F}, kTreesApartMeters, 1.0F);
			standInRows(things, kGrass, {-4.0F, -4.0F}, {62.0F, 26.0F}, 1.0F, 0.4F);
			placeGround(land, executor, {28.0F, 10.0F}, kPlacedMeters, things);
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

	/// The rectangle from the landing to `size`, with `corners` corners: past four, every other one of them set half a metre in.
	geometry::Ring outlineOf(glm::vec2 size, int corners) {
		const auto			  far = geometry::Vec2i64{std::llround(size.x * 1000.0F), std::llround(size.y * 1000.0F)};
		const geometry::Ring  rectangle{{0, 0}, {far.x, 0}, far, {0, far.y}};
		if (corners == 4) {
			return rectangle;
		}
		geometry::Ring	   ring;
		const std::int64_t round = 2 * (far.x + far.y);
		for (std::int64_t corner = 0; corner < corners; ++corner) {
			std::int64_t	   along = round * corner / corners;
			const std::int64_t in = corner % 2 == 0 ? 0 : 500;
			if (along < far.x) {
				ring.push_back({along, in});
			} else if ((along -= far.x) < far.y) {
				ring.push_back({far.x - in, along});
			} else if ((along -= far.y) < far.x) {
				ring.push_back({far.x - along, far.y - in});
			} else {
				ring.push_back({in, far.y - (along - far.x)});
			}
		}
		return ring;
	}

	constexpr int kFieldRounds = 8;

	/// A field, and nothing else to clear.
	class LoneField {
	  public:
		LoneField(float squareMeters, int piles, int corners, int spawned)
			: size(std::sqrt(squareMeters * 2.0F), std::sqrt(squareMeters / 2.0F)) {
			GoalTaskRegistry::Get().clear();
			registerDefinitions();
			world.registerSystem<TimeSystem>(testPlanetClock());
			marks = &world.registerSystem<MarkSystem>();
			marks->setPlacementData(&executor);
			marks->setEntries(&ecs::testing::shippedEntries());

			const fields::FieldStore::Added added = fields.add(construction::test::landingFrame(), outlineOf(size, corners), 0);
			if (!added.refusal.empty()) {
				throw std::runtime_error("no such field: " + added.refusal);
			}
			outline = fields.get(added.id)->outline;
			const FootprintBounds ground{outline};

			std::vector<Standing> things;
			constexpr glm::vec2	  kRound{4.0F, 4.0F};
			standInRows(things, kGrass, -kRound, size + kRound, 0.7F, 0.3F);
			standInRows(things, kTree, -kRound, size + kRound, kTreesApartMeters, 1.0F);
			standInRows(things, kBush, -kRound, size + kRound, 3.0F, 1.6F);
			standInRows(things, kStone, -kRound, size + kRound, 4.0F, 2.0F);
			for (const Standing& each : things) {
				const bool isOnField = ground.contains(kLanding + each.position);
				onField[each.defName] += isOnField ? 1U : 0U;
				if (isOnField && each.defName == kTree) {
					treesOnField.push_back(each.position);
				}
			}
			const float reach = glm::length(size) + 20.0F;
			for (int index = 0; index < kFieldRounds; ++index) {
				treesFarOff.emplace_back(size.x / 2.0F + static_cast<float>(index), -30.0F);
				things.push_back({kTree, treesFarOff.back()});
			}
			placeGround(land, executor, size / 2.0F, reach, things);

			NavigationSystem& navigation = world.registerSystem<NavigationSystem>();
			navigation.setGround(&land.keeper());
			navigation.setPlacementData(&executor);
			navigation.setConstructionWorld(&topology);
			const EntityID mover = world.createEntity();
			setPosition(world, mover, kLanding + size / 2.0F);
			world.addComponent<AgentRadius>(mover, AgentRadius{});
			Memory memory;
			memory.sightRadius = reach;
			world.addComponent<Memory>(mover, std::move(memory));
			navigation.finishPendingBuilds();

			// Those on the field spread evenly over it, no two at one place.
			const auto spread = [&](int index, float start) {
				const auto part = [index, start](float step) { return std::fmod(static_cast<float>(index / 10) * step + start, 1.0F); };
				return index % 10 == 0 ? glm::vec2(part(0.7548777F), part(0.5698403F)) * size
									   : glm::vec2(static_cast<float>(index % 100), -30.0F - static_cast<float>(index / 100));
			};
			for (int index = 0; index < piles; ++index) {
				const glm::vec2 at = spread(index, 0.5F);
				addPile(world, at);
				onField["piles"] += ground.contains(kLanding + at) ? 1U : 0U;
			}
			for (int index = 0; index < spawned; ++index) {
				const glm::vec2 at = spread(index, 0.3F);
				const EntityID	plant = world.createEntity();
				setPosition(world, plant, kLanding + at);
				world.addComponent<Appearance>(plant, Appearance{kBush});
				onField["spawned"] += ground.contains(kLanding + at) ? 1U : 0U;
			}
			const auto far = topology.commitFoundation(
				construction::test::landingFrame(), {{-60'000, 0}, {-50'000, 0}, {-50'000, 10'000}, {-60'000, 10'000}}, "Wood"
			);
			elsewhere = far.id;
			owner = world.createEntity();
			fields.setEntity(added.id, owner);
			clearing.setFields(&fields);
			setPosition(world, owner, kLanding + size / 2.0F);
			GoalTask goal;
			goal.type = GoalType::Field;
			goal.owner = GoalOwner::ConstructionGoalSystem;
			goal.destinationEntity = owner;
			goal.status = GoalStatus::Blocked;
			root = GoalTaskRegistry::Get().createGoal(std::move(goal));
			clearing.setConstructionWorld(&topology);
			clearing.setPlacementData(&executor, &land.keeper());
			for (int index = 0; index < 20; ++index) {
				const EntityID container = world.createEntity();
				setPosition(world, container, kLanding + glm::vec2(static_cast<float>(index), -20.0F));
				world.addComponent<Inventory>(container);
				world.addComponent<StorageConfiguration>(container, StorageConfiguration::createEmpty());
			}
		}

		~LoneField() {
			GoalTaskRegistry::Get().clear();
			assets::AssetRegistry::Get().clearDefinitions();
		}
		LoneField(const LoneField&) = delete;
		LoneField& operator=(const LoneField&) = delete;

		struct Round {
			double				listUs = 0.0;
			std::vector<double> tileUs;
		};
		Round round() {
			using Clock = std::chrono::steady_clock;
			const auto since = [](Clock::time_point start) {
				return std::chrono::duration<double, std::micro>(Clock::now() - start).count();
			};
			Round	   round;
			const auto listing = Clock::now();
			clearing.beginFieldRound(world);
			round.listUs = since(listing);
			for (bool isWhole = false; !isWhole;) {
				const auto start = Clock::now();
				isWhole = clearing.followField(world, owner, outline, root);
				round.tileUs.push_back(since(start));
				// As MarkSystem does each update, or they pile up over the whole run.
				(void)marks->registry().takeChanges();
				(void)marks->registry().takeUnread();
			}
			return round;
		}
		void drop() { clearing.drop(world, owner); }
		void fellFarOff() { fellOneOf(treesFarOff); }
		void fellOnTheField() {
			fellOneOf(treesOnField);
			--onField[kTree];
		}
		/// Something about the structures changes, far off.
		void changeStructures() {
			isBuilt = !isBuilt;
			topology.setState(elsewhere, isBuilt ? construction::FoundationState::Built : construction::FoundationState::Blueprint);
		}

		[[nodiscard]] std::size_t	marked() const { return marks->registry().regionMarkCount(owner); }
		/// How many of each kind stand or lie on the field, its loose piles as "piles", the plants that are entities as "spawned".
		[[nodiscard]] const std::map<std::string, std::size_t>& things() const { return onField; }
		[[nodiscard]] std::uint64_t searches() const { return clearing.setDownSearches(); }
		[[nodiscard]] std::uint64_t placedReads() const { return clearing.placedReads(); }

	  private:
		void fellOneOf(std::vector<glm::vec2>& trees) {
			const world::WorldPoint at = kLanding + trees.back();
			trees.pop_back();
			if (!executor.removeEntity(at.chunk(), at, kTree)) {
				throw std::runtime_error("no tree there to fell");
			}
		}

		world::globe::test_support::MadeUpGround land{world::WorldGrid::active().planet()};
		construction::ConstructionWorld			 topology;
		assets::PlacementExecutor				 executor{assets::AssetRegistry::Get()};
		World									 world;
		RegionClearing							 clearing;
		MarkSystem*								 marks = nullptr;
		fields::FieldStore						 fields{{.outline = {.maxPoints = 1000, .leastPointDistanceMm = 500, .leastAreaSquareMeters = 4.0}}};
		glm::vec2								 size;
		world::PointRing						 outline;
		std::map<std::string, std::size_t>		 onField;
		std::vector<glm::vec2>					 treesOnField;
		std::vector<glm::vec2>					 treesFarOff;
		EntityID								 owner = kInvalidEntity;
		uint64_t								 root = 0;
		construction::FoundationId				 elsewhere = construction::kInvalidFoundation;
		bool									 isBuilt = false;
	};

	void BM_FieldClearing(benchmark::State& state) {
		for (auto iteration : state) {
			const auto setting = [&state](int index) { return static_cast<int>(state.range(index)); };
			LoneField  field(static_cast<float>(state.range(0)), setting(1), setting(2), setting(3));
			std::vector<LoneField::Round> still;
			std::vector<LoneField::Round> far;
			std::vector<LoneField::Round> near;
			std::vector<LoneField::Round> spots;
			std::vector<LoneField::Round> first;
			std::uint64_t				  searches = 0;
			bool						  isReadAsItShould = true;
			for (int round = 0; round < kFieldRounds; ++round) {
				field.drop();
				first.push_back(field.round());
				(void)field.round(); // the marks of the first round's later tiles moved what its earlier ones were matched to
				still.push_back(field.round());
				const std::uint64_t readsBefore = field.placedReads();
				field.fellFarOff();
				far.push_back(field.round());
				isReadAsItShould = isReadAsItShould && field.placedReads() == readsBefore;
				field.fellOnTheField();
				near.push_back(field.round());
				isReadAsItShould = isReadAsItShould && field.placedReads() > readsBefore;
				field.changeStructures();
				searches = field.searches();
				spots.push_back(field.round());
				searches = field.searches() - searches;
			}
			std::size_t cleared = 0;
			for (const auto& [name, count] : field.things()) {
				state.counters[name] = static_cast<double>(count);
				cleared += name != kGrass ? count : 0;
			}
			if (field.marked() != cleared || searches == 0) {
				state.SkipWithError("not all that is on the field was marked, or no spot looked for");
				break;
			}
			if (!isReadAsItShould) {
				state.SkipWithError("the field was read for a tree far off, or not for one on it");
				break;
			}
			struct Cost {
				double best = 0.0;
				double middle = 0.0;
			};
			const auto costOf = [](const std::vector<LoneField::Round>& rounds, const auto& partOf) {
				std::vector<double> costs;
				std::ranges::transform(rounds, std::back_inserter(costs), partOf);
				std::ranges::sort(costs);
				return Cost{.best = costs.front(), .middle = costs[costs.size() / 2]};
			};
			const auto told = [&state](const std::string& part, Cost cost) {
				state.counters[part + "BestUs"] = cost.best;
				state.counters[part + "MidUs"] = cost.middle;
			};
			const auto dearest = [&costOf](const std::vector<LoneField::Round>& rounds) {
				Cost most;
				for (std::size_t tile = 0; tile < rounds.front().tileUs.size(); ++tile) {
					const Cost cost = costOf(rounds, [tile](const LoneField::Round& round) { return round.tileUs[tile]; });
					most = {.best = std::max(most.best, cost.best), .middle = std::max(most.middle, cost.middle)};
				}
				return most;
			};
			told("still", dearest(still));
			told("far", dearest(far));
			told("near", dearest(near));
			told("spots", dearest(spots));
			told("first", dearest(first));
			told("whole", costOf(still, [](const LoneField::Round& round) {
					 return std::accumulate(round.tileUs.begin(), round.tileUs.end(), 0.0);
				 }));
			told("list", costOf(still, &LoneField::Round::listUs));
			state.counters["tiles"] = static_cast<double>(still.front().tileUs.size());
			state.counters["marks"] = static_cast<double>(field.marked());
			state.counters["searches"] = static_cast<double>(searches);
			benchmark::DoNotOptimize(iteration);
		}
	}

} // namespace

BENCHMARK(BM_FieldClearing)
	->ArgsProduct({{600, 5000, 20'000}, {0, 3000}, {4}, {0}})
	->Args({5000, 0, 300, 0})
	->Args({5000, 0, 4, 300})
	->ArgNames({"squareMeters", "piles", "corners", "spawned"})
	->Iterations(1)
	->Unit(benchmark::kMillisecond);

BENCHMARK(BM_ClearingPoll)
	->ArgsProduct({{1, 10}, {0, 200, 2000}, {0, 1}})
	->Args({1, 2000, 2})
	->Args({10, 2000, 2})
	->ArgNames({"sites", "piles", "before"})
	->Iterations(1)
	->Unit(benchmark::kMillisecond);
