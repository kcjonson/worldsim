// The colonist AI's work decision and the claim index it reads (task-claims.md, Performance
// requirements), headless: no nav system, so every remembered source counts as reachable, as in the
// AIDecisionSystem tests. Each scenario builds its own World and clears the goal registry, so
// scenarios are independent of each other and of --benchmark_filter.
//
// BM_ClaimIndexRebuild: 200 colonists across 300 goals, each holding a task with claims of the
// usual shapes, half a work chain cutting and carrying in (Use on a tree, Inbound at the goal's destination,
// InFlight toward its root), half a fetch from stock (SourceQuantity on a storage container, Inbound, InFlight),
// and every fourth with a suspended record (Inbound, InFlight). Times one warm ClaimIndex::rebuild.
// A warm rebuild allocates only if its entry, group, or table storage moves or grows, so each
// rebuild compares their data pointers and capacities before and after (storageChanges).
//
// The work decision: range(0) colonists, each remembering the same range(1) trees that yield wood, with three goals that
// want wood: a storage container stocking it by cutting, a craft whose recipe needs it, and a build site that needs it.
// Every timed AIDecisionSystem::update re-decides every colonist (as BM_NeedDecisionRouted does), and fails the run if
// one did not. Development builds include the claim index validator the update runs, and report the queries each
// colonist's decision asks and the remembered definitions walked for them.
//
// BM_ChainWorkDecision: the work decision's colony, each colonist of a creature whose low recreation a chain to a tree
// meets, with an idle row and a work entry cutting wood for each harvest goal.
//
// BM_ChainGatheringDecision: the work decision's colony with the shipped work entries (the gathering, the pull, and the
// rest), each colonist a BenchChain with no chain of its own: what the colony's work costs a decision.
//
// BM_StorageGatheringDecision: the gathering's colony with range(2) Storage Boxes, each with the rules one starts with (a
// raw materials rule and a food rule), and four loose piles of each of twelve items of both categories, which every
// colonist remembers.
//
// BM_CategoryMinimumDecision: the same with the raw materials' minimum at range(3), 0 for none, every fifth Storage Box
// holding one of the items and every colonist remembering bushes of five more. With a minimum each box is short of its
// category, so that a decision offers a cut for each yield and a pull for each kind stored; the two together say what that costs.
// Every other colonist may not haul, so he leaves what he cuts and counts what lies about, and the rest count what he is cutting.
//
// BM_LoadedHaulerDecision: haulers on a trip into storage, each with two of something in hand, room for more of it, and no
// delivery chosen, among range(2) Storage Boxes, every third short of a minimum. With range(3) at 1 the goods are bulky, so
// his arms have no room for any other kind. Each is put back in that state before every decision, and the run fails if one
// isn't in it. With range(4) he carries that many other kinds for the same box as well.
//
// BM_HeldWorkCheck: the gathering's colony, those with work at a cut and the rest strolling, in updates in which nobody decides: what
// asking each one whether his work still holds costs, which every update of every action pays.
//
// BM_ColonyHaulersDecision: the loaded haulers of a colony some way in, each with range(4) other kinds in his load: range(2)
// Storage Boxes under the mixed rules and levels of colonyRules and stockAt, and range(3) piles of every kind all over.
//
// BM_FieldMarksDecision: the gathering's colony standing on ground of range(2) square metres, trees 2 m apart, bushes 3 m,
// and small stones 4 m, all of which they remember. range(3) is whose marks are on it: 0 nobody's, 1 the player's, 2 a
// field's. The player can't have a stone carried off, so bushes stand in the stones' place for 0 and 1, as many marks for the
// one as for the other. With marks, the run fails if a colonist is offered none.
//
// BM_FieldSeedDecision: the gathering's colony beside range(2) fields of a hectare with a crop and no seed in storage, each
// with its goal for seed. Every tenth of the trees is a wild plant that gives it, or with no fields a tree like the others.
// The run fails if a colonist is offered no seed to gather.
//
// BM_FieldStripsDecision: range(0) colonists beside range(1) fields of a hectare with all 1,000 strips of each open, and work
// that tills them. range(2) is how each stands before every decision: 0 idle, so he chooses; 1 holding the strip he chose; 2
// idle with the fields past the ground he can walk; 3 the same but for one field. 2 and 3 have a nav mesh. An update is
// StripSystem's and the decision's. firstUpdateUs is the first of all, dearestUpdateUs the dearest of them with the first, and
// updatesToSettle how many it took until everybody had his strip or had passed by every shut field for good. The run fails
// if somebody holds no strip, or in case 2 if somebody does, or if they never settle.
//
// BM_Tilling: twenty colonists tilling five such fields in long grass with 500 trees on them, and 1,000 loose piles
// elsewhere, on a nav mesh. The whole World::update is timed, of deciding, walking, working, the strips, and the clearing of
// the fields, and dearestUpdateUs is the one that counts. range(0) is what they do:
// - 0: work, for 600 updates, with twenty rooms of built walls just off the fields.
// - 1: all come to the ends of their strips in one update, which is timed with the 60 after it, in which what they did is
//   joined and each chooses again. Five times.
// - 2: all come to another half metre in one update, and it alone is timed. Ten times, at the shipped pace, so that
//   nobody is through his 10 m strip before the last has come to his.
// Each round begins with everybody at his work and where he stands for it. The run fails if somebody doesn't get there, or in
// case 2 if not all twenty looked at their ground. range(1) at 1 has them sow fields tilled beforehand, each fetching the
// seed for his strip from a storage container of his own 5 m off. That isn't run in case 2: a sower looks at his ground by the
// same code as a tiller, and at the shipped pace is through his strip before the last has come to his. range(1) at 2 has them
// reap fields that are ripe all over, as 1 is run and no case 2, since a reaper looks at no ground. Logging is silenced
// (QuietLogs): an unquieted run prints a line for every tuft turned under and every action begun, inside what is timed.

#include "AIDecisionSystem.h"
#include "../PlaceKeys.test.h"
#include "ActionSystem.h"
#include "ChainWiring.test.h"
#include "ConstructionSystem.h"
#include "CropSystem.h"
#include "MarkSystem.h"
#include "MovementSystem.h"
#include "NavigationSystem.h"
#include "OpenLand.test.h"
#include "PhysicsSystem.h"
#include "PlacedNothing.test.h"
#include "QuietLogs.bench.h"
#include "ShippedPriorityConfig.test.h"
#include "StorageGoalSystem.h"
#include "StripSystem.h"
#include "TimeSystem.h"
#include "WeatherSystem.h"

#include "../ActionEntries.h"
#include "../ClaimIndex.h"
#include "../ColonyMembership.h"
#include "../FieldSeed.test.h"
#include "../GoalTaskRegistry.h"
#include "../InventoryMass.h"
#include "../MarkRegistry.h"
#include "../ShippedConfig.test.h"
#include "../TestClimate.test.h"
#include "../World.h"
#include "../WorkPriorities.h"
#include "../WorkServices.h"
#include "../WorldSource.h"
#include "../components/Action.h"
#include "../components/AgentRadius.h"
#include "../components/Appearance.h"
#include "../components/Colonist.h"
#include "../components/DecisionTrace.h"
#include "../components/Inventory.h"
#include "../components/Location.h"
#include "../components/Memory.h"
#include "../components/Movement.h"
#include "../components/Needs.h"
#include "../components/SourceReachMemo.h"
#include "../components/StorageConfiguration.h"
#include "../components/StructureBlueprint.h"
#include "../components/Task.h"
#include "../components/Transform.h"
#include "../components/WorkQueue.h"

#include <ecs/EntityPosition.h>
#include <assets/AssetRegistry.h>
#include <assets/ConstructionRegistry.h>
#include <assets/EntryLoader.h>
#include <assets/PriorityConfig.h>
#include <assets/RecipeDef.test.h>
#include <assets/RecipeRegistry.h>
#include <assets/ShippedEntries.test.h>
#include <assets/placement/PlacementExecutor.h>
#include <construction/ConstructionPoints.test.h>
#include <construction/ConstructionWorld.h>
#include <fields/FieldStore.h>
#include <fields/FieldTestSupport.h>
#include <fields/StripKey.h>
#include <fields/WorkedGround.h>

#include "../ItemCounts.test.h"

#include <benchmark/benchmark.h>
#include <test-support/RepoRoot.h>
#include <test-support/TempFolder.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <map>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>
#include <ecs/TestPlanetClock.test.h>
#include <ecs/LandingPoints.test.h>
#include <ticks/Tick.h>

using ecs::test::fromLanding;
using ecs::test::kLanding;

namespace {

	struct Storage {
		const void* data	 = nullptr;
		std::size_t capacity = 0;

		bool operator==(const Storage&) const = default;
	};

	template <typename V> Storage storageOf(const V& v) { return {v.data(), v.capacity()}; }

	// Reads a private member's storage without editing its class: a member pointer named in an explicit
	// instantiation's template arguments is exempt from access checking ([temp.spec.general]), so
	// Expose<&X::m, Tag> hands Tag::read the storage of m in any X (as NavigationSystem.bench.cpp's Rob).
	template <auto Member, typename Tag> struct Expose {
		static Storage read(const ecs::ClaimIndex& index) { return storageOf(index.*Member); }
		static inline const bool registered = (Tag::read = &read, true);
	};
	struct EntriesOf {
		static inline Storage (*read)(const ecs::ClaimIndex&) = nullptr;
	};
	struct GroupsOf {
		static inline Storage (*read)(const ecs::ClaimIndex&) = nullptr;
	};
	struct TableOf {
		static inline Storage (*read)(const ecs::ClaimIndex&) = nullptr;
	};

	template struct Expose<&ecs::ClaimIndex::entries, EntriesOf>;
	template struct Expose<&ecs::ClaimIndex::groups, GroupsOf>;
	template struct Expose<&ecs::ClaimIndex::table, TableOf>;

	std::array<Storage, 3> indexStorage(const ecs::ClaimIndex& index) {
		return {EntriesOf::read(index), GroupsOf::read(index), TableOf::read(index)};
	}

	using Clock = std::chrono::steady_clock;

	constexpr float kTickSeconds = ticks::kSeconds;

	std::uint32_t hashU32(std::uint32_t x) {
		x ^= x >> 16U;
		x *= 0x7feb352dU;
		x ^= x >> 15U;
		x *= 0x846ca68bU;
		x ^= x >> 16U;
		return x;
	}

	double atPercentile(std::vector<double> values, double p) {
		if (values.empty()) {
			return 0.0;
		}
		std::sort(values.begin(), values.end());
		return values[std::min(values.size() - 1, static_cast<std::size_t>(p * static_cast<double>(values.size())))];
	}

	double meanOf(const std::vector<double>& values) {
		double sum = 0.0;
		for (const double v : values) {
			sum += v;
		}
		return values.empty() ? 0.0 : sum / static_cast<double>(values.size());
	}

	void BM_ClaimIndexRebuild(benchmark::State& state) {
		constexpr int		kColonists = 200;
		constexpr int		kGoals	   = 300;
		constexpr int		kRebuilds  = 1000;
		constexpr uint32_t	kWood	   = 11;
		constexpr uint32_t	kStone	   = 12;
		constexpr uint64_t	kTreeBase  = 0x7EE00000ULL;
		constexpr uint64_t	kDestBase  = 50000; // goal g's destination entity
		constexpr uint64_t	kStockBase = 60000; // the storage container a fetch takes from
		if (!ecs::loadShippedPriorityConfig()) {
			state.SkipWithError("priority-tuning.xml did not load");
			return;
		}
		const uint8_t committedWork = ecs::rungNamed("committed_work");
		const uint8_t opportunisticWork = ecs::rungNamed("opportunistic_work");
		for (auto _ : state) {
			ecs::World world;
			for (int c = 0; c < kColonists; ++c) {
				const ecs::EntityID colonist = world.createEntity();
				ecs::Task&			task	 = world.addComponent<ecs::Task>(colonist);
				const auto			goal	 = static_cast<uint64_t>(hashU32(static_cast<std::uint32_t>(c)) % kGoals) + 1;
				const uint64_t		dest	 = kDestBase + goal;
				task.instanceId				 = static_cast<uint64_t>(c) + 1;
				task.claimSeq				 = static_cast<uint64_t>(c) + 1;
				task.chain.depth			 = 1;
				task.chain.entryKind		 = ecs::ChainEntryKind::Work;
				if (c % 2 == 0) {
					task.priorityTier = committedWork;
					(void)task.claims.push(ecs::Claim::use(ecs::test::numberedKey(kTreeBase + c)));
					(void)task.claims.push(ecs::Claim::inbound(dest, kWood, 3));
					(void)task.claims.push(ecs::Claim::inFlight(goal, kWood, 3));
				} else {
					task.priorityTier = opportunisticWork;
					(void)task.claims.push(ecs::Claim::sourceQuantity(kStockBase + static_cast<uint64_t>(c % 20), kStone, 5));
					(void)task.claims.push(ecs::Claim::inbound(dest, kStone, 5));
					(void)task.claims.push(ecs::Claim::inFlight(goal, kStone, 5));
				}
				if (c % 4 == 0) {
					ecs::SuspendedWork record;
					record.instanceId	 = 100000 + static_cast<uint64_t>(c);
					record.claimSeq		 = record.instanceId;
					record.rootGoalId	 = (goal % kGoals) + 1;
					record.itemDefNameId = kStone;
					(void)record.claims.push(ecs::Claim::inbound(kDestBase + record.rootGoalId, kStone, 4));
					(void)record.claims.push(ecs::Claim::inFlight(record.rootGoalId, kStone, 4));
					task.load = {record};
				}
			}

			ecs::ClaimIndex index;
			index.rebuild(world); // cold: sizes the storage
			std::vector<double> rebuildUs;
			rebuildUs.reserve(kRebuilds);
			int storageChanges = 0;
			for (int i = 0; i < kRebuilds; ++i) {
				const std::array<Storage, 3> before = indexStorage(index);
				const Clock::time_point		 start	= Clock::now();
				index.rebuild(world);
				rebuildUs.push_back(std::chrono::duration<double, std::micro>(Clock::now() - start).count());
				storageChanges += indexStorage(index) == before ? 0 : 1;
			}
			benchmark::DoNotOptimize(index.size());
			state.counters["colonists"]		 = kColonists;
			state.counters["goals"]			 = kGoals;
			state.counters["entries"]		 = static_cast<double>(index.size());
			state.counters["rebuildMeanUs"]	 = meanOf(rebuildUs);
			state.counters["rebuildP99Us"]	 = atPercentile(rebuildUs, 0.99);
			state.counters["rebuildMaxUs"]	 = atPercentile(rebuildUs, 1.0);
			state.counters["storageChanges"] = storageChanges;
		}
	}

	constexpr const char* kWoodDef = "BenchWork_Wood";
	constexpr const char* kTreeDef = "BenchWork_Tree";
	constexpr const char* kStorageContainerDef  = "BenchWork_StorageContainer";
	constexpr const char* kRecipe  = "BenchWork_Recipe";
	constexpr const char* kSmallRecipe = "BenchWork_SmallRecipe";

	// The defs and the recipe every work decision run shares, registered once.
	void registerWorkDefs() {
		static const bool registered = [] {
			auto&					registry = assets::AssetRegistry::Get();
			assets::AssetDefinition wood;
			wood.defName						= kWoodDef;
			wood.label							= kWoodDef;
			wood.handsRequired					= 2;
			wood.category						= assets::ItemCategory::RawMaterial;
			wood.capabilities.carryable			= assets::CarryableCapability{1};
			wood.itemProperties					= assets::ItemProperties{};
			wood.itemProperties->stackSize		= 40;
			wood.itemProperties->massKg			= 2.5F;
			registry.registerTestDefinition(std::move(wood));

			assets::AssetDefinition tree;
			tree.defName								= kTreeDef;
			tree.label									= kTreeDef;
			tree.capabilities.harvestable				= assets::HarvestableCapability{};
			tree.capabilities.harvestable->yieldDefName = kWoodDef;
			tree.capabilities.harvestable->amountMin	= 2;
			tree.capabilities.harvestable->amountMax	= 3;
			tree.capabilities.harvestable->durability	= 1.0F;
			registry.registerTestDefinition(std::move(tree));

			assets::AssetDefinition container;
			container.defName				   = kStorageContainerDef;
			container.label				   = kStorageContainerDef;
			container.capabilities.storage = assets::StorageCapability{};
			registry.registerTestDefinition(std::move(container));

			assets::RecipeDef recipe;
			recipe.defName = kRecipe;
			recipe.label   = kRecipe;
			recipe.inputs.push_back({kWoodDef, 400});
			recipe.workAmount = assets::kTestRecipeWorkAmount;
			assets::RecipeRegistry::Get().registerTestRecipe(recipe);
			assets::RecipeDef small;
			small.defName = kSmallRecipe;
			small.label	  = kSmallRecipe;
			small.inputs.push_back({kWoodDef, 2});
			small.workAmount = assets::kTestRecipeWorkAmount;
			assets::RecipeRegistry::Get().registerTestRecipe(small);
			return true;
		}();
		(void)registered;
	}

	// `count` more stations, each with its craft goal: every other one's store holds its job's inputs, so its craft is
	// offered, and the rest wait on their materials.
	void craftAt(ecs::World& world, int count) {
		for (int index = 0; index < count; ++index) {
			const glm::vec2		at{-20.0F + 4.0F * static_cast<float>(index), 20.0F};
			const ecs::EntityID station = world.createEntity();
			ecs::setPosition(world, station, kLanding + at);
			world.addComponent<ecs::WorkQueue>(station).addJob(kSmallRecipe, 1);
			ecs::Inventory store = ecs::Inventory::createForStorage();
			if (index % 2 == 0) {
				addItem(store, kWoodDef, 2);
			}
			world.addComponent<ecs::Inventory>(station, std::move(store));
			ecs::GoalTask craft;
			craft.type				  = ecs::GoalType::Craft;
			craft.owner				  = ecs::GoalOwner::CraftingGoalSystem;
			craft.destinationEntity	  = station;
			craft.destinationPosition = kLanding + at;
			craft.status			  = index % 2 == 0 ? ecs::GoalStatus::Available : ecs::GoalStatus::Blocked;
			ecs::GoalTaskRegistry::Get().createGoal(std::move(craft));
		}
	}

	constexpr int kLooseItems = 12;
	constexpr int kPilesPerItem = 4;
	constexpr int kBoxesPerRow = 10;

	/// The Storage Boxes of a run and what lies about for them.
	struct Stock {
		int						boxes = 0;
		std::optional<uint32_t> rawMinimum;
		int						minimumEvery = 1; // the boxes with that minimum: every one, or every so many
		bool					bulky = false;	  // the goods take both hands
		bool					hauling = false;  // everybody is a hauler with goods in hand
		int						otherKinds = 0;	  // in each hauler's load beside those
		int						scatteredPiles = 0; // the piles of a colony some way in, its boxes under colonyRules; 0 for neither
	};

	enum class MarksOf : std::uint8_t { Nobody, Player, Field };

	/// Ground with things to clear round the colonists.
	struct GroundToClear {
		float	squareMeters = 0.0F; // 0 for none
		MarksOf marksOf = MarksOf::Nobody;
	};

	// What stands on `ground`, remembered in `memory` and marked in `marks`.
	void overgrow(
		ecs::World& world, const GroundToClear& ground, const assets::EntryLibrary& library, ecs::Memory& memory, ecs::MarkRegistry& marks
	) {
		constexpr const char* kBushDef = "BenchWork_FieldBush";
		constexpr const char* kStoneDef = "BenchWork_FieldStone";
		auto&				  registry = assets::AssetRegistry::Get();
		if (registry.getDefinition(kStoneDef) == nullptr) {
			assets::AssetDefinition stone;
			stone.defName = stone.label = kStoneDef;
			stone.handsRequired = 1;
			stone.category = assets::ItemCategory::RawMaterial;
			stone.capabilities.carryable = assets::CarryableCapability{1};
			stone.itemProperties = assets::ItemProperties{};
			stone.itemProperties->stackSize = 40;
			stone.itemProperties->massKg = 0.5F;
			registry.registerTestDefinition(std::move(stone));
			assets::AssetDefinition bush;
			bush.defName = bush.label = kBushDef;
			bush.capabilities.harvestable = assets::HarvestableCapability{};
			bush.capabilities.harvestable->yieldDefName = kStoneDef;
			bush.capabilities.harvestable->durability = 1.0F;
			registry.registerTestDefinition(std::move(bush));
		}
		const glm::vec2				  size(std::sqrt(ground.squareMeters * 2.0F), std::sqrt(ground.squareMeters / 2.0F));
		const glm::vec2				  corner = glm::vec2(9.0F, 0.0F) - size / 2.0F;
		std::vector<ecs::RegionThing> things;
		const auto					  stand = [&](const char* defName, const char* mark, assets::CapabilityType capability, float first, float apart) {
			   const uint32_t defNameId = registry.getDefNameId(defName);
			   const auto	  mask = static_cast<std::uint16_t>(1U << static_cast<std::size_t>(capability));
			   for (float y = first; y <= size.y; y += apart) {
				   for (float x = first; x <= size.x; x += apart) {
					   const world::WorldPoint at = kLanding + corner + glm::vec2(x, y);
					   memory.rememberWorldEntity(at, defNameId, mask);
					   ecs::RegionThing thing{.kind = library.findMark(mark), .defNameId = defNameId, .position = at};
					   if (capability == assets::CapabilityType::Carryable) {
						   // Half a metre past the nearest edge, as a field's clearing finds it.
						   const std::array<glm::vec2, 4> past{
							   glm::vec2(x, -0.5F), glm::vec2(x, size.y + 0.5F), glm::vec2(-0.5F, y), glm::vec2(size.x + 0.5F, y)
						   };
						   thing.setDownAt = kLanding + corner + *std::ranges::min_element(past, {}, [&](const glm::vec2& each) {
							   return glm::length(each - glm::vec2(x, y));
						   });
					   }
					   things.push_back(thing);
				   }
			   }
		};
		stand(kTreeDef, "chop", assets::CapabilityType::Harvestable, 1.0F, 2.0F);
		stand(kBushDef, "harvest", assets::CapabilityType::Harvestable, 0.6F, 3.0F);
		if (ground.marksOf == MarksOf::Field) {
			stand(kStoneDef, "carry_off", assets::CapabilityType::Carryable, 2.0F, 4.0F);
		} else {
			stand(kBushDef, "harvest", assets::CapabilityType::Harvestable, 2.0F, 4.0F);
		}

		if (ground.marksOf == MarksOf::Player) {
			for (const ecs::RegionThing& thing : things) {
				(void)marks.mark(thing.kind, thing.defNameId, thing.position, 0.0);
			}
		} else if (ground.marksOf == MarksOf::Field) {
			const world::WorldPoint low = kLanding + corner;
			const ecs::EntityID		field = world.createEntity();
			ecs::setPosition(world, field, low);
			ecs::GoalTask root;
			root.type = ecs::GoalType::Field;
			root.owner = ecs::GoalOwner::ConstructionGoalSystem;
			root.destinationEntity = field;
			root.destinationPosition = low;
			root.status = ecs::GoalStatus::Blocked;
			const uint64_t			rootGoal = ecs::GoalTaskRegistry::Get().createGoal(std::move(root));
			const world::PointRing	outline{low, low + glm::vec2(size.x, 0.0F), low + size, low + glm::vec2(0.0F, size.y)};
			const ecs::MarkRegion	region{.owner = field, .rootGoalId = rootGoal, .footprint = ecs::FootprintBounds{outline}};
			marks.keepRegion(region, things, 0.0);
		}
	}

	std::string looseItem(const Stock& stock, int index) {
		return (stock.bulky ? "BenchWork_Bulky" : "BenchWork_Loose") + std::to_string(index);
	}

	// Box `index` of a colony some way in: by turns all goods with a minimum of raw materials, all goods, one item alone, raw
	// materials before others, food with a minimum, and raw materials with one item's own numbers. No hauler lifts that item
	// first (itemInHand), so his trip is to a box that takes the rest of his load too.
	ecs::StorageConfiguration colonyRules(const Stock& stock, int index) {
		constexpr auto			  kRaw = assets::ItemCategory::RawMaterial;
		constexpr auto			  kFood = assets::ItemCategory::Food;
		const std::string		  item = looseItem(stock, 2 + (3 * (index / 6 % 4)));
		ecs::StorageConfiguration rules;
		if (index % 6 != 2 && index % 6 != 4) {
			rules.takeCategory(kRaw);
		}
		if (index % 6 < 2 || index % 6 == 4) {
			rules.takeCategory(kFood);
		}
		switch (index % 6) {
			case 0: rules.setRule({.defName = "*", .category = kRaw, .minAmount = stock.rawMinimum.value_or(0)}); break;
			case 2: rules.setRule({.defName = item, .category = kRaw, .priority = ecs::StoragePriority::High, .minAmount = 10}); break;
			case 3: rules.setRule({.defName = "*", .category = kRaw, .priority = ecs::StoragePriority::High}); break;
			case 4: rules.setRule({.defName = "*", .category = kFood, .minAmount = 20}); break;
			case 5: rules.setRule({.defName = item, .category = kRaw, .priority = ecs::StoragePriority::High, .minAmount = 10, .maxAmount = 60}); break;
			default: break;
		}
		return rules;
	}

	// The `boxes` of `stock`, their goals as StorageGoalSystem makes them, and the loose piles of kLooseItems items, every
	// third a food and the rest raw materials, remembered in `memory`. With a `rawMinimum`, that is set for the raw materials,
	// every fifth box holds one of them, and bushes of five others are remembered too.
	void stockAt(ecs::World& world, const Stock& stock, ecs::Memory& memory) {
		auto& registry = assets::AssetRegistry::Get();
		if (registry.getDefinition(looseItem(stock, 0)) == nullptr) {
			for (int index = 0; index < kLooseItems; ++index) {
				assets::AssetDefinition item;
				item.defName = looseItem(stock, index);
				item.label = item.defName;
				item.handsRequired = stock.bulky ? 2 : 1;
				item.category = index % 3 == 0 ? assets::ItemCategory::Food : assets::ItemCategory::RawMaterial;
				item.capabilities.carryable = assets::CarryableCapability{1};
				item.itemProperties = assets::ItemProperties{};
				item.itemProperties->stackSize = 40;
				item.itemProperties->massKg = 0.5F;
				registry.registerTestDefinition(std::move(item));
			}
		}
		const std::optional<uint32_t>	rawMinimum = stock.rawMinimum;
		const ecs::StorageConfiguration unshort = ecs::StorageConfiguration::createDefault(
			assets::StorageCapability{.acceptedCategories = {assets::ItemCategory::RawMaterial, assets::ItemCategory::Food}}
		);
		ecs::StorageConfiguration rules = unshort;
		if (rawMinimum.has_value()) {
			rules.setRule({.defName = "*", .category = assets::ItemCategory::RawMaterial, .minAmount = *rawMinimum});
		}
		for (int index = 0; index < stock.boxes; ++index) {
			const glm::vec2 at{
				-20.0F + 4.0F * static_cast<float>(index % kBoxesPerRow), -20.0F - 4.0F * static_cast<float>(index / kBoxesPerRow)
			};
			const ecs::EntityID container = world.createEntity();
			ecs::setPosition(world, container, kLanding + at);
			world.addComponent<ecs::Appearance>(container, ecs::Appearance{kStorageContainerDef, 1.0F, {1.0F, 1.0F, 1.0F, 1.0F}});
			world.addComponent<ecs::Inventory>(container, ecs::Inventory::createForStorage());
			world.addComponent<ecs::StorageConfiguration>(container, index % stock.minimumEvery == 0 ? rules : unshort);
			if (stock.scatteredPiles > 0) {
				const ecs::StorageConfiguration colony = colonyRules(stock, index);
				*world.getComponent<ecs::StorageConfiguration>(container) = colony;
				for (int item = 0; item < kLooseItems; ++item) {
					const std::string name = looseItem(stock, item);
					const uint32_t	  held = hashU32(static_cast<uint32_t>((index * kLooseItems) + item)) % 24U;
					if (held > 8 && colony.acceptsItem(name, registry.getDefinition(name)->category)) {
						ecs::addItem(*world.getComponent<ecs::Inventory>(container), name, held - 8);
					}
				}
			} else if (rawMinimum.has_value() && index % 5 == 0) {
				const int item = index % kLooseItems;
				ecs::addItem(*world.getComponent<ecs::Inventory>(container), looseItem(stock, item % 3 == 0 ? item + 1 : item), 5);
			}
		}
		if (rawMinimum.has_value()) {
			const auto harvestableMask = static_cast<std::uint16_t>(1U << static_cast<std::size_t>(assets::CapabilityType::Harvestable));
			for (const int item : {1, 2, 4, 5, 7}) {
				const std::string name = (stock.bulky ? "BenchWork_BulkyBush" : "BenchWork_Bush") + std::to_string(item);
				if (registry.getDefinition(name) == nullptr) {
					assets::AssetDefinition bush;
					bush.defName = bush.label = name;
					bush.capabilities.harvestable = assets::HarvestableCapability{};
					bush.capabilities.harvestable->yieldDefName = looseItem(stock, item);
					bush.capabilities.harvestable->amountMin = 2;
					bush.capabilities.harvestable->amountMax = 3;
					bush.capabilities.harvestable->durability = 1.0F;
					registry.registerTestDefinition(std::move(bush));
				}
				for (int bush = 0; bush < kPilesPerItem; ++bush) {
					const glm::vec2 at{-30.0F + 5.0F * static_cast<float>(item), 12.0F + 3.0F * static_cast<float>(bush)};
					memory.rememberWorldEntity(kLanding + at, registry.getDefNameId(name), harvestableMask);
				}
			}
		}
		auto& goals = world.registerSystem<ecs::StorageGoalSystem>();
		// The system polls on a throttle: run it until its first poll has made the goals.
		for (int frame = 0; goals.getActiveGoalCount() == 0 && frame < 1000; ++frame) {
			goals.update(kTickSeconds);
		}

		const auto carryableMask = static_cast<std::uint16_t>(1U << static_cast<std::size_t>(assets::CapabilityType::Carryable));
		const auto layPile = [&](int item, glm::vec2 at, uint32_t quantity) {
			const uint32_t		itemId = registry.getDefNameId(looseItem(stock, item));
			const ecs::EntityID entity = world.createEntity();
			ecs::setPosition(world, entity, kLanding + at);
			ecs::makeLoosePile(world, entity, itemId, kLanding + at, quantity);
			memory.rememberWorldEntity(kLanding + at, itemId, carryableMask);
		};
		if (stock.scatteredPiles > 0) {
			// Within 100 m of the colony, each 4 m from the next, so no two share a memory cell.
			constexpr int kSpots = 50 * 50;
			for (int pile = 0; pile < stock.scatteredPiles; ++pile) {
				const int spot = (pile * 1009) % kSpots;
				layPile(
					pile % kLooseItems, {-98.0F + 4.0F * static_cast<float>(spot % 50), -97.0F + 4.0F * static_cast<float>(spot / 50)},
					1 + (hashU32(static_cast<uint32_t>(pile)) % 8U)
				);
			}
			return;
		}
		for (int item = 0; item < kLooseItems; ++item) {
			for (int pile = 0; pile < kPilesPerItem; ++pile) {
				layPile(item, {-30.0F + 5.0F * static_cast<float>(item), 30.0F + 5.0F * static_cast<float>(pile)}, 5);
			}
		}
	}

	// The three goals that want wood, each a root and the Harvest child that cuts for it.
	void wantWood(ecs::World& world) {
		auto&		   goals  = ecs::GoalTaskRegistry::Get();
		const uint32_t woodId = assets::AssetRegistry::Get().getDefNameId(kWoodDef);

		const auto cut = [&](uint64_t root, ecs::GoalOwner owner, ecs::EntityID destination, glm::vec2 at) {
			ecs::GoalTask harvest;
			harvest.type				= ecs::GoalType::Harvest;
			harvest.owner				= owner;
			harvest.destinationEntity	= destination;
			harvest.destinationPosition = kLanding + at;
			harvest.acceptedDefNameIds	= {woodId};
			harvest.yieldDefNameId		= woodId;
			harvest.parentGoalId		= root;
			harvest.status				= ecs::GoalStatus::Available;
			goals.createGoal(std::move(harvest));
		};

		// A storage container stocking wood by cutting, toward a minimum far above what one cut lands.
		const glm::vec2		containerAt{10.0F, 10.0F};
		const ecs::EntityID container = world.createEntity();
		ecs::setPosition(world, container, kLanding + containerAt);
		world.addComponent<ecs::Appearance>(container, ecs::Appearance{kStorageContainerDef, 1.0F, {1.0F, 1.0F, 1.0F, 1.0F}});
		world.addComponent<ecs::Inventory>(container, ecs::Inventory::createForStorage());
		ecs::StorageConfiguration config;
		config.setRule(ecs::StorageRule{.defName = kWoodDef, .category = assets::ItemCategory::RawMaterial, .priority = ecs::StoragePriority::Medium, .minAmount = 400});
		world.addComponent<ecs::StorageConfiguration>(container, std::move(config));
		ecs::GoalTask umbrella;
		umbrella.type				 = ecs::GoalType::Haul;
		umbrella.owner				 = ecs::GoalOwner::StorageGoalSystem;
		umbrella.destinationEntity	 = container;
		umbrella.destinationPosition = kLanding + containerAt;
		umbrella.acceptedDefNameIds	 = {woodId};
		umbrella.status				 = ecs::GoalStatus::Available;
		cut(goals.createGoal(std::move(umbrella)), ecs::GoalOwner::StorageGoalSystem, container,containerAt);

		// A station whose queued job needs wood.
		const glm::vec2		stationAt{-10.0F, 10.0F};
		const ecs::EntityID station = world.createEntity();
		ecs::setPosition(world, station, kLanding + stationAt);
		world.addComponent<ecs::WorkQueue>(station).addJob(kRecipe, 1);
		world.addComponent<ecs::Inventory>(station, ecs::Inventory::createForStorage());
		ecs::GoalTask craft;
		craft.type				  = ecs::GoalType::Craft;
		craft.owner				  = ecs::GoalOwner::CraftingGoalSystem;
		craft.destinationEntity	  = station;
		craft.destinationPosition = kLanding + stationAt;
		craft.status			  = ecs::GoalStatus::Blocked;
		cut(goals.createGoal(std::move(craft)), ecs::GoalOwner::CraftingGoalSystem, station, stationAt);

		// A blueprint awaiting wood.
		const glm::vec2		siteAt{0.0F, -12.0F};
		const ecs::EntityID site = world.createEntity();
		ecs::setPosition(world, site, kLanding + siteAt);
		ecs::StructureBlueprint blueprint;
		blueprint.phase	   = ecs::StructureBlueprint::BuildPhase::AwaitingMaterials;
		blueprint.required = {{kWoodDef, 400}};
		world.addComponent<ecs::StructureBlueprint>(site, std::move(blueprint));
		ecs::GoalTask build;
		build.type				  = ecs::GoalType::Build;
		build.owner				  = ecs::GoalOwner::ConstructionGoalSystem;
		build.destinationEntity	  = site;
		build.destinationPosition = kLanding + siteAt;
		build.acceptedDefNameIds  = {woodId};
		build.status			  = ecs::GoalStatus::Blocked;
		cut(goals.createGoal(std::move(build)), ecs::GoalOwner::ConstructionGoalSystem, site, siteAt);
	}

	// A behavior library for BM_ChainWorkDecision, written beside the shipped actions and fact tuning: a creature whose
	// recreation a chain to a tree meets, with an idle row, and a work entry cutting wood for every harvest goal.
	struct ChainLibrary {
		assets::EntryLibrary	  library;
		ecs::ActionEntries		  actions;
		ecs::testing::WiredChains wired;
		std::vector<std::string>  errors;
	};

	constexpr const char* kChainCreature = "BenchChain";

	/// What a run wires: BM_ChainWorkDecision's resting creature and cut, or BM_ChainGatheringDecision's shipped work
	/// entries, or BM_FieldStripsDecision's tilling or BM_Tilling's sowing or reaping, for a creature with no chain of its own.
	enum class BenchChains : uint8_t { RestingAndCutting, Gathering, Tilling, Sowing, Reaping };

	std::unique_ptr<ChainLibrary> loadChainLibrary(BenchChains wired, std::string_view tilledPerHour = "36") {
		auto loaded = std::make_unique<ChainLibrary>();
		const test_support::TempFolder temporary("chain-bench");
		const std::filesystem::path&   root = temporary.path();
		const auto					   shipped = test_support::repoRoot() / "assets" / "config";
		for (const char* folder : {"behaviors/bench", "actions", "work", "orders", "facts", "creatures/BenchChain"}) {
			std::filesystem::create_directories(root / folder);
		}
		std::filesystem::copy(shipped / "facts", root / "facts", std::filesystem::copy_options::recursive);
		std::filesystem::copy(shipped / "actions", root / "actions", std::filesystem::copy_options::recursive);
		// The shipped behaviors hold the actions the shipped chains run.
		std::filesystem::copy(shipped / "behaviors", root / "behaviors", std::filesystem::copy_options::recursive);
		std::ofstream(root / "behaviors" / "bench" / "resting.xml") << R"(<behavior id="resting" label="Resting">
  <need id="recreation" label="Recreation" seek="50" urgent="25" critical="10"><drains perGameMinute="0.01"/><satisfiedBy chain="rest"/></need>
  <idle chain="loiter"/>
  <query id="trees"><from yields="BenchWork_Wood"/><weigh fact="distance" by="-1"/></query>
  <query id="spot"><from place="around" minRadius="2" radius="6" count="1"/><exclude fact="distance" above="6"/></query>
  <action id="sit" label="Sit" seconds="300" interruptable="true"><restore need="recreation" amount="30"/></action>
  <chain id="rest"><go query="trees"/><do action="sit"/></chain>
  <chain id="loiter"><go query="spot"/></chain>
</behavior>)";
		std::ofstream(root / "behaviors" / "bench" / "working.xml") << R"(<behavior id="working" label="Working"/>)";
		if (wired == BenchChains::Gathering) {
			// The shipped work names the shipped marks, which the orders folder holds
			std::filesystem::copy(shipped / "work", root / "work", std::filesystem::copy_options::recursive);
			std::filesystem::copy(shipped / "orders", root / "orders", std::filesystem::copy_options::recursive);
		} else if (wired == BenchChains::Tilling) {
			std::ofstream(root / "work" / "bench.xml") << R"(<colonyWork>
  <row id="farming" label="Farming"/>
  <work id="till" goal="till" category="farming" rung="committed_work"><source query="open_strip"/><chain id="till"/></work>
  <query id="open_strip"><from goal="strips"/><weigh fact="trip_seconds" by="-1"/><weigh fact="storage_distance" by="-6"/></query>
  <chain id="till"><go to="source"/><do action="turn_soil" claims="use"/></chain>
  <action id="turn_soil" label="Turn soil" interruptable="true" pays="along"><till squareMetersPerHour=")" << tilledPerHour << R"(" skill="Farming"/></action>
</colonyWork>)";
		} else if (wired == BenchChains::Sowing) {
			std::ofstream(root / "work" / "bench.xml") << R"(<colonyWork>
  <row id="farming" label="Farming"/>
  <work id="sow" goal="sow" category="farming" rung="committed_work"><source query="open_strip"/><chain id="sow"/></work>
  <query id="open_strip"><from goal="strips"/><weigh fact="trip_seconds" by="-1"/><weigh fact="storage_distance" by="-6"/></query>
  <query id="seed_to_get"><from container="goal"/><weigh fact="trip_seconds" by="-1"/></query>
  <chain id="sow"><have item="seed" fetch="get_seed"/><go to="source"/><do action="sow" claims="use inbound in_flight"/></chain>
  <chain id="get_seed"><go query="seed_to_get"/><do action="withdraw" claims="source_quantity"/></chain>
</colonyWork>)";
		} else if (wired == BenchChains::Reaping) {
			std::ofstream(root / "work" / "bench.xml") << R"(<colonyWork>
  <row id="farming" label="Farming"/>
  <work id="harvest_crops" goal="reap" category="farming" rung="committed_work"><source query="ripe_strip"/><chain id="reap"/></work>
  <query id="ripe_strip"><from goal="strips"/><weigh fact="trip_seconds" by="-1"/><weigh fact="storage_distance" by="-6"/><weigh fact="past_ripe" by="600"/></query>
  <chain id="reap"><go to="source"/><do action="reap" claims="use"/></chain>
</colonyWork>)";
		} else {
			std::ofstream(root / "work" / "bench.xml") << R"(<colonyWork>
  <row id="farming" label="Farming"/>
  <work id="cut" goal="harvest" category="farming" rung="opportunistic_work"><source query="trees_for_goal"/><chain id="cut_and_carry"/></work>
  <query id="trees_for_goal"><from yields="goal"/><weigh fact="distance" by="-1"/></query>
  <chain id="cut_and_carry"><go to="source"/><do action="harvest" claims="use"/><go to="destination"/><do action="deposit" claims="inbound in_flight" amount="carried"/></chain>
</colonyWork>)";
		}
		const std::string behavior = wired == BenchChains::RestingAndCutting ? "bench/resting" : "bench/working";
		std::ofstream(root / "creatures" / "BenchChain" / "BenchChain.xml")
			<< R"(<AssetDefinitions><AssetDef><defName>BenchChain</defName><assetType>simple</assetType><creature mood="false"><behavior id=")" << behavior
			<< R"("/></creature></AssetDef></AssetDefinitions>)";

		assets::EntrySources sources{
			.configRoot = root,
			.creatures = {assets::creatureConfigFiles(root / "creatures" / "BenchChain")},
			.rungs = assets::PriorityConfig::Get().rungs(),
		};
		sources.definitionId = [](std::string_view name) -> std::optional<uint32_t> {
			const auto& registry = assets::AssetRegistry::Get();
			const uint32_t id = registry.getDefNameId(std::string(name));
			if (registry.getDefinitionById(id) != nullptr) {
				return id;
			}
			// The shipped behaviors name shipped definitions this benchmark does not register.
			const auto shipped = assets::testing::shippedDefinitionNames().find(name);
			return shipped != assets::testing::shippedDefinitionNames().end() ? std::optional<uint32_t>(shipped->second) : std::nullopt;
		};
		assets::EntryLoad entries = assets::loadEntries(sources);
		loaded->errors = std::move(entries.errors);
		if (!loaded->errors.empty()) {
			return loaded;
		}
		loaded->library = std::move(entries.library);
		ecs::ActionEntriesLoad actions = ecs::resolveActionEntries(loaded->library);
		loaded->errors = std::move(actions.errors);
		loaded->actions = std::move(actions.actions);
		loaded->wired = ecs::testing::WiredChains::of(loaded->library, loaded->actions, &ecs::testing::shippedThoughtTypes(), ecs::testing::shippedVocabulary());
		loaded->errors.insert(loaded->errors.end(), loaded->wired.errors.begin(), loaded->wired.errors.end());
		return loaded;
	}

	/// A hauler as he stands once he has lifted the first goods of a trip into storage.
	struct LoadedHauler {
		ecs::Task	   task;
		ecs::Inventory inventory;
	};

	/// What hauler `index` has at his feet, a raw material.
	int itemInHand(int index) {
		return 1 + (3 * (index % 4));
	}

	/// He holds goods of a trip into storage he hasn't chosen to end, with room for more of them. Bulky ones fill his arms: no
	/// other kind fits.
	bool isLoaded(const ecs::Task& task, const ecs::Inventory& inventory, const Stock& stock, int index) {
		const auto&		  registry = assets::AssetRegistry::Get();
		const std::string held = looseItem(stock, itemInHand(index));
		const auto*		  root = ecs::GoalTaskRegistry::Get().getGoal(task.chain.goal.rootGoalId);
		const float		  carriedKg = ecs::carriedCargoMassKg(inventory, registry);
		const uint32_t	  otherFits = ecs::pickupUnitsThatFit(inventory, registry, looseItem(stock, itemInHand(index) + 1), carriedKg);
		return root != nullptr && root->owner == ecs::GoalOwner::StorageGoalSystem &&
			   ecs::gathersFor(task, root->id, registry.getDefNameId(held)) &&
			   ecs::pickupUnitsThatFit(inventory, registry, held, carriedKg) > 0 && (ecs::handHeldQuantity(inventory, held) > 0) == stock.bulky &&
			   (otherFits == 0) == stock.bulky;
	}

	/// Two each of `stock`'s other kinds, raw materials all, join what `hauler` carries.
	void addOtherKinds(LoadedHauler& hauler, const Stock& stock, int index) {
		const ecs::ChainProgress& chain = hauler.task.chain;
		for (int kind = 0; kind < stock.otherKinds; ++kind) {
			const std::string  name = looseItem(stock, (itemInHand(index) + 1 + (3 * kind)) % kLooseItems);
			const uint32_t	   item = assets::AssetRegistry::Get().getDefNameId(name);
			const uint64_t	   instance = ecs::GoalTaskRegistry::Get().allocateClaimSeq();
			ecs::SuspendedWork record{
				.instanceId = instance,
				.claimSeq = instance,
				.rootGoalId = chain.goal.rootGoalId,
				.goalId = chain.goal.rootGoalId,
				.itemDefNameId = item,
				.stocks = true
			};
			record.claims.push(ecs::Claim::inbound(static_cast<uint64_t>(chain.destination.entity()), item, 2));
			record.claims.push(ecs::Claim::inFlight(chain.goal.rootGoalId, item, 2));
			hauler.task.load.push_back(record);
			ecs::addItem(hauler.inventory, name, 2);
		}
	}

	/// Two of his item at the feet of each of `haulers`, who know of nothing else until each has lifted them; each as he then
	/// stands, none if one didn't.
	std::vector<LoadedHauler> loadHaulers(
		ecs::World& world, ecs::AIDecisionSystem& ai, const std::vector<ecs::EntityID>& haulers, const std::vector<glm::vec2>& homes, const Stock& stock
	) {
		const auto carryableMask = static_cast<std::uint16_t>(1U << static_cast<std::size_t>(assets::CapabilityType::Carryable));
		std::vector<ecs::Memory>				 known;
		std::vector<std::optional<LoadedHauler>> loaded(haulers.size());
		for (std::size_t index = 0; index < haulers.size(); ++index) {
			const uint32_t		item = assets::AssetRegistry::Get().getDefNameId(looseItem(stock, itemInHand(static_cast<int>(index))));
			const ecs::EntityID pile = world.createEntity();
			ecs::setPosition(world, pile, kLanding + homes[index]);
			ecs::makeLoosePile(world, pile, item, kLanding + homes[index], 2);
			ecs::Memory& memory = *world.getComponent<ecs::Memory>(haulers[index]);
			known.push_back(memory);
			memory = ecs::Memory{};
			memory.rememberWorldEntity(kLanding + homes[index], item, carryableMask);
			ecs::requestDecision(*world.getComponent<ecs::Task>(haulers[index]));
		}
		constexpr int kMostFrames = 6000;
		for (int frame = 0; frame < kMostFrames && !std::ranges::all_of(loaded, [](const auto& each) { return each.has_value(); }); ++frame) {
			world.updateOnly(ai, kTickSeconds);
			for (std::size_t index = 0; index < haulers.size(); ++index) {
				ecs::Task& task = *world.getComponent<ecs::Task>(haulers[index]);
				if (!loaded[index].has_value() && task.state == ecs::TaskState::Moving) {
					ecs::setPosition(world, haulers[index], task.targetPosition);
					task.state = ecs::TaskState::Arrived;
				}
			}
			world.getSystem<ecs::ActionSystem>().update(kTickSeconds);
			for (std::size_t index = 0; index < haulers.size(); ++index) {
				const ecs::Task&	  task = *world.getComponent<ecs::Task>(haulers[index]);
				const ecs::Inventory& inventory = *world.getComponent<ecs::Inventory>(haulers[index]);
				if (!loaded[index].has_value() && task.chain.goodsTaken && isLoaded(task, inventory, stock, static_cast<int>(index))) {
					loaded[index] = LoadedHauler{.task = task, .inventory = inventory};
					addOtherKinds(*loaded[index], stock, static_cast<int>(index));
				}
			}
		}
		std::vector<LoadedHauler> all;
		for (std::size_t index = 0; index < haulers.size(); ++index) {
			*world.getComponent<ecs::Memory>(haulers[index]) = known[index];
			if (!loaded[index].has_value()) {
				return {};
			}
			all.push_back(*loaded[index]);
		}
		return all;
	}

	/// Everybody with work to his plant and into his cut, then the update they decide in as it starts; how many cut.
	std::ptrdiff_t beginCuts(ecs::World& world, ecs::AIDecisionSystem& ai, const std::vector<ecs::EntityID>& colonists) {
		for (const ecs::EntityID e : colonists) {
			ecs::Task& task = *world.getComponent<ecs::Task>(e);
			if (task.chain.entryKind == ecs::ChainEntryKind::Work) {
				ecs::setPosition(world, e, task.targetPosition);
				task.state = ecs::TaskState::Arrived;
			}
		}
		world.getSystem<ecs::ActionSystem>().update(kTickSeconds);
		world.updateOnly(ai, kTickSeconds);
		return std::ranges::count_if(colonists, [&](ecs::EntityID e) { return world.getComponent<ecs::Action>(e)->isActive(); });
	}

	/// A BenchChain of the colony at `home`, who remembers what is in `known`.
	ecs::EntityID addWorker(ecs::World& world, glm::vec2 home, const ecs::Memory& known) {
		const ecs::EntityID e = world.createEntity();
		ecs::setPosition(world, e, kLanding + home);
		world.addComponent<ecs::Velocity>(e, ecs::Velocity{{0.0F, 0.0F}});
		world.addComponent<ecs::MovementTarget>(e, ecs::MovementTarget{fromLanding(0.0F, 0.0F), 2.0F, false});
		world.addComponent<ecs::NeedsComponent>(e, ecs::testing::shippedNeeds());
		world.addComponent<ecs::Memory>(e, known);
		world.addComponent<ecs::Inventory>(e, ecs::Inventory::createForColonist());
		world.addComponent<ecs::Task>(e, ecs::Task{});
		world.addComponent<ecs::DecisionTrace>(e, ecs::DecisionTrace{});
		world.addComponent<ecs::SourceReachMemo>(e, ecs::SourceReachMemo{});
		world.addComponent<ecs::Colonist>(e, ecs::Colonist{"Worker"});
		ecs::joinColony(world, e);
		world.addComponent<ecs::AgentRadius>(e, ecs::AgentRadius{0.3F, 1.0F});
		world.addComponent<ecs::Appearance>(e, ecs::Appearance{kChainCreature, 1.0F, {1.0F, 1.0F, 1.0F, 1.0F}});
		world.addComponent<ecs::Action>(e, ecs::Action{});
		return e;
	}

	/// A hectare each with a crop, in rows of five, the first `away` metres north of the landing and the third `thirdAway`; told
	/// to `strips` and every strip cut.
	struct HectareFields {
		fields::FieldStore									store{fields::test::kRules};
		fields::WorkedGround								worked;
		std::map<ecs::EntityID, std::vector<ecs::TileGround>> ground;
		std::vector<ecs::EntityID>							entities;

		void place(ecs::World& world, int count, std::int64_t away, std::int64_t thirdAway) {
			constexpr std::int64_t kSideMm = 100'000;
			const world::Frame&	   frame = construction::test::landingFrame();
			const std::uint32_t	   crop = ecs::test::defineCrop(0.5F, 1.05F); // as wide as the shipped one
			for (int index = 0; index < count; ++index) {
				const std::int64_t			  x = (index % 5) * (kSideMm + 1000);
				const std::int64_t			  y = ((index == 2 ? thirdAway : away) * 1000) + (index / 5 * (kSideMm + 1000));
				const geometry::Ring		  outline{{x, y}, {x + kSideMm, y}, {x + kSideMm, y + kSideMm}, {x, y + kSideMm}};
				const fields::FieldStore::Added added = store.add(frame, outline, 0);
				const ecs::EntityID			  entity = world.createEntity();
				store.setEntity(added.id, entity);
				(void)store.setCrop(added.id, crop);
				ecs::GoalTask root;
				root.type = ecs::GoalType::Field;
				root.owner = ecs::GoalOwner::ConstructionGoalSystem;
				root.destinationEntity = entity;
				root.destinationPosition = frame.point(outline.front());
				root.status = ecs::GoalStatus::Blocked;
				ecs::GoalTaskRegistry::Get().createGoal(std::move(root));
				ground[entity] = {{.corners = frame.ring(outline), .known = true}};
				entities.push_back(entity);
			}
		}

		void draw(ecs::World& world, ecs::StripSystem& strips, int count, std::int64_t away, std::int64_t thirdAway) {
			place(world, count, away, thirdAway);
			strips.setFields(&store, &worked);
			strips.setGroundTaken([this](ecs::EntityID field) { return std::span<const ecs::TileGround>(ground[field]); });
			strips.setStripsCutPerUpdate(100'000);
			for (int update = 0; update < 10; ++update) {
				strips.update(0.0F);
			}
		}

		/// Each field's goal for its seed, as ConstructionSystem makes it.
		void wantSeed() const {
			auto&			goals = ecs::GoalTaskRegistry::Get();
			const uint32_t	seed = assets::AssetRegistry::Get().getDefNameId(ecs::test::kSeed);
			for (const ecs::EntityID field : entities) {
				const ecs::GoalTask& root = *goals.getGoalByDestination(field);
				ecs::GoalTask		 goal;
				goal.type = ecs::GoalType::Seed;
				goal.owner = ecs::GoalOwner::ConstructionGoalSystem;
				goal.destinationEntity = field;
				goal.destinationPosition = root.destinationPosition;
				goal.parentGoalId = root.id;
				goal.acceptedDefNameIds = {seed};
				goal.yieldDefNameId = seed;
				goal.status = ecs::GoalStatus::Available;
				goals.createGoal(std::move(goal));
			}
		}
	};

	/// Seed in storage for any number of hectares, out of everybody's way.
	void storeSeed(ecs::World& world) {
		ecs::test::seedStoreAt(world, kLanding + glm::vec2{0.0F, -200.0F}, 10'000'000);
	}

	// The work decision's colony, each colonist a BenchChain: resting, its recreation low, so every decision also offers a
	// need chain (its query over the trees) and a work option per harvest goal (a source query each); gathering, the
	// shipped work entries' options. `fieldsToSow` want seed, of which every tenth tree remembered is a wild plant's.
	void runWorkDecision(
		benchmark::State& state, BenchChains wiredChains, int craftStations = 0, const Stock& stock = {},
		const GroundToClear& ground = {}, bool timesTheCheck = false, int fieldsToSow = 0
	) {
		const std::optional<uint32_t> rawMinimum = stock.rawMinimum;
		const int colonistCount = static_cast<int>(state.range(0));
		const int treeCount		= static_cast<int>(state.range(1));
		registerWorkDefs();
		if (!ecs::loadShippedPriorityConfig()) {
			state.SkipWithError("priority-tuning.xml did not load");
			return;
		}
		const uint32_t treeId = assets::AssetRegistry::Get().getDefNameId(kTreeDef);
		const auto	   harvestableMask = static_cast<std::uint16_t>(1U << static_cast<std::size_t>(assets::CapabilityType::Harvestable));
		const std::unique_ptr<ChainLibrary> chains = loadChainLibrary(wiredChains);
		if (!chains->errors.empty()) {
			state.SkipWithError(chains->errors.front().c_str());
			return;
		}

		for (auto _ : state) {
			ecs::GoalTaskRegistry::Get().clear();
			HectareFields			hectares;
			ecs::World				world;
			ecs::AIDecisionSystem&	ai = world.registerSystem<ecs::AIDecisionSystem>(assets::AssetRegistry::Get(), assets::RecipeRegistry::Get());
			world.registerSystem<ecs::TimeSystem>(ecs::testPlanetClock());
			world.registerSystem<ecs::ActionSystem>(chains->actions);
			ecs::testing::wireChains(world, chains->library, chains->wired);
			// A craft or a build in want of wood outranks stocking, so nobody would be hauling.
			if (!stock.hauling) {
				wantWood(world);
			}
			craftAt(world, craftStations);
			if (fieldsToSow > 0) {
				hectares.draw(world, world.registerSystem<ecs::StripSystem>(), fieldsToSow, 5, 5);
				hectares.wantSeed();
			}
			const uint32_t cropId = assets::AssetRegistry::Get().getDefNameId(ecs::test::kCrop);

			// One memory of trees within 100 m of the colony, which every colonist holds. Memory keys a
			// tree by its decimeter cell, so a draw landing in a known tree's cell is drawn again.
			ecs::Memory	  trees;
			std::uint32_t seed = 37;
			const auto	  unit = [&seed] {
				   seed = hashU32(seed + 0x9e3779b9U);
				   return static_cast<float>(seed & 0xFFFFFFU) / static_cast<float>(0xFFFFFFU);
			};
			for (int draws = 0; trees.worldEntityCount() < static_cast<std::size_t>(treeCount) && draws < 2 * treeCount; ++draws) {
				const float x = (unit() - 0.5F) * 200.0F;
				const float y = (unit() - 0.5F) * 200.0F;
				const uint32_t plant = fieldsToSow > 0 && draws % 10 == 0 ? cropId : treeId;
				trees.rememberWorldEntity(kLanding + glm::vec2{x, y}, plant, harvestableMask);
			}
			if (trees.worldEntityCount() != static_cast<std::size_t>(treeCount)) {
				state.SkipWithError("could not place every tree in its own memory cell");
				break;
			}
			if (stock.boxes > 0) {
				stockAt(world, stock, trees);
			}
			ecs::MarkRegistry marks;
			if (ground.squareMeters > 0.0F) {
				overgrow(world, ground, chains->library, trees, marks);
			}

			std::vector<ecs::EntityID> colonists;
			std::vector<glm::vec2>	   homes;
			for (int c = 0; c < colonistCount; ++c) {
				const glm::vec2		home{static_cast<float>(c) * 2.0F, 0.0F};
				const ecs::EntityID e = addWorker(world, home, trees);
				if (wiredChains == BenchChains::RestingAndCutting) {
					world.getComponent<ecs::NeedsComponent>(e)->get("recreation").value = 20.0F;
				}
				colonists.push_back(e);
				homes.push_back(home);
			}
			if (rawMinimum.has_value()) {
				for (std::size_t c = 0; c < colonists.size() && !stock.hauling; c += 2) {
					ecs::setWorkPriority(world, chains->library.workRows, colonists[c], chains->library.findWorkRow("hauling"), ecs::kWorkForbidden);
				}
				// Polled again now that somebody knows what can be cut and what the boxes hold.
				const auto container = static_cast<std::uint16_t>(1U << static_cast<std::size_t>(assets::CapabilityType::Storage));
				for (auto [box, rules, at] : world.view<ecs::StorageConfiguration, ecs::Location>()) {
					for (const ecs::EntityID e : colonists) {
						world.getComponent<ecs::Memory>(e)->rememberWorldEntity(
							at.point, assets::AssetRegistry::Get().getDefNameId(kStorageContainerDef), container
						);
					}
				}
				for (std::uint32_t update = 0; update < ecs::StorageGoalSystem::kPassUpdates; ++update) {
					world.getSystem<ecs::StorageGoalSystem>().update(kTickSeconds);
				}
				if (ecs::GoalTaskRegistry::Get().goalCount(ecs::GoalType::Harvest) <= (stock.hauling ? 0U : 3U) && *rawMinimum > 0) {
					state.SkipWithError("no box asks for a cut toward its category's minimum");
					break;
				}
			}

			const std::vector<LoadedHauler> haulers = stock.hauling ? loadHaulers(world, ai, colonists, homes, stock) : std::vector<LoadedHauler>{};
			if (stock.hauling && haulers.empty()) {
				state.SkipWithError("a hauler never lifted the first goods of a trip into storage");
				break;
			}

			// One update deciding every colonist, its time in us; nullopt if one did not decide, or is no loaded hauler where all
			// should be.
			const auto decide = [&]() -> std::optional<double> {
				for (std::size_t c = 0; c < haulers.size(); ++c) {
					ecs::Task& task = *world.getComponent<ecs::Task>(colonists[c]);
					task = haulers[c].task;
					ecs::Inventory& inventory = *world.getComponent<ecs::Inventory>(colonists[c]);
					inventory = haulers[c].inventory;
					*world.getComponent<ecs::Action>(colonists[c]) = ecs::Action{};
					if (!isLoaded(task, inventory, stock, static_cast<int>(c))) {
						return std::nullopt;
					}
				}
				for (std::size_t c = 0; c < colonists.size(); ++c) {
					ecs::setPosition(world, colonists[c], kLanding + homes[c]);
					ecs::requestDecision(*world.getComponent<ecs::Task>(colonists[c]));
				}
				const Clock::time_point start = Clock::now();
				world.updateOnly(ai, kTickSeconds);
				const double us = std::chrono::duration<double, std::micro>(Clock::now() - start).count();
				for (const ecs::EntityID e : colonists) {
					if (world.getComponent<ecs::Task>(e)->decisionAskedFor.has_value()) {
						return std::nullopt;
					}
				}
				return us;
			};

			if (timesTheCheck) {
				const bool			 decided = decide().has_value();
				const std::ptrdiff_t cutting = beginCuts(world, ai, colonists);
				if (!decided || cutting == 0) {
					state.SkipWithError("nobody began a cut");
					break;
				}
				state.counters["cutting"] = static_cast<double>(cutting);
				ai.resetDecisionCounts();
				constexpr int		kUpdates = 1000;
				std::vector<double> updateUs;
				updateUs.reserve(kUpdates);
				for (int update = 0; update < kUpdates; ++update) {
					const Clock::time_point start = Clock::now();
					world.updateOnly(ai, 0.0F); // no time passes, so no look comes due
					updateUs.push_back(std::chrono::duration<double, std::micro>(Clock::now() - start).count());
				}
				if (ai.decisionCounts().total(ecs::MoverKind::Colonist).made != 0) {
					state.SkipWithError("somebody decided in an update that was to check alone");
					break;
				}
				state.counters["updateMeanUs"] = meanOf(updateUs);
				state.counters["updateP99Us"] = atPercentile(updateUs, 0.99);
				state.counters["perColonistMeanUs"] = meanOf(updateUs) / static_cast<double>(colonistCount);
				continue;
			}

			constexpr int kWarmup	 = 3;
			const int	  timedUpdates = stock.scatteredPiles > 0 ? 10 : 200; // a colony that size takes hundreds of milliseconds an update
			bool		  allDecided = true;
			for (int i = 0; i < kWarmup && allDecided; ++i) {
				allDecided = decide().has_value();
			}
			std::vector<double> updateUs;
			updateUs.reserve(timedUpdates);
#ifdef DEVELOPMENT_BUILD
			const uint64_t queriesBefore = chains->wired.evaluator->evaluations;
			const uint64_t walksBefore = chains->wired.evaluator->memoryWalks;
#endif
			for (int i = 0; i < timedUpdates && allDecided; ++i) {
				const std::optional<double> us = decide();
				allDecided					   = us.has_value();
				updateUs.push_back(us.value_or(0.0));
			}
			if (!allDecided) {
				state.SkipWithError("a timed update did not re-decide every colonist, or found a hauler without his load");
				break;
			}

			const auto& options	 = world.getComponent<ecs::DecisionTrace>(colonists.front())->options;
			double		optionsAll = 0.0;
			double		markOptions = 0.0;
			double		carryOffs = 0.0;
			double		seedOptions = 0.0;
			bool		allOfferedSeed = true;
			bool		allOffered = true;
			for (const ecs::EntityID e : colonists) {
				const auto& his = world.getComponent<ecs::DecisionTrace>(e)->options;
				optionsAll += static_cast<double>(his.size());
				const auto ofMarks = std::ranges::count_if(his, [](const ecs::EvaluatedOption& option) {
					const ecs::GoalTask* goal = ecs::GoalTaskRegistry::Get().getGoal(option.chainGoalId);
					return goal != nullptr && goal->type == ecs::GoalType::Marked;
				});
				markOptions += static_cast<double>(ofMarks);
				carryOffs += static_cast<double>(std::ranges::count_if(his, [&](const ecs::EvaluatedOption& option) {
					const ecs::GoalTask* goal = ecs::GoalTaskRegistry::Get().getGoal(option.chainGoalId);
					return goal != nullptr && goal->marked.has_value() && goal->marked->kind == chains->library.findMark("carry_off");
				}));
				allOffered = allOffered && ofMarks > 0;
				const auto ofSeed = std::ranges::count_if(his, [](const ecs::EvaluatedOption& option) {
					const ecs::GoalTask* goal = ecs::GoalTaskRegistry::Get().getGoal(option.chainGoalId);
					return goal != nullptr && goal->type == ecs::GoalType::Seed;
				});
				seedOptions += static_cast<double>(ofSeed);
				allOfferedSeed = allOfferedSeed && ofSeed > 0;
			}
			if (ground.squareMeters > 0.0F) {
				if ((ground.marksOf == MarksOf::Nobody) != marks.empty() || (!marks.empty() && !allOffered)) {
					state.SkipWithError("the ground's marks are missing, or a colonist was offered none");
					break;
				}
				state.counters["marks"] = static_cast<double>(marks.size());
				state.counters["markOptionsMeanPerCol"] = markOptions / static_cast<double>(colonistCount);
				state.counters["carryOffOptionsMeanPerCol"] = carryOffs / static_cast<double>(colonistCount);
			}
			if (fieldsToSow > 0) {
				if (!allOfferedSeed) {
					state.SkipWithError("a colonist was offered no seed to gather");
					break;
				}
				state.counters["seedOptionsMeanPerCol"] = seedOptions / static_cast<double>(colonistCount);
			}
			if (optionsAll == 0.0) {
				state.SkipWithError("the library offered no chain option, so nothing of chains was timed");
				break;
			}
#ifdef DEVELOPMENT_BUILD
			// Per colonist decision: the queries asked, and the remembered definitions walked for them (the candidate memo
			// walks each once a decision, however many queries read it).
			const double decisions = static_cast<double>(timedUpdates) * static_cast<double>(colonistCount);
			state.counters["queriesPerDecision"] = static_cast<double>(chains->wired.evaluator->evaluations - queriesBefore) / decisions;
			state.counters["walksPerDecision"] = static_cast<double>(chains->wired.evaluator->memoryWalks - walksBefore) / decisions;
#endif
			state.counters["colonists"]			 = colonistCount;
			state.counters["trees"]				 = treeCount;
			state.counters["updateMeanUs"]		 = meanOf(updateUs);
			state.counters["updateP99Us"]		 = atPercentile(updateUs, 0.99);
			state.counters["updateMaxUs"]		 = atPercentile(updateUs, 1.0);
			state.counters["perColonistMeanUs"] = meanOf(updateUs) / static_cast<double>(colonistCount);
			state.counters["options"]			 = static_cast<double>(options.size());
			state.counters["optionsMeanPerCol"] = optionsAll / static_cast<double>(colonistCount);
		}
		ecs::GoalTaskRegistry::Get().clear();
	}

	void BM_ChainWorkDecision(benchmark::State& state) {
		runWorkDecision(state, BenchChains::RestingAndCutting);
	}

	void BM_ChainGatheringDecision(benchmark::State& state) {
		runWorkDecision(state, BenchChains::Gathering);
	}

	// The gathering's colony with eight more stations, half of whose crafts are offered and half waiting on materials.
	void BM_CraftDecision(benchmark::State& state) {
		runWorkDecision(state, BenchChains::Gathering, 8);
	}

	void BM_HeldWorkCheck(benchmark::State& state) {
		runWorkDecision(state, BenchChains::Gathering, 0, {}, {}, /*timesTheCheck=*/true);
	}

	void BM_StorageGatheringDecision(benchmark::State& state) {
		runWorkDecision(state, BenchChains::Gathering, 0, {.boxes = static_cast<int>(state.range(2))});
	}

	void BM_CategoryMinimumDecision(benchmark::State& state) {
		runWorkDecision(
			state, BenchChains::Gathering, 0, {.boxes = static_cast<int>(state.range(2)), .rawMinimum = static_cast<uint32_t>(state.range(3))}
		);
	}

	void BM_LoadedHaulerDecision(benchmark::State& state) {
		runWorkDecision(
			state, BenchChains::Gathering, 0,
			{.boxes = static_cast<int>(state.range(2)), .rawMinimum = 40U, .minimumEvery = 3, .bulky = state.range(3) != 0, .hauling = true, .otherKinds = static_cast<int>(state.range(4))}
		);
	}

	void BM_ColonyHaulersDecision(benchmark::State& state) {
		runWorkDecision(
			state, BenchChains::Gathering, 0,
			{.boxes = static_cast<int>(state.range(2)), .rawMinimum = 40U, .hauling = true, .otherKinds = static_cast<int>(state.range(4)), .scatteredPiles = static_cast<int>(state.range(3))}
		);
	}

	void BM_FieldMarksDecision(benchmark::State& state) {
		runWorkDecision(
			state, BenchChains::Gathering, 0, {},
			{.squareMeters = static_cast<float>(state.range(2)), .marksOf = static_cast<MarksOf>(state.range(3))}
		);
	}

	void BM_FieldSeedDecision(benchmark::State& state) {
		const ecs::testing::QuietLogs quiet;
		runWorkDecision(state, BenchChains::Gathering, 0, {}, {}, /*timesTheCheck=*/false, static_cast<int>(state.range(2)));
	}

	enum class Tiller : std::uint8_t { Idle, Holding, CutOff, CutOffButForOne };

	void BM_FieldStripsDecision(benchmark::State& state) {
		const int	 colonistCount = static_cast<int>(state.range(0));
		const int	 fieldCount = static_cast<int>(state.range(1));
		const Tiller tiller = static_cast<Tiller>(state.range(2));
		registerWorkDefs();
		if (!ecs::loadShippedPriorityConfig()) {
			state.SkipWithError("priority-tuning.xml did not load");
			return;
		}
		const std::unique_ptr<ChainLibrary> chains = loadChainLibrary(BenchChains::Tilling);
		if (!chains->errors.empty()) {
			state.SkipWithError(chains->errors.front().c_str());
			return;
		}
		for (auto _ : state) {
			ecs::GoalTaskRegistry::Get().clear();
			ecs::EmptyPlacement				placement;
			construction::ConstructionWorld construction;
			HectareFields					hectares;
			ecs::World						world;
			ecs::AIDecisionSystem& ai = world.registerSystem<ecs::AIDecisionSystem>(assets::AssetRegistry::Get(), assets::RecipeRegistry::Get());
			world.registerSystem<ecs::TimeSystem>(ecs::testPlanetClock());
			world.registerSystem<ecs::ActionSystem>(chains->actions);
			ecs::testing::wireChains(world, chains->library, chains->wired);
			ecs::StripSystem& strips = world.registerSystem<ecs::StripSystem>();
			const bool		  isOnMesh = tiller == Tiller::CutOff || tiller == Tiller::CutOffButForOne;
			storeSeed(world);
			hectares.draw(world, strips, fieldCount, isOnMesh ? 150 : 5, tiller == Tiller::CutOff ? 150 : 5);
			std::size_t open = 0;
			for (const ecs::EntityID field : hectares.entities) {
				open += strips.openStrips(field).size();
			}
			if (open != static_cast<std::size_t>(fieldCount) * 1000U) {
				state.SkipWithError("a field has strips that aren't open");
				break;
			}

			std::vector<ecs::EntityID> colonists;
			for (int c = 0; c < colonistCount; ++c) {
				colonists.push_back(addWorker(world, {230.0F + (static_cast<float>(c) * 2.0F), 0.0F}, ecs::Memory{}));
			}
			if (isOnMesh) {
				ecs::NavigationSystem& nav = world.registerSystem<ecs::NavigationSystem>();
				nav.setGround(ecs::testing::openLand());
				nav.setPlacementData(&placement.executor);
				nav.setConstructionWorld(&construction);
				ai.setNavigationSystem(&nav);
				nav.finishPendingBuilds();
			}

			const auto stripsHeld = [&] {
				return std::ranges::count_if(colonists, [&](ecs::EntityID e) {
					const ecs::ChainProgress& chain = world.getComponent<ecs::Task>(e)->chain;
					return chain.active() && std::holds_alternative<fields::StripKey>(chain.source.identity);
				});
			};
			const std::ptrdiff_t heldExpected = tiller == Tiller::CutOff || fieldCount == 0 ? 0 : colonistCount;
			// One update deciding every colonist, its time in us; nullopt if one did not decide, or holds what he shouldn't.
			const auto decide = [&]() -> std::optional<double> {
				for (const ecs::EntityID e : colonists) {
					ecs::Task& task = *world.getComponent<ecs::Task>(e);
					if (tiller != Tiller::Holding) {
						task = ecs::Task{};
					}
					ecs::requestDecision(task);
				}
				ai.resetDecisionCounts();
				const Clock::time_point start = Clock::now();
				world.updateOnly(strips, kTickSeconds);
				world.updateOnly(ai, kTickSeconds);
				const double us = std::chrono::duration<double, std::micro>(Clock::now() - start).count();
				const bool	 allDecided = ai.decisionCounts().total(ecs::MoverKind::Colonist).made == static_cast<std::uint64_t>(colonistCount);
				return allDecided && stripsHeld() == heldExpected ? std::optional(us) : std::nullopt;
			};

			const auto isSettled = [&strips] {
				bool isAwaited = false;
				strips.visitFields([&isAwaited](ecs::EntityID, const ecs::OpenStrips& ofField) {
					isAwaited = isAwaited || ofField.isAwaited();
				});
				return !isAwaited;
			};

			constexpr int				kUpdates = 400;
			const std::optional<double> first = decide();
			int							toSettle = isSettled() ? 1 : 0; // 0 until they have
			std::vector<double>			updateUs;
			updateUs.reserve(kUpdates);
			bool allWell = first.has_value();
			for (int update = 0; update < kUpdates && allWell; ++update) {
				const std::optional<double> us = decide();
				allWell = us.has_value();
				updateUs.push_back(us.value_or(0.0));
				if (toSettle == 0 && isSettled()) {
					toSettle = update + 2;
				}
			}
			if (toSettle == 0) {
				state.SkipWithError("the fields nobody can get to were never looked over");
				break;
			}
			if (!allWell) {
				state.SkipWithError("a colonist didn't decide, or holds a strip he shouldn't or none where he should");
				break;
			}
			state.counters["open"] = static_cast<double>(open);
			state.counters["firstUpdateUs"] = *first;
			state.counters["dearestUpdateUs"] = std::max(*first, std::ranges::max(updateUs));
			state.counters["updatesToSettle"] = toSettle;
			state.counters["updateMeanUs"] = meanOf(updateUs);
			state.counters["updateP99Us"] = atPercentile(updateUs, 0.99);
			state.counters["perColonistMeanUs"] = meanOf(updateUs) / static_cast<double>(colonistCount);
		}
		ecs::GoalTaskRegistry::Get().clear();
	}

	constexpr const char* kGrassDef = "BenchGrass";
	constexpr const char* kTrunkDef = "BenchTrunk";

	/// Grass 0.7 m apart over `fieldCount` of HectareFields' fields, 5 m from the landing, a tree to every 100 square metres in
	/// the eighth strip across of each ten, and nothing anywhere else.
	void growOnFields(assets::PlacementExecutor& executor, int fieldCount) {
		assets::AssetDefinition grass;
		grass.defName = kGrassDef;
		grass.role = assets::AssetRole::Groundcover;
		assets::AssetRegistry::Get().registerTestDefinition(std::move(grass));
		assets::AssetDefinition trunk;
		trunk.defName = kTrunkDef;
		trunk.setCollisionAllClasses({.type = assets::CollisionShapeType::Rect, .halfExtentsMeters = {0.2F, 0.2F}});
		assets::AssetRegistry::Get().registerTestDefinition(std::move(trunk));
		constexpr float								   kApart = 0.7F;
		std::vector<assets::AsyncChunkPlacementResult> chunks;

		const auto put = [&chunks](const char* defName, float x, float y) {
			const world::WorldPoint at = fromLanding(x, y);
			auto					chunk = std::ranges::find(chunks, at.chunk(), &assets::AsyncChunkPlacementResult::coord);
			if (chunk == chunks.end()) {
				chunk = chunks.emplace(chunks.end());
				chunk->coord = at.chunk();
			}
			chunk->spatialIndex.insert({.defName = defName, .offset = assets::ChunkOffset::of(at)});
		};
		for (float y = 5.3F; y < 105.0F; y += kApart) {
			for (float x = 0.3F; x < static_cast<float>(fieldCount) * 101.0F; x += kApart) {
				put(kGrassDef, x, y);
			}
		}
		for (int tree = 0; tree < fieldCount * 100; ++tree) {
			const float x = (static_cast<float>(tree / 100) * 101.0F) + (static_cast<float>(tree % 10) * 10.0F) + 5.25F;
			put(kTrunkDef, x, 12.5F + (static_cast<float>(tree / 10 % 10) * 10.0F));
		}
		for (assets::AsyncChunkPlacementResult& chunk : chunks) {
			executor.storeChunkResult(std::move(chunk));
		}
		ecs::placeNothingElsewhere(executor);
	}

	/// Twenty rooms 5 m square, 3 m behind where the tillers begin. False when a wall isn't taken.
	bool buildRooms(construction::ConstructionWorld& construction) {
		constexpr std::int64_t kSideMm = 5000;
		for (std::int64_t room = 0; room < 20; ++room) {
			const std::int64_t	 x = (room * 25'000) + 2500;
			const geometry::Ring corners{{x, -3000 - kSideMm}, {x + kSideMm, -3000 - kSideMm}, {x + kSideMm, -3000}, {x, -3000}};
			for (std::size_t corner = 0; corner < corners.size(); ++corner) {
				const construction::SegmentCommitResult wall = construction.commitSegment(
					construction::test::landingFrame(),
					corners[corner],
					corners[(corner + 1) % corners.size()],
					"Wood",
					"Standard",
					construction::kInvalidFoundation,
					construction.version()
				);
				if (!wall.ok()) {
					return false;
				}
				for (const construction::SegmentId segment : wall.createdSegments) {
					construction.setSegmentState(segment, construction::FoundationState::Built);
				}
			}
		}
		return true;
	}

	enum class FieldWork : std::uint8_t { Till, Sow, Reap };
	enum class AtOnce : std::uint8_t { Nothing, Stop, EnterHalfMetre };

	void BM_Tilling(benchmark::State& state) {
		const ecs::testing::QuietLogs quiet;
		constexpr int kColonists = 20;
		constexpr int kFields = 5;
		constexpr int kMostUpdates = 2000;
		const auto	  atOnce = static_cast<AtOnce>(state.range(0));
		const auto					  work = static_cast<FieldWork>(state.range(1));
		registerWorkDefs();
		auto& materials = assets::ConstructionRegistry::Get();
		materials.clear();
		if (!materials.load((test_support::repoRoot() / "assets" / "config" / "construction").string())) {
			state.SkipWithError("the construction config did not load");
			return;
		}
		if (!ecs::loadShippedPriorityConfig()) {
			state.SkipWithError("priority-tuning.xml did not load");
			return;
		}
		const std::unique_ptr<ChainLibrary> chains =
			work == FieldWork::Sow	  ? loadChainLibrary(BenchChains::Sowing)
			: work == FieldWork::Reap ? loadChainLibrary(BenchChains::Reaping)
									  : loadChainLibrary(BenchChains::Tilling, atOnce == AtOnce::EnterHalfMetre ? "2" : "36");
		if (!chains->errors.empty()) {
			state.SkipWithError(chains->errors.front().c_str());
			return;
		}
		for (auto _ : state) {
			ecs::GoalTaskRegistry::Get().clear();
			assets::PlacementExecutor placement{assets::AssetRegistry::Get()};
			growOnFields(placement, kFields);
			construction::ConstructionWorld construction;
			if (atOnce == AtOnce::Nothing && !buildRooms(construction)) {
				state.SkipWithError("a wall wasn't taken");
				break;
			}
			HectareFields					hectares;
			ecs::World						world;
			world.registerSystem<ecs::TimeSystem>(ecs::testPlanetClock());
			world.registerSystem<ecs::MarkSystem>().setPlacementData(&placement);
			ecs::AIDecisionSystem& ai = world.registerSystem<ecs::AIDecisionSystem>(assets::AssetRegistry::Get(), assets::RecipeRegistry::Get());
			world.registerSystem<ecs::MovementSystem>();
			world.registerSystem<ecs::PhysicsSystem>();
			world.registerSystem<ecs::ActionSystem>(chains->actions);
			ecs::testing::wireChains(world, chains->library, chains->wired);
			ecs::StripSystem& strips = world.registerSystem<ecs::StripSystem>();
			storeSeed(world);
			hectares.place(world, kFields, 5, 5);
			if (work != FieldWork::Till) {
				world.registerSystem<ecs::WeatherSystem>(ecs::test::planetAt(120, 0));
				auto& crops = world.registerSystem<ecs::CropSystem>();
				crops.setFields(&hectares.store, &hectares.worked);
				for (const fields::Field& field : hectares.store.all()) {
					const fields::RowAxes					   drawn{.frame = field.frame, .origin = {}, .rowMillidegrees = 0};
					const std::vector<geometry::RegionPolygon> whole{fields::movedToRows(drawn, fields::axesOf(field), field.ring).value()};
					hectares.worked.join(fields::axesOf(field), whole);
					if (work == FieldWork::Reap) {
						crops.setGrowth(crops.sow(field, whole), {.degreeDays = static_cast<double>(ecs::test::kRipeDegreeDays)});
					}
				}
			}
			strips.setFields(&hectares.store, &hectares.worked);
			ecs::ConstructionSystem& clearing = world.registerSystem<ecs::ConstructionSystem>();
			clearing.setConstructionWorld(&construction);
			clearing.setFields(&hectares.store);
			clearing.setPlacementData(&placement, ecs::testing::openLand());
			strips.setGroundTaken([&clearing](ecs::EntityID field) { return clearing.groundTaken(field); });
			// No setIsClear: the trunks are there to be tilled round, as those just off a field are, and would hold it up.
			std::size_t looks = 0;
			strips.setTakenNow([&](ecs::EntityID field, const world::PointRing& about) {
				++looks;
				return clearing.takenNow(field, about);
			});
			strips.setTurnUnder([&](const world::PointRing& about, const auto& isWorked) { clearing.turnUnder(about, isWorked); });

			for (int pile = 0; pile < 1000; ++pile) {
				const ecs::EntityID		e = world.createEntity();
				const world::WorldPoint at = fromLanding(static_cast<float>(pile % 50) * 3.0F, -40.0F - static_cast<float>(pile / 50) * 3.0F);
				ecs::setPosition(world, e, at);
				world.addComponent<ecs::Appearance>(e, ecs::Appearance{kWoodDef});
				ecs::makeLoosePile(world, e, assets::AssetRegistry::Get().getDefNameId(kWoodDef), at, 5);
			}
			// The fields are looked over and cut before anybody comes.
			strips.setStripsCutPerUpdate(100'000);
			const fields::StripWork cutFor = work == FieldWork::Till  ? fields::StripWork::Till
											 : work == FieldWork::Sow ? fields::StripWork::Sow
																	  : fields::StripWork::Reap;
			const auto				isCut = [&] {
				 return std::ranges::all_of(hectares.entities, [&](ecs::EntityID field) {
					// 95 of 1.05 m across a hectare are whole, and what is left at its edge is narrower.
					 return strips.openStrips(field, cutFor).size() >= (work == FieldWork::Till ? 1000U : 950U);
				});
			};
			for (int update = 0; update < kMostUpdates && !isCut(); ++update) {
				world.update(kTickSeconds);
			}
			if (!isCut()) {
				state.SkipWithError("a field has strips that aren't open");
				break;
			}
			strips.setStripsCutPerUpdate(ecs::StripSystem::kStripsCutPerUpdate);

			std::vector<ecs::EntityID> colonists;
			for (int c = 0; c < kColonists; ++c) {
				const float x = (static_cast<float>(c) * 25.0F) + 5.0F;
				ecs::Memory known;
				if (work == FieldWork::Sow) {
					const world::WorldPoint at = fromLanding(x + 5.0F, 0.0F);
					const ecs::EntityID		container = ecs::test::seedStoreAt(world, at, 10'000);
					world.addComponent<ecs::Appearance>(container, ecs::Appearance{kStorageContainerDef});
					known.rememberWorldEntity(
						at,
						assets::AssetRegistry::Get().getDefNameId(kStorageContainerDef),
						static_cast<std::uint16_t>(1U << static_cast<std::size_t>(assets::CapabilityType::Storage))
					);
				}
				colonists.push_back(addWorker(world, {x, 0.0F}, known));
			}
			ecs::NavigationSystem& nav = world.registerSystem<ecs::NavigationSystem>();
			nav.setGround(ecs::testing::openLand());
			nav.setPlacementData(&placement);
			nav.setConstructionWorld(&construction);
			ai.setNavigationSystem(&nav);
			nav.finishPendingBuilds();

			const auto stretchOf = [&](ecs::EntityID e) -> const fields::Stretch* {
				const ecs::WorkedStrip* till = world.getComponent<ecs::Action>(e)->workedStrip();
				return till != nullptr && till->isAtStart ? strips.stretchOf(e, till->strip) : nullptr;
			};
			const auto isAtHisWork = [&](ecs::EntityID e) {
				const ecs::WorkedStrip* till = world.getComponent<ecs::Action>(e)->workedStrip();
				return stretchOf(e) != nullptr && ecs::metersApart(ecs::placeOf(world, e), till->stand) < 0.05F;
			};
			const auto getToWork = [&] {
				for (int update = 0; update < kMostUpdates; ++update) {
					if (std::ranges::all_of(colonists, isAtHisWork)) {
						return true;
					}
					world.update(kTickSeconds);
				}
				return false;
			};
			// Brings each one's work to just short of the end of his strip, or of the half metre he is on.
			const auto bringToTheEdge = [&] {
				constexpr double kShortMm = 0.05;
				for (const ecs::EntityID e : colonists) {
					const fields::Stretch& stretch = *stretchOf(e);
					const auto			   length = static_cast<double>(std::abs(stretch.to - stretch.from));
					double				   left = length - stretch.workedMm;
					if (atOnce == AtOnce::EnterHalfMetre) {
						constexpr auto kHalfMetre = static_cast<double>(fields::kHalfMetreMm);
						const double   way = stretch.to < stretch.from ? -1.0 : 1.0;
						const double   place = static_cast<double>(stretch.from) + (way * stretch.workedMm);
						const double   next = way > 0.0 ? (std::floor(place / kHalfMetre) + 1.0) * kHalfMetre
														: (std::ceil(place / kHalfMetre) - 1.0) * kHalfMetre;
						left = std::min(left, std::abs(next - place));
					}
					(void)strips.moveOn(e, stretch.strip, std::max(left - kShortMm, 0.0));
				}
			};

			const int			rounds = atOnce == AtOnce::Nothing ? 1 : atOnce == AtOnce::Stop ? 5 : 10;
			const int			updates = atOnce == AtOnce::Nothing ? 600 : atOnce == AtOnce::Stop ? 61 : 1;
			std::vector<double> updateUs;
			const char*			problem = nullptr;
			for (int round = 0; round < rounds && problem == nullptr; ++round) {
				if (!getToWork()) {
					problem = "somebody doesn't get to his work";
					break;
				}
				if (atOnce != AtOnce::Nothing) {
					bringToTheEdge();
				}
				looks = 0;
				for (int update = 0; update < updates; ++update) {
					const Clock::time_point start = Clock::now();
					world.update(kTickSeconds);
					updateUs.push_back(std::chrono::duration<double, std::micro>(Clock::now() - start).count());
				}
				if (atOnce == AtOnce::EnterHalfMetre && looks != colonists.size()) {
					problem = "they didn't all come to a half metre at once";
				}
			}
			if (problem != nullptr) {
				state.SkipWithError(problem);
				break;
			}
			state.counters["dearestUpdateUs"] = std::ranges::max(updateUs);
			state.counters["updateMeanUs"] = meanOf(updateUs);
			state.counters["updateP99Us"] = atPercentile(updateUs, 0.99);
		}
		materials.clear();
		ecs::GoalTaskRegistry::Get().clear();
	}

} // namespace

BENCHMARK(BM_ClaimIndexRebuild)->Iterations(1)->Unit(benchmark::kMillisecond);
BENCHMARK(BM_ChainWorkDecision)
	->ArgsProduct({{1, 8}, {100, 1000, 5000}})
	->Iterations(1)
	->Unit(benchmark::kMillisecond);
BENCHMARK(BM_ChainGatheringDecision)
	->ArgsProduct({{1, 8}, {100, 1000, 5000}})
	->Iterations(1)
	->Unit(benchmark::kMillisecond);
BENCHMARK(BM_CraftDecision)->Args({8, 1000})->Iterations(1)->Unit(benchmark::kMillisecond);
BENCHMARK(BM_HeldWorkCheck)->Args({8, 1000})->Args({50, 1000})->Iterations(1)->Unit(benchmark::kMillisecond);
BENCHMARK(BM_StorageGatheringDecision)->Args({8, 1000, 6})->Iterations(1)->Unit(benchmark::kMillisecond);
BENCHMARK(BM_CategoryMinimumDecision)->Args({8, 1000, 50, 0})->Args({8, 1000, 50, 40})->Iterations(1)->Unit(benchmark::kMillisecond);
BENCHMARK(BM_LoadedHaulerDecision)
	->Args({8, 1000, 50, 0, 0})
	->Args({8, 1000, 50, 1, 0})
	->Args({8, 1000, 50, 0, 1})
	->Args({8, 1000, 50, 0, 2})
	->Iterations(1)->Unit(benchmark::kMillisecond);
BENCHMARK(BM_ColonyHaulersDecision)->Args({10, 1000, 60, 2000, 3})->Iterations(1)->Unit(benchmark::kMillisecond);
BENCHMARK(BM_FieldMarksDecision)
	->ArgsProduct({{10}, {1000}, {600, 5000}, {0, 1, 2}})
	->ArgNames({"colonists", "trees", "squareMeters", "marksOf"})
	->Iterations(1)
	->Unit(benchmark::kMillisecond);
BENCHMARK(BM_FieldSeedDecision)
	->Args({20, 1000, 0})
	->Args({20, 1000, 10})
	->ArgNames({"colonists", "trees", "fields"})
	->Iterations(1)
	->Unit(benchmark::kMillisecond);
BENCHMARK(BM_FieldStripsDecision)
	->Args({20, 0, 0})
	->Args({20, 10, 0})
	->Args({20, 10, 1})
	->Args({20, 10, 2})
	->Args({20, 10, 3})
	->ArgNames({"colonists", "fields", "tiller"})
	->Iterations(1)
	->Unit(benchmark::kMillisecond);
BENCHMARK(BM_Tilling)
	->Args({0, 0})
	->Args({1, 0})
	->Args({2, 0})
	->Args({0, 1})
	->Args({1, 1})
	->Args({0, 2})
	->Args({1, 2})
	->ArgNames({"atOnce", "work"})
	->Iterations(1)
	->Unit(benchmark::kMillisecond);
