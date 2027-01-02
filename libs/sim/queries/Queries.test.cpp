// Query evaluation (/docs/technical/queries-and-chains.md, Queries): each source, each row, both picks, the
// walk's horizon and the alternates that widen it, fallback rows, claims, the wait and everything that ends it,
// the Reserved row, meals sized per item, work gates, the kept target, the cost at 10,000 remembered things, no
// allocation once warm, determinism, and the nearest sources over a large memory. Entries are read by the
// real loader (QueryEntries.test.h). No nav system is wired here, so everything is reachable and every place
// walkable; the relief query against the toilet finder on real terrain, and the wait's component and epoch
// stamps, are in AIDecisionSystem.test.cpp.

#include "QueryEntries.test.h"
#include "QueryEvaluator.h"

#include <ecs/EntityPosition.h>
#include <ecs/AnimalKeys.test.h>
#include <ecs/PlaceKeys.test.h>
#include <conditions/ConditionVocabulary.h>
#include <conditions/RowConditions.h>
#include <ecs/ClaimIndex.h>
#include <ecs/ColliderEntityIndex.h>
#include <ecs/ColonistRules.h>
#include <ecs/ColonyMembership.h>
#include <ecs/CutWork.h>
#include <ecs/LoosePileIndex.h>
#include <ecs/OpenStrips.h>
#include <ecs/PlacedItemIndex.h>
#include <ecs/UniqueItems.h>
#include <ecs/WorldSource.h>
#include <ecs/ShippedConfig.test.h>
#include <ecs/ActionEntries.h>
#include <ecs/World.h>
#include <ecs/components/Action.h>
#include <ecs/components/Appearance.h>
#include <ecs/components/Inventory.h>
#include <ecs/components/LowMood.h>
#include <ecs/components/Memory.h>
#include <ecs/components/MemoryQueries.h>
#include <ecs/components/Mood.h>
#include <ecs/components/Needs.h>
#include <ecs/components/Owner.h>
#include <ecs/components/ResourceStack.h>
#include <ecs/components/SourceReachMemo.h>
#include <ecs/components/StorageConfiguration.h>
#include <ecs/components/Task.h>
#include <ecs/components/Thoughts.h>
#include <ecs/components/Transform.h>
#include <ecs/systems/ShippedPriorityConfig.test.h>

#include <assets/AssetRegistry.h>
#include <assets/PartsAsset.h>
#include <fields/StripKey.h>

#include <world/coordinates/WorldGrid.h>
#include <world/coordinates/WorldPoint.h>
#include <world/coordinates/WorldPointTestSupport.h>

#include "../ecs/ItemCounts.test.h"

#include <gtest/gtest.h>
#include <test-support/RepoRoot.h>

#include <glm/geometric.hpp>

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <functional>
#include <limits>
#include <memory>
#include <new>
#include <numbers>
#include <optional>
#include <random>
#include <set>
#include <string>
#include <string_view>
#include <array>
#include <tuple>
#include <utility>
#include <vector>
#include <ecs/NearPlaces.test.h>

using ecs::test::fromLanding;
using ecs::test::kLanding;

// Allocations are counted only while a test asks (NoAllocationOnceWarm); every other allocation of the binary
// goes straight to malloc. Replacing the scalar forms is enough: the array and nothrow forms call them.
namespace {
	thread_local bool	  countAllocations = false;
	thread_local uint64_t allocationsCounted = 0;
} // namespace

void* operator new(std::size_t size) {
	if (countAllocations) {
		++allocationsCounted;
	}
	if (void* memory = std::malloc(size == 0 ? 1 : size)) {
		return memory;
	}
	throw std::bad_alloc();
}

void operator delete(void* memory) noexcept {
	std::free(memory);
}

void operator delete(void* memory, std::size_t) noexcept {
	std::free(memory);
}

namespace queries::test {

	namespace {

		[[nodiscard]] uint16_t bitOf(assets::CapabilityType capability) {
			return static_cast<uint16_t>(1U << static_cast<unsigned>(capability));
		}

		constexpr uint32_t kWater = 3001;
		constexpr uint32_t kOtherWater = 3002;
		constexpr uint32_t kBed = 3003;
		constexpr uint32_t kToilet = 3004;
		constexpr uint32_t kWaste = 3005;

		constexpr ecs::EntityID kSelf = 900;

		constexpr uint8_t kUseClaim = 1U << static_cast<unsigned>(assets::ClaimKind::Use);
		constexpr uint8_t kSourceClaim = 1U << static_cast<unsigned>(assets::ClaimKind::SourceQuantity);

		/// The pick, after checking there is one; an empty candidate (and a failure) when there is none.
		const QueryCandidate& pickOf(const QueryResult& result) {
			static const QueryCandidate kNone;
			EXPECT_EQ(result.outcome, QueryOutcome::Found);
			if (result.target() == nullptr) {
				ADD_FAILURE() << "no pick";
				return kNone;
			}
			return *result.target();
		}

	} // namespace

	class QueriesTest : public ::testing::Test {
	  protected:
		void SetUp() override {
			// The ladder the claim holders' rungs and the eater rule read.
			ASSERT_TRUE(ecs::loadShippedPriorityConfig());
			assets::AssetRegistry& registry = assets::AssetRegistry::Get();
			berry = registerEdible(registry, "Berry", 50.0F, 0.3F);
			stew = registerEdible(registry, "Stew", 75.0F, 0.3F);
			assets::AssetDefinition bushDef;
			bushDef.defName = "BerryBush";
			bushDef.label = "Berry bush";
			bushDef.capabilities.harvestable = assets::HarvestableCapability{};
			bushDef.capabilities.harvestable->yieldDefName = "Berry";
			registry.registerTestDefinition(std::move(bushDef));
			bush = registry.getDefNameId("BerryBush");
			assets::AssetDefinition humanDef;
			humanDef.defName = "Human";
			humanDef.label = "Human";
			registry.registerTestDefinition(std::move(humanDef));
			human = registry.getDefNameId("Human");
		}

		void TearDown() override { assets::AssetRegistry::Get().clearDefinitions(); }

		static uint32_t registerSleepable(const char* name, float quality) {
			assets::AssetDefinition def;
			def.defName = name;
			def.capabilities.sleepable = assets::SleepableCapability{.quality = quality};
			assets::AssetRegistry::Get().registerTestDefinition(std::move(def));
			return assets::AssetRegistry::Get().getDefNameId(name);
		}

		static uint32_t registerEdible(assets::AssetRegistry& registry, const char* name, float quality, float nutrition) {
			assets::AssetDefinition def;
			def.defName = name;
			def.label = name;
			def.capabilities.carryable = assets::CarryableCapability{1};
			def.itemProperties = assets::ItemProperties{};
			def.itemProperties->stackSize = 20;
			def.itemProperties->edible = assets::EdibleCapability{nutrition, quality, false};
			registry.registerTestDefinition(std::move(def));
			return registry.getDefNameId(name);
		}

		void load(const std::string& queries, const std::string& workQueries = {}) {
			library = test_entries::loadQueryEntries(queries, workQueries);
			rowConditions = ecs::testing::rowConditionsOf(library);
			evaluator.emplace(library, assets::AssetRegistry::Get(), kinds, rowConditions);
		}

		/// A creature in `conditionWorld` with every need at 100, which the queries are then asked for: a row's
		/// condition reads its components.
		ecs::EntityID askForACreatureWithNeeds() {
			const ecs::EntityID creature = conditionWorld.createEntity();
			ecs::NeedsComponent needs = ecs::testing::shippedNeeds();
			for (ecs::Need& need : needs.all()) {
				need.value = 100.0F;
			}
			conditionWorld.addComponent<ecs::NeedsComponent>(creature, needs);
			world.world = &conditionWorld;
			return creature;
		}

		void setNeed(ecs::EntityID creature, std::string_view need, float value) {
			conditionWorld.getComponent<ecs::NeedsComponent>(creature)->get(need).value = value;
		}

		[[nodiscard]] QueryRequest request(std::string_view name) {
			const auto handle = library.findQuery(
				name.find('/') == std::string_view::npos && behaviorQuery ? "test/" + std::string(name) : std::string(name)
			);
			EXPECT_TRUE(handle.valid()) << name;
			return QueryRequest{.query = handle, .creature = kSelf, .position = fromLanding(0.0F, 0.0F), .memory = &memory};
		}

		QueryResult run(const QueryRequest& asked) { return evaluator->evaluate(asked, world); }
		QueryResult run(std::string_view name) { return run(request(name)); }

		void remember(glm::vec2 position, uint32_t def, assets::CapabilityType capability) {
			memory.rememberWorldEntity(kLanding + position, def, bitOf(capability));
		}

		[[nodiscard]] static ecs::PlaceKey keyOf(glm::vec2 position, uint32_t def) {
			return ecs::placeKey(kLanding + position, def);
		}

		/// Claims of `kinds` read for a creature whose option serves hunger on the rung `rung`.
		[[nodiscard]] static ClaimReading readingAt(uint8_t kinds, std::string_view rung) {
			return ClaimReading{.kinds = kinds, .needs = ecs::testing::shippedNeeds().bitOf("hunger"), .tier = ecs::rungNamed(rung)};
		}

		/// What a holder's chain is for: work, serving no need, or hunger, as a need chain's option serves it.
		enum class Holding : uint8_t { Work, Hunger };

		/// A chain task in `claimWorld` holding `claim`, on the ladder's rung `rung`, for `holding`; returns its instance id.
		uint64_t holdClaim(const ecs::Claim& claim, Holding holding, std::string_view rung) {
			const ecs::EntityID holder = claimWorld.createEntity();
			ecs::Task&			task = claimWorld.addComponent<ecs::Task>(holder);
			task.chain.depth = 1;
			task.chain.needs = holding == Holding::Hunger ? ecs::testing::shippedNeeds().bitOf("hunger") : ecs::NeedMask{0};
			task.instanceId = ++instances;
			task.claimSeq = instances;
			task.priorityTier = ecs::rungNamed(rung);
			EXPECT_TRUE(task.claims.push(claim));
			holders.push_back(holder);
			claims.rebuild(claimWorld);
			world.claims = &claims;
			return task.instanceId;
		}

		/// Bushes regrow until `readyAt`, on the simulation clock.
		void regrowUntil(double newReadyAt) {
			readyAt = newReadyAt;
			world.regrowth = &regrowth;
		}

		ecs::Memory							  memory;
		assets::EntryLibrary				  library;
		conditions::RowConditions			  rowConditions;
		std::optional<QueryEvaluator>		  evaluator;
		ecs::World							  conditionWorld;
		QueryWorld							  world;
		std::vector<assets::ConditionKindDef> kinds{
			{.name = "bed", .capability = assets::CapabilityType::Sleepable},
			{.name = "colonist"}
		};

		/// A human in `conditionWorld` the creature saw at `at` at `seenAt`, a colony member or not.
		ecs::EntityID humanSeenAt(glm::vec2 at, double seenAt, bool member = true) {
			const ecs::EntityID seen = conditionWorld.createEntity();
			if (member) {
				ecs::joinColony(conditionWorld, seen);
			}
			memory.rememberDynamicEntity(ecs::MoverName(seen), human, kLanding + at, seenAt);
			world.world = &conditionWorld;
			return seen;
		}
		ecs::World				   claimWorld;
		ecs::ClaimIndex			   claims;
		std::vector<ecs::EntityID> holders;
		uint64_t				   instances = 0;
		double					   readyAt = 0.0;
		RegrowthQuery			   regrowth = [this](uint32_t, world::WorldPoint, double now) -> std::optional<double> {
			 return now < readyAt ? std::optional<double>(readyAt) : std::nullopt;
		};
		bool	 behaviorQuery = true;
		uint32_t berry = 0;
		uint32_t stew = 0;
		uint32_t bush = 0;
		uint32_t human = 0;
	};

	// --- Sources ---------------------------------------------------------------------------------------------------

	TEST_F(QueriesTest, CapabilityRowTakesRememberedThingsWithTheCapability) {
		load(R"(<query id="water"><from capability="drinkable"/><weigh fact="distance" by="-1"/></query>)");
		EXPECT_EQ(run("water").outcome, QueryOutcome::NothingKnown);
		remember({5.0F, 0.0F}, kWater, assets::CapabilityType::Drinkable);
		remember({3.0F, 0.0F}, kWater, assets::CapabilityType::Drinkable);
		remember({1.0F, 0.0F}, kOtherWater, assets::CapabilityType::Edible);

		const QueryCandidate& water = pickOf(run("water"));
		EXPECT_EQ(water.kind(), CandidateKind::Thing);
		EXPECT_EQ(std::get<ecs::PlaceKey>(water.identity), keyOf({3.0F, 0.0F}, kWater));
		EXPECT_EQ(water.claimKind, assets::ClaimKind::Use);
		EXPECT_NEAR(water.distance, 3.0F, ecs::test::kPlaceRoundingMeters);
	}

	TEST_F(QueriesTest, KindRowTakesItsCapabilityOrItsRecentlySeenMovers) {
		load(R"(<query id="bed"><from kind="bed"/><weigh fact="distance" by="-1"/></query>
			<query id="someone"><from kind="colonist"/><weigh fact="distance" by="-1"/></query>)");
		remember({4.0F, 0.0F}, kBed, assets::CapabilityType::Sleepable);
		const ecs::EntityID recent = humanSeenAt({2.0F, 0.0F}, 6000.0);
		humanSeenAt({1.0F, 0.0F}, 600.0);
		world.now = 6300.0;
		world.recentSightingGameMinutes = 30.0;

		EXPECT_EQ(std::get<ecs::PlaceKey>(pickOf(run("bed")).identity), keyOf({4.0F, 0.0F}, kBed));
		const QueryCandidate& someone = pickOf(run("someone"));
		EXPECT_EQ(someone.kind(), CandidateKind::Mover);
		EXPECT_EQ(someone.entity(), recent) << "the nearer mover was seen too long ago to count";
	}

	// A mark's animal is its goal's candidate while it is simulated, under the entity it has now, with the claim on its key.
	// Seen lately but not simulated, it is none, and is one again as soon as it is back.
	TEST_F(QueriesTest, AMarkedAnimalIsACandidateOnlyWhileItIsSimulated) {
		behaviorQuery = false;
		load("", R"(<query id="marked_thing"><from goal="marked"/><weigh fact="distance" by="-1"/></query>)");
		const ecs::AnimalKey key = ecs::test::testAnimalKey();
		const auto			 putIn = [&] {
			  const ecs::EntityID animal = conditionWorld.createEntity();
			  conditionWorld.addComponent<ecs::WildAnimal>(animal, ecs::test::testAnimal());
			  return animal;
		};
		const ecs::EntityID first = putIn();
		memory.rememberDynamicEntity(key, human, fromLanding(2.0F, 0.0F), 100.0);
		world.world = &conditionWorld;
		world.now = 105.0;
		world.recentSightingGameMinutes = 30.0;
		const QueryGoal goal{.goalId = 4, .marked = key};
		QueryRequest	hunt = request("marked_thing");
		hunt.goal = &goal;
		hunt.claims = readingAt(kUseClaim, "committed_work");
		{
			const QueryCandidate& animal = pickOf(run(hunt));
			EXPECT_EQ(animal.identity, ecs::TargetIdentity{ecs::MoverKey{first}});
			EXPECT_EQ(animal.claimTarget, ecs::ClaimTarget(key));
		}

		conditionWorld.destroyEntity(first);
		EXPECT_EQ(run(hunt).target(), nullptr);
		const ecs::EntityID back = putIn();
		EXPECT_EQ(pickOf(run(hunt)).entity(), back);
		holdClaim(ecs::Claim::use(key), Holding::Work, "committed_work");
		EXPECT_EQ(run(hunt).outcome, QueryOutcome::AllPassedOver) << "another holds it";
	}

	// The engine answers the kind colonist: a recently seen human who is a colony member.
	TEST_F(QueriesTest, AHumanWhoIsNotAColonyMemberIsNoColonistCandidate) {
		load(R"(<query id="someone"><from kind="colonist"/><weigh fact="distance" by="-1"/></query>)");
		const ecs::EntityID member = humanSeenAt({3.0F, 0.0F}, 100.0);
		humanSeenAt({1.0F, 0.0F}, 100.0, false);
		world.now = 105.0;
		world.recentSightingGameMinutes = 30.0;
		EXPECT_EQ(pickOf(run("someone")).entity(), member) << "the nearer human left the colony";
	}

	TEST_F(QueriesTest, ItemRowTakesOneDefinition) {
		load(R"(<query id="berries"><from item="Berry"/><weigh fact="distance" by="-1"/></query>)");
		remember({6.0F, 0.0F}, berry, assets::CapabilityType::Carryable);
		remember({2.0F, 0.0F}, stew, assets::CapabilityType::Carryable);
		EXPECT_EQ(std::get<ecs::PlaceKey>(pickOf(run("berries")).identity), keyOf({6.0F, 0.0F}, berry));
	}

	// A regrowing bush is passed over for a ready one; when every bush regrows the query waits on the nearest.
	TEST_F(QueriesTest, YieldsRowTakesRememberedHarvestablesOfTheItem) {
		load(R"(<query id="bushes"><from yields="Berry"/><weigh fact="distance" by="-1"/></query>
			<query id="food_bushes"><from yields="edible"/><weigh fact="distance" by="-1"/></query>)");
		remember({5.0F, 0.0F}, bush, assets::CapabilityType::Harvestable);
		remember({2.0F, 0.0F}, bush, assets::CapabilityType::Carryable); // not remembered as a harvestable
		remember({1.0F, 0.0F}, berry, assets::CapabilityType::Carryable);

		for (const char* name : {"bushes", "food_bushes"}) {
			const QueryCandidate& found = pickOf(run(name));
			EXPECT_EQ(std::get<ecs::PlaceKey>(found.identity), keyOf({5.0F, 0.0F}, bush)) << name;
			EXPECT_EQ(found.item, berry) << name;
		}

		regrowUntil(50.0);
		const QueryResult regrowing = run("bushes");
		EXPECT_EQ(regrowing.outcome, QueryOutcome::AllPassedOver);
		EXPECT_EQ(regrowing.waitingOnReason, PassOverReason::Regrowing);
		ASSERT_TRUE(regrowing.waitingOn.has_value());
		EXPECT_EQ(std::get<ecs::PlaceKey>(regrowing.waitingOn->identity), keyOf({5.0F, 0.0F}, bush));
	}

	TEST_F(QueriesTest, PileRowTakesLoosePilesOfTheItem) {
		load(R"(<query id="piles"><from pile="edible"/><weigh fact="distance" by="-1"/></query>)");
		remember({4.0F, 0.0F}, berry, assets::CapabilityType::Carryable);
		remember({3.0F, 0.0F}, stew, assets::CapabilityType::Carryable);
		remember({1.0F, 0.0F}, bush, assets::CapabilityType::Harvestable);

		const QueryCandidate& pile = pickOf(run("piles"));
		EXPECT_EQ(std::get<ecs::PlaceKey>(pile.identity), keyOf({3.0F, 0.0F}, stew));
		EXPECT_EQ(pile.item, stew);
		EXPECT_EQ(pile.claimKind, assets::ClaimKind::SourceQuantity);
	}

	// A tool row takes a loose or a stored tool of the type the request names, nearest first, and with none named nothing.
	TEST_F(QueriesTest, ToolRowsTakeTheToolTypeTheRequestNames) {
		const auto registerTool = [](const char* name, const char* type) {
			assets::AssetDefinition def;
			def.defName = name;
			def.category = assets::ItemCategory::Tool;
			def.toolType = type;
			def.capabilities.carryable = assets::CarryableCapability{1};
			def.itemProperties = assets::ItemProperties{};
			assets::AssetRegistry::Get().registerTestDefinition(std::move(def));
			return assets::AssetRegistry::Get().getDefNameId(name);
		};
		const uint32_t stoneAxe = registerTool("StoneAxe", "Axe");
		const uint32_t ironAxe = registerTool("IronAxe", "Axe");
		const uint32_t knife = registerTool("Knife", "Knife");
		behaviorQuery = false;
		load("", R"(<query id="tool_to_get"><from pile="tool"/><from container="tool"/><weigh fact="distance" by="-1"/></query>)");
		remember({1.0F, 0.0F}, berry, assets::CapabilityType::Carryable);
		remember({2.0F, 0.0F}, knife, assets::CapabilityType::Carryable);
		remember({6.0F, 0.0F}, stoneAxe, assets::CapabilityType::Carryable);
		const std::vector<KnownStorageContainer> containers = {
			{.storageContainer = 50, .key = ecs::test::numberedKey(500), .position = fromLanding(3.0F, 0.0F), .item = knife, .quantity = 1},
			{.storageContainer = 51, .key = ecs::test::numberedKey(510), .position = fromLanding(4.0F, 0.0F), .item = ironAxe, .quantity = 3},
		};
		world.storageContainers = containers;

		QueryRequest asked = request("tool_to_get");
		asked.claims = readingAt(kSourceClaim, "opportunistic_work");
		asked.claims.wanted = 1;
		asked.alternates = 7;
		EXPECT_EQ(run(asked).target(), nullptr) << "a request naming no tool type finds none";
		asked.toolType = "Axe";
		const QueryResult axes = run(asked);
		ASSERT_EQ(axes.ranked.size(), 2U);
		EXPECT_EQ(axes.ranked[0].entity(), 51U);
		EXPECT_EQ(axes.ranked[0].item, ironAxe);
		EXPECT_EQ(axes.ranked[0].claimQuantity, 1U);
		EXPECT_EQ(std::get<ecs::PlaceKey>(axes.ranked[1].identity), keyOf({6.0F, 0.0F}, stoneAxe));
		asked.toolType = "Knife";
		EXPECT_EQ(std::get<ecs::PlaceKey>(pickOf(run(asked)).identity), keyOf({2.0F, 0.0F}, knife));
		asked.toolType = "Spade";
		EXPECT_EQ(run(asked).target(), nullptr);
		asked.toolType = "Axe";
		asked.ownToolOnly = true;
		EXPECT_EQ(run(asked).target(), nullptr) << "none of them is the creature's";
	}

	TEST_F(QueriesTest, StorageContainerRowTakesEveryStorageContainerAndItemTheColonyKnows) {
		load(R"(<query id="berry_container"><from container="Berry"/><weigh fact="distance" by="-1"/></query>
			<query id="food_container"><from container="edible"/><weigh fact="distance" by="-1"/></query>)");
		const std::vector<KnownStorageContainer> containers = {
			{.storageContainer = 50,
			 .key = ecs::test::numberedKey(500),
			 .position = fromLanding(5.0F, 0.0F),
			 .item = berry,
			 .quantity = 3},
			{.storageContainer = 50,
			 .key = ecs::test::numberedKey(500),
			 .position = fromLanding(5.0F, 0.0F),
			 .item = stew,
			 .quantity = 2},
			{.storageContainer = 51,
			 .key = ecs::test::numberedKey(510),
			 .position = fromLanding(2.0F, 0.0F),
			 .item = stew,
			 .quantity = 1},
			{.storageContainer = 52,
			 .key = ecs::test::numberedKey(520),
			 .position = fromLanding(1.0F, 0.0F),
			 .item = berry,
			 .quantity = 4,
			 .packaged = true},
		};
		world.storageContainers = containers;

		const QueryResult berries = run("berry_container");
		const QueryCandidate& berryContainer = pickOf(berries);
		EXPECT_EQ(berryContainer.entity(), 50U) << "a packaged storage container is no source";
		EXPECT_EQ(berryContainer.item, berry);
		EXPECT_EQ(berryContainer.left, 3U);
		EXPECT_EQ(berries.ranked.size(), 1U);

		QueryRequest asked = request("food_container");
		asked.alternates = 2;
		const QueryResult food = run(asked);
		ASSERT_EQ(food.ranked.size(), 3U) << "a storage container with two foods is two candidates";
		EXPECT_EQ(food.ranked[0].entity(), 51U);
		EXPECT_EQ(
			std::make_pair(food.ranked[1].entity(), food.ranked[1].item),
			std::make_pair(containers[0].storageContainer, std::min(berry, stew))
		);
		EXPECT_EQ(
			std::make_pair(food.ranked[2].entity(), food.ranked[2].item),
			std::make_pair(containers[0].storageContainer, std::max(berry, stew))
		);

		const std::vector<KnownStorageContainer> onlyPackaged = {containers[3]};
		world.storageContainers = onlyPackaged;
		const QueryResult packaged = run("berry_container");
		EXPECT_EQ(packaged.outcome, QueryOutcome::AllPassedOver);
		EXPECT_EQ(packaged.waitingOnReason, PassOverReason::Packaged);
	}

	TEST_F(QueriesTest, PlaceHereIsWhereTheCreatureStands) {
		load(R"(<query id="ground"><from place="here"/><weigh fact="distance" by="-1"/></query>)");
		QueryRequest asked = request("ground");
		asked.position = fromLanding(12.5F, -3.0F);
		const QueryCandidate& ground = pickOf(run(asked));
		EXPECT_EQ(ground.kind(), CandidateKind::Place);
		EXPECT_EQ(world::offset(kLanding, ground.position), world::offset(kLanding, asked.position));
	}

	TEST_F(QueriesTest, PlaceAroundDrawsSeededPointsInTheRing) {
		// A go step names the query: a query only counted may not draw points.
		load(
			R"(<chain id="wander"><go query="ring"/></chain>
			<query id="ring" pick="weighted"><from place="around" minRadius="2" radius="8" count="5"/><exclude fact="distance" above="8"/></query>)"
		);
		QueryRequest asked = request("ring");
		asked.alternates = 4;
		const auto points = [&](uint32_t seed) {
			foundation::Pcg32 generator(seed);
			world.generator = &generator;
			std::vector<glm::vec2> drawn;
			for (const QueryCandidate& candidate : run(asked).ranked) {
				EXPECT_GE(candidate.distance, 2.0F - 1.0e-4F);
				EXPECT_LE(candidate.distance, 8.0F);
				drawn.push_back(world::offset(kLanding, candidate.position));
			}
			std::ranges::sort(drawn, [](glm::vec2 first, glm::vec2 second) {
				return std::tie(first.x, first.y) < std::tie(second.x, second.y);
			});
			return drawn;
		};
		const std::vector<glm::vec2> first = points(42);
		EXPECT_EQ(first.size(), 5U);
		EXPECT_EQ(points(42), first) << "the same seed draws the same points";
		EXPECT_NE(points(43), first);
	}

	// A weighted pick of alike points drawn round the creature takes the first point that fits and draws no more, so a
	// wanderer's points follow the seed draw for draw: one point's angle and distance, and nothing for the pick. They are
	// the points the same generator gives drawn evenly over the angle and then the distance, to the rounding of places.
	// From two places: the row's radius bounds the draw, so no point is lost to measuring its distance back from rounded places.
	TEST_F(QueriesTest, AWeightedDrawOfAlikePointsTakesTheFirstThatFitsAndDrawsNoMore) {
		load(
			R"(<chain id="wander"><go query="ring"/></chain>
			<query id="ring" pick="weighted"><from place="around" minRadius="2.4" radius="8" count="6"/></query>)"
		);
		for (const glm::vec2 origin : {glm::vec2{0.0F, 0.0F}, glm::vec2{1000.5F, -750.25F}}) {
			foundation::Pcg32 generator(42);
			world.generator = &generator;
			foundation::Pcg32 reference(42);
			QueryRequest asked = request("ring");
			asked.position = kLanding + origin;
			for (int decision = 0; decision < 64; ++decision) {
				const glm::vec2 pick = world::offset(asked.position, pickOf(run(asked)).position);
				const float		angle = reference.nextFloat() * 2.0F * std::numbers::pi_v<float>;
				const float		distance = 2.4F + reference.nextFloat() * (8.0F - 2.4F);
				const glm::vec2 drawn{std::cos(angle) * distance, std::sin(angle) * distance};
				EXPECT_LE(glm::distance(pick, drawn), ecs::test::kPlaceRoundingMeters) << "decision " << decision << " from " << origin.x;
			}
			EXPECT_EQ(generator.nextUInt32(), reference.nextUInt32()) << "two draws for each point and none for the pick, from " << origin.x;
		}
	}

	// The relief query's spots: 16 points drawn within 20 m, each scored by how near the nearest pile and the nearest food
	// are. A second pile as near as the first reads no higher, where a sum would have doubled it.
	TEST_F(QueriesTest, ReliefSpotsAreDrawnAndWeighTheNearestPileAndFood) {
		load(
			R"(<chain id="relieve"><go query="spot"/></chain>
			<query id="spot"><from place="around" radius="20" count="16"/><weigh fact="distance" by="-1"/><weigh fact="waste_nearby" by="10"/><weigh fact="food_nearby" by="-20"/></query>)"
		);
		const QueryRequest asked = request("spot");
		const auto		   nearnessAt = [&](glm::vec2 at, uint16_t factIndex) {
			QueryCandidate place{.identity = ecs::PointPlace{}};
			  place.position = kLanding + at;
			  return evaluator->factOf(asked, world, place, factIndex).value_or(-1.0);
		};
		EXPECT_DOUBLE_EQ(nearnessAt({2.0F, 0.0F}, fact::kWasteNearby), 0.0) << "no pile";
		remember({6.0F, 0.0F}, kWaste, assets::CapabilityType::Waste);
		EXPECT_NEAR(nearnessAt({2.0F, 0.0F}, fact::kWasteNearby), 0.5, ecs::test::kPlaceRoundingMeters) << "4 m of the tuned 8";
		remember({2.0F, 4.0F}, kWaste, assets::CapabilityType::Waste);
		remember({2.0F, -7.0F}, kWaste, assets::CapabilityType::Waste);
		EXPECT_NEAR(nearnessAt({2.0F, 0.0F}, fact::kWasteNearby), 0.5, ecs::test::kPlaceRoundingMeters) << "the nearest counts, not how many";
		EXPECT_NEAR(nearnessAt({6.0F, 0.0F}, fact::kWasteNearby), 1.0, ecs::test::kPlaceRoundingMeters) << "right on a pile";
		EXPECT_NEAR(nearnessAt({14.0F, 0.0F}, fact::kWasteNearby), 0.0, ecs::test::kPlaceRoundingMeters) << "at the tuned distance";
		remember({-10.0F, 0.0F}, berry, assets::CapabilityType::Edible);
		EXPECT_NEAR(nearnessAt({-4.0F, 0.0F}, fact::kFoodNearby), 0.6, ecs::test::kPlaceRoundingMeters) << "6 m of the tuned 15";

		QueryRequest everySpot = asked;
		everySpot.alternates = 15;
		foundation::Pcg32 generator(29);
		world.generator = &generator;
		const QueryResult result = run(everySpot);
		ASSERT_EQ(result.ranked.size(), 16U) << "no mesh, so every point drawn stands";
		for (const QueryCandidate& spot : result.ranked) {
			EXPECT_EQ(spot.kind(), CandidateKind::Place);
			EXPECT_LE(spot.distance, 20.0F);
			const double expected = -spot.distance + 10.0 * nearnessAt(world::offset(kLanding, spot.position), fact::kWasteNearby) -
									20.0 * nearnessAt(world::offset(kLanding, spot.position), fact::kFoodNearby);
			EXPECT_NEAR(spot.score, expected, 1.0e-4) << std::get<ecs::SpotIndex>(spot.identity).value;
			EXPECT_LE(spot.score, result.ranked[0].score);
		}
		foundation::Pcg32 reference(29);
		for (int draw = 0; draw < 32; ++draw) {
			reference.nextUInt32();
		}
		EXPECT_EQ(generator.nextUInt32(), reference.nextUInt32()) << "two draws for each of the 16 points";
	}

	TEST_F(QueriesTest, GoalRowsTakeTheDestinationAndItsFreeSpots) {
		behaviorQuery = false;
		load("", R"(<query id="to_destination"><from goal="destination"/><weigh fact="distance" by="-1"/></query>
			<query id="to_spot"><from goal="spots"/><weigh fact="distance" by="-1"/></query>)");
		const std::vector<world::WorldPoint> spots = {
			fromLanding(9.0F, 1.0F), fromLanding(11.0F, 1.0F), fromLanding(10.0F, 2.0F)
		};
		const QueryGoal				 goal{.goalId = 4, .destination = 70, .destinationPosition = fromLanding(10.0F, 0.0F), .builderSpots = spots};

		QueryRequest toDestination = request("to_destination");
		toDestination.goal = &goal;
		const QueryCandidate& destination = pickOf(run(toDestination));
		EXPECT_EQ(destination.kind(), CandidateKind::Destination);
		EXPECT_EQ(destination.entity(), 70U);

		// An item with nowhere to stand is no destination (rotatable-placed-items 12).
		QueryGoal	 blocked = goal;
		blocked.nowhereToStand = true;
		QueryRequest toBlocked = request("to_destination");
		toBlocked.goal = &blocked;
		EXPECT_EQ(run(toBlocked).target(), nullptr);

		QueryRequest toSpot = request("to_spot");
		toSpot.goal = &goal;
		toSpot.claims.kinds = 1U << static_cast<unsigned>(assets::ClaimKind::Slot);
		EXPECT_EQ(pickOf(run(toSpot)).identity, ecs::TargetIdentity{ecs::SpotIndex{0}});
		holdClaim(ecs::Claim::slot(70, 0), Holding::Hunger, "committed_work");
		const QueryCandidate& spot = pickOf(run(toSpot));
		EXPECT_EQ(spot.identity, ecs::TargetIdentity{ecs::SpotIndex{2}}) << "the nearest spot is another builder's";
		EXPECT_EQ(spot.claimKind, assets::ClaimKind::Slot);
	}

	// Without it a colonist goes for the nearest scrap of a field first, and its strips are worked far from storage.
	TEST_F(QueriesTest, AFieldsStripsRankByTheWalkForTheGroundTheyHaveAndByStorage) {
		behaviorQuery = false;
		load("", R"(<query id="open_strip"><from goal="strips"/><weigh fact="trip_seconds" by="-1"/><weigh fact="storage_distance" by="-6"/></query>)");
		const auto keyOfBand = [](std::int32_t band) { return fields::StripKey{.field = 70, .band = band}; };
		const std::array<ecs::OpenStrip, 3> strips{{
			{.key = keyOfBand(0), .firstEnd = fromLanding(4.0F, 0.0F), .lastEnd = fromLanding(14.0F, 0.0F), .squareMeters = 10.0F},
			{.key = keyOfBand(1), .firstEnd = fromLanding(4.0F, 1.0F), .lastEnd = fromLanding(2.0F, 1.0F), .squareMeters = 2.0F},
			{.key = keyOfBand(2), .firstEnd = fromLanding(5.0F, 2.0F), .lastEnd = fromLanding(15.0F, 2.0F), .squareMeters = 10.0F},
		}};
		ecs::OpenStrips						open;
		for (const ecs::OpenStrip& strip : strips) {
			open.put(strip);
		}
		const QueryGoal goal{.goalId = 4, .destination = 70, .destinationPosition = kLanding, .strips = &open};
		QueryRequest	asked = request("open_strip");
		asked.goal = &goal;
		asked.supply = SupplyReading{.secondsPerMeter = 30.0F, .wanted = 10};
		asked.claims.kinds = kUseClaim;

		const QueryCandidate whole = pickOf(run(asked));
		EXPECT_EQ(whole.kind(), CandidateKind::Strip);
		EXPECT_EQ(whole.identity, ecs::TargetIdentity{keyOfBand(0)}) << "the nearer has a fifth of the ground";
		EXPECT_EQ(whole.claimKind, assets::ClaimKind::Use);
		EXPECT_NEAR(whole.score, -120.0F, 0.5F);
		EXPECT_EQ(evaluator->count(asked, world).survivors, 3U);

		ecs::OpenStrip farFromStorage = strips[0];
		farFromStorage.storageMeters = 10.0F;
		open.put(farFromStorage);
		EXPECT_EQ(pickOf(run(asked)).identity, ecs::TargetIdentity{keyOfBand(2)}) << "a metre nearer storage is worth a fifth of a metre's walk";

		holdClaim(ecs::Claim::use(keyOfBand(2)), Holding::Work, "committed_work");
		EXPECT_EQ(pickOf(run(asked)).identity, ecs::TargetIdentity{keyOfBand(0)}) << "another holds it";

		asked.keepStrip = keyOfBand(1);
		const QueryResult held = run(asked);
		EXPECT_EQ(pickOf(held).identity, ecs::TargetIdentity{keyOfBand(1)}) << "his own, whatever else is open";
		EXPECT_EQ(pickOf(held).position, strips[1].lastEnd) << "by its nearer end";
		EXPECT_EQ(held.visits, 1U);
		const world::WorldPoint reached = fromLanding(9.0F, 1.0F);
		asked.keepStripAt = reached;
		EXPECT_EQ(pickOf(run(asked)).identity, ecs::TargetIdentity{keyOfBand(1)}) << "at work on it, and both its ends are nearer";
		EXPECT_EQ(pickOf(run(asked)).position, reached);
		EXPECT_EQ(pickOf(run(asked)).goal, asked.position) << "he goes nowhere for it";
		asked.keepStripAt.reset();
		asked.keepStrip = keyOfBand(9);
		EXPECT_EQ(pickOf(run(asked)).identity, ecs::TargetIdentity{keyOfBand(0)}) << "one no longer open is let go";
	}

	// Without it what loses its grain waits for every strip that is a step nearer.
	TEST_F(QueriesTest, AStripPastRipeIsWorthALongerWalk) {
		behaviorQuery = false;
		load(
			"",
			R"(<query id="ripe_strip"><from goal="strips"/><weigh fact="trip_seconds" by="-1"/><weigh fact="past_ripe" by="600"/></query>)"
		);
		const auto keyOfBand = [](std::int32_t band) {
			return fields::StripKey{.field = 70, .band = band, .work = fields::StripWork::Reap};
		};
		ecs::OpenStrips open;
		open.put({.key = keyOfBand(0), .firstEnd = fromLanding(4.0F, 0.0F), .lastEnd = fromLanding(14.0F, 0.0F), .squareMeters = 10.0F});
		const QueryGoal goal{.goalId = 4, .destination = 70, .destinationPosition = kLanding, .strips = &open};
		QueryRequest	asked = request("ripe_strip");
		asked.goal = &goal;
		asked.supply = SupplyReading{.secondsPerMeter = 30.0F, .wanted = 10};
		asked.claims.kinds = kUseClaim;
		for (const float away : {20.0F, 28.0F}) {
			SCOPED_TRACE(away);
			open.put(
				{.key = keyOfBand(1),
				 .firstEnd = fromLanding(-away, 0.0F),
				 .lastEnd = fromLanding(-away - 10.0F, 0.0F),
				 .squareMeters = 10.0F,
				 .isPastRipe = true}
			);
			EXPECT_EQ(pickOf(run(asked)).identity, ecs::TargetIdentity{keyOfBand(away < 24.0F ? 1 : 0)});
		}
	}

	// Without it a strip somebody left is begun again from its other end when that is nearer.
	TEST_F(QueriesTest, AStripIsGoneOnWithFromWhereItsWorkStopped) {
		behaviorQuery = false;
		load("", R"(<query id="open_strip"><from goal="strips"/><weigh fact="distance" by="-1"/></query>)");
		ecs::OpenStrip strip{
			.key = {.field = 70}, .firstEnd = fromLanding(4.0F, 0.0F), .lastEnd = fromLanding(9.0F, 0.0F), .squareMeters = 5.0F
		};
		ecs::OpenStrips open;
		const QueryGoal goal{.goalId = 4, .destination = 70, .destinationPosition = kLanding, .strips = &open};
		QueryRequest	asked = request("open_strip");
		asked.goal = &goal;
		asked.claims.kinds = kUseClaim;
		for (const bool isHeld : {false, true}) {
			SCOPED_TRACE(isHeld);
			asked.keepStrip = isHeld ? std::optional(strip.key) : std::nullopt;
			for (const bool isWorkedToFirst : {false, true}) {
				for (const bool isWorkedToLast : {false, true}) {
					strip.isWorkedToFirst = isWorkedToFirst;
					strip.isWorkedToLast = isWorkedToLast;
					open.put(strip);
					const bool isFarther = isWorkedToLast && !isWorkedToFirst;
					EXPECT_EQ(pickOf(run(asked)).position, isFarther ? strip.lastEnd : strip.firstEnd);
					EXPECT_NEAR(pickOf(run(asked)).score, isFarther ? -9.0F : -4.0F, 0.01F);
				}
			}
		}
	}

	// Strips are scored a block at a time, and by both their ends, which must never pass by the one that scoring them all by
	// the end he goes to would choose, in whatever order they opened, closed, and were cut again.
	TEST_F(QueriesTest, TheStripsAskedFirstAreTheBestOfThemAll) {
		behaviorQuery = false;
		load("", R"(<query id="shipped"><from goal="strips"/><weigh fact="trip_seconds" by="-1"/><weigh fact="storage_distance" by="-6"/></query>
			<query id="far_from_storage"><from goal="strips"/><weigh fact="trip_seconds" by="-1"/><weigh fact="storage_distance" by="20"/></query>
			<query id="farthest"><from goal="strips"/><weigh fact="distance" by="1"/></query>
			<query id="by_destination"><from goal="strips"/><weigh fact="trip_seconds" by="-1"/><weigh fact="destination_distance" by="-40"/></query>)");
		struct Weights {
			std::string_view query;
			float			 trip = 0.0F;
			float			 storage = 0.0F;
			float			 distance = 0.0F;
			float			 destination = 0.0F;
		};
		constexpr std::array<Weights, 4> kAsked{{
			{.query = "shipped", .trip = -1.0F, .storage = -6.0F},
			{.query = "far_from_storage", .trip = -1.0F, .storage = 20.0F},
			{.query = "farthest", .distance = 1.0F},
			{.query = "by_destination", .trip = -1.0F, .destination = -40.0F},
		}};
		constexpr SupplyReading kTilling{.secondsPerMeter = 30.0F, .wanted = 10};
		constexpr std::size_t	kCompared = 6;
		constexpr std::size_t	kHeldByOthers = 3;

		std::mt19937 generator(1969);
		const auto	 between = [&generator](float least, float most) {
			  return least + (static_cast<float>(generator() % 10000) / 10000.0F * (most - least));
		};
		ecs::EntityID field = 1000;
		for (int layout = 0; layout < 24; ++layout) {
			for (const Weights& weights : kAsked) {
				SCOPED_TRACE("layout " + std::to_string(layout) + ", " + std::string(weights.query));
				++field;
				const float						 turned = between(0.0F, std::numbers::pi_v<float>);
				const glm::vec2					 along{std::cos(turned), std::sin(turned)};
				const glm::vec2					 across{-along.y, along.x};
				const glm::vec2					 storage{between(-60.0F, 60.0F), between(-60.0F, 60.0F)};
				std::vector<ecs::OpenStrip>		 strips;
				for (std::int32_t band = -25; band < 25; ++band) {
					for (std::int32_t segment = -3; segment < 3; ++segment) {
						if (generator() % 5 == 0) {
							continue;
						}
						const float		open = between(1.0F, 10.0F);
						const float		start = (static_cast<float>(segment) * 10.0F) + between(0.0F, 10.0F - open);
						const glm::vec2 first = across * static_cast<float>(band) + along * start;
						const glm::vec2 last = first + along * open;
						strips.push_back(
							{.key = {.field = field, .band = band, .segment = fields::segmentNumber(segment)},
							 .firstEnd = kLanding + first,
							 .lastEnd = kLanding + last,
							 .isWorkedToFirst = generator() % 3 == 0,
							 .isWorkedToLast = generator() % 3 == 0,
							 .squareMeters = generator() % 3 == 0 ? open : 10.0F,
							 .storageMeters = std::min(glm::distance(first, storage), glm::distance(last, storage))}
						);
					}
				}
				enum class Change : std::uint8_t { OpenElsewhere, Erase, Open };
				std::vector<std::pair<Change, ecs::OpenStrip>> changes;
				for (const ecs::OpenStrip& strip : strips) {
					changes.emplace_back(Change::OpenElsewhere, strip);
				}
				for (std::int32_t band = -32; band < 32; ++band) {
					changes.emplace_back(
						Change::OpenElsewhere,
						ecs::OpenStrip{.key = {.field = field, .band = band, .segment = fields::segmentNumber(band % 5)}}
					);
				}
				std::ranges::shuffle(changes, generator);
				const auto inTurn = [&](Change change, const std::vector<ecs::OpenStrip>& of) {
					std::vector<ecs::OpenStrip> shuffled = of;
					std::ranges::shuffle(shuffled, generator);
					for (const ecs::OpenStrip& strip : shuffled) {
						changes.emplace_back(change, strip);
					}
				};
				std::vector<ecs::OpenStrip> closed;
				for (const auto& [change, strip] : changes) {
					if (!std::ranges::binary_search(strips, strip.key, {}, &ecs::OpenStrip::key) || generator() % 3 == 0) {
						closed.push_back(strip);
					}
				}
				inTurn(Change::Erase, closed);
				inTurn(Change::Open, strips);
				ecs::OpenStrips open;
				for (auto& [change, strip] : changes) {
					if (change == Change::Erase) {
						open.erase(strip.key);
						continue;
					}
					if (change == Change::OpenElsewhere) {
						strip.firstEnd = strip.lastEnd = kLanding + glm::vec2{between(-90.0F, 90.0F), between(-90.0F, 90.0F)};
						strip.squareMeters = 20.0F;
					}
					strip.storageMeters = 0.0F;
					open.put(strip);
				}
				open.measureStorage([&storage](const ecs::OpenStrip& strip) {
					return std::min(
						glm::distance(world::offset(kLanding, strip.firstEnd), storage),
						glm::distance(world::offset(kLanding, strip.lastEnd), storage)
					);
				});
				ASSERT_TRUE(std::ranges::equal(open.all(), strips, {}, &ecs::OpenStrip::key, &ecs::OpenStrip::key));
				strips.assign(open.all().begin(), open.all().end());
				const QueryGoal goal{.goalId = 4, .destination = field, .destinationPosition = kLanding, .strips = &open};
				QueryRequest asked = request(weights.query);
				asked.goal = &goal;
				asked.supply = kTilling;
				asked.claims.kinds = kUseClaim;
				asked.position = kLanding + glm::vec2{between(-50.0F, 50.0F), between(-50.0F, 50.0F)};
				if (layout % 2 == 1) {
					asked.withinMeters = 60.0F;
				}
				std::vector<world::WorldPoint> shut;
				for (const ecs::OpenStrip& strip : strips) {
					for (const world::WorldPoint& end : {strip.firstEnd, strip.lastEnd}) {
						if (generator() % 3 == 0) {
							shut.push_back(end);
						}
					}
				}
				std::ranges::sort(shut);
				ecs::SourceReachMemo reach;
				reach.recordFieldEnds(field, asked.position, 0, shut);
				asked.reach = &reach;

				std::vector<std::pair<float, fields::StripKey>> bestFirst;
				for (const ecs::OpenStrip& strip : strips) {
					const float toFirst = ecs::metersApart(asked.position, strip.firstEnd);
					const float toLast = ecs::metersApart(asked.position, strip.lastEnd);
					if (std::min(toFirst, toLast) > asked.withinMeters) {
						continue;
					}
					const bool isOneWorked = strip.isWorkedToFirst != strip.isWorkedToLast;
					bool	   isToLast = isOneWorked ? strip.isWorkedToLast : toLast < toFirst;
					if (std::ranges::binary_search(shut, isToLast ? strip.lastEnd : strip.firstEnd)) {
						isToLast = !isToLast;
						if (std::ranges::binary_search(shut, isToLast ? strip.lastEnd : strip.firstEnd)) {
							continue;
						}
					}
					const float		 meters = isToLast ? toLast : toFirst;
					const SupplyTrip trip{
						.source = {.holds = strip.squareMeters, .harvested = false},
						.walkToSourceSeconds = meters * kTilling.secondsPerMeter,
						.wanted = static_cast<float>(kTilling.wanted),
					};
					const float toDestination = ecs::metersApart(kLanding, isToLast ? strip.lastEnd : strip.firstEnd);
					bestFirst.emplace_back(
						(weights.trip * tripCostSeconds(trip)) + (weights.storage * strip.storageMeters) + (weights.distance * meters) +
							(weights.destination * toDestination),
						strip.key
					);
				}
				std::ranges::stable_sort(bestFirst, std::ranges::greater{}, &std::pair<float, fields::StripKey>::first);
				ASSERT_GE(bestFirst.size(), kCompared);

				EXPECT_EQ(pickOf(run(asked)).identity, ecs::TargetIdentity{bestFirst.front().second});
				asked.alternates = kCompared - 1;
				const QueryResult several = run(asked);
				ASSERT_EQ(several.ranked.size(), kCompared);
				for (std::size_t rank = 0; rank < kCompared; ++rank) {
					EXPECT_EQ(several.ranked[rank].identity, ecs::TargetIdentity{bestFirst[rank].second}) << "rank " << rank;
				}
				asked.alternates = 0;
				for (std::size_t rank = 0; rank < kHeldByOthers; ++rank) {
					holdClaim(ecs::Claim::use(bestFirst[rank].second), Holding::Work, "committed_work");
				}
				EXPECT_EQ(pickOf(run(asked)).identity, ecs::TargetIdentity{bestFirst[kHeldByOthers].second}) << "others hold those before it";
			}
		}
	}

	// Without it a colonist sets out for a field on the far side of the world, or never learns he has come near enough to one.
	TEST_F(QueriesTest, AStripPastTheLimitIsNoneUntilHeComesNearer) {
		behaviorQuery = false;
		load("", R"(<query id="open_strip"><from goal="strips"/><weigh fact="trip_seconds" by="-1"/></query>)");
		const auto keyOfBand = [](std::int32_t band) { return fields::StripKey{.field = 70, .band = band}; };
		const std::array<ecs::OpenStrip, 2> strips{{
			{.key = keyOfBand(0), .firstEnd = fromLanding(4.0F, 0.0F), .lastEnd = fromLanding(14.0F, 0.0F), .squareMeters = 10.0F},
			{.key = keyOfBand(1), .firstEnd = fromLanding(5.5F, 0.0F), .lastEnd = fromLanding(15.5F, 0.0F), .squareMeters = 10.0F},
		}};
		ecs::OpenStrips						open;
		for (const ecs::OpenStrip& strip : strips) {
			open.put(strip);
		}
		const QueryGoal goal{.goalId = 4, .destination = 70, .destinationPosition = kLanding, .strips = &open};
		QueryRequest	asked = request("open_strip");
		asked.goal = &goal;
		asked.supply = SupplyReading{.secondsPerMeter = 30.0F, .wanted = 10};
		asked.claims.kinds = kUseClaim;
		asked.withinMeters = 5.0F;
		holdClaim(ecs::Claim::use(keyOfBand(0)), Holding::Work, "committed_work");

		EXPECT_EQ(run(asked).outcome, QueryOutcome::AllPassedOver) << "another holds the one within it";
		EXPECT_TRUE(run(asked).fromWait);
		asked.position = fromLanding(1.0F, 0.0F);
		EXPECT_EQ(pickOf(run(asked)).identity, ecs::TargetIdentity{keyOfBand(1)});
	}

	// --- Rows ------------------------------------------------------------------------------------------------------

	TEST_F(QueriesTest, WeighAddsEachFactTimesItsWeight) {
		load(R"(<query id="food"><from pile="edible"/><weigh fact="distance" by="-0.1"/><weigh fact="quality" by="4"/></query>)");
		remember({5.0F, 0.0F}, berry, assets::CapabilityType::Carryable);
		remember({20.0F, 0.0F}, stew, assets::CapabilityType::Carryable);
		// Berries -0.5 + 4 x 0.5 = 1.5; stew at 20 m -2 + 4 x 0.75 = 1.
		EXPECT_EQ(pickOf(run("food")).item, berry);
		EXPECT_NEAR(pickOf(run("food")).score, 1.5F, ecs::test::kPlaceRoundingMeters);

		remember({10.0F, 0.0F}, stew, assets::CapabilityType::Carryable);
		EXPECT_EQ(std::get<ecs::PlaceKey>(pickOf(run("food")).identity), keyOf({10.0F, 0.0F}, stew)) << "stew at 10 m scores 2";
	}

	TEST_F(QueriesTest, TheQualityFactIsTheAssetsQualityOnZeroToOne) {
		const uint32_t porridge = registerEdible(assets::AssetRegistry::Get(), "Porridge", 62.0F, 0.3F);
		load(R"(<query id="food"><from pile="edible"/><weigh fact="quality" by="1"/></query>)");
		remember({1.0F, 0.0F}, porridge, assets::CapabilityType::Carryable);
		EXPECT_FLOAT_EQ(pickOf(run("food")).score, 0.62F) << "quality 62 of 100";
	}

	TEST_F(QueriesTest, ExcludeRemovesWhatIsBeyondItsLine) {
		load(R"(<query id="near"><from capability="drinkable"/><exclude fact="distance" above="8"/><weigh fact="distance" by="-1"/></query>
			<query id="good_food"><from pile="edible"/><exclude fact="quality" below="0.6"/><weigh fact="distance" by="-1"/></query>)");
		remember({10.0F, 0.0F}, kWater, assets::CapabilityType::Drinkable);
		EXPECT_EQ(run("near").outcome, QueryOutcome::AllExcluded);
		remember({6.0F, 0.0F}, kWater, assets::CapabilityType::Drinkable);
		EXPECT_EQ(std::get<ecs::PlaceKey>(pickOf(run("near")).identity), keyOf({6.0F, 0.0F}, kWater));

		// A definition-scoped exclusion removes every berry before any is visited.
		for (int i = 0; i < 20; ++i) {
			remember({1.0F + static_cast<float>(i), 1.0F}, berry, assets::CapabilityType::Carryable);
		}
		remember({30.0F, 0.0F}, stew, assets::CapabilityType::Carryable);
		const QueryResult good = run("good_food");
		EXPECT_EQ(pickOf(good).item, stew);
		EXPECT_EQ(good.visits, 1U);
	}

	// Prefer by an item fact at a place (sleep), above a line (distance), and by a definition fact (quality).
	TEST_F(QueriesTest, PreferRanksWhatItWouldExcludeBelowEverythingItKeeps) {
		load(
			R"(<query id="sleep"><from capability="sleepable"/><from place="here"/><prefer fact="is_place"/><weigh fact="sleep_quality" by="100"/><weigh fact="distance" by="-1"/></query>
			<query id="near_first"><from pile="edible"/><prefer fact="distance" above="10"/><weigh fact="quality" by="4"/></query>
			<query id="good_first"><from pile="edible"/><prefer fact="quality" below="0.6"/><weigh fact="distance" by="-1"/></query>)"
		);
		const QueryCandidate& ground = pickOf(run("sleep"));
		EXPECT_EQ(ground.kind(), CandidateKind::Place);
		EXPECT_EQ(ground.preferClass, 1U);

		const uint32_t lowBed = registerSleepable("LowBed", 40.0F);
		remember({30.0F, 0.0F}, lowBed, assets::CapabilityType::Sleepable);
		const QueryResult bed = run("sleep");
		EXPECT_EQ(std::get<ecs::PlaceKey>(pickOf(bed).identity), keyOf({30.0F, 0.0F}, lowBed))
			<< "any bed before the ground, at any distance, at any quality";
		EXPECT_EQ(bed.visits, 1U) << "the ground, the lower class, is not walked once a bed survives";

		remember({6.0F, 0.0F}, berry, assets::CapabilityType::Carryable);
		remember({12.0F, 0.0F}, stew, assets::CapabilityType::Carryable);
		EXPECT_EQ(pickOf(run("near_first")).item, berry) << "the better stew is past the line";
		EXPECT_EQ(pickOf(run("good_first")).item, stew) << "the nearer berries are below the quality line";
	}

	// Among sleepable things a quality point is worth a metre (place_to_sleep): a bed at 70 beats a spot at 55 up to 15 m
	// farther.
	TEST_F(QueriesTest, SleepTradesAPlacesQualityAgainstDistance) {
		load(
			R"(<query id="sleep"><from capability="sleepable"/><from place="here"/><prefer fact="is_place"/><weigh fact="sleep_quality" by="100"/><weigh fact="distance" by="-1"/></query>)"
		);
		const uint32_t bed = registerSleepable("Bed", 70.0F);
		const uint32_t spot = registerSleepable("Spot", 55.0F);
		remember({5.0F, 0.0F}, spot, assets::CapabilityType::Sleepable);
		remember({21.0F, 0.0F}, bed, assets::CapabilityType::Sleepable);
		EXPECT_EQ(std::get<ecs::PlaceKey>(pickOf(run("sleep")).identity), keyOf({5.0F, 0.0F}, spot)) << "55 - 5 against 70 - 21";
		remember({0.0F, 19.0F}, bed, assets::CapabilityType::Sleepable);
		EXPECT_EQ(std::get<ecs::PlaceKey>(pickOf(run("sleep")).identity), keyOf({0.0F, 19.0F}, bed)) << "70 - 19 against 55 - 5";
	}

	// A seat's comfort is its sittable comfort over 100; a thing that is not sittable, and a place, read 0.
	TEST_F(QueriesTest, ComfortReadsASittableThingsComfort) {
		load(
			R"(<query id="seat"><from capability="sittable"/><from capability="sleepable"/><from place="here"/><weigh fact="comfort" by="10"/><weigh fact="distance" by="-1"/></query>)"
		);
		const auto registerSittable = [](const char* name, float comfort) {
			assets::AssetDefinition def;
			def.defName = name;
			def.capabilities.sittable = assets::SittableCapability{.comfort = comfort};
			assets::AssetRegistry::Get().registerTestDefinition(std::move(def));
			return assets::AssetRegistry::Get().getDefNameId(name);
		};
		const uint32_t bed = registerSleepable("Bed", 90.0F);
		remember({0.5F, 0.0F}, bed, assets::CapabilityType::Sleepable);
		EXPECT_EQ(pickOf(run("seat")).kind(), CandidateKind::Place) << "a bed is no seat: 0 - 0.5 against where he stands";

		const uint32_t chair = registerSittable("Chair", 60.0F);
		const uint32_t stool = registerSittable("Stool", 20.0F);
		remember({5.0F, 0.0F}, chair, assets::CapabilityType::Sittable);
		remember({1.5F, 0.0F}, stool, assets::CapabilityType::Sittable);
		EXPECT_EQ(std::get<ecs::PlaceKey>(pickOf(run("seat")).identity), keyOf({5.0F, 0.0F}, chair)) << "6 - 5 against 2 - 1.5, and 0 where he stands";
	}

	TEST_F(QueriesTest, ScaleMultipliesAFactsWeightForACreatureWithTheTrait) {
		load(R"(<query id="food"><from pile="edible"/><weigh fact="distance" by="-1"/><weigh fact="quality" by="4"/>
			<scale trait="gourmand" fact="quality" by="2"/></query>)");
		remember({1.0F, 0.0F}, berry, assets::CapabilityType::Carryable);
		remember({2.5F, 0.0F}, stew, assets::CapabilityType::Carryable);
		EXPECT_EQ(pickOf(run("food")).item, berry) << "-1 + 2 against -2.5 + 3";

		const std::vector<std::string> traits = {"gourmand"};
		QueryRequest				   gourmand = request("food");
		gourmand.traits = traits;
		EXPECT_EQ(pickOf(run(gourmand)).item, stew) << "-1 + 4 against -2.5 + 6";
	}

	// --- Picks -----------------------------------------------------------------------------------------------------

	TEST_F(QueriesTest, PickBestTakesTheHighestScoreThenTheNearestThenTheLowestKey) {
		load(R"(<query id="water"><from capability="drinkable"/><weigh fact="distance" by="-1"/></query>
			<query id="food"><from pile="edible"/><weigh fact="quality" by="4"/></query>)");
		// Three waters in one place, so they tie, and one farther off.
		for (const uint32_t water : {kOtherWater, kToilet, kWater}) {
			remember({3.0F, 0.0F}, water, assets::CapabilityType::Drinkable);
		}
		remember({0.0F, 4.0F}, kWater, assets::CapabilityType::Drinkable);
		QueryRequest asked = request("water");
		asked.alternates = 3;
		const QueryResult result = run(asked);
		ASSERT_EQ(result.ranked.size(), 4U);
		const std::vector<ecs::PlaceKey> tied = {keyOf({3.0F, 0.0F}, kWater), keyOf({3.0F, 0.0F}, kOtherWater), keyOf({3.0F, 0.0F}, kToilet)};
		for (std::size_t index = 0; index < tied.size(); ++index) {
			EXPECT_EQ(std::get<ecs::PlaceKey>(result.ranked[index].identity), tied[index]);
		}
		EXPECT_EQ(std::get<ecs::PlaceKey>(result.ranked[3].identity), keyOf({0.0F, 4.0F}, kWater));

		// Berries 4 m and 3 m off with only their quality to go by: equal, and the nearer is first.
		remember({4.0F, 0.0F}, berry, assets::CapabilityType::Carryable);
		remember({0.0F, -3.0F}, berry, assets::CapabilityType::Carryable);
		const QueryResult	  foods = run("food");
		const QueryCandidate& food = pickOf(foods);
		EXPECT_FLOAT_EQ(food.score, 2.0F);
		EXPECT_EQ(std::get<ecs::PlaceKey>(food.identity), keyOf({0.0F, -3.0F}, berry));
	}

	TEST_F(QueriesTest, PickWeightedDrawsBySeedFromTheBestSixteen) {
		load(
			R"(<query id="water" pick="weighted"><from capability="drinkable"/><exclude fact="distance" above="30"/><weigh fact="distance" by="-1"/></query>)"
		);
		for (int distance = 1; distance <= 20; ++distance) {
			remember({static_cast<float>(distance), 0.0F}, kWater, assets::CapabilityType::Drinkable);
		}
		const auto draws = [&](uint32_t seed) {
			foundation::Pcg32 generator(seed);
			world.generator = &generator;
			std::vector<int> picks(21, 0);
			for (int draw = 0; draw < 2000; ++draw) {
				++picks[static_cast<std::size_t>(std::lround(pickOf(run("water")).distance))];
			}
			return picks;
		};
		const std::vector<int> picks = draws(7);
		EXPECT_EQ(draws(7), picks) << "the same seed, the same picks";
		// Each of the best 16 by its score less the worst of them, plus 1: 16 for the nearest, 1 for the 16th.
		for (int distance = 1; distance <= 16; ++distance) {
			EXPECT_GT(picks[static_cast<std::size_t>(distance)], 0) << distance;
		}
		for (int distance = 17; distance <= 20; ++distance) {
			EXPECT_EQ(picks[static_cast<std::size_t>(distance)], 0) << distance;
		}
		EXPECT_GT(picks[1], 5 * picks[16]);
	}

	// The human's idle_place: where he last slept, ate, and worked, 20 to 3 to 2. Each draw is the one the seed's next number
	// names over the weights' shares, the candidates in rank order (alike, so nearest first). A place he has none of is not
	// in the draw, nor is where he ate or worked over 40 m off.
	TEST_F(QueriesTest, LastPlacesAreDrawnByTheirWeights) {
		library = ecs::testing::shippedEntries();
		rowConditions = ecs::testing::rowConditionsOf(library);
		evaluator.emplace(library, assets::AssetRegistry::Get(), kinds, rowConditions);
		behaviorQuery = false;
		constexpr std::string_view kIdlePlace = "human/idle_place";
		EXPECT_EQ(run(kIdlePlace).outcome, QueryOutcome::NothingKnown);

		using assets::CandidateSource;
		const world::WorldPoint slept = fromLanding(6.0F, 0.0F);
		const world::WorldPoint ate = fromLanding(0.0F, 12.0F);
		const world::WorldPoint worked = fromLanding(-20.0F, 0.0F);
		memory.lastPlaces.note(CandidateSource::PlaceSlept, slept);
		memory.lastPlaces.note(CandidateSource::PlaceAte, ate);
		memory.lastPlaces.note(CandidateSource::PlaceWorked, worked);
		foundation::Pcg32 generator(42);
		foundation::Pcg32 foreseen(42);
		world.generator = &generator;
		int elsewhere = 0;
		for (int draw = 0; draw < 64; ++draw) {
			const float at = foreseen.nextFloat() * 25.0F;
			EXPECT_EQ(pickOf(run(kIdlePlace)).position, at < 20.0F ? slept : at < 23.0F ? ate : worked) << "draw " << draw;
			elsewhere += at < 20.0F ? 0 : 1;
		}
		EXPECT_GT(elsewhere, 0) << "the seed names all three";

		const auto drawnFrom = [&] {
			QueryRequest all = request(kIdlePlace);
			all.alternates = 4;
			return run(all).ranked.size();
		};
		EXPECT_EQ(drawnFrom(), 3U);
		memory.lastPlaces.note(CandidateSource::PlaceAte, fromLanding(0.0F, 41.0F));
		EXPECT_EQ(drawnFrom(), 2U);
		memory.lastPlaces.note(CandidateSource::PlaceWorked, fromLanding(-41.0F, 0.0F));
		EXPECT_EQ(drawnFrom(), 1U);
		memory.lastPlaces.note(CandidateSource::PlaceSlept, fromLanding(300.0F, 0.0F));
		EXPECT_EQ(pickOf(run(kIdlePlace)).position, fromLanding(300.0F, 0.0F)) << "where he slept is a place however far off";
		memory.lastPlaces.note(CandidateSource::PlaceWorked, fromLanding(-39.0F, 0.0F));
		memory.lastPlaces.slept.reset();
		EXPECT_EQ(pickOf(run(kIdlePlace)).position, fromLanding(-39.0F, 0.0F)) << "never slept, and ate too far off";
	}

	TEST_F(QueriesTest, IdlePlaceDistanceMeasuresFromThePlaceHeIdlesAbout) {
		load(R"(<query id="near"><from capability="drinkable"/><exclude fact="idle_place_distance" above="5"/><weigh fact="distance" by="-1"/></query>)");
		remember({3.0F, 0.0F}, kWater, assets::CapabilityType::Drinkable);
		remember({12.0F, 0.0F}, kWater, assets::CapabilityType::Drinkable);
		EXPECT_NEAR(pickOf(run("near")).distance, 3.0F, ecs::test::kPlaceRoundingMeters) << "it reads 0 with no such place";
		memory.lastPlaces.idle = ecs::IdlePlace{.position = fromLanding(14.0F, 0.0F)};
		EXPECT_NEAR(pickOf(run("near")).distance, 12.0F, ecs::test::kPlaceRoundingMeters);
	}

	// --- The walk --------------------------------------------------------------------------------------------------

	// Each thing its own definition, so each is its own seed of the walk: the horizon stops it after the winner,
	// or after the alternates a need's nearest-of round asks for (kNearestOfCount, widened by doubling). A
	// definition-scoped fact with no upper bound (colony_stock) is worked out per definition, so it still leaves
	// each definition a horizon. An item-scoped fact nothing answers (freshness) reads 0, so it widens no horizon.
	TEST_F(QueriesTest, TheHorizonEndsTheWalkAndAlternatesWidenIt) {
		load(
			R"(<query id="water"><from capability="drinkable"/><weigh fact="distance" by="-1"/></query>
			<query id="water_by_stock"><from capability="drinkable"/><weigh fact="distance" by="-1"/><weigh fact="colony_stock" by="1"/></query>
			<query id="water_by_freshness"><from capability="drinkable"/><weigh fact="distance" by="-1"/><weigh fact="freshness" by="30"/></query>)"
		);
		for (uint32_t i = 0; i < 50; ++i) {
			remember({static_cast<float>(i + 1), 0.0F}, kWater + 100 + i, assets::CapabilityType::Drinkable);
		}
		QueryRequest asked = request("water");
		EXPECT_EQ(run(asked).visits, 1U);
		for (const std::size_t round : {ecs::kNearestOfCount, ecs::kNearestOfCount << 1, ecs::kNearestOfCount << 2}) {
			asked.alternates = round - 1;
			const QueryResult result = run(asked);
			EXPECT_EQ(result.visits, round);
			ASSERT_EQ(result.ranked.size(), round);
			EXPECT_NEAR(result.ranked.back().distance, static_cast<float>(round), ecs::test::kPlaceRoundingMeters);
		}
		// colony_stock reads 0 for every water (no storage container holds one), so each definition's bound is its own terms.
		EXPECT_EQ(run("water_by_stock").visits, 1U);
		EXPECT_EQ(run("water_by_freshness").visits, 1U);
	}

	// A definition with more than 32 occupied cells is walked outward in rings: from beside a block of cells
	// the walk looks in a few rings and finds the nearest; from far away it switches partway to opening every
	// occupied cell left. Both pick what a brute-force sort picks.
	TEST_F(QueriesTest, TheRingWalkFindsWhatABruteForceSortFinds) {
		load(R"(<query id="water"><from capability="drinkable"/><weigh fact="distance" by="-1"/></query>)");
		for (int cellX = 1; cellX <= 16; ++cellX) {
			for (int cellY = 0; cellY < 16; ++cellY) {
				const glm::vec2 position{static_cast<float>(cellX) * 16.0F + 3.0F, static_cast<float>(cellY) * 16.0F + 5.0F};
				remember(position, kWater, assets::CapabilityType::Drinkable);
			}
		}
		const std::size_t occupied = memory.rememberedOfDefinition(kWater)->cells.size();
		ASSERT_GT(occupied, 32U);
		const auto bruteForce = [&](glm::vec2 from) {
			// Nearest first, ties by the offset from the asker (x, then y), then by key: the walk's order.
			std::vector<std::tuple<float, float, float, ecs::PlaceKey>> everything;
			for (const auto& [key, known] : memory.knownWorldEntities) {
				const glm::vec2 offset = world::offset(kLanding, known.position) - from;
				everything.emplace_back(glm::dot(offset, offset), offset.x, offset.y, key);
			}
			std::ranges::sort(everything);
			return everything;
		};
		for (const glm::vec2 from : {glm::vec2{8.0F, 128.0F}, glm::vec2{-3000.0F, -2500.0F}}) {
			QueryRequest asked = request("water");
			asked.position = kLanding + from;
			asked.alternates = ecs::kNearestOfCount - 1;
			const QueryResult result = run(asked);
			const auto		  expected = bruteForce(from);
			ASSERT_EQ(result.ranked.size(), ecs::kNearestOfCount);
			for (std::size_t index = 0; index < ecs::kNearestOfCount; ++index) {
				EXPECT_EQ(std::get<ecs::PlaceKey>(result.ranked[index].identity), std::get<3>(expected[index]))
					<< "from (" << from.x << ", " << from.y << ") " << index;
			}
			if (from.x > 0.0F) {
				EXPECT_LT(result.cellsTouched, occupied) << "beside the block, a few rings";
			} else {
				EXPECT_GT(result.cellsTouched, occupied) << "far away, rings cost more, and every occupied cell is opened";
			}
		}
	}

	// Weighing `trip_seconds`, the walk ends at a bound worked out per definition. Whatever is scattered round him (plants with
	// a pool and without, quick and slow to cut, piles of one to six units, piles nobody has counted, and storage containers
	// with a few units above their minimum), the pick and the runners-up are what costing every known source gives. So are they
	// with two of the plants walked to by way of a tool. With a limit on what a source may add to the walk in, those within it
	// are ranked alone, and the rest only where there are none.
	TEST_F(QueriesTest, TheCheapestTripIsFoundAsABruteForceScanFindsIt) {
		behaviorQuery = false;
		load(
			"",
			R"(<query id="any_source"><from yields="goal"/><from pile="goal"/><from container="goal"/><weigh fact="trip_seconds" by="-1"/></query>
			<query id="a_cut"><from yields="goal"/><weigh fact="trip_seconds" by="-1"/></query>
			<query id="a_pile"><from pile="goal"/><weigh fact="trip_seconds" by="-1"/></query>)"
		);
		struct Plant {
			const char* name;
			uint32_t	amountMin;
			uint32_t	amountMax;
			uint32_t	poolMin;
			uint32_t	poolMax;
			float		durability;
			uint32_t	definition = 0;
		};
		std::array<Plant, 4> plants{{
			{"PoolBush", 1, 1, 3, 5, 40.0F},
			{"QuickReed", 2, 3, 0, 0, 1.0F},
			{"SlowTree", 14, 30, 0, 0, 1800.0F},
			{"BigPool", 2, 2, 20, 30, 15.0F},
		}};
		for (Plant& plant : plants) {
			assets::AssetDefinition definition;
			definition.defName = plant.name;
			definition.capabilities.harvestable = assets::HarvestableCapability{};
			definition.capabilities.harvestable->yieldDefName = "Berry";
			definition.capabilities.harvestable->amountMin = plant.amountMin;
			definition.capabilities.harvestable->amountMax = plant.amountMax;
			definition.capabilities.harvestable->totalResourceMin = plant.poolMin;
			definition.capabilities.harvestable->totalResourceMax = plant.poolMax;
			definition.capabilities.harvestable->durability = plant.durability;
			assets::AssetRegistry::Get().registerTestDefinition(std::move(definition));
			plant.definition = assets::AssetRegistry::Get().getDefNameId(plant.name);
		}

		struct Source {
			glm::vec2			position;
			ecs::TargetIdentity identity;
			/// What it holds, one for a pile nobody has counted (a berry is picked up one at a time), and what one take of it
			/// brings, no limit for loose goods.
			float		 holds;
			float		 perTake;
			const Plant* plant = nullptr;
			/// Of its durability, what a cut put down has done.
			float workDone = 0.0F;
		};
		constexpr float kSecondsPerMeter = 30.0F;
		constexpr float kPickupSeconds = 30.0F;
		constexpr float kCutRate = 1.0F / 6.0F;
		constexpr float kLean = 0.2F;
		constexpr float kUnlimited = std::numeric_limits<float>::infinity();

		std::mt19937 generator(1570);
		const auto	 between = [&generator](float least, float most) {
			  return least + (static_cast<float>(generator() % 10000) / 10000.0F * (most - least));
		};
		const auto point = [&between](float extent) {
			const float x = between(-extent, extent);
			const float y = between(-extent, extent);
			return glm::vec2{x, y};
		};
		uint64_t known = 0;
		uint64_t visited = 0;
		for (int layout = 0; layout < 24; ++layout) {
			SCOPED_TRACE("layout " + std::to_string(layout));
			memory = ecs::Memory{};
			ecs::World			pileWorld;
			ecs::LoosePileIndex piles;
			ecs::CutWork		cutWork;
			std::vector<Source> sources;
			const float			extent = layout % 3 == 0 ? 60.0F : 220.0F;
			const int			perPlant = layout % 2 == 0 ? 60 : 4;
			for (const Plant& plant : plants) {
				for (int index = 0; index < perPlant; ++index) {
					const glm::vec2 at = point(extent);
					remember(at, plant.definition, assets::CapabilityType::Harvestable);
					const float aCut = static_cast<float>(plant.amountMin + plant.amountMax) / 2.0F;
					const float pool = static_cast<float>(plant.poolMin + plant.poolMax) / 2.0F;
					sources.push_back({at, keyOf(at, plant.definition), pool > 0.0F ? pool : aCut, aCut, &plant});
					if (index % 4 == 0) {
						sources.back().workDone = between(0.1F, 0.95F) * plant.durability;
						cutWork.start(keyOf(at, plant.definition));
						cutWork.add(keyOf(at, plant.definition), sources.back().workDone);
					}
				}
			}
			for (int index = 0; index < 80; ++index) {
				const glm::vec2 at = point(extent);
				remember(at, berry, assets::CapabilityType::Carryable);
				const uint32_t units = generator() % 7;
				if (units > 0) {
					const ecs::EntityID pile = pileWorld.createEntity();
					pileWorld.addComponent<ecs::ResourceStack>(pile, ecs::ResourceStack{.quantity = units});
					piles.add(pile, berry, kLanding + at);
				}
				sources.push_back({at, keyOf(at, berry), units > 0 ? static_cast<float>(units) : 1.0F, kUnlimited});
			}
			std::vector<KnownStorageContainer> containers;
			for (uint32_t index = 0; index < 6; ++index) {
				const glm::vec2 at = point(extent);
				const uint32_t	aboveMinimum = 1 + (generator() % 6);
				containers.push_back(
					{.storageContainer = 500 + index,
					 .key = ecs::test::numberedKey(5000 + index),
					 .position = kLanding + at,
					 .item = berry,
					 .quantity = aboveMinimum}
				);
				sources.push_back({at, ecs::StorageContainerKey{.place = containers.back().key, .container = 500 + index}, static_cast<float>(aboveMinimum), kUnlimited});
			}
			world.world = &pileWorld;
			world.piles = &piles;
			world.cutWork = &cutWork;
			world.storageContainers = containers;

			struct Trip {
				bool  carriesSome;
				bool  fetchesTool;
				float mostAdded = kUnbounded;
			};
			for (const uint32_t wanted : {1U, 4U, 12U}) {
				for (const auto& [carriesSome, fetchesTool, mostAdded] :
					 {Trip{false, false}, Trip{true, false}, Trip{false, true}, Trip{true, true}, Trip{true, false, 40.0F}, Trip{true, true, 40.0F}}) {
					const bool limited = mostAdded < kUnbounded;
					for (const float withinMeters : {kUnbounded, 45.0F}) {
						for (const char* query : {"any_source", "a_cut", "a_pile"}) {
							const glm::vec2 here = point(extent);
							const glm::vec2 tool = point(extent * 0.5F);
							const WayPoint	byTool{.position = kLanding + tool, .meters = glm::distance(here, tool)};
							const auto		takesTool = [&](uint32_t definition) {
								 return fetchesTool && (definition == plants[0].definition || definition == plants[2].definition);
							};
							const auto throughTool = [&](uint32_t definition) { return GateAnswer(true, takesTool(definition) ? &byTool : nullptr); };
							const glm::vec2 destination = point(extent * 1.5F);
							const QueryGoal goal{
								.goalId = 1, .destination = 70, .destinationPosition = kLanding + destination, .item = berry
							};
							QueryRequest asked = request(query);
							asked.position = kLanding + here;
							asked.goal = &goal;
							// Asked for the pick alone, the walk may end before the limit is reached.
							asked.alternates = limited && layout % 2 == 1 ? 0 : 5;
							asked.claims = {.kinds = kSourceClaim, .wanted = wanted};
							asked.withinMeters = withinMeters;
							asked.gate = DefinitionGate::of(throughTool);
							asked.supply = SupplyReading{
								.secondsPerMeter = kSecondsPerMeter,
								.wanted = wanted,
								.takeSeconds = kPickupSeconds,
								.cutRate = kCutRate,
								.harvestedLean = kLean,
								.carriesSome = carriesSome,
								.mostAddedSeconds = mostAdded * kSecondsPerMeter,
							};

							struct Cost {
								bool		  pastLimit;
								float		  seconds;
								const Source* source;
							};
							std::vector<Cost> costs;
							bool			  onTheLine = false; // rounding decides which side of the limit one is on
							float										 mostLoads = 1.0F;
							for (const Source& source : sources) {
								const bool	byWay = source.plant != nullptr && takesTool(source.plant->definition);
								const float toTool = byWay ? byTool.meters : 0.0F;
								const float walk = glm::distance(byWay ? tool : here, source.position);
								const bool	cut = source.plant != nullptr;
								const bool	pile = !cut && std::holds_alternative<ecs::PlaceKey>(source.identity);
								if (toTool + walk > withinMeters || (query == std::string_view("a_cut") && !cut) ||
									(query == std::string_view("a_pile") && !pile)) {
									continue;
								}
								const float gives = std::min(source.holds, static_cast<float>(wanted));
								const float takes = std::max(std::ceil(gives / source.perTake), 1.0F);
								const float work = takes * (cut ? source.plant->durability / kCutRate : kPickupSeconds);
								const float straightIn = carriesSome ? glm::distance(here, destination) : 0.0F;
								const float seconds = (((walk * kSecondsPerMeter) + work) * static_cast<float>(wanted) / gives) +
													  ((toTool + glm::distance(source.position, destination) - straightIn) * kSecondsPerMeter) -
													  (source.workDone / kCutRate);
								mostLoads = std::max(mostLoads, static_cast<float>(wanted) / gives);
								const float added = toTool + walk + glm::distance(source.position, destination) - straightIn;
								onTheLine = onTheLine || std::abs(added - mostAdded) < 4.0F * ecs::test::kPlaceRoundingMeters;
								costs.push_back({added > mostAdded, seconds * (cut ? 1.0F : 1.0F - kLean), &source});
							}
							if (onTheLine) {
								continue;
							}
							std::ranges::sort(costs, {}, [](const Cost& cost) { return std::pair(cost.pastLimit, cost.seconds); });

							evaluator->beginDecision();
							const QueryResult result = run(asked);
							known += limited ? 0 : costs.size();
							visited += limited ? 0 : result.visits;
							SCOPED_TRACE(
								std::string(query) + ", wanted " + std::to_string(wanted) + (carriesSome ? ", with goods in hand" : "") +
								(fetchesTool ? ", by way of a tool" : "") + (limited ? ", within a limit" : "") +
								(withinMeters < kUnbounded ? ", within 45 m" : "")
							);
							const auto joining =
								static_cast<std::size_t>(std::ranges::count_if(costs, [](const Cost& cost) { return !cost.pastLimit; }));
							ASSERT_EQ(result.ranked.size(), std::min<std::size_t>(joining > 0 ? joining : costs.size(), asked.alternates + 1));
							// To the source and back once a load, to the tool, and to the goal
							const float rounding = ecs::test::kPlaceRoundingMeters * kSecondsPerMeter * (mostLoads + 2.0F);
							const auto	slack = [&](float cost) { return 0.05F + (std::abs(cost) * 1.0e-4F) + rounding; };
							for (std::size_t index = 0; index < result.ranked.size(); ++index) {
								ASSERT_NEAR(-result.ranked[index].score, costs[index].seconds, slack(costs[index].seconds)) << index;
							}
							if (!costs.empty()) {
								// Two sources may cost the same within the rounding.
								const auto picked = std::ranges::find_if(costs, [&](const Cost& cost) {
									return cost.source->identity == result.ranked.front().identity;
								});
								ASSERT_NE(picked, costs.end());
								EXPECT_NEAR(picked->seconds, costs.front().seconds, slack(costs.front().seconds));
								EXPECT_EQ(picked->pastLimit, costs.front().pastLimit);
							}
						}
					}
				}
			}
		}
		EXPECT_LT(visited * 4, known * 3) << "the walk hardly ended early";
	}

	// What a pile holds ends the search for one early, and never changes what it finds: over random ground, the queries of one
	// decision (their goals, the units wanted, the claims read, the limits, and the refusals all their own) give the pick, the
	// alternates, and what is held or refused ahead of them that a search of every pile gives.
	TEST_F(QueriesTest, PilesPassedByForWhatTheyHoldChangeNoAnswer) {
		behaviorQuery = false;
		load("", R"(<query id="pile"><from pile="Berry"/><weigh fact="trip_seconds" by="-1"/></query>
			<query id="any_source"><from yields="Berry"/><from pile="Berry"/><weigh fact="trip_seconds" by="-1"/></query>)");
		constexpr float	   kSecondsPerMeter = 30.0F;
		constexpr uint32_t kHuge = 60;
		std::mt19937	   generator(1866);
		std::mt19937	   lifts(1921);
		const auto		   below = [&generator](uint32_t end) { return static_cast<uint32_t>(generator() % end); };
		const auto		   point = [&](uint32_t extent) {
			return glm::vec2{static_cast<float>(below(20 * extent)) / 10.0F, static_cast<float>(below(20 * extent)) / 10.0F} -
				   static_cast<float>(extent);
		};
		// With no huge pile, with one, and with a tenth of them huge: the plain queries for a full load alone.
		std::array<uint64_t, 3> visited{};
		std::array<uint64_t, 3> visitedByAll{};
		uint32_t				held = 0;
		uint32_t				refusedAhead = 0;
		uint32_t				cases = 0;
		for (uint32_t layout = 0; layout < 340; ++layout) {
			SCOPED_TRACE("layout " + std::to_string(layout));
			const std::size_t hugePiles = layout % 3;
			memory = ecs::Memory{};
			ecs::World			pileWorld;
			ecs::LoosePileIndex piles;
			ecs::World			holdersWorld;
			world.world = &pileWorld;
			world.piles = &piles;
			const uint32_t extent = layout % 2 == 0 ? 150 : 40;
			for (int index = 0; index < 4; ++index) {
				remember(point(extent), bush, assets::CapabilityType::Harvestable);
			}
			for (uint32_t index = 0; index < 90; ++index) {
				const glm::vec2 at = point(extent);
				remember(at, berry, assets::CapabilityType::Carryable);
				// One in nine has gone since he saw it, and one in ten has another in its cell.
				const bool	   huge = hugePiles == 1 ? index == 40 : hugePiles == 2 && index % 10 == 0;
				const uint32_t units = huge ? kHuge : index % 9 == 0 ? 0 : 1 + below(8);
				for (uint32_t pile = 0; pile < (units == 0 ? 0U : index % 10 == 5 ? 2U : 1U); ++pile) {
					const ecs::EntityID entity = pileWorld.createEntity();
					pileWorld.addComponent<ecs::ResourceStack>(entity, ecs::ResourceStack{.quantity = pile == 0 ? units : 1 + below(8)});
					piles.add(entity, berry, kLanding + at);
				}
				if (index % 4 == 0) {
					ecs::Task& task = holdersWorld.addComponent<ecs::Task>(holdersWorld.createEntity());
					task.chain.depth = 1;
					task.instanceId = ++instances;
					task.claimSeq = instances;
					task.priorityTier = ecs::rungNamed("committed_work");
					ASSERT_TRUE(task.claims.push(
						ecs::Claim::sourceQuantity(keyOf(at, berry), berry, below(2) == 0 ? std::max(units, 1U) : 1 + below(4))
					));
				}
			}
			claims.rebuild(holdersWorld);
			world.claims = &claims;

			const WayPoint byTool{.position = kLanding + point(extent), .meters = 20.0F};
			const auto	   throughTool = [&](uint32_t definition) { return GateAnswer(true, definition == bush ? &byTool : nullptr); };
			evaluator->beginDecision();
			for (int query = 0; query < 14; ++query) {
				const QueryGoal goal{.goalId = 1, .destination = 70, .destinationPosition = kLanding + point(extent), .item = berry};
				QueryRequest	asked = request(below(4) == 0 ? "any_source" : "pile");
				asked.goal = &goal;
				asked.alternates = below(3) == 0 ? below(4) : 0;
				const uint32_t wanted = below(3) == 0 ? 1 + below(8) : 30 + below(30);
				asked.claims = {.kinds = kSourceClaim, .wanted = below(2) == 0 ? wanted : 1 + below(90)};
				asked.withinMeters = below(3) == 0 ? 60.0F : kUnbounded;
				if (below(2) == 0) {
					asked.gate = DefinitionGate::of(throughTool);
				}
				if (below(5) == 0) {
					asked.keepKey = memory.rememberedOfDefinition(berry)->keys[below(80)];
					asked.keepWorthSeconds = 2000.0F;
				}
				asked.supply = SupplyReading{
					.secondsPerMeter = kSecondsPerMeter,
					.wanted = wanted,
					.takeSeconds = 30.0F,
					.harvestedLean = 0.2F,
					.carriesSome = below(2) == 0,
					.mostAddedSeconds = below(3) == 0 ? 30.0F * kSecondsPerMeter : kUnbounded,
				};
				if (lifts() % 3 == 0) {
					asked.supply->mostLifted = 1 + static_cast<uint32_t>(lifts() % 20);
				}
				const uint32_t carries = below(3) == 0 ? 1 + below(5) : kHuge * 2;
				const auto	   tooMuch = [carries](const QueryCandidate& candidate) { return candidate.claimQuantity > carries; };
				asked.refusal = CandidateRefusal::of(tooMuch);

				struct Answer {
					QueryOutcome							outcome;
					std::vector<ecs::TargetIdentity>		ranked;
					std::vector<float>						scores;
					std::optional<ecs::TargetIdentity>		reserved;
					std::optional<ecs::TargetIdentity>		refused;
				};
				const auto answerOf = [](const QueryResult& result, std::size_t most) {
					Answer answer{.outcome = result.outcome};
					for (std::size_t index = 0; index < std::min(result.ranked.size(), most); ++index) {
						answer.ranked.push_back(result.ranked[index].identity);
						answer.scores.push_back(result.ranked[index].score);
					}
					answer.reserved = result.reserved.has_value() ? std::optional(result.reserved->identity) : std::nullopt;
					answer.refused = result.refused.has_value() ? std::optional(result.refused->identity) : std::nullopt;
					return answer;
				};
				const std::size_t most = asked.alternates + 1;
				const QueryResult early = run(asked);
				const Answer	  found = answerOf(early, most);
				const bool plain = most == 1 && wanted >= 30 && carries > kHuge && asked.supply->mostAddedSeconds == kUnbounded;
				visited[hugePiles] += plain ? early.visits : 0;
				// Room for every one of them leaves nothing to beat, so none is passed by.
				asked.alternates = 200;
				const QueryResult whole = run(asked);
				const Answer	  expected = answerOf(whole, most);
				visitedByAll[hugePiles] += plain ? whole.visits : 0;
				SCOPED_TRACE("query " + std::to_string(query) + ", wanted " + std::to_string(wanted));
				ASSERT_EQ(found.outcome, expected.outcome);
				ASSERT_EQ(found.ranked, expected.ranked);
				ASSERT_EQ(found.scores, expected.scores);
				ASSERT_EQ(found.reserved, expected.reserved);
				ASSERT_EQ(found.refused, expected.refused);
				held += found.reserved.has_value() ? 1 : 0;
				refusedAhead += found.refused.has_value() ? 1 : 0;
				++cases;
			}
		}
		EXPECT_GT(held, cases / 50);
		EXPECT_GT(refusedAhead, cases / 50);
		for (std::size_t huge = 0; huge < visited.size(); ++huge) {
			EXPECT_LT(visited[huge] * 4, visitedByAll[huge]) << huge;
		}
	}

	// Which pile he gets, which he was refused or finds held ahead of it, and which is cheapest to come back for are what the
	// costs written out here say, whoever's a pile is and however it is claimed.
	TEST_F(QueriesTest, PilesHeldOwnedAndRefusedRankAsTheirCostsWrittenOutSay) {
		behaviorQuery = false;
		load("", R"(<query id="pile"><from pile="Berry"/><weigh fact="trip_seconds" by="-1"/></query>)");
		constexpr float			kSecondsPerMeter = 30.0F;
		constexpr float			kTakeSeconds = 30.0F;
		constexpr float			kLean = 0.2F;
		constexpr ecs::EntityID kSomebodyElse = 900000;
		constexpr float			kSlack = 1.0F;
		const uint32_t			uncounted = assets::AssetRegistry::Get().getDefinitionById(berry)->capabilities.carryable->quantity;
		std::mt19937			generator(983);
		std::mt19937			lifts(1921);
		const auto				below = [&generator](uint32_t end) { return static_cast<uint32_t>(generator() % end); };
		const auto				point = [&] { return glm::vec2{static_cast<float>(below(1200)), static_cast<float>(below(1200))} / 10.0F - 60.0F; };
		enum class Whose : uint8_t { Anybodys, His, SomebodyElses, ClaimedItself };
		struct Pile {
			world::WorldPoint at;
			uint32_t		  units = 0; // 0 for one gone since he saw it
			uint32_t		  claimed = 0;
			Whose			  whose = Whose::Anybodys;
		};
		struct Costed {
			ecs::TargetIdentity identity;
			bool				pastLimit = false;
			float				seconds = 0.0F;
			[[nodiscard]] bool	ahead(const Costed& other) const { return std::tie(pastLimit, seconds) < std::tie(other.pastLimit, other.seconds); }
			[[nodiscard]] bool	near(const Costed& other) const { return pastLimit == other.pastLimit && std::abs(seconds - other.seconds) < kSlack; }
		};
		uint32_t cases = 0;
		uint32_t refusals = 0;
		uint32_t reservedAhead = 0;
		uint32_t backForAnother = 0;
		uint32_t favorDecides = 0;
		uint32_t backForTooMany = 0;
		for (uint32_t layout = 0; layout < 200; ++layout) {
			memory = ecs::Memory{};
			ecs::World			pileWorld;
			ecs::LoosePileIndex piles;
			ecs::World			holdersWorld;
			world.world = &pileWorld;
			world.piles = &piles;
			std::vector<Pile> laid;
			const auto		  hold = [&](const ecs::Claim& claim) {
				   ecs::Task& task = holdersWorld.addComponent<ecs::Task>(holdersWorld.createEntity());
				   task.chain.depth = 1;
				   task.instanceId = ++instances;
				   task.claimSeq = instances;
				   task.priorityTier = ecs::rungNamed("committed_work");
				   ASSERT_TRUE(task.claims.push(claim));
			};
			for (uint32_t index = 0; index < 50; ++index) {
				const glm::vec2 at = point();
				remember(at, berry, assets::CapabilityType::Carryable);
				Pile pile{.at = kLanding + at, .units = index % 8 == 0 ? 0 : 1 + below(12)};
				if (index % 5 == 1 && pile.units > 0) {
					pile.whose = static_cast<Whose>(1 + below(3));
					pile.units = 1;
				} else if (index % 3 == 0) {
					pile.claimed = 1 + below(12);
					hold(ecs::Claim::sourceQuantity(keyOf(at, berry), berry, pile.claimed));
				}
				if (pile.units > 0) {
					const ecs::EntityID entity = pileWorld.createEntity();
					auto&				stack = pileWorld.addComponent<ecs::ResourceStack>(entity, ecs::ResourceStack{.quantity = pile.units});
					if (pile.whose != Whose::Anybodys) {
						const ecs::EntityID item = pileWorld.createEntity();
						stack.uniqueItem = item;
						if (pile.whose == Whose::ClaimedItself) {
							hold(ecs::Claim::use(item));
						} else {
							ecs::setOwner(pileWorld, item, pile.whose == Whose::His ? request("pile").creature : kSomebodyElse);
						}
					}
					piles.add(entity, berry, pile.at);
				}
				laid.push_back(pile);
			}
			claims.rebuild(holdersWorld);
			world.claims = &claims;
			evaluator->beginDecision();
			for (int query = 0; query < 8; ++query) {
				SCOPED_TRACE("layout " + std::to_string(layout) + ", query " + std::to_string(query));
				const QueryGoal goal{.goalId = 1, .destination = 70, .destinationPosition = kLanding + point(), .item = berry};
				const uint32_t	asks = 1 + below(12);
				const uint32_t	wanted = 1 + below(12);
				const uint32_t	carries = 1 + below(6);
				const auto		later = static_cast<float>(1 + below(20));
				const float		mostAdded = below(2) == 0 ? 20.0F * kSecondsPerMeter : kUnbounded;
				const uint32_t	mostLifted = mostAdded < kUnbounded && lifts() % 2 == 0 ? 1 + static_cast<uint32_t>(lifts() % 8) : std::numeric_limits<uint32_t>::max();
				QueryRequest	asked = request("pile");
				asked.goal = &goal;
				asked.claims = {.kinds = kSourceClaim | kUseClaim, .wanted = asks};
				asked.supply = SupplyReading{
					.secondsPerMeter = kSecondsPerMeter,
					.wanted = wanted,
					.takeSeconds = kTakeSeconds,
					.harvestedLean = kLean,
					.carriesSome = true,
					.mostAddedSeconds = mostAdded,
					.mostLifted = mostLifted,
				};
				const auto tooMuch = [carries](const QueryCandidate& candidate) { return candidate.claimQuantity > carries; };
				// The asker favors every seventh pile, as he does one laid down for his container.
				const auto favorOf = [this, &laid, later](const ecs::TargetIdentity& identity) {
					for (std::size_t index = 0; index < laid.size(); index += 7) {
						if (identity == ecs::TargetIdentity{ecs::placeKey(laid[index].at, berry)}) {
							return 1500.0F / later;
						}
					}
					return 0.0F;
				};
				const auto comingBack = [&favorOf, later](const QueryCandidate& candidate) -> std::array<float, 2> {
					const float cost = joinsLoad(*candidate.trip) ? tripCostPerUnit(returnTrip(*candidate.trip, later)) : kUnbounded;
					return {cost - favorOf(candidate.identity), cost};
				};
				asked.refusal = CandidateRefusal::of(tooMuch);
				asked.comingBack = CandidateCosts::of(comingBack);

				std::optional<Costed> free;
				std::optional<Costed> refused;
				std::optional<Costed> held;
				// By whether it is past a limit.
				std::array<std::array<float, 2>, 2> backs{{{kUnbounded, kUnbounded}, {kUnbounded, kUnbounded}}};
				bool				  close = false; // two that rank within the rounding of a place
				const auto			  keep = [&close](std::optional<Costed>& best, const Costed& each) {
					   close = close || (best.has_value() && best->near(each));
					   best = !best.has_value() || each.ahead(*best) ? each : best;
				};
				const float straightIn = ecs::metersApart(asked.position, goal.destinationPosition) * kSecondsPerMeter;
				for (const Pile& pile : laid) {
					if (pile.whose == Whose::SomebodyElses) {
						continue;
					}
					const float out = ecs::metersApart(asked.position, pile.at) * kSecondsPerMeter;
					const float in = ecs::metersApart(pile.at, goal.destinationPosition) * kSecondsPerMeter;
					// One nobody can count is there to look at until somebody claims it.
					const uint32_t lying = pile.units > 0 ? pile.units : std::min(asks, uncounted);
					const uint32_t left = pile.units == 0 && pile.claimed > 0 ? 0 : lying - std::min(lying, pile.claimed);
					const bool	   taken = left == 0 || pile.whose == Whose::ClaimedItself;
					const auto	   gives = static_cast<float>(std::min(asks, taken ? lying : left));
					const float	   added = out + in - straightIn;
					close = close || std::abs(added - mostAdded) < kSlack;
					const bool	   tooMany = gives > static_cast<float>(mostLifted);
					Costed		   each{.identity = ecs::placeKey(pile.at, berry), .pastLimit = added > mostAdded || tooMany};
					const auto most = static_cast<float>(wanted);
					each.seconds = ((out + kTakeSeconds) * most / std::min(most, gives) + in - straightIn) * (1.0F - kLean);
					if (taken) {
						keep(held, each);
						continue;
					}
					keep(gives > static_cast<float>(carries) ? refused : free, each);
					if (added <= mostAdded) {
						std::array<float, 2>& back = backs[tooMany ? 1 : 0];
						each.seconds = ((in + kTakeSeconds) * later / std::min(later, gives) + in) * (1.0F - kLean) / later;
						back = {std::min(back[0], each.seconds - favorOf(each.identity)), std::min(back[1], each.seconds)};
					}
				}
				close = close || (free && refused && free->near(*refused)) || (held && free && held->near(*free)) ||
						(held && refused && held->near(*refused));
				if (close) {
					continue;
				}
				++cases;
				if (refused && free && free->pastLimit && !refused->pastLimit) {
					free.reset();
				}
				if (refused && free && free->ahead(*refused)) {
					refused.reset();
				}
				const std::optional<Costed>& best = free ? free : refused;
				if (held && best && best->ahead(*held)) {
					held.reset();
				}
				const auto identityOf = [](const auto& each) { return each.has_value() ? std::optional(each->identity) : std::nullopt; };
				const QueryResult result = run(asked);
				ASSERT_EQ(result.target() != nullptr, free.has_value());
				if (free.has_value()) {
					ASSERT_EQ(result.target()->identity, free->identity);
					EXPECT_NEAR(-result.target()->score, free->seconds, kSlack);
				}
				ASSERT_EQ(identityOf(result.refused), identityOf(refused));
				ASSERT_EQ(identityOf(result.reserved), identityOf(held));
				const std::optional<Costed>& ahead = refused ? refused : free;
				const bool					 within = ahead && !ahead->pastLimit;
				const bool					 looks = refused || (within && mostLifted < std::numeric_limits<uint32_t>::max());
				for (std::size_t measure = 0; measure < backs.size(); ++measure) {
					const std::optional<QueryCandidate>& cheapest = result.cheapestBack[measure];
					const float back = !looks ? kUnbounded : within ? std::min(backs[0][measure], backs[1][measure]) : backs[1][measure];
					ASSERT_EQ(cheapest.has_value(), back < kUnbounded);
					if (cheapest.has_value()) {
						ASSERT_NEAR(comingBack(*cheapest)[measure], back, 0.1F);
						backForTooMany += within && cheapest->preferClass == 1;
						backForAnother += refused && cheapest->identity != refused->identity && (!free || cheapest->identity != free->identity);
					}
				}
				favorDecides += result.cheapestBack[0].has_value() && result.cheapestBack[0]->identity != result.cheapestBack[1]->identity;
				refusals += refused.has_value();
				reservedAhead += held.has_value();
			}
		}
		EXPECT_GT(cases, 1000U);
		EXPECT_GT(refusals, cases / 10);
		EXPECT_GT(reservedAhead, cases / 10);
		EXPECT_GT(backForAnother, cases / 20);
		EXPECT_GT(favorDecides, cases / 50);
		EXPECT_GT(backForTooMany, cases / 50);
	}

	// With no pile too big for him about, looking for one to come back for asks the way to none of the small ones.
	TEST_F(QueriesTest, NoPileTooBigAboutCostsNoLookAtTheRest) {
		behaviorQuery = false;
		load("", R"(<query id="pile"><from pile="Berry"/><weigh fact="trip_seconds" by="-1"/></query>)");
		ecs::World			pileWorld;
		ecs::LoosePileIndex piles;
		world.world = &pileWorld;
		world.piles = &piles;
		for (int index = 0; index < 60; ++index) {
			const glm::vec2		at{5.0F + static_cast<float>(index), 0.0F};
			const ecs::EntityID pile = pileWorld.createEntity();
			pileWorld.addComponent<ecs::ResourceStack>(pile, ecs::ResourceStack{.quantity = 2});
			piles.add(pile, berry, kLanding + at);
			remember(at, berry, assets::CapabilityType::Carryable);
		}
		const QueryGoal goal{.goalId = 1, .destination = 70, .destinationPosition = kLanding, .item = berry};
		QueryRequest	asked = request("pile");
		asked.goal = &goal;
		asked.claims = {.kinds = kSourceClaim, .wanted = 8};
		asked.supply = SupplyReading{
			.secondsPerMeter = 30.0F, .wanted = 8, .takeSeconds = 30.0F, .carriesSome = true, .mostAddedSeconds = 9000.0F, .mostLifted = 3
		};
		const auto comingBack = [](const QueryCandidate& candidate) -> std::array<float, 2> {
			const float cost = tripCostPerUnit(returnTrip(*candidate.trip, 8.0F));
			return {cost, cost};
		};
		asked.comingBack = CandidateCosts::of(comingBack);
		evaluator->beginDecision();
		const QueryResult result = run(asked);
		ASSERT_NE(result.target(), nullptr);
		EXPECT_LT(result.visits, 10U);
	}

	// A pile laid larger since the last decision is priced by what lies there now, however little it held before.
	TEST_F(QueriesTest, APileThatGrewIsFoundAtTheNextDecision) {
		behaviorQuery = false;
		load("", R"(<query id="pile"><from pile="Berry"/><weigh fact="trip_seconds" by="-1"/></query>)");
		ecs::World			pileWorld;
		ecs::LoosePileIndex piles;
		world.world = &pileWorld;
		world.piles = &piles;
		const auto lay = [&](glm::vec2 at, uint32_t units) {
			const ecs::EntityID pile = pileWorld.createEntity();
			pileWorld.addComponent<ecs::ResourceStack>(pile, ecs::ResourceStack{.quantity = units});
			piles.add(pile, berry, kLanding + at);
			remember(at, berry, assets::CapabilityType::Carryable);
			return pile;
		};
		lay({5.0F, 0.0F}, 8);
		const ecs::EntityID small = lay({20.0F, 0.0F}, 1);
		QueryRequest		asked = request("pile");
		asked.claims = {.kinds = kSourceClaim, .wanted = 40};
		asked.supply = SupplyReading{.secondsPerMeter = 30.0F, .wanted = 40, .takeSeconds = 30.0F};
		evaluator->beginDecision();
		const QueryResult before = run(asked);
		EXPECT_EQ(std::get<ecs::PlaceKey>(pickOf(before).identity), keyOf({5.0F, 0.0F}, berry));
		EXPECT_EQ(before.visits, 1U) << "one berry 20 m off can't beat eight beside him";
		pileWorld.getComponent<ecs::ResourceStack>(small)->quantity = 40;
		evaluator->beginDecision();
		EXPECT_EQ(std::get<ecs::PlaceKey>(pickOf(run(asked)).identity), keyOf({20.0F, 0.0F}, berry));
	}

	// A pile another colonist takes whole is shown ahead of the pick only where it would have been picked but for them, priced
	// by what lies in it.
	TEST_F(QueriesTest, APileHeldWholeIsAheadOnlyByWhatLiesInIt) {
		behaviorQuery = false;
		load("", R"(<query id="pile"><from pile="Berry"/><weigh fact="trip_seconds" by="-1"/></query>)");
		ecs::World			pileWorld;
		ecs::LoosePileIndex piles;
		world.world = &pileWorld;
		world.piles = &piles;
		const auto lay = [&](glm::vec2 at, uint32_t units) {
			const ecs::EntityID pile = pileWorld.createEntity();
			pileWorld.addComponent<ecs::ResourceStack>(pile, ecs::ResourceStack{.quantity = units});
			piles.add(pile, berry, kLanding + at);
			remember(at, berry, assets::CapabilityType::Carryable);
			return pile;
		};
		const ecs::EntityID heldPile = lay({5.0F, 0.0F}, 1);
		lay({8.0F, 0.0F}, 8);
		holdClaim(ecs::Claim::sourceQuantity(keyOf({5.0F, 0.0F}, berry), berry, 8), Holding::Work, "committed_work");
		QueryRequest asked = request("pile");
		asked.claims = {.kinds = kSourceClaim, .wanted = 8};
		asked.supply = SupplyReading{.secondsPerMeter = 30.0F, .wanted = 8, .takeSeconds = 30.0F};
		evaluator->beginDecision();
		EXPECT_FALSE(run(asked).reserved.has_value()) << "one berry is no nearer load than eight";
		pileWorld.getComponent<ecs::ResourceStack>(heldPile)->quantity = 8;
		evaluator->beginDecision();
		const QueryResult held = run(asked);
		EXPECT_EQ(std::get<ecs::PlaceKey>(pickOf(held).identity), keyOf({8.0F, 0.0F}, berry));
		ASSERT_TRUE(held.reserved.has_value());
		EXPECT_EQ(std::get<ecs::PlaceKey>(held.reserved->identity), keyOf({5.0F, 0.0F}, berry));
	}

	// The ring walk anywhere on the smallest planet, longitude 180 through the block or a pole beside it: more than 32
	// occupied cells, asked from inside them at either end and from far off, give a brute-force sort's order, and take
	// about as many looks everywhere.
	TEST_F(QueriesTest, TheRingWalkFindsWhatABruteForceSortFindsAnywhere) {
		const world::WorldGrid::Scope smallPlanet{world::test::smallPlanet()};
		load(R"(<query id="water"><from capability="drinkable"/><weigh fact="distance" by="-1"/></query>)");
		std::size_t fewestLooks = std::numeric_limits<std::size_t>::max();
		std::size_t mostLooks = 0;
		for (const world::test::TestPlace& testPlace : world::test::kTestPlaces) {
			SCOPED_TRACE(testPlace.name);
			const world::test::TestPoints at{world::test::pointAt(testPlace)};
			ecs::Memory					  remembered;
			for (int cellX = -6; cellX < 6; ++cellX) {
				for (int cellY = 0; cellY < 4; ++cellY) {
					remembered.rememberWorldEntity(at(cellX * 16.0 + 3.0, cellY * 16.0 + 5.0), kWater, bitOf(assets::CapabilityType::Drinkable));
				}
			}
			EXPECT_GT(remembered.rememberedOfDefinition(kWater)->cells.size(), 32U);
			// Ranked as the query scores them: by distance, then offset. Far off, two things whose squared distances
			// differ can share one float distance.
			const auto bruteForce = [&](world::WorldPoint from) {
				std::vector<std::tuple<float, float, float, ecs::PlaceKey>> everything;
				for (const auto& [key, known] : remembered.knownWorldEntities) {
					const glm::vec2 offset = world::offset(from, known.position);
					everything.emplace_back(ecs::metersApart(from, known.position), offset.x, offset.y, key);
				}
				std::ranges::sort(everything);
				return everything;
			};
			std::size_t looks = 0;
			for (const world::WorldPoint from : {at(-40.0, 30.0), at(30.0, 20.0), at(4000.0, 30.0)}) {
				QueryRequest asked = request("water");
				asked.position = from;
				asked.memory = &remembered;
				asked.alternates = ecs::kNearestOfCount - 1;
				const QueryResult result = run(asked);
				const auto		  expected = bruteForce(from);
				ASSERT_EQ(result.ranked.size(), ecs::kNearestOfCount);
				for (std::size_t index = 0; index < ecs::kNearestOfCount; ++index) {
					// Two within the rounding of places may come either way about
					EXPECT_NEAR(result.ranked[index].distance, std::get<0>(expected[index]), ecs::test::kPlaceRoundingMeters) << index;
				}
				looks += result.cellsTouched;
			}
			fewestLooks = std::min(fewestLooks, looks);
			mostLooks = std::max(mostLooks, looks);
		}
		EXPECT_LE(mostLooks, 2 * fewestLooks);
	}

	// A nearness fact counts what lies on the other side of longitude 180 or beside a pole: food a few metres west scores a
	// place as the same layout does anywhere else.
	TEST_F(QueriesTest, ANearnessFactReachesTheSameEverywhere) {
		const world::WorldGrid::Scope smallPlanet{world::test::smallPlanet()};
		load(R"(<query id="here"><from place="here"/><weigh fact="food_nearby" by="1"/></query>)");
		std::vector<float> scores;
		for (const world::test::TestPlace& testPlace : world::test::kTestPlaces) {
			SCOPED_TRACE(testPlace.name);
			const world::test::TestPoints at{world::test::pointAt(testPlace)};
			ecs::Memory					  remembered;
			remembered.rememberWorldEntity(at(-1.5, 1.0), berry, bitOf(assets::CapabilityType::Edible));
			QueryRequest asked = request("here");
			asked.position = at(1.5, 0.0);
			asked.memory = &remembered;
			const QueryResult result = run(asked);
			ASSERT_EQ(result.outcome, QueryOutcome::Found);
			scores.push_back(result.ranked.front().score);
		}
		EXPECT_GT(scores.front(), 0.0F);
		for (const float score : scores) {
			EXPECT_NEAR(score, scores.front(), ecs::test::kPlaceRoundingMeters);
		}
	}

	TEST_F(QueriesTest, AFallbackRowIsTakenOnlyWhenNothingElseSurvivesAndIgnoresTheRows) {
		load(
			R"(<query id="relief"><from capability="toilet"/><from place="here" fallback="true"/><exclude fact="is_place"/><exclude fact="distance" above="20"/><weigh fact="distance" by="-1"/></query>)"
		);
		const QueryCandidate& ground = pickOf(run("relief"));
		EXPECT_TRUE(ground.fallback);
		EXPECT_EQ(ground.kind(), CandidateKind::Place) << "no exclusion removes a fallback candidate";

		remember({30.0F, 0.0F}, kToilet, assets::CapabilityType::Toilet);
		EXPECT_TRUE(pickOf(run("relief")).fallback) << "the latrine is excluded, so nothing else survives";
		remember({12.0F, 0.0F}, kToilet, assets::CapabilityType::Toilet);
		const QueryCandidate& latrine = pickOf(run("relief"));
		EXPECT_FALSE(latrine.fallback);
		EXPECT_EQ(std::get<ecs::PlaceKey>(latrine.identity), keyOf({12.0F, 0.0F}, kToilet));
	}

	// The place facts read 0 on a thing: a latrine by bio piles is no better than a bare one, and a latrine is
	// never on the shore.
	TEST_F(QueriesTest, PlaceFactsReadZeroOnAThing) {
		load(
			R"(<query id="relief"><from capability="toilet"/><weigh fact="distance" by="-1"/><weigh fact="waste_nearby" by="10"/></query>)"
		);
		remember({4.0F, 0.0F}, kToilet, assets::CapabilityType::Toilet);
		remember({9.0F, 0.0F}, kToilet, assets::CapabilityType::Toilet);
		remember({9.0F, 0.5F}, kWaste, assets::CapabilityType::Waste);
		const QueryCandidate& latrine = pickOf(run("relief"));
		EXPECT_EQ(std::get<ecs::PlaceKey>(latrine.identity), keyOf({4.0F, 0.0F}, kToilet));
		EXPECT_NEAR(latrine.score, -4.0F, ecs::test::kPlaceRoundingMeters);
		const float	 within = library.factTuning[fact::kOnShore];
		const double withinMm = static_cast<double>(within) * 1000.0;
		EXPECT_TRUE(onShoreAtDistance(withinMm, within)) << "exactly the tuned distance is on the shore";
		EXPECT_FALSE(onShoreAtDistance(withinMm + 0.5, within));
	}

	// --- Claims ----------------------------------------------------------------------------------------------------

	// An eater at least as urgent takes a bush (passed over); work only holds it (`held`). When every candidate is
	// passed over the query waits, and is not walked again until a claim is released.
	TEST_F(QueriesTest, ClaimsPassOverWhatTakesItAndTheQueryWaitsWhenAllAre) {
		load(R"(<query id="food"><from yields="Berry"/><weigh fact="distance" by="-1"/></query>
			<query id="free_food"><from yields="Berry"/><prefer fact="held"/><weigh fact="distance" by="-1"/></query>)");
		const glm::vec2 nearBush{2.0F, 0.0F};
		const glm::vec2 farBush{6.0F, 0.0F};
		remember(nearBush, bush, assets::CapabilityType::Harvestable);
		remember(farBush, bush, assets::CapabilityType::Harvestable);
		QueryRequest asked = request("food");
		asked.claims = readingAt(kUseClaim, "ordinary_need");

		holdClaim(ecs::Claim::use(keyOf(nearBush, bush)), Holding::Work, "opportunistic_work");
		const QueryCandidate& heldByWork = pickOf(run(asked));
		EXPECT_EQ(std::get<ecs::PlaceKey>(heldByWork.identity), keyOf(nearBush, bush)) << "work never takes food from a hungry creature";
		EXPECT_FLOAT_EQ(heldByWork.held, 1.0F);
		QueryRequest preferFree = request("free_food");
		preferFree.claims = asked.claims;
		EXPECT_EQ(std::get<ecs::PlaceKey>(pickOf(run(preferFree)).identity), keyOf(farBush, bush)) << "free food before held food";

		claimWorld.destroyEntity(holders.back());
		holdClaim(ecs::Claim::use(keyOf(nearBush, bush)), Holding::Hunger, "ordinary_need");
		EXPECT_EQ(std::get<ecs::PlaceKey>(pickOf(run(asked)).identity), keyOf(farBush, bush));

		const uint64_t	  farEater = holdClaim(ecs::Claim::use(keyOf(farBush, bush)), Holding::Hunger, "critical_need");
		const QueryResult waiting = run(asked);
		EXPECT_EQ(waiting.outcome, QueryOutcome::AllPassedOver);
		ASSERT_TRUE(waiting.waitingOn.has_value());
		EXPECT_EQ(std::get<ecs::PlaceKey>(waiting.waitingOn->identity), keyOf(nearBush, bush));
		EXPECT_EQ(waiting.waitingOnReason, PassOverReason::Claimed);
		EXPECT_EQ(waiting.visits, 2U);
		const QueryResult stillWaiting = run(asked);
		EXPECT_TRUE(stillWaiting.fromWait);
		EXPECT_EQ(stillWaiting.visits, 0U);
		EXPECT_EQ(stillWaiting.outcome, QueryOutcome::AllPassedOver);

		claims.retire(farEater);
		const QueryResult released = run(asked);
		EXPECT_FALSE(released.fromWait);
		EXPECT_EQ(std::get<ecs::PlaceKey>(pickOf(released).identity), keyOf(farBush, bush));
	}

	// The eater rule is food's alone. For a creature whose option serves a need, a bed held by work, or by a creature
	// serving another need, is taken all the same and passed over; food so held is only held.
	TEST_F(QueriesTest, AnythingButFoodAnyOtherHolderTakes) {
		load(R"(<query id="beds"><from capability="sleepable"/><weigh fact="distance" by="-1"/></query>)");
		assets::AssetDefinition bedDef;
		bedDef.defName = "Bed";
		bedDef.capabilities.sleepable = assets::SleepableCapability{};
		assets::AssetRegistry::Get().registerTestDefinition(std::move(bedDef));
		const uint32_t	bed = assets::AssetRegistry::Get().getDefNameId("Bed");
		const glm::vec2 nearBed{2.0F, 0.0F};
		const glm::vec2 farBed{6.0F, 0.0F};
		remember(nearBed, bed, assets::CapabilityType::Sleepable);
		remember(farBed, bed, assets::CapabilityType::Sleepable);
		QueryRequest asked = request("beds");
		asked.claims = readingAt(kUseClaim, "ordinary_need");

		holdClaim(ecs::Claim::use(keyOf(nearBed, bed)), Holding::Work, "opportunistic_work");
		EXPECT_EQ(std::get<ecs::PlaceKey>(pickOf(run(asked)).identity), keyOf(farBed, bed)) << "a bed work holds is taken";

		claimWorld.destroyEntity(holders.back());
		const ecs::EntityID thirsty = claimWorld.createEntity();
		ecs::Task&			drinking = claimWorld.addComponent<ecs::Task>(thirsty);
		drinking.chain.depth = 1;
		drinking.chain.needs = ecs::testing::shippedNeeds().bitOf("thirst");
		drinking.instanceId = 500;
		drinking.claimSeq = 500;
		drinking.priorityTier = ecs::rungNamed("ordinary_need");
		ASSERT_TRUE(drinking.claims.push(ecs::Claim::use(keyOf(nearBed, bed))));
		claims.rebuild(claimWorld);
		EXPECT_EQ(std::get<ecs::PlaceKey>(pickOf(run(asked)).identity), keyOf(farBed, bed)) << "a bed held for another need is taken";
	}

	// A chain holding food is an eater by the needs its option serves: one serving hunger on a rung no lower takes the
	// bush from a hungry creature; one serving thirst only holds it.
	TEST_F(QueriesTest, AChainHoldingFoodTakesItOnlyWhenItServesTheSameNeed) {
		load(R"(<query id="food"><from yields="Berry"/><weigh fact="distance" by="-1"/></query>)");
		const glm::vec2 nearBush{2.0F, 0.0F};
		const glm::vec2 farBush{6.0F, 0.0F};
		remember(nearBush, bush, assets::CapabilityType::Harvestable);
		remember(farBush, bush, assets::CapabilityType::Harvestable);
		QueryRequest asked = request("food");
		asked.claims = readingAt(kUseClaim, "ordinary_need");
		const auto chainHolding = [&](std::string_view need) {
			const ecs::EntityID holder = claimWorld.createEntity();
			ecs::Task&			task = claimWorld.addComponent<ecs::Task>(holder);
			task.chain.depth = 1;
			task.chain.needs = ecs::testing::shippedNeeds().bitOf(need);
			task.instanceId = ++instances;
			task.claimSeq = instances;
			task.priorityTier = ecs::rungNamed("ordinary_need");
			EXPECT_TRUE(task.claims.push(ecs::Claim::use(keyOf(nearBush, bush))));
			holders.push_back(holder);
			claims.rebuild(claimWorld);
			world.claims = &claims;
		};

		chainHolding("thirst");
		const QueryCandidate& held = pickOf(run(asked));
		EXPECT_EQ(std::get<ecs::PlaceKey>(held.identity), keyOf(nearBush, bush)) << "a chain serving another need only holds food";
		EXPECT_FLOAT_EQ(held.held, 1.0F);

		claimWorld.destroyEntity(holders.back());
		chainHolding("hunger");
		EXPECT_EQ(std::get<ecs::PlaceKey>(pickOf(run(asked)).identity), keyOf(farBush, bush)) << "a chain serving hunger takes it";
	}

	TEST_F(QueriesTest, TheReservedRowIsTheBestTakenCandidateAheadOfThePick) {
		load(R"(<query id="food"><from pile="Berry"/><weigh fact="distance" by="-1"/></query>)");
		const glm::vec2 nearPile{2.0F, 0.0F};
		const glm::vec2 farPile{9.0F, 0.0F};
		remember(nearPile, berry, assets::CapabilityType::Carryable);
		remember(farPile, berry, assets::CapabilityType::Carryable);
		holdClaim(ecs::Claim::sourceQuantity(keyOf(nearPile, berry), berry, 1), Holding::Hunger, "ordinary_need");
		QueryRequest asked = request("food");
		asked.claims = readingAt(kSourceClaim, "ordinary_need");

		const QueryResult result = run(asked);
		EXPECT_EQ(std::get<ecs::PlaceKey>(pickOf(result).identity), keyOf(farPile, berry));
		ASSERT_TRUE(result.reserved.has_value());
		EXPECT_EQ(std::get<ecs::PlaceKey>(result.reserved->identity), keyOf(nearPile, berry));
		EXPECT_EQ(result.reservedBy, holders.front());

		asked.claims.tier = ecs::rungNamed("critical_need");
		EXPECT_EQ(std::get<ecs::PlaceKey>(pickOf(run(asked)).identity), keyOf(nearPile, berry)) << "a more urgent eater is not held back";
	}

	// A meal's units follow the item's nutrition: 70 points short is 3 berries (30 a unit) but 1 piece of meat
	// (80). Each storage container holds 2, one of them claimed by a hauler. By the decision's rule (unclaimed < the smaller
	// of the meal and what is left) the berries are held and the meat is free.
	TEST_F(QueriesTest, AMealIsSizedPerItemAndHeldFollowsIt) {
		const uint32_t meat = registerEdible(assets::AssetRegistry::Get(), "Meat", 50.0F, 0.8F);
		load(R"(<query id="food_container"><from container="edible"/><prefer fact="held"/><weigh fact="distance" by="-1"/></query>)");
		const std::vector<KnownStorageContainer> containers = {
			{.storageContainer = 60,
			 .key = ecs::test::numberedKey(600),
			 .position = fromLanding(3.0F, 0.0F),
			 .item = berry,
			 .quantity = 2},
			{.storageContainer = 61,
			 .key = ecs::test::numberedKey(610),
			 .position = fromLanding(5.0F, 0.0F),
			 .item = meat,
			 .quantity = 2},
		};
		world.storageContainers = containers;
		holdClaim(ecs::Claim::sourceQuantity(60, berry, 1), Holding::Work, "opportunistic_work");
		holdClaim(ecs::Claim::sourceQuantity(61, meat, 1), Holding::Work, "opportunistic_work");

		QueryRequest meal = request("food_container");
		meal.alternates = 1;
		meal.claims = readingAt(kSourceClaim, "ordinary_need");
		meal.claims.mealShortfall = 70.0F;
		const QueryResult	  sized = run(meal);
		const QueryCandidate& meatContainer = pickOf(sized);
		EXPECT_EQ(meatContainer.item, meat);
		EXPECT_FLOAT_EQ(meatContainer.held, 0.0F);
		EXPECT_EQ(meatContainer.wanted, 1U);
		EXPECT_EQ(meatContainer.left, 2U);
		EXPECT_EQ(meatContainer.claimQuantity, 1U);
		ASSERT_EQ(sized.ranked.size(), 1U) << "the held berries are in the lower class, not an alternate";

		QueryRequest flat = request("food_container");
		flat.claims = readingAt(kSourceClaim, "ordinary_need");
		flat.claims.wanted = 3;
		const QueryCandidate& berryContainer = pickOf(run(flat));
		EXPECT_EQ(berryContainer.item, berry) << "with one count for every item both read held, and the nearer wins";
		EXPECT_FLOAT_EQ(berryContainer.held, 1.0F);
		EXPECT_EQ(berryContainer.claimQuantity, 2U);
	}

	// --- The wait --------------------------------------------------------------------------------------------------

	// A wait is the answer to one request: asked for another goal item, or by a creature whose need turned
	// critical (so the eater ahead of it no longer takes the food), the query is walked again.
	TEST_F(QueriesTest, AWaitHoldsOnlyForTheRequestItWasRecordedFor) {
		behaviorQuery = false;
		load(
			R"(<query id="food"><from yields="Berry"/><weigh fact="distance" by="-1"/></query>)",
			R"(<query id="pile_for_goal"><from pile="goal"/><weigh fact="distance" by="-1"/></query>)"
		);
		remember({2.0F, 0.0F}, berry, assets::CapabilityType::Carryable);
		remember({4.0F, 0.0F}, stew, assets::CapabilityType::Carryable);
		holdClaim(ecs::Claim::sourceQuantity(keyOf({2.0F, 0.0F}, berry), berry, 1), Holding::Work, "opportunistic_work");

		const QueryGoal forBerries{.goalId = 7, .destination = 70, .item = berry};
		const QueryGoal forStew{.goalId = 7, .destination = 70, .item = stew};
		QueryRequest	haul = request("pile_for_goal");
		haul.claims = {.kinds = kSourceClaim};
		haul.goal = &forBerries;
		EXPECT_EQ(run(haul).outcome, QueryOutcome::AllPassedOver);
		EXPECT_TRUE(run(haul).fromWait);
		haul.goal = &forStew;
		const QueryResult stewResult = run(haul);
		EXPECT_FALSE(stewResult.fromWait);
		EXPECT_EQ(pickOf(stewResult).item, stew);

		remember({6.0F, 0.0F}, bush, assets::CapabilityType::Harvestable);
		holdClaim(ecs::Claim::use(keyOf({6.0F, 0.0F}, bush)), Holding::Hunger, "ordinary_need");
		QueryRequest eat = request("test/food");
		eat.claims = readingAt(kUseClaim, "ordinary_need");
		EXPECT_EQ(run(eat).outcome, QueryOutcome::AllPassedOver);
		EXPECT_TRUE(run(eat).fromWait);
		eat.claims.tier = ecs::rungNamed("critical_need");
		const QueryResult critical = run(eat);
		EXPECT_FALSE(critical.fromWait);
		EXPECT_EQ(std::get<ecs::PlaceKey>(pickOf(critical).identity), keyOf({6.0F, 0.0F}, bush));
	}

	// Each thing a wait read ends it: the memory, a claim released and a claim added, a storage container's contents, a verdict,
	// and the source turning ready. Moving does not, for a query with no place rows and no distance bound; with something past
	// the bound it does.
	TEST_F(QueriesTest, EverythingAWaitReadEndsItAndMovingDoesNot) {
		load(R"(<query id="food"><from yields="Berry"/><from container="Stew"/><weigh fact="distance" by="-1"/></query>)");
		remember({3.0F, 0.0F}, bush, assets::CapabilityType::Harvestable);
		remember({8.0F, 0.0F}, bush, assets::CapabilityType::Harvestable);
		// A storage container's one stew is another eater's, so the claims are read and stamped.
		const std::vector<KnownStorageContainer> containers = {
			{.storageContainer = 55,
			 .key = ecs::test::numberedKey(550),
			 .position = fromLanding(20.0F, 0.0F),
			 .item = stew,
			 .quantity = 1}
		};
		world.storageContainers = containers;
		holdClaim(ecs::Claim::sourceQuantity(55, stew, 1), Holding::Hunger, "critical_need");
		regrowUntil(100.0);
		world.now = 10.0;
		ecs::SourceReachMemo reach;
		QueryRequest		 asked = request("food");
		asked.claims = readingAt(static_cast<uint8_t>(kUseClaim | kSourceClaim), "ordinary_need");
		asked.reach = &reach;
		const auto waits = [&] {
			return run(asked).outcome == QueryOutcome::AllPassedOver && run(asked).fromWait;
		};
		const auto walksAgain = [&] {
			return !run(asked).fromWait;
		};

		ASSERT_TRUE(waits());
		asked.position = fromLanding(40.0F, -25.0F);
		EXPECT_TRUE(run(asked).fromWait) << "moving changes nothing this query read";

		remember({50.0F, 50.0F}, kWater, assets::CapabilityType::Drinkable);
		EXPECT_TRUE(walksAgain()) << "the memory moved";
		ASSERT_TRUE(waits());
		const uint64_t added = holdClaim(ecs::Claim::use(ecs::test::numberedKey(99)), Holding::Work, "opportunistic_work");
		EXPECT_TRUE(walksAgain()) << "a claim was added";
		ASSERT_TRUE(waits());
		claims.retire(added);
		EXPECT_TRUE(walksAgain()) << "a claim was released";
		ASSERT_TRUE(waits());
		world.storageContainersStamp = 1;
		EXPECT_TRUE(walksAgain()) << "a storage container's contents changed";
		ASSERT_TRUE(waits());
		reach.recordVerdict(ecs::test::numberedKey(12345), {.connectivityEpoch = 0, .beliefVersion = memory.beliefVersion}, 0);
		EXPECT_TRUE(walksAgain()) << "a verdict was found";

		std::vector<KnownStorageContainer> withOneFarther = containers;
		withOneFarther.push_back(
			{.storageContainer = 56, .key = ecs::test::numberedKey(560), .position = fromLanding(100.0F, 0.0F), .item = stew, .quantity = 1}
		);
		world.storageContainers = withOneFarther;
		world.storageContainersStamp = 2;
		asked.withinMeters = 50.0F;
		asked.position = fromLanding(0.0F, 0.0F);
		ASSERT_TRUE(waits());
		asked.position = fromLanding(60.0F, 0.0F);
		EXPECT_EQ(std::get<ecs::StorageContainerKey>(pickOf(run(asked)).identity).container, 56U) << "it came within the bound as he walked";

		world.storageContainers = containers;
		world.storageContainersStamp = 3;
		asked.withinMeters = kUnbounded;
		asked.position = fromLanding(40.0F, -25.0F);
		ASSERT_TRUE(waits());
		world.now = 100.0;
		const QueryResult ready = run(asked);
		EXPECT_FALSE(ready.fromWait);
		EXPECT_EQ(std::get<ecs::PlaceKey>(pickOf(ready).identity), keyOf({8.0F, 0.0F}, bush))
			<< "the sources are ready, and from (40, -25) this one is nearer";
	}

	// A pile's live count is read from the world, and grows with no claim, memory, or storage container changing, so a pile
	// passed over records no wait.
	TEST_F(QueriesTest, APilePassedOverOnItsLiveCountRecordsNoWait) {
		load(R"(<query id="food"><from pile="Berry"/><weigh fact="distance" by="-1"/></query>)");
		const glm::vec2 pileAt{2.0F, 0.0F};
		remember(pileAt, berry, assets::CapabilityType::Carryable);
		ecs::World			pileWorld;
		ecs::LoosePileIndex piles;
		const ecs::EntityID pile = pileWorld.createEntity();
		pileWorld.addComponent<ecs::ResourceStack>(pile, ecs::ResourceStack{.quantity = 1});
		piles.add(pile, berry, kLanding + pileAt);
		world.world = &pileWorld;
		world.piles = &piles;
		holdClaim(ecs::Claim::sourceQuantity(keyOf(pileAt, berry), berry, 1), Holding::Hunger, "critical_need");
		QueryRequest asked = request("food");
		asked.claims = readingAt(kSourceClaim, "ordinary_need");

		EXPECT_EQ(run(asked).outcome, QueryOutcome::AllPassedOver);
		pileWorld.getComponent<ecs::ResourceStack>(pile)->quantity += 5;
		const QueryResult dropped = run(asked);
		EXPECT_FALSE(dropped.fromWait);
		EXPECT_EQ(pickOf(dropped).left, 5U);
	}

	/// QueriesTest with the shipped Shirt, loaded before SetUp takes any id: a folder load gives every definition a new one.
	class ShirtQueriesTest : public QueriesTest {
	  protected:
		void SetUp() override {
			assets::AssetRegistry::Get().loadDefinitionsFromFolder(
				(test_support::repoRoot() / "assets" / "world" / "garments" / "Shirt").string(), assets::AssetChecks::Authoring
			);
			ASSERT_NE(assets::AssetRegistry::Get().getDefinition("Shirt"), nullptr);
			QueriesTest::SetUp();
		}
	};

	// A thing somebody owns is only a candidate for them, taken as the one item it is; for anybody else, and for the
	// colony's work, there is nothing there to take. A pile of his own beside a shared one is his first.
	TEST_F(ShirtQueriesTest, AnOwnedPileIsItsOwnersAloneAndNoWorkTakesIt) {
		load(R"(<query id="shirt"><from pile="Shirt"/><weigh fact="distance" by="-1"/><weigh fact="owned_by_self" by="10"/></query>
			<query id="any_shirt"><from pile="Shirt"/><weigh fact="distance" by="-1"/><weigh fact="has_owner" by="-1"/></query>
			<query id="own_shirt"><from pile="Shirt"/><weigh fact="distance" by="-1"/><weigh fact="owned_by_self" by="60"/></query>)");
		const uint32_t		shirt = assets::AssetRegistry::Get().getDefNameId("Shirt");
		ecs::World			pileWorld;
		ecs::LoosePileIndex piles;
		world.world = &pileWorld;
		world.piles = &piles;
		const ecs::EntityID ana = pileWorld.createEntity();
		const ecs::EntityID bo = pileWorld.createEntity();
		const auto			layShirt = [&](glm::vec2 at, ecs::EntityID owner) {
			 ecs::Goods			 goods = ecs::makeGoods(pileWorld, "Shirt", 1);
			 const ecs::EntityID item = goods.uniqueItems().front();
			 const ecs::EntityID pile = pileWorld.createEntity();
			 ecs::layOnPile(pileWorld.addComponent<ecs::ResourceStack>(pile), std::move(goods));
			 piles.add(pile, shirt, kLanding + at);
			 remember(at, shirt, assets::CapabilityType::Carryable);
			 ecs::setOwner(pileWorld, item, owner);
			 return item;
		};
		const ecs::EntityID hers = layShirt({5.0F, 0.0F}, ana);
		const auto			ask = [&](std::string_view name, ecs::EntityID creature, bool sharedOnly = false) {
			 QueryRequest asked = request(name);
			 asked.creature = creature;
			 asked.sharedOnly = sharedOnly;
			 asked.claims = readingAt(kUseClaim | kSourceClaim, "ordinary_need");
			 return run(asked);
		};
		const QueryCandidate& own = pickOf(ask("shirt", ana));
		EXPECT_EQ(own.uniqueItem, hers);
		EXPECT_EQ(own.claimKind, assets::ClaimKind::Use);
		EXPECT_EQ(own.claimTarget, ecs::ClaimTarget::entity(hers));
		EXPECT_NEAR(own.score, 5.0F, ecs::test::kPlaceRoundingMeters);
		for (const bool forWork : {false, true}) {
			const QueryResult passed = ask("shirt", forWork ? ana : bo, forWork);
			EXPECT_EQ(passed.outcome, QueryOutcome::AllPassedOver);
			EXPECT_EQ(passed.waitingOnReason, PassOverReason::Owned);
		}
		QueryRequest counted = request("shirt");
		counted.creature = bo;
		EXPECT_EQ(evaluator->count(counted, world).survivors, 0U);

		const ecs::EntityID sharedShirt = layShirt({3.0F, 0.0F}, ecs::kInvalidEntity);
		EXPECT_EQ(pickOf(ask("shirt", ana)).uniqueItem, hers) << "2 m farther, and hers";
		EXPECT_EQ(pickOf(ask("shirt", bo)).uniqueItem, ecs::kInvalidEntity);
		EXPECT_NEAR(pickOf(ask("any_shirt", ana)).score, -3.0F, ecs::test::kPlaceRoundingMeters);

		// Hers no longer, it is a shared one like the other, and the facts read so at once.
		ecs::setOwner(pileWorld, hers, ecs::kInvalidEntity);
		EXPECT_NEAR(pickOf(ask("shirt", ana)).score, -3.0F, ecs::test::kPlaceRoundingMeters);

		// One of hers too far off for the walk alone to look: her own could still be worth it there, and a shared one never.
		const ecs::EntityID far = layShirt({50.0F, 0.0F}, ana);
		EXPECT_EQ(pickOf(ask("own_shirt", ana)).uniqueItem, far);
		EXPECT_NEAR(pickOf(ask("own_shirt", bo)).score, -3.0F, ecs::test::kPlaceRoundingMeters);

		// The shared ones by name are left to whoever has claimed them by their ids.
		holdClaim(ecs::Claim::use(sharedShirt), Holding::Work, "critical_need");
		EXPECT_NEAR(pickOf(ask("shirt", bo)).score, -5.0F, ecs::test::kPlaceRoundingMeters);
		holdClaim(ecs::Claim::use(hers), Holding::Work, "critical_need");
		const QueryResult passed = ask("shirt", bo);
		EXPECT_EQ(passed.outcome, QueryOutcome::AllPassedOver);
		EXPECT_EQ(passed.waitingOnReason, PassOverReason::Claimed);
	}

	// A placed thing somebody else owns is passed over by a step that would use it, and by nothing else; its owner may use
	// his own whatever he is at.
	TEST_F(QueriesTest, APlacedThingIsUsedByItsOwnerAlone) {
		load(R"(<query id="beds"><from capability="sleepable"/><weigh fact="distance" by="-1"/></query>
			<query id="own_first"><from capability="sleepable"/><weigh fact="distance" by="-1"/><weigh fact="owned_by_self" by="200"/></query>)");
		assets::AssetDefinition definition;
		definition.defName = "PlacedBed";
		definition.assetType = assets::AssetType::Parts;
		assets::PartsAsset parts;
		parts.useAreas.push_back({.name = {}, .polygons = {{.outer = {{-1.0F, -0.5F}, {1.0F, -0.5F}, {1.0F, 0.5F}, {-1.0F, 0.5F}}}}});
		definition.parts = std::make_shared<const assets::PartsAsset>(std::move(parts));
		definition.capabilities.sleepable = assets::SleepableCapability{.quality = 70.0F};
		assets::AssetRegistry::Get().registerTestDefinition(std::move(definition));
		const uint32_t bedId = assets::AssetRegistry::Get().getDefNameId("PlacedBed");
		ecs::World	   bedWorld;
		const auto	   placeBed = [&](glm::vec2 at) {
			const ecs::EntityID bed = bedWorld.createEntity();
			ecs::setPosition(bedWorld, bed, kLanding + at);
			bedWorld.addComponent<ecs::Rotation>(bed, ecs::Rotation{0.0F});
			bedWorld.addComponent<ecs::Appearance>(bed, ecs::Appearance{"PlacedBed"});
			remember(at, bedId, assets::CapabilityType::Sleepable);
			return bed;
		};
		const ecs::EntityID ana = bedWorld.createEntity();
		const ecs::EntityID bo = bedWorld.createEntity();
		const ecs::EntityID nearBed = placeBed({3.0F, 0.0F});
		const ecs::EntityID farBed = placeBed({40.0F, 0.0F});
		ecs::ColliderEntityIndex obstacles;
		static_cast<void>(obstacles.refresh(bedWorld, assets::AssetRegistry::Get()));
		ecs::PlacedItemIndex placed;
		placed.refresh(obstacles, bedWorld, assets::AssetRegistry::Get());
		world.world = &bedWorld;
		world.placedItems = &placed;
		const auto ask = [&](std::string_view name, ecs::EntityID creature, uint8_t kinds = kUseClaim, bool sharedOnly = false) {
			QueryRequest asked = request(name);
			asked.creature = creature;
			asked.sharedOnly = sharedOnly;
			asked.claims = readingAt(kinds, "ordinary_need");
			return run(asked);
		};
		const auto distanceOf = [&](const QueryResult& result) { return pickOf(result).distance; };
		EXPECT_NEAR(distanceOf(ask("own_first", bo)), 3.0F, ecs::test::kPlaceRoundingMeters) << "both shared";

		ecs::setOwner(bedWorld, nearBed, ana);
		ecs::setOwner(bedWorld, farBed, bo);
		EXPECT_NEAR(distanceOf(ask("beds", ana)), 3.0F, ecs::test::kPlaceRoundingMeters);
		EXPECT_NEAR(distanceOf(ask("beds", bo)), 40.0F, ecs::test::kPlaceRoundingMeters) << "the nearer one is hers";
		EXPECT_NEAR(distanceOf(ask("beds", ana, kUseClaim, true)), 3.0F, ecs::test::kPlaceRoundingMeters) << "her own, in a low mood too";
		EXPECT_NEAR(distanceOf(ask("beds", bo, uint8_t{0})), 3.0F, ecs::test::kPlaceRoundingMeters) << "a step that uses nothing may draw hers";

		ecs::setOwner(bedWorld, nearBed, ecs::kInvalidEntity);
		EXPECT_NEAR(distanceOf(ask("beds", bo)), 3.0F, ecs::test::kPlaceRoundingMeters);
		EXPECT_NEAR(distanceOf(ask("own_first", bo)), 40.0F, ecs::test::kPlaceRoundingMeters) << "his own, past a shared one";

		// With nothing he may use he asks afresh each time, since nothing marks when an owner lets go.
		ecs::setOwner(bedWorld, nearBed, ana);
		ecs::setOwner(bedWorld, farBed, bedWorld.createEntity());
		const QueryResult none = ask("beds", bo);
		EXPECT_EQ(none.outcome, QueryOutcome::AllPassedOver);
		EXPECT_EQ(none.waitingOnReason, PassOverReason::Owned);
		ecs::setOwner(bedWorld, farBed, ecs::kInvalidEntity);
		EXPECT_NEAR(distanceOf(ask("beds", bo)), 40.0F, ecs::test::kPlaceRoundingMeters);
	}

	// Each item somebody owns in a storage container is a row of its own beside the shared ones, no part of the colony's
	// stock, and held by whoever claimed that item.
	TEST_F(QueriesTest, AnOwnedItemInAStorageContainerIsItsOwnersAloneAndNoStock) {
		load(R"(<query id="stew"><from container="Stew"/><weigh fact="distance" by="-1"/><weigh fact="owned_by_self" by="1"/></query>
			<query id="stocked"><from container="Stew"/><weigh fact="colony_stock" by="-1"/></query>)");
		ecs::World								 stewWorld;
		const ecs::EntityID						 ana = stewWorld.createEntity();
		const ecs::EntityID						 bo = stewWorld.createEntity();
		const ecs::EntityID						 herStew = stewWorld.createEntity();
		ecs::setOwner(stewWorld, herStew, ana);
		world.world = &stewWorld;
		const std::vector<KnownStorageContainer> containers = {
			{.storageContainer = 50, .key = ecs::test::numberedKey(500), .position = fromLanding(4.0F, 0.0F), .item = stew, .quantity = 2},
			{.storageContainer = 50, .key = ecs::test::numberedKey(500), .position = fromLanding(4.0F, 0.0F), .item = stew, .quantity = 1, .uniqueItem = herStew, .owner = ana}
		};
		world.storageContainers = containers;
		world.storageContainersStamp = 1;
		QueryRequest asked = request("stew");
		asked.claims = readingAt(kUseClaim | kSourceClaim, "ordinary_need");
		asked.creature = ana;
		EXPECT_EQ(pickOf(run(asked)).uniqueItem, herStew);
		asked.creature = bo;
		EXPECT_EQ(pickOf(run(asked)).uniqueItem, ecs::kInvalidEntity);
		asked.creature = ana;
		asked.sharedOnly = true;
		EXPECT_EQ(pickOf(run(asked)).uniqueItem, ecs::kInvalidEntity);
		asked.sharedOnly = false;
		holdClaim(ecs::Claim::use(herStew), Holding::Work, "critical_need");
		EXPECT_EQ(pickOf(run(asked)).uniqueItem, ecs::kInvalidEntity) << "somebody has claimed hers";
		EXPECT_NEAR(pickOf(run("stocked")).score, -2.0F, ecs::test::kPlaceRoundingMeters) << "two shared ones";
	}

	TEST_F(QueriesTest, ForgettingACreatureDropsItsWait) {
		load(R"(<query id="food"><from yields="Berry"/><weigh fact="distance" by="-1"/></query>)");
		remember({3.0F, 0.0F}, bush, assets::CapabilityType::Harvestable);
		regrowUntil(100.0);
		EXPECT_EQ(run("food").outcome, QueryOutcome::AllPassedOver);
		EXPECT_TRUE(run("food").fromWait);
		evaluator->forget(kSelf);
		EXPECT_FALSE(run("food").fromWait);
	}

	// What a wait does not stamp, and where it records none. Bushes that only regrow wait across a claim anyone
	// adds (the claims are read only when a claim took a candidate). A mover row records no wait (a sighting moves
	// no memory version), nor does an exclusion on `held` (it read the units wanted and live counts).
	TEST_F(QueriesTest, AWaitStampsClaimsOnlyWhenOneWasReadAndRecordsNoneWhereNothingCoversIt) {
		load(R"(<query id="food"><from yields="Berry"/><weigh fact="distance" by="-1"/></query>
			<query id="someone"><from kind="colonist"/><weigh fact="distance" by="-1"/></query>
			<query id="free_pile"><from pile="Berry"/><exclude fact="held"/><weigh fact="distance" by="-1"/></query>)");
		remember({3.0F, 0.0F}, bush, assets::CapabilityType::Harvestable);
		regrowUntil(100.0);
		EXPECT_EQ(run("food").outcome, QueryOutcome::AllPassedOver);
		holdClaim(ecs::Claim::use(ecs::test::numberedKey(99)), Holding::Work, "opportunistic_work");
		EXPECT_TRUE(run("food").fromWait) << "no claim took a bush, so the claims were not stamped";

		const ecs::EntityID seen = humanSeenAt({2.0F, 0.0F}, 100.0);
		world.now = 105.0;
		world.recentSightingGameMinutes = 30.0;
		holdClaim(ecs::Claim::use(static_cast<uint64_t>(seen)), Holding::Hunger, "critical_need");
		QueryRequest toSomeone = request("someone");
		toSomeone.claims = readingAt(kUseClaim, "ordinary_need");
		EXPECT_EQ(run(toSomeone).outcome, QueryOutcome::AllPassedOver);
		EXPECT_FALSE(run(toSomeone).fromWait);

		remember({2.0F, 1.0F}, berry, assets::CapabilityType::Carryable);
		remember({5.0F, 1.0F}, berry, assets::CapabilityType::Carryable);
		holdClaim(ecs::Claim::sourceQuantity(keyOf({2.0F, 1.0F}, berry), berry, 1), Holding::Work, "opportunistic_work");
		holdClaim(ecs::Claim::sourceQuantity(keyOf({5.0F, 1.0F}, berry), berry, 1), Holding::Hunger, "critical_need");
		QueryRequest toPile = request("free_pile");
		toPile.claims = readingAt(kSourceClaim, "ordinary_need");
		EXPECT_EQ(run(toPile).outcome, QueryOutcome::AllPassedOver);
		EXPECT_FALSE(run(toPile).fromWait);
	}

	// --- Gates and the kept target ---------------------------------------------------------------------------------

	// The request's gate answers per definition, before any thing of it is visited: no tool for the bush, no room
	// for the stew, so the berries are taken. It is asked each evaluation; nothing of it is kept.
	TEST_F(QueriesTest, TheWorkGateIsAskedPerDefinitionBeforeAnyThing) {
		load(R"(<query id="food"><from yields="edible"/><from pile="edible"/><weigh fact="distance" by="-1"/></query>)");
		remember({1.0F, 0.0F}, bush, assets::CapabilityType::Harvestable);
		remember({2.0F, 0.0F}, stew, assets::CapabilityType::Carryable);
		remember({5.0F, 0.0F}, berry, assets::CapabilityType::Carryable);
		bool				 haveTool = false;
		bool				 haveRoomForStew = false;
		const auto			 gate = [&](uint32_t definition) {
			  return (definition != bush || haveTool) && (definition != stew || haveRoomForStew);
		};
		QueryRequest asked = request("food");
		asked.gate = DefinitionGate::of(gate);
		const QueryResult gated = run(asked);
		EXPECT_EQ(pickOf(gated).item, berry);
		EXPECT_EQ(gated.visits, 1U);
		haveTool = true;
		EXPECT_EQ(std::get<ecs::PlaceKey>(pickOf(run(asked)).identity), keyOf({1.0F, 0.0F}, bush));
	}

	// A tree whose axe is 50 m off is the one nearest the axe, and the walk goes out from the axe, so it costs a holder's
	// handful of visits and not every tree nearer him than the pick. A bush needing no tool is measured from him all the same.
	TEST_F(QueriesTest, AWalkByWayOfAToolGoesOutFromTheTool) {
		load(
			R"(<query id="cut"><from yields="Berry"/><weigh fact="distance" by="-1"/></query>
			<query id="food"><from yields="Berry"/><from pile="Berry"/><weigh fact="distance" by="-1"/></query>)"
		);
		for (int column = -6; column <= 30; ++column) {
			for (int row = -6; row <= 6; ++row) {
				remember({static_cast<float>(column) * 2.0F, static_cast<float>(row) * 2.0F + 0.5F}, bush, assets::CapabilityType::Harvestable);
			}
		}
		remember({0.0F, -60.0F}, berry, assets::CapabilityType::Carryable);
		const WayPoint axe{.position = kLanding + glm::vec2{50.0F, 0.0F}, .meters = 50.0F};
		const auto	   throughAxe = [&](uint32_t definition) { return GateAnswer(true, definition == bush ? &axe : nullptr); };
		QueryRequest   asked = request("cut");
		const QueryResult held = run(asked);
		EXPECT_EQ(std::get<ecs::PlaceKey>(pickOf(held).identity), keyOf({0.0F, 0.5F}, bush));
		const uint32_t holdersVisits = held.visits;

		asked.gate = DefinitionGate::of(throughAxe);
		const QueryResult fetched = run(asked);
		EXPECT_EQ(std::get<ecs::PlaceKey>(pickOf(fetched).identity), keyOf({50.0F, 0.5F}, bush));
		EXPECT_NEAR(pickOf(fetched).distance, 50.5F, ecs::test::kPlaceRoundingMeters);
		EXPECT_FLOAT_EQ(pickOf(fetched).wayMeters, 50.0F);
		EXPECT_EQ(fetched.visits, holdersVisits);

		asked = request("food");
		asked.gate = DefinitionGate::of(throughAxe);
		EXPECT_EQ(std::get<ecs::PlaceKey>(pickOf(run(asked)).identity), keyOf({50.0F, 0.5F}, bush)) << "50.5 m by way of the axe";
		remember({0.0F, -50.25F}, berry, assets::CapabilityType::Carryable);
		EXPECT_EQ(pickOf(run(asked)).item, berry);
	}

	// With one source near enough to join the load, the runners-up are looked for no farther out than another could join from:
	// of three hundred piles past that none is visited.
	TEST_F(QueriesTest, RunnersUpToASourceThatJoinsTheLoadAreLookedForWithinItsLimit) {
		behaviorQuery = false;
		load("", R"(<query id="pile"><from pile="goal"/><weigh fact="trip_seconds" by="-1"/></query>)");
		remember({5.0F, 0.0F}, berry, assets::CapabilityType::Carryable);
		for (int index = 0; index < 300; ++index) {
			remember({40.0F + static_cast<float>(index % 20) * 3.0F, static_cast<float>(index / 20) * 3.0F}, berry, assets::CapabilityType::Carryable);
		}
		const QueryGoal goal{.goalId = 1, .destination = 70, .destinationPosition = kLanding + glm::vec2{20.0F, 0.0F}, .item = berry};
		QueryRequest	asked = request("pile");
		asked.goal = &goal;
		asked.withinMeters = 120.0F;
		asked.supply = SupplyReading{.secondsPerMeter = 30.0F, .takeSeconds = 30.0F, .carriesSome = true, .mostAddedSeconds = 20.0F * 30.0F};
		EXPECT_EQ(run(asked).visits, 1U);
		asked.alternates = 1;
		const QueryResult both = run(asked);
		EXPECT_EQ(both.ranked.size(), 1U);
		EXPECT_EQ(both.visits, 1U);
	}

	// By way of a tool a source that joins the load may lie farther along his walk than one he goes to straight: the bush adds
	// 30 m, 27 m of them on the way there, and the pile he comes to first, far quicker to take, adds 44 m.
	TEST_F(QueriesTest, ASourceByWayOfAToolJoinsTheLoadPastANearerOneThatDoesNot) {
		behaviorQuery = false;
		load("", R"(<query id="any"><from yields="goal"/><from pile="goal"/><weigh fact="trip_seconds" by="-1"/></query>)");
		remember({3.0F, 0.0F}, bush, assets::CapabilityType::Harvestable);
		remember({22.0F, 0.0F}, berry, assets::CapabilityType::Carryable);
		const WayPoint	axe{.position = kLanding + glm::vec2{15.0F, 0.0F}, .meters = 15.0F};
		const auto		throughAxe = [&](uint32_t definition) { return GateAnswer(true, definition == bush ? &axe : nullptr); };
		const QueryGoal goal{.goalId = 1, .destination = 70, .destinationPosition = kLanding, .item = berry};
		QueryRequest	asked = request("any");
		asked.goal = &goal;
		asked.gate = DefinitionGate::of(throughAxe);
		asked.supply = SupplyReading{
			.secondsPerMeter = 30.0F, .takeSeconds = 30.0F, .cutRate = 0.0001F, .carriesSome = true, .mostAddedSeconds = 40.0F * 30.0F
		};
		EXPECT_EQ(std::get<ecs::PlaceKey>(pickOf(run(asked)).identity), keyOf({3.0F, 0.0F}, bush));
	}

	// The target the creature heads for is asked first: taken alone while it survives, in one visit, however many are
	// nearer, and when it is passed over the round goes on to the nearest 8, in 9 visits (the kept one and the eight).
	TEST_F(QueriesTest, TheKeptTargetIsAskedFirstAndTakenAloneWhileItSurvives) {
		load(R"(<query id="water"><from capability="drinkable"/><weigh fact="distance" by="-1"/></query>)");
		for (uint32_t i = 0; i < 50; ++i) {
			remember({static_cast<float>(i + 1), 0.0F}, kWater + 100 + i, assets::CapabilityType::Drinkable);
		}
		const ecs::PlaceKey kept = keyOf({20.0F, 0.0F}, kWater + 119);
		QueryRequest		asked = request("water");
		asked.alternates = ecs::kNearestOfCount - 1;
		asked.keepKey = kept;
		asked.claims = readingAt(kUseClaim, "ordinary_need");

		const QueryResult keptResult = run(asked);
		ASSERT_EQ(keptResult.ranked.size(), 1U);
		EXPECT_EQ(std::get<ecs::PlaceKey>(keptResult.ranked[0].identity), kept);
		EXPECT_EQ(keptResult.visits, 1U);

		holdClaim(ecs::Claim::use(kept), Holding::Hunger, "critical_need");
		const QueryResult passedOver = run(asked);
		ASSERT_EQ(passedOver.ranked.size(), ecs::kNearestOfCount);
		for (uint32_t index = 0; index < ecs::kNearestOfCount; ++index) {
			EXPECT_EQ(
				std::get<ecs::PlaceKey>(passedOver.ranked[index].identity),
				keyOf({static_cast<float>(index + 1), 0.0F}, kWater + 100 + index)
			) << index;
		}
		EXPECT_EQ(passedOver.visits, 9U);
	}

	// He goes on to the pile he is bound for, though both add more to his trip than they may and a free one costs less. One held
	// that costs more than the free one is not what kept him from better.
	TEST_F(QueriesTest, AHeldPileIsNamedOnlyAheadOfTheBestFreeOneWhateverHeIsBoundFor) {
		behaviorQuery = false;
		load("", R"(<query id="pile"><from pile="goal"/><weigh fact="trip_seconds" by="-1"/></query>)");
		const auto pileAt = [](float north) { return glm::vec2{0.0F, north}; };
		ecs::World			pileWorld;
		ecs::LoosePileIndex piles;
		world.world = &pileWorld;
		world.piles = &piles;
		for (const float north : {30.0F, 40.0F, 50.0F}) {
			const ecs::EntityID pile = pileWorld.createEntity();
			pileWorld.addComponent<ecs::ResourceStack>(pile, ecs::ResourceStack{.quantity = 8});
			piles.add(pile, berry, kLanding + pileAt(north));
			remember(pileAt(north), berry, assets::CapabilityType::Carryable);
		}
		const QueryGoal goal{.goalId = 1, .destination = 70, .destinationPosition = kLanding + glm::vec2{20.0F, 0.0F}, .item = berry};
		QueryRequest	asked = request("pile");
		asked.goal = &goal;
		asked.claims = {.kinds = kSourceClaim, .wanted = 8};
		asked.keepKey = keyOf(pileAt(50.0F), berry);
		asked.keepWorthSeconds = 0.0F;
		asked.supply = SupplyReading{.secondsPerMeter = 30.0F, .wanted = 8, .takeSeconds = 30.0F, .carriesSome = true, .mostAddedSeconds = 10.0F * 30.0F};
		holdClaim(ecs::Claim::sourceQuantity(keyOf(pileAt(40.0F), berry), berry, 8), Holding::Work, "committed_work");
		evaluator->beginDecision();
		const QueryResult behindAFreeOne = run(asked);
		ASSERT_EQ(std::get<ecs::PlaceKey>(pickOf(behindAFreeOne).identity), keyOf(pileAt(50.0F), berry));
		EXPECT_FALSE(behindAFreeOne.reserved.has_value());

		holdClaim(ecs::Claim::sourceQuantity(keyOf(pileAt(30.0F), berry), berry, 8), Holding::Work, "committed_work");
		evaluator->beginDecision();
		const QueryResult noFreeOne = run(asked);
		ASSERT_EQ(std::get<ecs::PlaceKey>(pickOf(noFreeOne).identity), keyOf(pileAt(50.0F), berry));
		ASSERT_TRUE(noFreeOne.reserved.has_value());
		EXPECT_EQ(std::get<ecs::PlaceKey>(noFreeOne.reserved->identity), keyOf(pileAt(30.0F), berry));
	}

	// A storage container is remembered under the same key the colony files it by: kept, it is still asked as a storage container.
	// A kept bush held by work lands in the lower prefer class, so it is not taken alone and a free bush wins.
	TEST_F(QueriesTest, AKeptStorageContainerIsAskedAsAStorageContainerAndAKeptHeldBushDoesNotEndTheChoice) {
		constexpr uint32_t kStorageContainerDef = 3010;
		load(R"(<query id="food_container"><from container="edible"/><weigh fact="distance" by="-1"/></query>
			<query id="free_food"><from yields="Berry"/><prefer fact="held"/><weigh fact="distance" by="-1"/></query>)");
		const glm::vec2 containerAt{6.0F, 0.0F};
		remember(containerAt, kStorageContainerDef, assets::CapabilityType::Storage);
		const std::vector<KnownStorageContainer> containers = {{.storageContainer = 50, .key = keyOf(containerAt, kStorageContainerDef), .position = kLanding + containerAt, .item = berry, .quantity = 3}};
		world.storageContainers = containers;
		QueryRequest toContainer = request("food_container");
		toContainer.keepKey = keyOf(containerAt, kStorageContainerDef);
		const QueryResult kept = run(toContainer);
		EXPECT_EQ(pickOf(kept).entity(), 50U);
		EXPECT_EQ(kept.ranked.size(), 1U);

		const glm::vec2 heldBush{2.0F, 0.0F};
		const glm::vec2 freeBush{9.0F, 0.0F};
		remember(heldBush, bush, assets::CapabilityType::Harvestable);
		remember(freeBush, bush, assets::CapabilityType::Harvestable);
		holdClaim(ecs::Claim::use(keyOf(heldBush, bush)), Holding::Work, "opportunistic_work");
		QueryRequest eat = request("free_food");
		eat.claims = readingAt(kUseClaim, "ordinary_need");
		eat.keepKey = keyOf(heldBush, bush);
		EXPECT_EQ(std::get<ecs::PlaceKey>(pickOf(run(eat)).identity), keyOf(freeBush, bush)) << "free food first, at any distance";
	}

	// A kept storage container picks the item a fresh pick would, whatever order the storage container lists its items in, so
	// a colonist walking to it for one food keeps that food across a decision.
	TEST_F(QueriesTest, AKeptStorageContainerPicksTheItemAFreshPickWould) {
		constexpr uint32_t kStorageContainerDef = 3010;
		load(R"(<query id="food_container"><from container="edible"/><weigh fact="distance" by="-1"/></query>)");
		const glm::vec2 containerAt{6.0F, 0.0F};
		remember(containerAt, kStorageContainerDef, assets::CapabilityType::Storage);
		const ecs::PlaceKey containerKey = keyOf(containerAt, kStorageContainerDef);
		ASSERT_GT(stew, berry);
		const std::vector<KnownStorageContainer> containers = {
			{.storageContainer = 50, .key = containerKey, .position = kLanding + containerAt, .item = stew, .quantity = 3},
			{.storageContainer = 50, .key = containerKey, .position = kLanding + containerAt, .item = berry, .quantity = 3},
		};
		world.storageContainers = containers;
		QueryRequest toContainer = request("food_container");
		const uint32_t freshItem = pickOf(run(toContainer)).item;
		EXPECT_EQ(freshItem, berry);
		toContainer.keepKey = containerKey;
		const QueryResult kept = run(toContainer);
		EXPECT_EQ(pickOf(kept).item, freshItem);
		EXPECT_EQ(kept.ranked.size(), 1U);
	}

	// With nothing free, a kept bush held by work stays the pick over a nearer bush work also holds, as the
	// decision offers the held source it meets first, so gatherers moving about do not flip him between them.
	TEST_F(QueriesTest, AKeptHeldBushStaysThePickWhenNothingIsFree) {
		load(R"(<query id="free_food"><from yields="Berry"/><prefer fact="held"/><weigh fact="distance" by="-1"/></query>)");
		const glm::vec2 keptBush{10.0F, 0.0F};
		const glm::vec2 nearBush{3.0F, 0.0F};
		remember(keptBush, bush, assets::CapabilityType::Harvestable);
		remember(nearBush, bush, assets::CapabilityType::Harvestable);
		holdClaim(ecs::Claim::use(keyOf(keptBush, bush)), Holding::Work, "opportunistic_work");
		holdClaim(ecs::Claim::use(keyOf(nearBush, bush)), Holding::Work, "opportunistic_work");
		QueryRequest eat = request("free_food");
		eat.claims = readingAt(kUseClaim, "ordinary_need");
		EXPECT_EQ(std::get<ecs::PlaceKey>(pickOf(run(eat)).identity), keyOf(nearBush, bush)) << "with nothing kept, the nearer held bush";
		eat.keepKey = keyOf(keptBush, bush);
		const QueryResult kept = run(eat);
		EXPECT_EQ(std::get<ecs::PlaceKey>(pickOf(kept).identity), keyOf(keptBush, bush));
		EXPECT_EQ(kept.ranked.size(), 1U);

		remember({20.0F, 0.0F}, bush, assets::CapabilityType::Harvestable);
		EXPECT_EQ(std::get<ecs::PlaceKey>(pickOf(run(eat)).identity), keyOf({20.0F, 0.0F}, bush))
			<< "free food still wins over the kept held bush";
	}

	// --- Cost, allocation, determinism ---------------------------------------------------------------------------

	namespace {
		/// 10,000 remembered piles of food (carryable and edible) over a 2 km square, by a fixed sequence.
		void rememberTenThousand(ecs::Memory& memory, const std::vector<uint32_t>& foods, uint32_t seed, bool shuffled) {
			std::vector<std::pair<glm::vec2, uint32_t>> things;
			std::mt19937								generator(seed);
			for (std::size_t i = 0; i < ecs::Memory::kMaxWorldEntities; ++i) {
				const float x = static_cast<float>(generator() % 200000) / 100.0F - 1000.0F;
				const float y = static_cast<float>(generator() % 200000) / 100.0F - 1000.0F;
				things.emplace_back(glm::vec2{x, y}, foods[i % foods.size()]);
			}
			if (shuffled) {
				std::mt19937 shuffler(seed + 1);
				for (std::size_t i = things.size() - 1; i > 0; --i) {
					std::swap(things[i], things[shuffler() % (i + 1)]);
				}
			}
			for (const auto& [position, def] : things) {
				memory.rememberWorldEntity(
					kLanding + position, def, static_cast<uint16_t>(bitOf(assets::CapabilityType::Carryable) | bitOf(assets::CapabilityType::Edible))
				);
			}
		}
	} // namespace

	TEST_F(QueriesTest, TenThousandRememberedThingsVisitOnlyTheNearest) {
		const uint32_t cabbage = registerEdible(assets::AssetRegistry::Get(), "Cabbage", 25.0F, 0.3F);
		load(R"(<query id="food"><from pile="edible"/><weigh fact="distance" by="-1"/></query>)");
		rememberTenThousand(memory, {berry, stew, cabbage}, 11, false);
		ASSERT_EQ(memory.worldEntityCount(), ecs::Memory::kMaxWorldEntities);
		std::size_t occupiedCells = 0;
		for (const uint32_t food : {berry, stew, cabbage}) {
			occupiedCells += memory.rememberedOfDefinition(food)->cells.size();
		}

		QueryRequest asked = request("food");
		asked.alternates = ecs::kNearestOfCount - 1;
		const QueryResult result = run(asked);
		ASSERT_EQ(result.ranked.size(), ecs::kNearestOfCount);
		EXPECT_EQ(result.visits, ecs::kNearestOfCount);
		EXPECT_LT(result.cellsTouched, 400U) << "of " << occupiedCells << " occupied cells: the walk goes out in rings";
		RecordProperty("cellsTouched", static_cast<int>(result.cellsTouched));
		RecordProperty("occupiedCells", static_cast<int>(occupiedCells));

		std::vector<std::pair<float, ecs::PlaceKey>> everything;
		for (const auto& [key, known] : memory.knownWorldEntities) {
			const glm::vec2 offset = world::offset(kLanding, known.position) - world::offset(kLanding, asked.position);
			everything.emplace_back(glm::dot(offset, offset), key);
		}
		std::ranges::sort(everything);
		for (std::size_t index = 0; index < ecs::kNearestOfCount; ++index) {
			EXPECT_EQ(std::get<ecs::PlaceKey>(result.ranked[index].identity), everything[index].second) << index;
		}
	}

	TEST_F(QueriesTest, NoAllocationOnceWarm) {
		load(
			R"(<query id="food"><from pile="edible"/><from container="edible"/><from place="here" fallback="true"/><prefer fact="held"/>
			<weigh fact="distance" by="-1"/><weigh fact="quality" by="2"/></query>
			<chain id="relieve"><go query="spot"/></chain>
			<query id="spot"><from place="around" radius="20" count="16"/><weigh fact="distance" by="-1"/><weigh fact="waste_nearby" by="10"/><weigh fact="food_nearby" by="-20"/></query>)"
		);
		foundation::Pcg32 generator(3);
		world.generator = &generator;
		rememberTenThousand(memory, {berry, stew}, 5, false);
		remember({4.0F, 4.0F}, kWaste, assets::CapabilityType::Waste);
		holdClaim(ecs::Claim::use(1), Holding::Work, "opportunistic_work");
		const std::vector<KnownStorageContainer> containers = {
			{.storageContainer = 50,
			 .key = ecs::test::numberedKey(500),
			 .position = fromLanding(3.0F, 3.0F),
			 .item = berry,
			 .quantity = 2}
		};
		world.storageContainers = containers;
		QueryRequest food = request("food");
		food.alternates = ecs::kNearestOfCount - 1;
		food.claims = readingAt(kSourceClaim, "ordinary_need");
		food.claims.mealShortfall = 40.0F;
		const QueryRequest spot = request("spot");
		QueryRequest decidedSpot = spot;
		decidedSpot.decisionDraws = true;
		// A decision's ask draws into the kept points and the second ask answers from them.
		const auto decided = [&] {
			evaluator->beginDecision();
			uint32_t foundTwice = run(decidedSpot).outcome == QueryOutcome::Found ? 1U : 0U;
			foundTwice += run(decidedSpot).outcome == QueryOutcome::Found ? 1U : 0U;
			return foundTwice;
		};
		// A gate that refuses stew, made from a lambda per evaluation, and a kept target that is gone, so it is
		// looked for and the walk goes on, as the decision asks.
		uint32_t   refused = 0;
		const auto noStew = [&refused, this](uint32_t definition) {
			refused += definition == stew ? 1U : 0U;
			return definition != stew;
		};
		const auto gatedAndKept = [&] {
			QueryRequest asked = food;
			asked.gate = DefinitionGate::of(noStew);
			asked.keepKey = ecs::test::numberedKey(501);
			return run(asked);
		};

		for (int warmUp = 0; warmUp < 2; ++warmUp) {
			(void)run(food);
			(void)run(spot);
			(void)gatedAndKept();
			(void)decided();
		}
		countAllocations = true;
		{ const std::vector<int> probe(1); }
		countAllocations = false;
		ASSERT_GT(allocationsCounted, 0U) << "the counter sees an allocation";

		allocationsCounted = 0;
		countAllocations = true;
		uint32_t found = 0;
		for (int i = 0; i < 50; ++i) {
			found += run(food).outcome == QueryOutcome::Found ? 1U : 0U;
			found += run(spot).outcome == QueryOutcome::Found ? 1U : 0U;
			found += gatedAndKept().outcome == QueryOutcome::Found ? 1U : 0U;
			found += decided();
		}
		countAllocations = false;
		EXPECT_EQ(found, 250U);
		EXPECT_GT(refused, 0U) << "the gate was asked";
		EXPECT_EQ(allocationsCounted, 0U);
	}

	// The same memory filled in another order: the same picks, keys, and scores to the bit, piles
	// mirrored about the asker included.
	TEST_F(QueriesTest, TheSameMemoryFilledInAnotherOrderGivesTheSameResult) {
		load(R"(<query id="food"><from pile="edible"/><weigh fact="distance" by="-1"/><weigh fact="quality" by="1"/></query>
			<chain id="relieve"><go query="spot"/></chain>
			<query id="spot"><from place="around" radius="20" count="16"/><weigh fact="distance" by="-1"/><weigh fact="food_nearby" by="-20"/></query>
			<query id="mirrored"><from capability="drinkable"/><weigh fact="distance" by="-1"/></query>)");
		ecs::Memory shuffled;
		rememberTenThousand(memory, {berry, stew}, 3, false);
		rememberTenThousand(shuffled, {berry, stew}, 3, true);
		const std::vector<glm::vec2> mirror = {{13.0F, -2.0F}, {13.0F, -12.0F}, {8.0F, -7.0F}, {18.0F, -7.0F}};
		for (std::size_t index = 0; index < mirror.size(); ++index) {
			memory.rememberWorldEntity(kLanding + mirror[index], kWater, bitOf(assets::CapabilityType::Drinkable));
			shuffled.rememberWorldEntity(kLanding + mirror[mirror.size() - 1 - index], kWater, bitOf(assets::CapabilityType::Drinkable));
		}
		ASSERT_EQ(memory.worldEntityCount(), shuffled.worldEntityCount());

		for (const char* name : {"food", "spot", "mirrored"}) {
			QueryRequest asked = request(name);
			asked.position = fromLanding(13.0F, -7.0F);
			asked.alternates = 5;
			foundation::Pcg32 generator(5);
			world.generator = &generator;
			const QueryResult				  first = run(asked);
			const std::vector<QueryCandidate> inOrder(first.ranked.begin(), first.ranked.end());
			asked.memory = &shuffled;
			asked.creature = kSelf + 1;
			generator = foundation::Pcg32(5);
			const QueryResult other = run(asked);
			ASSERT_EQ(other.ranked.size(), inOrder.size()) << name;
			for (std::size_t index = 0; index < inOrder.size(); ++index) {
				EXPECT_EQ(other.ranked[index].identity, inOrder[index].identity) << name << " " << index;
				EXPECT_EQ(world::offset(kLanding, other.ranked[index].position), world::offset(kLanding, inOrder[index].position)) << name << " " << index;
				EXPECT_EQ(other.ranked[index].score, inOrder[index].score) << name << " " << index << ": scores equal to the bit";
			}
			if (std::string_view(name) == "mirrored") {
				ASSERT_EQ(inOrder.size(), 4U);
				for (std::size_t index = 0; index < inOrder.size(); ++index) {
					EXPECT_NEAR(inOrder[index].score, inOrder[0].score, 2.0F * ecs::test::kPlaceRoundingMeters) << "all four tie, but for rounding";
				}
			}
		}
	}

	// --- Equivalence ---------------------------------------------------------------------------------------------

	// FindsANeedSourceInALargeMemory's thirsty colonist: 9,990 waters, each its own definition, beside piles and
	// trees, and no mesh. A nearest-water query keeping kNearestOfCount ranked picks the 8 nearest waters, nearest
	// first, asking about those 8 alone.
	TEST_F(QueriesTest, ANearestSourceQueryPicksTheNearestEightOverALargeMemory) {
		load(R"(<query id="water"><from capability="drinkable"/><weigh fact="distance" by="-1"/></query>)");
		for (int i = 0; i < 3; ++i) {
			remember({3.0F + static_cast<float>(i), 0.0F}, berry, assets::CapabilityType::Carryable);
		}
		for (int i = 0; i < 2; ++i) {
			remember({-3.0F - static_cast<float>(i), 0.0F}, bush, assets::CapabilityType::Harvestable);
		}
		for (int i = 0; i < 9990; ++i) {
			remember(
				{static_cast<float>(i), static_cast<float>(i)}, kWater + 1000 + static_cast<uint32_t>(i), assets::CapabilityType::Drinkable
			);
		}

		QueryRequest asked = request("water");
		asked.alternates = ecs::kNearestOfCount - 1;
		const QueryResult result = run(asked);
		ASSERT_EQ(result.ranked.size(), ecs::kNearestOfCount);
		for (uint32_t index = 0; index < ecs::kNearestOfCount; ++index) {
			const auto at = static_cast<float>(index);
			EXPECT_EQ(std::get<ecs::PlaceKey>(result.ranked[index].identity), keyOf({at, at}, kWater + 1000 + index)) << index;
		}
		EXPECT_EQ(result.visits, 8U);
	}

	// --- The candidate memo ----------------------------------------------------------------------------------------

	namespace {
		/// Everything a caller reads of an answer, copied out of the evaluator's scratch.
		struct Answer {
			QueryOutcome				  outcome = QueryOutcome::NothingKnown;
			std::vector<QueryCandidate>	  ranked;
			std::optional<QueryCandidate> reserved;
			ecs::EntityID				  reservedBy = ecs::kInvalidEntity;
			std::optional<QueryCandidate> waitingOn;
			PassOverReason				  waitingOnReason = PassOverReason::None;
			uint32_t					  visits = 0;
		};

		[[nodiscard]] Answer answerOf(const QueryResult& result) {
			return Answer{
				.outcome = result.outcome,
				.ranked = {result.ranked.begin(), result.ranked.end()},
				.reserved = result.reserved,
				.reservedBy = result.reservedBy,
				.waitingOn = result.waitingOn,
				.waitingOnReason = result.waitingOnReason,
				.visits = result.visits,
			};
		}

		void expectSameCandidate(const QueryCandidate& shared, const QueryCandidate& alone, const std::string& context) {
			EXPECT_EQ(shared.kind(), alone.kind()) << context;
			EXPECT_EQ(shared.identity, alone.identity) << context;
			EXPECT_EQ(shared.sourceRow, alone.sourceRow) << context;
			EXPECT_EQ(shared.defNameId, alone.defNameId) << context;
			EXPECT_EQ(shared.item, alone.item) << context;
			EXPECT_EQ(world::offset(kLanding, shared.position), world::offset(kLanding, alone.position)) << context;
			EXPECT_EQ(world::offset(kLanding, shared.goal), world::offset(kLanding, alone.goal)) << context;
			EXPECT_EQ(shared.distance, alone.distance) << context;
			EXPECT_EQ(shared.score, alone.score) << context;
			EXPECT_EQ(shared.held, alone.held) << context;
			EXPECT_EQ(shared.left, alone.left) << context;
			EXPECT_EQ(shared.preferClass, alone.preferClass) << context;
			EXPECT_EQ(shared.claimQuantity, alone.claimQuantity) << context;
		}

		void expectSameAnswer(const Answer& shared, const Answer& alone, const std::string& context) {
			EXPECT_EQ(shared.outcome, alone.outcome) << context;
			EXPECT_EQ(shared.visits, alone.visits) << context;
			ASSERT_EQ(shared.ranked.size(), alone.ranked.size()) << context;
			for (std::size_t index = 0; index < alone.ranked.size(); ++index) {
				expectSameCandidate(shared.ranked[index], alone.ranked[index], context + " ranked " + std::to_string(index));
			}
			ASSERT_EQ(shared.reserved.has_value(), alone.reserved.has_value()) << context;
			if (alone.reserved.has_value()) {
				expectSameCandidate(*shared.reserved, *alone.reserved, context + " reserved");
			}
			EXPECT_EQ(shared.reservedBy, alone.reservedBy) << context;
			ASSERT_EQ(shared.waitingOn.has_value(), alone.waitingOn.has_value()) << context;
			if (alone.waitingOn.has_value()) {
				expectSameCandidate(*shared.waitingOn, *alone.waitingOn, context + " waiting on");
			}
			EXPECT_EQ(shared.waitingOnReason, alone.waitingOnReason) << context;
		}

		/// What a query's record holds after a pass, read by asking it again in a new decision: whether it replays a wait,
		/// and what that wait shows.
		struct Waited {
			bool				fromWait = false;
			PassOverReason		reason = PassOverReason::None;
			ecs::TargetIdentity waitingOn;
			bool				operator==(const Waited&) const = default;
		};

		/// The orders a shared pass asks in: as written, reversed (the long asks first), and one shuffle from a fixed seed,
		/// drawn by hand so every platform shuffles alike.
		[[nodiscard]] std::vector<std::vector<std::size_t>> askOrders(std::size_t count) {
			std::vector<std::size_t> written(count);
			for (std::size_t index = 0; index < count; ++index) {
				written[index] = index;
			}
			std::vector<std::size_t> reversed(written.rbegin(), written.rend());
			std::vector<std::size_t> shuffled = written;
			std::mt19937			 shuffler(1234);
			for (std::size_t index = count - 1; index > 0; --index) {
				std::swap(shuffled[index], shuffled[shuffler() % (index + 1)]);
			}
			return {written, reversed, shuffled};
		}
	} // namespace

	// Every goal's pile and cut of one item, a query over every food, and a query bounded by distance, asked in one
	// decision in three orders (as written, reversed so the long rounds extend the walks before the short asks read
	// them, and shuffled): each remembered definition is walked once, and each query answers exactly what it answers
	// asked alone on an evaluator of its own, by its own goal, kept target, claims, and bound, and records the same wait.
	// Berries and bushes cover more than 32 cells each, so their walks go out in rings; the stew's and the thorns' few
	// cells are opened at once. The world holds what an order bug would show: a berry and a stew at one distance, a
	// berry in his own cell at the very distance of the cell a stew stands on the edge of, a claimed bush, a kept pile,
	// and thorns that all regrow, so their cut waits.
	TEST_F(QueriesTest, QueriesOfOneItemInOneDecisionWalkHisMemoryOnce) {
		behaviorQuery = false;
		load(
			"",
			R"(<query id="pile_for_goal"><from pile="goal"/><weigh fact="distance" by="-1"/><weigh fact="destination_distance" by="-2"/></query>
			<query id="cut_for_goal"><from yields="goal"/><weigh fact="distance" by="-1"/><weigh fact="destination_distance" by="-2"/></query>
			<query id="near_piles"><from pile="goal"/><exclude fact="distance" above="20"/><weigh fact="distance" by="-1"/></query>
			<query id="nearest_cut"><from yields="goal"/><weigh fact="distance" by="-1"/></query>
			<query id="cheapest_trip"><from yields="goal"/><from pile="goal"/><weigh fact="trip_seconds" by="-1"/></query>
			<query id="food_piles"><from pile="edible"/><weigh fact="distance" by="-1"/></query>)"
		);
		assets::AssetDefinition thornDef;
		thornDef.defName = "ThornBush";
		thornDef.capabilities.harvestable = assets::HarvestableCapability{};
		thornDef.capabilities.harvestable->yieldDefName = "Stew";
		assets::AssetRegistry::Get().registerTestDefinition(std::move(thornDef));
		const uint32_t thorn = assets::AssetRegistry::Get().getDefNameId("ThornBush");

		const glm::vec2 here{8.0F, -4.0F};
		std::mt19937	generator(29);
		const auto		scatter = [&generator](float extent) {
			 const float x = static_cast<float>(generator() % 20000) / 20000.0F * extent - extent / 2.0F;
			 const float y = static_cast<float>(generator() % 20000) / 20000.0F * extent - extent / 2.0F;
			 return glm::vec2{x, y};
		};
		for (int index = 0; index < 300; ++index) {
			remember(scatter(240.0F), berry, assets::CapabilityType::Carryable);
			remember(scatter(240.0F), bush, assets::CapabilityType::Harvestable);
		}
		for (int index = 0; index < 12; ++index) {
			remember(scatter(40.0F), stew, assets::CapabilityType::Carryable);
		}
		// One distance, two definitions: 6 and 8 metres off each way.
		remember(here + glm::vec2{6.0F, 8.0F}, berry, assets::CapabilityType::Carryable);
		remember(here + glm::vec2{8.0F, 6.0F}, stew, assets::CapabilityType::Carryable);
		// 8 m off in his own cell, and 8 m off in another.
		std::optional<glm::vec2> inHisCell;
		std::optional<glm::vec2> inAnother;
		for (int step = 0; step < 32; ++step) {
			const float		angle = static_cast<float>(step) * std::numbers::pi_v<float> / 16.0F;
			const glm::vec2 at = here + glm::vec2{std::cos(angle), std::sin(angle)} * 8.0F;
			const bool		isHis = ecs::memoryCellOf(fromLanding(at.x, at.y)) == ecs::memoryCellOf(fromLanding(here.x, here.y));
			(isHis ? inHisCell : inAnother) = at;
		}
		ASSERT_TRUE(inHisCell && inAnother) << "test setup: a border of cells within 8 m";
		remember(*inHisCell, berry, assets::CapabilityType::Carryable);
		remember(*inAnother, stew, assets::CapabilityType::Carryable);
		const glm::vec2 claimedBush{11.0F, -4.0F};
		remember(claimedBush, bush, assets::CapabilityType::Harvestable);
		holdClaim(ecs::Claim::use(keyOf(claimedBush, bush)), Holding::Work, "opportunistic_work");
		const glm::vec2 keptPile{33.0F, -4.0F};
		remember(keptPile, berry, assets::CapabilityType::Carryable);
		for (const glm::vec2 at : {glm::vec2{20.0F, 10.0F}, glm::vec2{-15.0F, 5.0F}, glm::vec2{5.0F, 30.0F}}) {
			remember(at, thorn, assets::CapabilityType::Harvestable);
		}
		const RegrowthQuery thornsRegrow = [thorn](uint32_t definition, world::WorldPoint, double) -> std::optional<double> {
			return definition == thorn ? std::optional<double>(500.0) : std::nullopt;
		};
		world.regrowth = &thornsRegrow;
		ASSERT_GT(memory.rememberedOfDefinition(berry)->cells.size(), 32U);
		ASSERT_GT(memory.rememberedOfDefinition(bush)->cells.size(), 32U);
		ASSERT_LE(memory.rememberedOfDefinition(stew)->cells.size(), 32U);

		const std::vector<QueryGoal> goals = {
			{.goalId = 1, .destination = 71, .destinationPosition = fromLanding(60.0F, 20.0F), .item = berry},
			{.goalId = 2, .destination = 72, .destinationPosition = fromLanding(-80.0F, 10.0F), .item = berry},
			{.goalId = 3, .destination = 73, .destinationPosition = fromLanding(5.0F, -90.0F), .item = berry},
			{.goalId = 4, .destination = 74, .destinationPosition = fromLanding(30.0F, -30.0F), .item = berry},
			{.goalId = 5, .destination = 75, .destinationPosition = fromLanding(-20.0F, 40.0F), .item = berry},
			{.goalId = 6, .destination = 76, .destinationPosition = fromLanding(0.0F, 50.0F), .item = stew},
			{.goalId = 7, .destination = 77, .destinationPosition = fromLanding(40.0F, 40.0F), .item = berry},
		};
		struct Ask {
			std::string					 name;
			const QueryGoal*			 goal = nullptr;
			std::size_t					 alternates = 0;
			bool						 readsClaims = false;
			std::optional<ecs::PlaceKey> keep;
		};
		const std::size_t	   round = ecs::kNearestOfCount - 1;
		const std::vector<Ask> asks = {
			{.name = "pile_for_goal", .goal = &goals[0]},
			{.name = "cut_for_goal", .goal = &goals[0], .readsClaims = true},
			{.name = "pile_for_goal", .goal = &goals[1], .keep = keyOf(keptPile, berry)},
			{.name = "cut_for_goal", .goal = &goals[1]},
			{.name = "pile_for_goal", .goal = &goals[3], .alternates = round},
			{.name = "food_piles", .alternates = round},
			{.name = "cut_for_goal", .goal = &goals[2], .alternates = round, .readsClaims = true},
			{.name = "near_piles", .goal = &goals[6]},
			{.name = "near_piles", .goal = &goals[4], .alternates = round},
			{.name = "cut_for_goal", .goal = &goals[5]},
			{.name = "pile_for_goal", .goal = &goals[2]},
			{.name = "nearest_cut", .goal = &goals[4], .readsClaims = true},
			{.name = "cheapest_trip", .goal = &goals[0], .alternates = round, .readsClaims = true},
		};
		const std::size_t regrowingAsk = 9;
		const auto		  requestFor = [&](const Ask& ask) {
			   QueryRequest asked = request(ask.name);
			   asked.position = kLanding + here;
			   asked.goal = ask.goal;
			   asked.alternates = ask.alternates;
			   asked.keepKey = ask.keep;
			   if (ask.readsClaims) {
				   asked.claims = ClaimReading{.kinds = kUseClaim};
			   }
			   if (ask.name == "cheapest_trip") {
				   asked.claims.wanted = 4;
				   asked.supply = SupplyReading{.secondsPerMeter = 30.0F, .wanted = 4, .takeSeconds = 30.0F, .harvestedLean = 0.2F};
			   }
			   return asked;
		};
		const auto waitedOf = [&](const Ask& ask) {
			evaluator->beginDecision();
			const QueryResult again = run(requestFor(ask));
			return Waited{
				.fromWait = again.fromWait,
				.reason = again.waitingOnReason,
				.waitingOn = again.waitingOn.has_value() ? again.waitingOn->identity : ecs::TargetIdentity{},
			};
		};
		const auto freshEvaluator = [this] { evaluator.emplace(library, assets::AssetRegistry::Get(), kinds, rowConditions); };

		// Alone: each ask on an evaluator of its own, so no other ask's records or walks are there.
		std::vector<Answer> alone;
		std::vector<Waited> waitedAlone;
		for (const Ask& ask : asks) {
			freshEvaluator();
			evaluator->beginDecision();
			alone.push_back(answerOf(run(requestFor(ask))));
			waitedAlone.push_back(waitedOf(ask));
		}
		for (std::size_t index = 0; index < asks.size(); ++index) {
			EXPECT_EQ(alone[index].outcome, index == regrowingAsk ? QueryOutcome::AllPassedOver : QueryOutcome::Found) << index;
		}
		EXPECT_TRUE(waitedAlone[regrowingAsk].fromWait) << "the thorns' cut records a wait";
		EXPECT_EQ(waitedAlone[regrowingAsk].reason, PassOverReason::Regrowing);
		ASSERT_TRUE(alone[11].reserved.has_value());
		EXPECT_EQ(std::get<ecs::PlaceKey>(alone[11].reserved->identity), keyOf(claimedBush, bush))
			<< "the claimed bush is the nearest cut's Reserved row";
		ASSERT_EQ(alone[2].ranked.size(), 1U);
		EXPECT_EQ(std::get<ecs::PlaceKey>(alone[2].ranked[0].identity), keyOf(keptPile, berry)) << "the kept pile is taken alone";
		EXPECT_NE(alone[0].ranked.front().identity, alone[10].ranked.front().identity) << "each goal's destination picks its own pile";
		// The walk's order itself, which alone and shared share: the food round is the eight nearest piles of either
		// food by distance, then offset (x, then y), then key, a brute-force sort's, and visits those eight alone.
		std::vector<std::tuple<float, float, float, ecs::PlaceKey>> piles;
		for (const auto& [key, known] : memory.knownWorldEntities) {
			if (known.defNameId == berry || known.defNameId == stew) {
				const glm::vec2 offset = world::offset(fromLanding(here.x, here.y), known.position);
				piles.emplace_back(glm::dot(offset, offset), offset.x, offset.y, key);
			}
		}
		std::ranges::sort(piles);
		ASSERT_EQ(alone[5].ranked.size(), ecs::kNearestOfCount);
		for (std::size_t index = 0; index < ecs::kNearestOfCount; ++index) {
			EXPECT_EQ(std::get<ecs::PlaceKey>(alone[5].ranked[index].identity), std::get<3>(piles[index])) << index;
		}
		EXPECT_EQ(alone[5].visits, ecs::kNearestOfCount);

		for (const std::vector<std::size_t>& order : askOrders(asks.size())) {
			freshEvaluator();
			evaluator->beginDecision();
#ifdef DEVELOPMENT_BUILD
			const uint64_t before = evaluator->memoryWalks;
#endif
			std::string orderName;
			for (const std::size_t index : order) {
				orderName += std::to_string(index) + " ";
			}
			for (const std::size_t index : order) {
				expectSameAnswer(answerOf(run(requestFor(asks[index]))), alone[index], "order " + orderName + "ask " + std::to_string(index));
			}
#ifdef DEVELOPMENT_BUILD
			EXPECT_EQ(evaluator->memoryWalks - before, 4U) << "the berries, the bushes, the stew, and the thorns, once each; order " << orderName;
#endif
			for (std::size_t index = 0; index < asks.size(); ++index) {
				EXPECT_EQ(waitedOf(asks[index]), waitedAlone[index]) << "order " << orderName << "ask " << index;
			}
		}
	}

	// A walk serves one decision of one creature from one place over one memory: a decision begun afresh walks again,
	// and another creature, another place, or a thing forgotten since is never read from a walk made before.
	TEST_F(QueriesTest, AWalkIsNeverReadByAnotherDecisionCreatureOrPlace) {
		load(R"(<query id="piles"><from pile="Berry"/><weigh fact="distance" by="-1"/></query>)");
		remember({2.0F, 0.0F}, berry, assets::CapabilityType::Carryable);
		remember({6.0F, 0.0F}, berry, assets::CapabilityType::Carryable);
		remember({-5.0F, 0.0F}, berry, assets::CapabilityType::Carryable);

		// A query's cellsTouched counts the cells its own asks opened: asked again in the decision, it opens none.
		evaluator->beginDecision();
#ifdef DEVELOPMENT_BUILD
		uint64_t before = evaluator->memoryWalks;
#endif
		const QueryResult first = run("piles");
		EXPECT_EQ(std::get<ecs::PlaceKey>(pickOf(first).identity), keyOf({2.0F, 0.0F}, berry));
		EXPECT_GT(first.cellsTouched, 0U);
		const QueryResult again = run("piles");
		EXPECT_EQ(std::get<ecs::PlaceKey>(pickOf(again).identity), keyOf({2.0F, 0.0F}, berry));
		EXPECT_EQ(again.cellsTouched, 0U) << "the walk the first ask made";
		evaluator->beginDecision();
#ifdef DEVELOPMENT_BUILD
		EXPECT_EQ(evaluator->memoryWalks - before, 1U) << "one decision, one walk";
		before = evaluator->memoryWalks;
#endif
		const QueryResult nextDecision = run("piles");
		EXPECT_EQ(std::get<ecs::PlaceKey>(pickOf(nextDecision).identity), keyOf({2.0F, 0.0F}, berry));
		EXPECT_GT(nextDecision.cellsTouched, 0U) << "the next decision walks again";
#ifdef DEVELOPMENT_BUILD
		EXPECT_EQ(evaluator->memoryWalks - before, 1U) << "the next decision walks again";
#endif

		// Forgotten between two asks, as the chain runner asks between decisions.
		memory.forgetWorldEntity(fromLanding(2.0F, 0.0F), berry);
		EXPECT_EQ(std::get<ecs::PlaceKey>(pickOf(run("piles")).identity), keyOf({-5.0F, 0.0F}, berry));

		QueryRequest elsewhere = request("piles");
		elsewhere.position = fromLanding(7.0F, 0.0F);
		EXPECT_EQ(std::get<ecs::PlaceKey>(pickOf(run(elsewhere)).identity), keyOf({6.0F, 0.0F}, berry)) << "another place";

		// Another creature, as many things remembered (the same memory version), standing where the first stood.
		ecs::Memory other;
		for (const float x : {9.0F, 12.0F, 15.0F, 18.0F}) {
			other.rememberWorldEntity(kLanding + glm::vec2{x, 0.0F}, berry, bitOf(assets::CapabilityType::Carryable));
		}
		ASSERT_EQ(other.worldEntityChanges.version(), memory.worldEntityChanges.version());
		EXPECT_EQ(std::get<ecs::PlaceKey>(pickOf(run("piles")).identity), keyOf({-5.0F, 0.0F}, berry));
		QueryRequest otherCreature = request("piles");
		otherCreature.creature = kSelf + 1;
		otherCreature.memory = &other;
		EXPECT_EQ(std::get<ecs::PlaceKey>(pickOf(run(otherCreature)).identity), keyOf({9.0F, 0.0F}, berry));

		// A creature forgotten takes its walks with it, so an id used again never reads them.
		evaluator->forget(kSelf + 1);
		EXPECT_GT(run(otherCreature).cellsTouched, 0U);
	}

	// A gate and a claim reading are each query's own, read against the shared walk: the plain ask takes the nearest bush,
	// one gated off bushes the nearest pile, and one whose claims pass the nearest bush over, gated off piles, the next
	// bush with the first as its Reserved row. Each answers as it does asked alone.
	TEST_F(QueriesTest, AQueryWithItsOwnGateOrClaimsTakesItsOwnAnswerFromTheSharedWalk) {
		load(R"(<query id="food"><from yields="Berry"/><from pile="Berry"/><weigh fact="distance" by="-1"/></query>)");
		remember({1.0F, 0.0F}, bush, assets::CapabilityType::Harvestable);
		remember({2.0F, 0.0F}, berry, assets::CapabilityType::Carryable);
		remember({3.0F, 0.0F}, bush, assets::CapabilityType::Harvestable);
		remember({4.0F, 0.0F}, berry, assets::CapabilityType::Carryable);
		holdClaim(ecs::Claim::use(keyOf({1.0F, 0.0F}, bush)), Holding::Work, "opportunistic_work");
		const auto noBushes = [this](uint32_t definition) { return definition != bush; };
		const auto noPiles = [this](uint32_t definition) { return definition != berry; };

		QueryRequest plain = request("food");
		QueryRequest gated = request("food");
		gated.gate = DefinitionGate::of(noBushes);
		QueryRequest claimed = request("food");
		claimed.claims = ClaimReading{.kinds = kUseClaim};
		claimed.gate = DefinitionGate::of(noPiles);
		const std::vector<QueryRequest> asks = {plain, gated, claimed};

		const auto freshEvaluator = [this] { evaluator.emplace(library, assets::AssetRegistry::Get(), kinds, rowConditions); };
		std::vector<Answer> alone;
		for (const QueryRequest& asked : asks) {
			freshEvaluator();
			evaluator->beginDecision();
			alone.push_back(answerOf(run(asked)));
		}
		ASSERT_EQ(alone[0].ranked.size(), 1U);
		EXPECT_EQ(std::get<ecs::PlaceKey>(alone[0].ranked[0].identity), keyOf({1.0F, 0.0F}, bush));
		ASSERT_EQ(alone[1].ranked.size(), 1U);
		EXPECT_EQ(std::get<ecs::PlaceKey>(alone[1].ranked[0].identity), keyOf({2.0F, 0.0F}, berry));
		ASSERT_EQ(alone[2].ranked.size(), 1U);
		EXPECT_EQ(std::get<ecs::PlaceKey>(alone[2].ranked[0].identity), keyOf({3.0F, 0.0F}, bush));
		ASSERT_TRUE(alone[2].reserved.has_value());
		EXPECT_EQ(std::get<ecs::PlaceKey>(alone[2].reserved->identity), keyOf({1.0F, 0.0F}, bush));

		// Every order of the three.
		std::vector<std::size_t> order = {0, 1, 2};
		do {
			freshEvaluator();
			evaluator->beginDecision();
#ifdef DEVELOPMENT_BUILD
			const uint64_t before = evaluator->memoryWalks;
#endif
			const std::string orderName = std::to_string(order[0]) + std::to_string(order[1]) + std::to_string(order[2]);
			for (const std::size_t index : order) {
				expectSameAnswer(answerOf(run(asks[index])), alone[index], "order " + orderName + " ask " + std::to_string(index));
			}
#ifdef DEVELOPMENT_BUILD
			EXPECT_EQ(evaluator->memoryWalks - before, 2U) << "the bushes and the piles, once each; order " << orderName;
#endif
		} while (std::ranges::next_permutation(order).found);
	}

	// A decision's ask draws a query's points once for the creature at its spot: the query asked again in the decision
	// answers from the same points and draws nothing; the next decision, another spot, or an ask outside a decision draws
	// afresh.
	TEST_F(QueriesTest, AQueryAskedAgainInOneDecisionAnswersFromItsFirstDraw) {
		load(
			R"(<chain id="relieve"><go query="spot"/></chain>
			<query id="spot"><from place="around" radius="20" count="16"/><weigh fact="distance" by="-1"/></query>)"
		);
		foundation::Pcg32 generator(11);
		world.generator = &generator;
		QueryRequest asked = request("spot");
		asked.alternates = 15;
		asked.decisionDraws = true;
		const auto pointsOf = [&](const QueryRequest& ask) {
			std::vector<glm::vec2> points;
			for (const QueryCandidate& candidate : run(ask).ranked) {
				points.push_back(world::offset(kLanding, candidate.position));
			}
			return points;
		};

		evaluator->beginDecision();
		const std::vector<glm::vec2> first = pointsOf(asked);
		ASSERT_EQ(first.size(), 16U);
		foundation::Pcg32 reference(11);
		for (int draw = 0; draw < 32; ++draw) {
			reference.nextUInt32();
		}
		EXPECT_EQ(pointsOf(asked), first) << "asked again in the decision";
		foundation::Pcg32 afterFirst = generator;
		EXPECT_EQ(afterFirst.nextUInt32(), reference.nextUInt32()) << "the second ask drew nothing";

		QueryRequest elsewhere = asked;
		elsewhere.position = fromLanding(3.0F, 0.0F);
		EXPECT_NE(pointsOf(elsewhere), first) << "another spot draws its own";
		QueryRequest outside = asked;
		outside.decisionDraws = false;
		EXPECT_NE(pointsOf(outside), first) << "an ask outside a decision draws afresh";
		evaluator->beginDecision();
		EXPECT_NE(pointsOf(asked), first) << "the next decision draws afresh";
	}

	// A query that draws places draws what it draws asked alone, from the same seed, after another query of the decision
	// walked the memory it also reads: no walk draws, and the draws are never shared.
	TEST_F(QueriesTest, AQueryThatDrawsPlacesDrawsAsItDoesAlone) {
		load(
			R"(<chain id="wander"><go query="water_or_ring"/></chain>
			<query id="water"><from capability="drinkable"/><weigh fact="distance" by="-1"/></query>
			<query id="water_or_ring" pick="weighted"><from capability="drinkable"/><from place="around" minRadius="2" radius="8" count="5"/><exclude fact="distance" above="12"/><weigh fact="distance" by="-1"/></query>)"
		);
		remember({5.0F, 0.0F}, kWater, assets::CapabilityType::Drinkable);
		remember({-7.0F, 3.0F}, kWater, assets::CapabilityType::Drinkable);
		QueryRequest draws = request("water_or_ring");
		draws.alternates = 6;

		foundation::Pcg32 aloneGenerator(77);
		world.generator = &aloneGenerator;
		evaluator->beginDecision();
		const Answer alone = answerOf(run(draws));
		ASSERT_EQ(alone.outcome, QueryOutcome::Found);

		foundation::Pcg32 sharedGenerator(77);
		world.generator = &sharedGenerator;
		evaluator->beginDecision();
#ifdef DEVELOPMENT_BUILD
		const uint64_t before = evaluator->memoryWalks;
#endif
		EXPECT_EQ(std::get<ecs::PlaceKey>(pickOf(run("water")).identity), keyOf({5.0F, 0.0F}, kWater));
		expectSameAnswer(answerOf(run(draws)), alone, "drawn after a shared walk");
#ifdef DEVELOPMENT_BUILD
		EXPECT_EQ(evaluator->memoryWalks - before, 1U);
#endif
		EXPECT_EQ(sharedGenerator.nextUInt32(), aloneGenerator.nextUInt32()) << "the same draws, no more";
	}

	// --- Facts nothing answers -------------------------------------------------------------------------------------

	// An exclude or prefer row on a fact nothing answers would decide on a value the sim does not have: the answer
	// names the row and nothing is walked, whether or not the row's condition holds. A weigh row on such a fact reads 0
	// for every candidate, and the load log names each row.
	TEST_F(QueriesTest, RowsThatCannotBeEvaluatedAreNamedAndWalkNothing) {
		load(
			R"xml(<query id="fresh_food"><from pile="edible"/><weigh fact="distance" by="-1"/><exclude fact="freshness" below="0.5" when="need(recreation) &lt; 30"/></query>
			<query id="own_bed"><from kind="bed"/><exclude fact="owner_present" above="0"/></query>
			<query id="meaty"><from pile="edible"/><weigh fact="distance" by="-1"/><weigh fact="contains(meat)" by="5"/></query>)xml"
		);
		remember({3.0F, 0.0F}, berry, assets::CapabilityType::Carryable);

		// Asked for a creature whose recreation is not low, so the row's condition is false.
		QueryRequest freshFood = request("fresh_food");
		freshFood.creature = askForACreatureWithNeeds();
		const QueryResult fresh = run(freshFood);
		EXPECT_EQ(fresh.outcome, QueryOutcome::FactNotAnswered);
		EXPECT_EQ(fresh.row, 2U);
		EXPECT_EQ(fresh.visits, 0U);
		const QueryCount freshCount = evaluator->count(freshFood, world);
		EXPECT_EQ(freshCount.outcome, QueryOutcome::FactNotAnswered);
		EXPECT_EQ(freshCount.row, 2U);
		const QueryCount ownBeds = evaluator->count(request("own_bed"), world);
		EXPECT_EQ(ownBeds.outcome, QueryOutcome::FactNotAnswered);
		EXPECT_EQ(ownBeds.row, 1U);
		EXPECT_NEAR(pickOf(run("meaty")).score, -3.0F, ecs::test::kPlaceRoundingMeters);

		const std::string file = "[behaviors] test/sample.xml: <query id=\"";
		const std::string readsZero = " is answered by nothing, so it reads 0 for every candidate";
		const std::string notAnswered = " is answered by nothing, so the query answers that the fact is not answered";
		EXPECT_EQ(
			unansweredFactUses(library),
			(std::vector<std::string>{
				file + "fresh_food\"> row 3 <exclude> fact \"freshness\"" + notAnswered,
				file + "own_bed\"> row 2 <exclude> fact \"owner_present\"" + notAnswered,
				file + "meaty\"> row 3 <weigh> fact \"contains\"" + readsZero,
			})
		);
	}

	// --- Conditions on rows ----------------------------------------------------------------------------------------

	// A row with a `when` applies only while its condition is true of the creature the query is asked for: a weigh
	// row adds nothing and an exclude row removes nothing while it is false.
	TEST_F(QueriesTest, ARowAppliesOnlyWhileItsConditionHolds) {
		load(R"xml(<query id="food"><from pile="edible"/><weigh fact="distance" by="-1"/><weigh fact="quality" by="40" when="need(recreation) &lt; 30"/></query>
			<query id="near_food"><from pile="edible"/><weigh fact="distance" by="-1"/><exclude fact="distance" above="5" when="need(recreation) &lt; 30"/></query>
			<query id="plain_food"><from pile="edible"/><weigh fact="distance" by="-1"/><exclude fact="quality" above="0.6" when="need(recreation) &lt; 30"/></query>)xml");
		remember({2.0F, 0.0F}, berry, assets::CapabilityType::Carryable);
		remember({8.0F, 0.0F}, stew, assets::CapabilityType::Carryable);
		const ecs::EntityID creature = askForACreatureWithNeeds();
		const auto			asked = [&](std::string_view name) {
			 QueryRequest made = request(name);
			 made.creature = creature;
			 return made;
		};

		EXPECT_EQ(pickOf(run(asked("food"))).defNameId, berry) << "recreation is not low, so quality weighs nothing";
		EXPECT_NEAR(pickOf(run(asked("food"))).score, -2.0F, ecs::test::kPlaceRoundingMeters);
		EXPECT_EQ(evaluator->count(asked("near_food"), world).survivors, 2U);
		QueryRequest both = asked("plain_food");
		both.alternates = 1;
		EXPECT_EQ(run(both).ranked.size(), 2U);

		setNeed(creature, "recreation", 20.0F);
		EXPECT_EQ(pickOf(run(asked("food"))).defNameId, stew) << "the better food 6 m further wins once quality weighs 40";
		EXPECT_NEAR(pickOf(run(asked("food"))).score, -8.0F + 40.0F * 0.75F, ecs::test::kPlaceRoundingMeters);
		EXPECT_EQ(evaluator->count(asked("near_food"), world).survivors, 1U) << "the stew is beyond the bound that now applies";
		EXPECT_EQ(pickOf(run(asked("near_food"))).defNameId, berry);
		const QueryResult plain = run(both);
		ASSERT_EQ(plain.ranked.size(), 1U) << "every stew is removed by the definition's quality";
		EXPECT_EQ(plain.ranked.front().defNameId, berry);

		setNeed(creature, "recreation", 100.0F);
		EXPECT_EQ(pickOf(run(asked("food"))).defNameId, berry) << "the definition terms worked out while the row applied are not kept";
		EXPECT_NEAR(pickOf(run(asked("food"))).score, -2.0F, ecs::test::kPlaceRoundingMeters);
		EXPECT_EQ(evaluator->count(asked("near_food"), world).survivors, 2U);
		EXPECT_EQ(run(both).ranked.size(), 2U);
	}

	// Unknown is not true: a condition about a creature with no needs, or asked with no world to read, leaves its row
	// out, as a false one does.
	TEST_F(QueriesTest, ARowWhoseConditionIsUnknownDoesNotApply) {
		load(R"xml(<query id="food"><from pile="edible"/><weigh fact="distance" by="-1"/><weigh fact="quality" by="40" when="need(recreation) &lt; 30 or need(recreation) >= 30"/></query>)xml");
		remember({2.0F, 0.0F}, berry, assets::CapabilityType::Carryable);
		remember({8.0F, 0.0F}, stew, assets::CapabilityType::Carryable);
		EXPECT_EQ(pickOf(run("food")).defNameId, berry) << "no world to ask the condition in";

		const ecs::EntityID creature = askForACreatureWithNeeds();
		QueryRequest		asked = request("food");
		asked.creature = conditionWorld.createEntity();
		EXPECT_EQ(pickOf(run(asked)).defNameId, berry) << "a creature with no needs";
		asked.creature = creature;
		EXPECT_EQ(pickOf(run(asked)).defNameId, stew) << "true of a creature that has the need, whatever its level";
	}

	// A recorded wait is for the rows that applied when it was recorded: a condition turning walks the query again.
	TEST_F(QueriesTest, AWaitEndsWhenARowsConditionTurns) {
		load(R"xml(<query id="bushes"><from yields="Berry"/><weigh fact="distance" by="-1"/><exclude fact="distance" above="5" when="need(recreation) &lt; 30"/></query>)xml");
		remember({8.0F, 0.0F}, bush, assets::CapabilityType::Harvestable);
		regrowUntil(100.0);
		world.now = 10.0;
		const ecs::EntityID creature = askForACreatureWithNeeds();
		QueryRequest		asked = request("bushes");
		asked.creature = creature;
		ASSERT_EQ(run(asked).outcome, QueryOutcome::AllPassedOver);
		ASSERT_TRUE(run(asked).fromWait);

		setNeed(creature, "recreation", 20.0F);
		const QueryResult bounded = run(asked);
		EXPECT_FALSE(bounded.fromWait);
		EXPECT_EQ(bounded.outcome, QueryOutcome::AllExcluded) << "the bush is beyond the bound that now applies";

		setNeed(creature, "recreation", 100.0F);
		const QueryResult unbounded = run(asked);
		EXPECT_FALSE(unbounded.fromWait);
		EXPECT_EQ(unbounded.outcome, QueryOutcome::AllPassedOver);
	}

	// Conditions are parsed at load, and asking one allocates nothing. The evaluation allocates nothing either while the
	// same rows apply; a condition turning drops the definition terms kept for the old rows, which are then worked out
	// and stored again.
	TEST_F(QueriesTest, AConditionalRowAllocatesNothingWhileTheSameRowsApply) {
		load(R"xml(<query id="food"><from pile="edible"/><weigh fact="distance" by="-1"/><weigh fact="quality" by="40" when="need(recreation) &lt; 30 and not need(hunger) > 90"/>
			<exclude fact="distance" above="50" when="need(recreation) >= 30"/></query>)xml");
		rememberTenThousand(memory, {berry, stew}, 5, false);
		const ecs::EntityID creature = askForACreatureWithNeeds();
		QueryRequest		asked = request("food");
		asked.creature = creature;
		// Both sets of rows are asked before counting, so the scratch has held each.
		for (const float level : {100.0F, 20.0F, 100.0F}) {
			setNeed(creature, "recreation", level);
			(void)run(asked);
		}
		allocationsCounted = 0;
		countAllocations = true;
		uint32_t found = 0;
		for (int i = 0; i < 50; ++i) {
			found += run(asked).outcome == QueryOutcome::Found ? 1U : 0U;
		}
		countAllocations = false;
		EXPECT_EQ(found, 50U);
		EXPECT_EQ(allocationsCounted, 0U);
	}

	// A condition the vocabulary cannot parse is a load error naming the file, the query, the row, and the column.
	TEST_F(QueriesTest, AConditionTheVocabularyLacksIsALoadError) {
		const assets::EntryLibrary broken = test_entries::loadQueryEntries(
			R"xml(<query id="food"><from pile="edible"/><weigh fact="distance" by="-1"/><weigh fact="quality" by="2" when="pocket_food &lt; 1"/>
			<exclude fact="held" when="need(recreation) &lt;"/><exclude fact="held" when="need(recreation) &lt; 30"/></query>)xml"
		);
		const conditions::RowConditionsLoad compiled = conditions::compileRowConditions(broken, ecs::testing::shippedVocabulary());
		ASSERT_EQ(compiled.errors.size(), 2U) << ::testing::PrintToString(compiled.errors);
		EXPECT_EQ(compiled.errors[0].rfind("[behaviors] test/sample.xml: <query id=\"food\"> row 3 <weigh>: ", 0), 0U) << compiled.errors[0];
		EXPECT_NE(compiled.errors[0].find("pocket_food"), std::string::npos) << compiled.errors[0];
		EXPECT_NE(compiled.errors[0].find("at column 1 in 'pocket_food < 1'"), std::string::npos) << compiled.errors[0];
		EXPECT_EQ(compiled.errors[1].rfind("[behaviors] test/sample.xml: <query id=\"food\"> row 4 <exclude>: ", 0), 0U) << compiled.errors[1];

		// A query takes at most 64 rows with a condition: one more is the load's one error, and such conditions are
		// never wired.
		std::string crowded = R"(<query id="crowded"><from pile="edible"/><weigh fact="distance" by="-1"/>)";
		for (int row = 0; row < 65; ++row) {
			crowded += R"xml(<weigh fact="quality" by="1" when="need(recreation) &lt; 30"/>)xml";
		}
		const assets::EntryLibrary			tooMany = test_entries::loadQueryEntries(crowded + "</query>");
		const conditions::RowConditionsLoad refused = conditions::compileRowConditions(tooMany, ecs::testing::shippedVocabulary());
		EXPECT_EQ(
			refused.errors,
			std::vector<std::string>{
				"[behaviors] test/sample.xml: <query id=\"crowded\"> has 65 rows with a condition; a query takes at most 64"
			}
		);
		EXPECT_FALSE(refused.conditions.compiledFrom(tooMany));
	}

	// --- Low-mood rows ---------------------------------------------------------------------------------------------

	namespace {
		/// A low-mood behavior around `rows` (its `<weight>` and `<requires>` rows), drawing a colonist within 5 m as its
		/// target when `targeted`.
		[[nodiscard]] std::string lowMoodBehavior(const std::string& rows, bool targeted) {
			const std::string target = targeted ? R"(<target query="someone"/>)" : "";
			return R"(<lowMood rampStart="40" rampFull="30" base="6" cooldownHours="4" announce="sulked" toast="none" tendency="Sulks" card="Sulking">)" + target + rows +
				   R"(<effect chain="sulk"/><ends after="task"/><relief amount="none"/></lowMood>
				<query id="someone" pick="weighted"><from kind="colonist"/><exclude fact="distance" above="5"/></query>
				<chain id="sulk"><leave_colony/></chain>)";
		}
	} // namespace

	// A low-mood behavior's rows parse at load with the rest, and are asked with its drawn target bound as `target`;
	// `per` names the Number term, with its arguments, its multiplier is raised to.
	TEST_F(QueriesTest, LowMoodRowsParseWithTheTargetBound) {
		load(lowMoodBehavior(
			R"xml(<weight when="need(hunger) &lt; 30" multiply="2"/><weight per="carried_food" multiply="0.8"/><requires when="target != self"/>
			<weight per="hours_worked(24)" multiply="0.8"/><weight when="crowded" multiply="2"/>)xml",
			true
		));
		ASSERT_TRUE(rowConditions.compiledFrom(library));
		const std::size_t behavior = library.findBehavior("test/sample").index;
		EXPECT_TRUE(rowConditions.ofLowMoodWeight(behavior, 0).has_value());
		EXPECT_FALSE(rowConditions.perOfLowMoodWeight(behavior, 0).has_value());
		EXPECT_FALSE(rowConditions.ofLowMoodWeight(behavior, 1).has_value()) << "a per row has no condition";
		const std::optional<uint32_t> carried = rowConditions.perOfLowMoodWeight(behavior, 1);
		ASSERT_TRUE(carried.has_value());
		// A declared term nothing answers loads: it reads Unknown, so its weight does not apply.
		const std::optional<uint32_t> worked = rowConditions.perOfLowMoodWeight(behavior, 2);
		ASSERT_TRUE(worked.has_value());
		const std::optional<uint32_t> crowded = rowConditions.ofLowMoodWeight(behavior, 3);
		ASSERT_TRUE(crowded.has_value()) << "crowded is declared, waiting on crowding";
		const std::optional<uint32_t> requirement = rowConditions.ofLowMoodRequirement(behavior, 0);
		ASSERT_TRUE(requirement.has_value());

		const ecs::EntityID colonist = askForACreatureWithNeeds();
		EXPECT_EQ(rowConditions.number(*carried, {.world = conditionWorld, .colonist = colonist}), std::nullopt) << "no pack, no answer";
		addItem(conditionWorld.addComponent<ecs::Inventory>(colonist, ecs::Inventory::createForColonist()), "Berry", 2);
		EXPECT_EQ(rowConditions.number(*carried, {.world = conditionWorld, .colonist = colonist}), std::optional<double>(2.0))
			<< "the per row reads carried_food: the edible units he carries";
		conditionWorld.getComponent<ecs::Inventory>(colonist)->leftHand = ecs::ItemStack{"Berry", 1};
		EXPECT_EQ(rowConditions.number(*carried, {.world = conditionWorld, .colonist = colonist}), std::optional<double>(3.0)) << "in his hands too";
		EXPECT_EQ(rowConditions.number(*worked, {.world = conditionWorld, .colonist = colonist}), std::nullopt);
		EXPECT_FALSE(rowConditions.holds(*crowded, {.world = conditionWorld, .colonist = colonist})) << "nothing answers it: Unknown, not applied";
		const ecs::EntityID other = conditionWorld.createEntity();
		EXPECT_TRUE(rowConditions.holds(*requirement, {.world = conditionWorld, .colonist = colonist, .target = other}));
		EXPECT_FALSE(rowConditions.holds(*requirement, {.world = conditionWorld, .colonist = colonist, .target = colonist}));
		EXPECT_FALSE(rowConditions.holds(*requirement, {.world = conditionWorld, .colonist = colonist}))
			<< "with no target bound the requirement is Unknown, and fails";
	}

	// A low-mood row that cannot be read is a load error naming the file, the behavior, and the row: one that does not
	// parse, one naming target in a behavior that draws none, an end naming target at all, and a per that is not one term
	// answering a Number.
	TEST_F(QueriesTest, ALowMoodRowThatCannotBeReadIsALoadError) {
		const auto errorsOf = [](const std::string& rows, bool targeted) {
			const assets::EntryLibrary written = test_entries::loadQueryEntries(lowMoodBehavior(rows, targeted));
			return conditions::compileRowConditions(written, ecs::testing::shippedVocabulary()).errors;
		};
		const std::string where = "[behaviors] test/sample.xml: <behavior id=\"sample\"> <lowMood> ";

		const std::vector<std::string> unparsed = errorsOf(R"xml(<weight when="need(hunger) &lt;" multiply="2"/>)xml", true);
		ASSERT_EQ(unparsed.size(), 1U) << ::testing::PrintToString(unparsed);
		EXPECT_EQ(unparsed[0].rfind(where + "row 1 <weight>: ", 0), 0U) << unparsed[0];

		EXPECT_EQ(errorsOf(R"(<requires when="target != self"/>)", false), std::vector<std::string>{where + "row 1 <requires> names target, and the behavior has no <target> to draw one"});
		EXPECT_TRUE(errorsOf(R"(<requires when="target != self"/>)", true).empty()) << "the same row in a behavior that draws a target";

		EXPECT_EQ(
			errorsOf(R"(<weight per="observed" multiply="0.8"/>)", true),
			std::vector<std::string>{where + "row 1 <weight> per: 'observed' does not answer a number at column 1 in 'observed'"}
		) << "a Truth term";
		EXPECT_EQ(
			errorsOf(R"(<weight per="hours_worked" multiply="0.8"/>)", true),
			std::vector<std::string>{where + "row 1 <weight> per: 'hours_worked' takes 1 arguments at column 1 in 'hours_worked'"}
		) << "a term without the argument it takes";
		EXPECT_EQ(
			errorsOf(R"(<weight per="bad_days" multiply="0.8"/>)", true),
			std::vector<std::string>{where + "row 1 <weight> per: unknown term 'bad_days' at column 1 in 'bad_days'"}
		) << "no term of the vocabulary";
		EXPECT_EQ(
			errorsOf(R"(<weight per="carried_food &gt; 2" multiply="0.8"/>)", true),
			std::vector<std::string>{where + "row 1 <weight> per: unexpected '>' at column 14 in 'carried_food > 2'"}
		) << "a comparison";
		EXPECT_EQ(
			errorsOf(R"(<ends when="target != self"/>)", true),
			std::vector<std::string>{where + "row 1 <ends when> names target, which an end is not asked with"}
		) << "an end is asked of the colonist alone";
	}

	// The terms that read the query engine are checked at load. A fact is of the candidate a behavior drew, so in every
	// row of a <lowMood> it takes target; a fact on target describes some kind of candidate the target query draws (with
	// some rows that do, it loads, and reads Unknown on anything else drawn); and outside a <lowMood>, which alone is asked
	// with the engine, a fact or count_of is an error.
	TEST_F(QueriesTest, TheTermsThatReadTheQueryEngineAreCheckedAtLoad) {
		const auto errorsOf = [this](const std::string& rows, const std::string& from, bool targeted = true, const std::string& beside = "") {
			const assets::EntryLibrary written = test_entries::loadQueryEntries(
				std::string(R"(<lowMood base="6" cooldownHours="4" announce="sulked" toast="none" tendency="Sulks" card="Sulking">)") + (targeted ? R"(<target query="drawn"/>)" : "") + rows +
				R"(<effect chain="sulk"/><ends after="task"/><relief amount="none"/></lowMood>
				<query id="drawn" pick="weighted">)" +
				from + R"(<exclude fact="distance" above="5"/></query><chain id="sulk"><leave_colony/></chain>)" + beside
			);
			const conditions::RowConditionsLoad compiled = conditions::compileRowConditions(written, ecs::testing::shippedVocabulary());
			std::vector<std::string> errors = compiled.errors;
			const std::vector<std::string> facts = queries::targetFactErrors(written, compiled.conditions, ecs::testing::shippedVocabulary(), kinds);
			errors.insert(errors.end(), facts.begin(), facts.end());
			return errors;
		};
		const std::string where = "[behaviors] test/sample.xml: <behavior id=\"sample\"> <lowMood> ";
		const std::string colonists = R"(<from kind="colonist"/>)";
		const std::string beds = R"(<from kind="bed"/>)";
		const auto		  other = [](const std::string& row, const std::string& fact) {
			 return row + " reads the fact " + fact + " of something other than target; a fact is of the candidate the <target> drew, as " + fact + "(target)";
		};

		EXPECT_TRUE(errorsOf(R"xml(<weight when="human_mood(target) &lt; 0.3" multiply="2"/><requires when="distance(target) &lt; 3"/>)xml", colonists).empty());
		EXPECT_EQ(
			errorsOf(R"xml(<weight when="human_mood(target) &lt; 0.3" multiply="2"/>)xml", beds),
			std::vector<std::string>{where + "row 1 <weight> reads human_mood(target), which describes movers, and query \"test/drawn\" draws none of them"}
		);
		EXPECT_EQ(
			errorsOf(R"xml(<requires when="on_shore(target) &gt; 0"/>)xml", beds),
			std::vector<std::string>{where + "row 1 <requires> reads on_shore(target), which describes places, and query \"test/drawn\" draws none of them"}
		) << "a place's fact on a target that is always a thing";
		EXPECT_EQ(
			errorsOf(R"xml(<requires when="destination_distance(target) &lt; 3"/>)xml", beds),
			std::vector<std::string>{
				where + "row 1 <requires> reads destination_distance(target), which reads the goal a work option serves, and an episode serves none"
			}
		);
		EXPECT_TRUE(errorsOf(R"xml(<weight when="human_mood(target) &lt; 0.3" multiply="2"/>)xml", beds + colonists).empty())
			<< "some rows draw humans: it reads Unknown on a bed";

		// A fact takes target in every row of a <lowMood>, a behavior with no <target> included.
		EXPECT_EQ(errorsOf(R"xml(<requires when="distance(self) &lt; 3"/>)xml", beds), std::vector<std::string>{other(where + "row 1 <requires>", "distance")});
		EXPECT_EQ(
			errorsOf(R"xml(<weight per="sleep_quality(self)" multiply="2"/>)xml", beds), std::vector<std::string>{other(where + "row 1 <weight> per", "sleep_quality")}
		);
		EXPECT_EQ(
			errorsOf(R"xml(<weight when="built_by_self(owner(target)) &gt; 0" multiply="2"/>)xml", beds),
			std::vector<std::string>{other(where + "row 1 <weight>", "built_by_self")}
		) << "a fact nothing answers is still a fact";
		EXPECT_EQ(
			errorsOf(R"xml(<ends when="human_mood(self) &gt; 0.5"/>)xml", beds), std::vector<std::string>{other(where + "row 1 <ends when>", "human_mood")}
		);
		EXPECT_EQ(
			errorsOf(R"xml(<requires when="distance(self) &lt; 3"/>)xml", beds, false), std::vector<std::string>{other(where + "row 1 <requires>", "distance")}
		) << "a behavior with no <target>";
		// The shipped vocabulary names the shipped library's queries.
		EXPECT_TRUE(
			errorsOf(R"xml(<requires when="count_of(human/food_to_eat) &gt; 0"/><ends when="count_of(human/food_to_eat) &lt; 1"/>)xml", beds, false).empty()
		) << "count_of in any row of a <lowMood>";

		// Outside a <lowMood> no row is asked with the engine.
		EXPECT_EQ(
			errorsOf("", beds, true, R"xml(<idle chain="sulk" when="count_of(human/food_to_eat) &gt; 0"/>)xml"),
			std::vector<std::string>{"[behaviors] test/sample.xml: <behavior id=\"sample\"> row 1 <idle> reads count_of, which only a <lowMood> row is asked with"}
		);
		EXPECT_EQ(
			errorsOf(
				"", beds, true,
				R"xml(<query id="spot"><from place="here"/><weigh fact="distance" by="-1"/><weigh fact="is_place" by="1" when="distance(self) &lt; 3"/></query>)xml"
			),
			std::vector<std::string>{"[behaviors] test/sample.xml: <query id=\"spot\"> row 3 <weigh> reads distance, which only a <lowMood> row is asked with"}
		);
	}

	// human_mood: a human candidate's mood over its 100 points, which a query weighs and a low-mood row reads of its drawn
	// target; factOf reads a candidate's fact as its query weighs it, none for a fact nothing answers, one that does not
	// describe the candidate's kind, and one that reads a goal none was asked with.
	TEST_F(QueriesTest, HumanMoodReadsAHumanCandidatesMoodAndFactOfReadsACandidate) {
		load(R"(<query id="lowest" pick="weighted"><from kind="colonist"/><exclude fact="distance" above="10"/><weigh fact="human_mood" by="-10"/></query>)");
		world.now = 105.0;
		world.recentSightingGameMinutes = 30.0;
		const ecs::EntityID cheerful = humanSeenAt({1.0F, 0.0F}, 100.0);
		const ecs::EntityID glum = humanSeenAt({3.0F, 0.0F}, 100.0);
		conditionWorld.addComponent<ecs::Mood>(cheerful, ecs::Mood{.value = 80.0F});
		conditionWorld.addComponent<ecs::Mood>(glum, ecs::Mood{.value = 20.0F});

		// A weighted draw over the two: the glum one scores 6 above the cheerful one, so is drawn 7 times in 8.
		uint32_t		  glumPicks = 0;
		foundation::Pcg32 generator(7);
		world.generator = &generator;
		for (int draw = 0; draw < 200; ++draw) {
			glumPicks += pickOf(run(request("lowest"))).entity() == glum ? 1U : 0U;
		}
		EXPECT_GT(glumPicks, 150U) << "the lowest mood is the likeliest target";

		const QueryRequest asked = request("lowest");
		const auto		   candidateOf = [&](const ecs::TargetIdentity& identity) {
			QueryCandidate candidate{.identity = identity};
			candidate.distance = candidate.kind() == CandidateKind::Mover ? 3.0F : 0.0F;
			return candidate;
		};
		const QueryCandidate glumCandidate = candidateOf(ecs::MoverKey{glum});
		EXPECT_EQ(evaluator->factOf(asked, world, glumCandidate, fact::kHumanMood), std::optional<double>(0.2F));
		EXPECT_EQ(evaluator->factOf(asked, world, glumCandidate, fact::kDistance), std::optional<double>(3.0F));
		EXPECT_EQ(evaluator->factOf(asked, world, candidateOf(ecs::MoverKey{cheerful}), fact::kHumanMood), std::optional<double>(0.8F));
		EXPECT_EQ(evaluator->factOf(asked, world, candidateOf(ecs::PointPlace{}), fact::kHumanMood), std::nullopt) << "a place has no mood";
		EXPECT_EQ(evaluator->factOf(asked, world, candidateOf(ecs::PointPlace{}), fact::kIsPlace), std::optional<double>(1.0));
		EXPECT_EQ(evaluator->factOf(asked, world, glumCandidate, factIndex("built_by_self")), std::nullopt) << "answered by nothing";
		EXPECT_EQ(evaluator->factOf(asked, world, glumCandidate, fact::kQuality), std::nullopt) << "a mover is no item to have a quality";
		EXPECT_EQ(evaluator->factOf(asked, world, glumCandidate, fact::kWasteNearby), std::nullopt) << "a fact of places";
		EXPECT_EQ(evaluator->factOf(asked, world, glumCandidate, fact::kDestinationDistance), std::nullopt) << "no goal is asked";
		const ecs::EntityID moodless = humanSeenAt({2.0F, 0.0F}, 100.0);
		EXPECT_EQ(evaluator->factOf(asked, world, candidateOf(ecs::MoverKey{moodless}), fact::kHumanMood), std::nullopt)
			<< "a human with no mood";
	}

	// sleeping: 1 for a creature candidate whose action is an asleep one, so a query passes over a sleeper; 0 awake or
	// doing nothing.
	TEST_F(QueriesTest, SleepingReadsACreatureCandidateAsleep) {
		load(R"(<query id="awake_near"><from kind="colonist"/><exclude fact="distance" above="10"/><exclude fact="sleeping"/><weigh fact="distance" by="-1"/></query>)");
		world.now = 105.0;
		world.recentSightingGameMinutes = 30.0;
		const ecs::EntityID sleeper = humanSeenAt({1.0F, 0.0F}, 100.0);
		const ecs::EntityID waking = humanSeenAt({3.0F, 0.0F}, 100.0);
		ecs::ActionValues asleep;
		asleep.asleep = true;
		ecs::Action sleeping;
		sleeping.values = &asleep;
		conditionWorld.addComponent<ecs::Action>(sleeper, sleeping);
		conditionWorld.addComponent<ecs::Action>(waking, ecs::Action{});
		EXPECT_EQ(pickOf(run("awake_near")).entity(), waking) << "the nearer one sleeps";
		conditionWorld.getComponent<ecs::Action>(sleeper)->values = nullptr;
		EXPECT_EQ(pickOf(run("awake_near")).entity(), sleeper) << "awake, the nearer";
	}

	// went_to, latest_target, and gave_up_on: whom the asker's episode in bursts walked to for its landed bursts, how many,
	// the one the latest went to, and whom he gave up on since; all 0 with no episode in bursts.
	TEST_F(QueriesTest, BurstFactsReadWhomHisBurstsWentToTheLatestAndWhomHeGaveUpOn) {
		load(R"(<query id="someone_new"><from kind="colonist"/><exclude fact="went_to" above="0"/><weigh fact="distance" by="-1"/></query>)");
		world.now = 105.0;
		world.recentSightingGameMinutes = 30.0;
		const ecs::EntityID visited = humanSeenAt({1.0F, 0.0F}, 100.0);
		const ecs::EntityID fresh = humanSeenAt({3.0F, 0.0F}, 100.0);
		const ecs::EntityID self = conditionWorld.createEntity();
		QueryRequest		asked = request("someone_new");
		asked.creature = self;
		EXPECT_EQ(pickOf(run(asked)).entity(), visited) << "no episode: he has gone to nobody";
		conditionWorld.addComponent<ecs::LowMoodEpisode>(self, ecs::LowMoodEpisode{.bursts = 4});
		auto* episode = conditionWorld.getComponent<ecs::LowMoodEpisode>(self);
		episode->gaveUpOn.push_back(fresh);
		episode->visit(visited);
		episode->visit(visited);
		EXPECT_EQ(pickOf(run(asked)).entity(), fresh) << "the nearer one has had his bursts";
		const QueryCandidate visitedCandidate{.identity = ecs::MoverKey{visited}};
		const QueryCandidate freshCandidate{.identity = ecs::MoverKey{fresh}};
		EXPECT_EQ(evaluator->factOf(asked, world, visitedCandidate, fact::kWentTo), std::optional<double>(2.0));
		EXPECT_EQ(evaluator->factOf(asked, world, visitedCandidate, fact::kLatestTarget), std::optional<double>(1.0));
		EXPECT_EQ(evaluator->factOf(asked, world, freshCandidate, fact::kLatestTarget), std::optional<double>(0.0));
		EXPECT_EQ(evaluator->factOf(asked, world, freshCandidate, fact::kGaveUpOn), std::optional<double>(0.0))
			<< "a landed burst clears whom he gave up on";
		episode->gaveUpOn.push_back(fresh);
		EXPECT_EQ(evaluator->factOf(asked, world, freshCandidate, fact::kGaveUpOn), std::optional<double>(1.0));
		EXPECT_EQ(evaluator->factOf(asked, world, freshCandidate, fact::kWentTo), std::optional<double>(0.0));
	}

	// A colonist is a candidate where she stands now: memory says whom he knows of, and her distance is to where she is,
	// so a range never reaches one who walked off after he saw her.
	TEST_F(QueriesTest, AColonistIsMeasuredWhereSheStandsNotWhereHeLastSawHer) {
		load(R"(<query id="near"><from kind="colonist"/><exclude fact="distance" above="30"/><weigh fact="distance" by="-1"/></query>)");
		world.now = 105.0;
		world.recentSightingGameMinutes = 30.0;
		const ecs::EntityID walkedOff = humanSeenAt({10.0F, 0.0F}, 100.0);
		ecs::setPosition(conditionWorld, walkedOff, fromLanding(100.0F, 0.0F));
		EXPECT_EQ(run("near").outcome, QueryOutcome::AllExcluded) << "seen 10 m off, 100 m off now";
		ecs::setPosition(conditionWorld, walkedOff, fromLanding(29.0F, 0.0F));
		const QueryResult inside = run("near");
		ASSERT_EQ(inside.outcome, QueryOutcome::Found);
		EXPECT_NEAR(inside.target()->distance, 29.0F, ecs::test::kPlaceRoundingMeters) << "measured to where she is";
	}

	// mood_source: how much of what the creature feels is about a human candidate, and which way, so a snipe's query
	// leans toward whoever put it in its mood and a kind act's toward whoever lifted it.
	TEST_F(QueriesTest, MoodSourceWeighsTheHumanAHeldThoughtIsAbout) {
		load(R"(<query id="who_to_snipe_at"><from kind="colonist"/><weigh fact="distance" by="-1"/><weigh fact="mood_source" by="-20"/></query>)");
		world.now = 105.0;
		world.recentSightingGameMinutes = 30.0;
		const ecs::EntityID nearer = humanSeenAt({1.0F, 0.0F}, 100.0);
		const ecs::EntityID farther = humanSeenAt({3.0F, 0.0F}, 100.0);
		const ecs::EntityID self = conditionWorld.createEntity();
		QueryRequest		asked = request("who_to_snipe_at");
		asked.creature = self;
		EXPECT_EQ(pickOf(run(asked)).entity(), nearer) << "with no thoughts nobody is the source of anything";

		ecs::Thoughts& thoughts = conditionWorld.addComponent<ecs::Thoughts>(self);
		const auto	   hold = [&](ecs::ThoughtSubject subject, float amount, uint32_t count) {
			const ecs::ThoughtId id = thoughts.nextId++;
			thoughts.record.push_back({.id = id, .subject = subject, .moodEffect = ecs::MoodEffect::timed(amount, 24.0F), .count = count});
			thoughts.heldIds.push_back(id);
		};
		hold(ecs::ThoughtSubject::aboutColonist(farther), -5.0F, 2);
		hold(ecs::ThoughtSubject::aboutNothing(), -10.0F, 1);
		const QueryCandidate& source = pickOf(run(asked));
		EXPECT_EQ(source.entity(), farther) << "half of what it feels is about the farther one, and against him";
		EXPECT_NEAR(source.score, -3.0F + -20.0F * -0.5F, ecs::test::kPlaceRoundingMeters);

		thoughts.record.front().moodEffect->amount = 5.0F;
		EXPECT_EQ(pickOf(run(asked)).entity(), nearer) << "a lift reads the other way, so a snipe turns from him";
		thoughts.record.front().endedAt = 104.0;
		const QueryCandidate& ended = pickOf(run(asked));
		EXPECT_EQ(ended.entity(), nearer);
		EXPECT_NEAR(ended.score, -1.0F, ecs::test::kPlaceRoundingMeters) << "a thought no longer held counts for nothing";
	}

	// --- Counting and the definition facts ------------------------------------------------------------------------

	TEST_F(QueriesTest, CountOfCountsWhatSurvivesTheExclusions) {
		load(R"(<query id="free_water"><from capability="drinkable"/><exclude fact="held"/></query>)");
		for (int i = 0; i < 3; ++i) {
			remember({static_cast<float>(i) * 100.0F, 0.0F}, kWater, assets::CapabilityType::Drinkable);
		}
		// `held` reads the claims by the eater rule, so the count is asked with the creature's rungs.
		QueryRequest asked = request("free_water");
		asked.claims = readingAt(0, "ordinary_need");
		EXPECT_EQ(evaluator->count(asked, world).survivors, 3U);
		holdClaim(ecs::Claim::use(keyOf({100.0F, 0.0F}, kWater)), Holding::Work, "opportunistic_work");
		EXPECT_EQ(evaluator->count(asked, world).survivors, 2U);
	}

	// A harvestable's definition facts read its yield's definition; colony_stock reads the storage containers the colony knows,
	// and the cached definition terms are worked out again when the storage containers move.
	TEST_F(QueriesTest, DefinitionFactsReadTheYieldAndTheColonysStock) {
		load(R"(<query id="bush_quality"><from yields="Berry"/><weigh fact="distance" by="-1"/><weigh fact="quality" by="4"/></query>
			<query id="stocked"><from pile="edible"/><weigh fact="distance" by="-1"/><weigh fact="colony_stock" by="-1"/></query>)");
		remember({1.0F, 0.0F}, bush, assets::CapabilityType::Harvestable);
		EXPECT_NEAR(pickOf(run("bush_quality")).score, -1.0F + 4.0F * 0.5F, ecs::test::kPlaceRoundingMeters);

		remember({1.0F, 0.0F}, berry, assets::CapabilityType::Carryable);
		remember({3.0F, 0.0F}, stew, assets::CapabilityType::Carryable);
		EXPECT_EQ(pickOf(run("stocked")).item, berry);
		const std::vector<KnownStorageContainer> containers = {
			{.storageContainer = 50,
			 .key = ecs::test::numberedKey(500),
			 .position = fromLanding(9.0F, 0.0F),
			 .item = berry,
			 .quantity = 5}
		};
		world.storageContainers = containers;
		world.storageContainersStamp = 1;
		const QueryCandidate& stocked = pickOf(run("stocked"));
		EXPECT_EQ(stocked.item, stew) << "berries the colony holds five of score -6, stew at 3 m -3";
		EXPECT_NEAR(stocked.score, -3.0F, ecs::test::kPlaceRoundingMeters);
	}

	// A storage container with nowhere to stand (rotatable-placed-items 12) is no source, but what it holds is still the colony's stock.
	TEST_F(QueriesTest, AStorageContainerWithNowhereToStandIsNoSourceButItsStockCounts) {
		load(R"(<query id="berry_container"><from container="Berry"/><weigh fact="distance" by="-1"/></query>
			<query id="stocked"><from pile="edible"/><weigh fact="distance" by="-1"/><weigh fact="colony_stock" by="-1"/></query>)");
		const std::vector<KnownStorageContainer> containers = {
			{.storageContainer = 50,
			 .key = ecs::test::numberedKey(500),
			 .position = fromLanding(9.0F, 0.0F),
			 .item = berry,
			 .quantity = 5,
			 .nowhereToStand = true}
		};
		world.storageContainers = containers;
		world.storageContainersStamp = 1;
		EXPECT_EQ(run("berry_container").target(), nullptr) << "nobody is sent to it";
		remember({1.0F, 0.0F}, berry, assets::CapabilityType::Carryable);
		remember({3.0F, 0.0F}, stew, assets::CapabilityType::Carryable);
		const QueryCandidate& stocked = pickOf(run("stocked"));
		EXPECT_EQ(stocked.item, stew) << "its five berries still count against the nearer berry pile";
		EXPECT_NEAR(stocked.score, -3.0F, ecs::test::kPlaceRoundingMeters);
	}

	TEST_F(QueriesTest, BelowDestinationReadsTheStorageContainersPriorityAgainstTheGoals) {
		behaviorQuery = false;
		load(
			"",
			R"(<query id="pull"><from container="goal"/><exclude fact="below_destination" below="1"/><weigh fact="distance" by="-1"/></query>)"
		);
		const std::vector<KnownStorageContainer> containers = {
			{.storageContainer = 50,
			 .key = ecs::test::numberedKey(500),
			 .position = fromLanding(2.0F, 0.0F),
			 .item = berry,
			 .quantity = 4,
			 .priority = 2},
			{.storageContainer = 51,
			 .key = ecs::test::numberedKey(510),
			 .position = fromLanding(6.0F, 0.0F),
			 .item = berry,
			 .quantity = 4,
			 .priority = 0},
		};
		world.storageContainers = containers;
		QueryGoal	 goal{.goalId = 9, .destination = 60, .destinationPosition = fromLanding(20.0F, 0.0F), .item = berry, .destinationRank = 2};
		QueryRequest asked = request("pull");
		asked.goal = &goal;
		EXPECT_EQ(pickOf(run(asked)).entity(), 51U) << "only a storage container strictly below the destination's priority is pulled from";
		goal.destinationRank.reset();
		EXPECT_EQ(pickOf(run(asked)).entity(), 50U) << "a destination that is no storage container takes from the nearest, whatever its priority";
	}

	// A category's rule pulls nothing out of shared storage; one naming the item, at the same level but with
	// a maximum of its own, does. The crated one is passed over, so that there is a wait.
	TEST_F(QueriesTest, ADestinationsRuleComingToNameTheItemEndsTheWait) {
		behaviorQuery = false;
		load(
			"",
			R"(<query id="pull"><from container="goal"/><exclude fact="below_destination" below="1"/><weigh fact="distance" by="-1"/></query>)"
		);
		world.world = &conditionWorld;
		const ecs::EntityID crated = conditionWorld.createEntity();
		conditionWorld.addComponent<ecs::Owner>(crated, ecs::Owner{.colonist = kSelf});
		const ecs::EntityID source = conditionWorld.createEntity();
		const ecs::EntityID destination = conditionWorld.createEntity();
		const auto category = assets::AssetRegistry::Get().getDefinitionById(berry)->category;
		auto& rules = conditionWorld.addComponent<ecs::StorageConfiguration>(destination);
		rules.takeCategory(category);
		rules.setRule({.defName = "*", .category = category, .priority = ecs::StoragePriority::High});
		const std::vector<KnownStorageContainer> containers = {
			{.storageContainer = crated,
			 .key = ecs::test::numberedKey(400),
			 .position = fromLanding(1.0F, 0.0F),
			 .item = berry,
			 .quantity = 4,
			 .packaged = true},
			{.storageContainer = source,
			 .key = ecs::test::numberedKey(500),
			 .position = fromLanding(2.0F, 0.0F),
			 .item = berry,
			 .quantity = 4,
			 .priority = 0}
		};
		world.storageContainers = containers;
		const QueryGoal goal{
			.goalId = 9, .destination = destination, .destinationPosition = fromLanding(20.0F, 0.0F), .item = berry, .destinationRank = 2
		};
		QueryRequest asked = request("pull");
		asked.goal = &goal;
		EXPECT_EQ(run(asked).target(), nullptr);
		ASSERT_TRUE(run(asked).fromWait);
		rules.setRule({.defName = "Berry", .category = category, .priority = ecs::StoragePriority::High, .maxAmount = 40});
		const QueryResult named = run(asked);
		EXPECT_FALSE(named.fromWait);
		EXPECT_EQ(pickOf(named).entity(), source);
	}

} // namespace queries::test
