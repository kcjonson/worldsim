// The colonist AI's need and idle decisions, the paths 2026-12-14-behavior-data-migration.md moves to data. Headless, as
// AIDecision.bench.cpp's are: no nav system, so every remembered source counts as reachable and no route is asked
// for. The shipped chains are wired, as GameScene wires them, with an ActionSystem the chains start through (never
// updated, so nothing acts and no loose pile is in its index: a remembered pile has no live count). The routed half
// of a need decision is BM_NeedDecisionRouted's (NavigationSystem.bench.cpp). Development builds include the claim
// index validator the update runs. Every timed update also includes the suspended-work refresh, the claim index
// rebuild, and the whole decision trace. Logging is silenced for each bench's run (QuietLogs): every category at
// Warning, so no Info line is printed in the timed update, though a log call still formats its message. Each
// scenario builds its own World and clears the goal registry, so scenarios are independent of each other and of
// --benchmark_filter.
//
// BM_NeedDecision: range(0) Humans, hungry (40, under the seek threshold and not urgent; every other need met, so
// only Hunger's chain asks its query), each remembering the same full memory within 100 m of the colony: 8,500 berry
// bushes and 1,000 loose piles of berries (9,500 edible sources), and 500 water points. Memory holds 10,000 world
// entities (Memory::kMaxWorldEntities). No goal exists, so the decision is the needs path and the idle options.
// After an untimed first decision, every timed update re-decides every colonist (as the work decision benches do). range(1)
// picks the path:
// - 0, kept: he is heading for a bush for Hunger, so the food query asks only that one first, takes it alone, and
//   the decision keeps his task. The run fails if a task's instance changed, or (development builds) if the update's
//   need-source visits are not one per colonist.
// - 1, fresh: his task is cleared before each update (untimed), the state ActionSystem leaves when an action
//   completes, so the food query walks its nearest sources from scratch and he takes a new task, which adds building
//   its reason string and recording its claims. The run fails if a task's instance did not change, or (development
//   builds) if the visits are fewer than kNearestOfCount for each colonist.
// Either fails if a colonist did not decide, is not running the chain he ran at the first decision, or has no
// source.
//
// BM_IdleDecision: range(0) Humans with every need met and nothing to do, each remembering range(1) world entities:
// trees no goal wants and a tenth as many water points. No need seeks, so no need's query is asked; the gather-food
// idle row asks its query of food bushes, of which none is remembered. After a first decision every colonist
// strolls (`human/stroll`), and a wander that is walking decides every half second of play (shouldReEvaluate), so each is
// asked to decide before every timed update: the run fails if a timed update left one undecided or one stopped wandering. Nothing moves him, so each
// decision keeps the wander's point and draws none. The wander is offered headless only because an idle row walking
// to a drawn place is withheld only where a nav system has no mesh, and a world with no nav system has none; the
// bench depends on it.
//
// BM_EpisodeRoll: range(0) Humans at mood 0 with every need met, the shipped library with two low-mood behaviors of
// the bench's own added to the human (a copy of the config and the human's folder in a temporary root): one acting
// where he stands, one walking to a place its weighted query draws around him. The episode tuning is the shipped one
// with the roll's chance at 1, and each behavior's cooldown shorter than the hour between looks, so every look hits. Every timed update asks each colonist to decide.
// range(1) picks the path:
// - 0, between looks: the clock stands still, so the roll costs each colonist its one comparison of the clock.
// - 1, every update a look: the clock moves a game hour before each update, so each colonist's roll records his mood,
//   drifts his affinities, rolls, draws the walking behavior's target, picks, and holds the episode his decision then
//   offers on the low_mood rung.
// The run fails if a colonist never held an episode in the looking path, or held one in the other.
//
// Every bench reports the update's mean, p99, and worst time, its mean per colonist, and the options in the
// first colonist's decision trace after the last decision.

#include "AIDecisionSystem.h"
#include "ActionSystem.h"
#include "ChainWiring.test.h"
#include "ShippedPriorityConfig.test.h"

#include "TimeSystem.h"

#include "../ActionEntries.h"
#include "../ColonyMembership.h"
#include "../GoalTaskRegistry.h"
#include "../ShippedConfig.test.h"
#include "../World.h"
#include "../components/Action.h"
#include "../components/AgentRadius.h"
#include "../components/Appearance.h"
#include "../components/Colonist.h"
#include "../components/DecisionTrace.h"
#include "../components/Inventory.h"
#include "../components/LowMood.h"
#include "../components/Memory.h"
#include "../components/MemoryQueries.h"
#include "../components/Mood.h"
#include "../components/Movement.h"
#include "../components/Needs.h"
#include "../components/SourceReachMemo.h"
#include "../components/Task.h"
#include "../components/Transform.h"

#include <ecs/EntityPosition.h>
#include <assets/AssetRegistry.h>
#include <assets/MoodConfig.h>
#include <assets/RecipeRegistry.h>
#include <assets/ShippedEntries.test.h>
#include <test-support/TempFolder.h>
#include <cedar/utils/Log.h>

#include <benchmark/benchmark.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <optional>
#include <string>
#include <vector>
#include <ecs/TestPlanetClock.test.h>
#include <ecs/LandingPoints.test.h>
#include <ticks/Tick.h>

using ecs::test::fromLanding;
using ecs::test::kLanding;

namespace {

	using Clock = std::chrono::steady_clock;

	// Every log category at Warning for a bench's run, the levels before it put back after. Initialized
	// first, so the levels don't depend on whether another bench initialized the logger.
	class QuietLogs {
	  public:
		QuietLogs() {
			cedar::Logger::initialize();
			for (std::size_t category = 0; category < saved.size(); ++category) {
				saved[category] = cedar::Logger::getLevel(static_cast<cedar::LogCategory>(category));
				cedar::Logger::setLevel(static_cast<cedar::LogCategory>(category), cedar::LogLevel::Warning);
			}
		}
		~QuietLogs() {
			for (std::size_t category = 0; category < saved.size(); ++category) {
				cedar::Logger::setLevel(static_cast<cedar::LogCategory>(category), saved[category]);
			}
		}
		QuietLogs(const QuietLogs&) = delete;
		QuietLogs& operator=(const QuietLogs&) = delete;

	  private:
		std::array<cedar::LogLevel, static_cast<std::size_t>(cedar::LogCategory::Count)> saved{};
	};

#ifdef DEVELOPMENT_BUILD
	// Reads AIDecisionSystem's private needSourceVisits without editing its class: a member pointer named
	// in an explicit instantiation's template arguments is exempt from access checking
	// ([temp.spec.general]), as AIDecision.bench.cpp's Expose.
	struct NeedVisits {
		static inline std::uint64_t (*read)(const ecs::AIDecisionSystem&) = nullptr;
	};
	template <auto Member>
	struct ExposeNeedVisits {
		static std::uint64_t	 read(const ecs::AIDecisionSystem& decisions) { return decisions.*Member; }
		static inline const bool registered = (NeedVisits::read = &read, true);
	};
	template struct ExposeNeedVisits<&ecs::AIDecisionSystem::needSourceVisits>;
#endif

	constexpr float kTickSeconds = ticks::kSeconds;
	constexpr int	kWarmup = 3;
	constexpr int	kDecisions = 200;

	constexpr const char* kBerryDef = "BenchNeed_Berry";
	constexpr const char* kBushDef = "BenchNeed_BerryBush";
	constexpr const char* kWaterDef = "BenchNeed_Water";
	constexpr const char* kWoodDef = "BenchIdle_Wood";
	constexpr const char* kTreeDef = "BenchIdle_Tree";

	std::uint32_t hashU32(std::uint32_t value) {
		value ^= value >> 16U;
		value *= 0x7feb352dU;
		value ^= value >> 15U;
		value *= 0x846ca68bU;
		value ^= value >> 16U;
		return value;
	}

	double atPercentile(std::vector<double> values, double percentile) {
		if (values.empty()) {
			return 0.0;
		}
		std::sort(values.begin(), values.end());
		return values[std::min(values.size() - 1, static_cast<std::size_t>(percentile * static_cast<double>(values.size())))];
	}

	double meanOf(const std::vector<double>& values) {
		double sum = 0.0;
		for (const double value : values) {
			sum += value;
		}
		return values.empty() ? 0.0 : sum / static_cast<double>(values.size());
	}

	// The defs both benches remember, registered once.
	void registerDefs() {
		static const bool registered = [] {
			auto& registry = assets::AssetRegistry::Get();

			assets::AssetDefinition berry;
			berry.defName = kBerryDef;
			berry.label = kBerryDef;
			berry.category = assets::ItemCategory::Food;
			berry.capabilities.carryable = assets::CarryableCapability{1};
			berry.itemProperties = assets::ItemProperties{};
			berry.itemProperties->stackSize = 20;
			berry.itemProperties->massKg = 0.05F;
			berry.itemProperties->edible = assets::EdibleCapability{0.3F, 50.0F, true};
			registry.registerTestDefinition(std::move(berry));

			assets::AssetDefinition bush;
			bush.defName = kBushDef;
			bush.label = kBushDef;
			bush.capabilities.harvestable = assets::HarvestableCapability{};
			bush.capabilities.harvestable->yieldDefName = kBerryDef;
			bush.capabilities.harvestable->destructive = false;
			bush.capabilities.harvestable->regrowthTime = 36000.0F;
			registry.registerTestDefinition(std::move(bush));

			assets::AssetDefinition water;
			water.defName = kWaterDef;
			water.label = kWaterDef;
			water.capabilities.drinkable = assets::DrinkableCapability{};
			registry.registerTestDefinition(std::move(water));

			assets::AssetDefinition wood;
			wood.defName = kWoodDef;
			wood.label = kWoodDef;
			wood.handsRequired = 2;
			wood.category = assets::ItemCategory::RawMaterial;
			wood.capabilities.carryable = assets::CarryableCapability{1};
			wood.itemProperties = assets::ItemProperties{};
			wood.itemProperties->stackSize = 40;
			wood.itemProperties->massKg = 2.5F;
			registry.registerTestDefinition(std::move(wood));

			assets::AssetDefinition tree;
			tree.defName = kTreeDef;
			tree.label = kTreeDef;
			tree.capabilities.harvestable = assets::HarvestableCapability{};
			tree.capabilities.harvestable->yieldDefName = kWoodDef;
			registry.registerTestDefinition(std::move(tree));
			return true;
		}();
		(void)registered;
	}

	// Remembers `count` of `defName` at random points within 100 m of the origin, each in its own memory
	// cell (Memory keys a world entity by its decimeter cell and def). False if one could not be placed.
	bool rememberAround(ecs::Memory& memory, const char* defName, int count, std::uint32_t seed) {
		const auto&	   registry = assets::AssetRegistry::Get();
		const uint32_t defId = registry.getDefNameId(defName);
		const uint16_t mask = registry.getCapabilityMask(defId);
		const auto	   unit = [&seed] {
			seed = hashU32(seed + 0x9e3779b9U);
			return static_cast<float>(seed & 0xFFFFFFU) / static_cast<float>(0xFFFFFFU);
		};
		int placed = 0;
		for (int draws = 0; placed < count && draws < 2 * count; ++draws) {
			const glm::vec2 at{(unit() - 0.5F) * 200.0F, (unit() - 0.5F) * 200.0F};
			placed += memory.rememberWorldEntity(kLanding + at, defId, mask) ? 1 : 0;
		}
		return placed == count;
	}

	// The shipped chains resolved once, kept for every scenario's world.
	ecs::testing::WiredChains& shippedChains() {
		static ecs::testing::WiredChains chains = ecs::testing::WiredChains::of(
			ecs::testing::shippedEntries(), ecs::testing::shippedActions(), &ecs::testing::shippedThoughtTypes(), ecs::testing::shippedVocabulary()
		);
		return chains;
	}

	// An AIDecisionSystem and the ActionSystem the chains start through in `world`, with the shipped chains wired; null
	// when they do not resolve.
	ecs::AIDecisionSystem* wiredDecisions(ecs::World& world) {
		ecs::AIDecisionSystem& decisions = world.registerSystem<ecs::AIDecisionSystem>(assets::AssetRegistry::Get(), assets::RecipeRegistry::Get());
		world.registerSystem<ecs::TimeSystem>(ecs::testPlanetClock());
		world.registerSystem<ecs::ActionSystem>(ecs::testing::shippedActions());
		if (!shippedChains().errors.empty()) {
			return nullptr;
		}
		ecs::testing::wireChains(world, ecs::testing::shippedEntries(), shippedChains());
		return &decisions;
	}

	// A Human at `home` with the shipped needs, all met, and `memory`.
	ecs::EntityID addColonist(ecs::World& world, glm::vec2 home, const ecs::Memory& memory) {
		const ecs::EntityID colonist = world.createEntity();
		ecs::setPosition(world, colonist, kLanding + home);
		world.addComponent<ecs::Velocity>(colonist, ecs::Velocity{{0.0F, 0.0F}});
		world.addComponent<ecs::MovementTarget>(colonist, ecs::MovementTarget{fromLanding(0.0F, 0.0F), 2.0F, false});
		world.addComponent<ecs::NeedsComponent>(colonist, ecs::testing::shippedNeeds());
		world.addComponent<ecs::Memory>(colonist, memory);
		world.addComponent<ecs::Inventory>(colonist, ecs::Inventory::createForColonist());
		world.addComponent<ecs::Task>(colonist, ecs::Task{});
		world.addComponent<ecs::Action>(colonist, ecs::Action{});
		world.addComponent<ecs::Appearance>(colonist, ecs::Appearance{"Human"});
		world.addComponent<ecs::DecisionTrace>(colonist, ecs::DecisionTrace{});
		world.addComponent<ecs::SourceReachMemo>(colonist, ecs::SourceReachMemo{});
		world.addComponent<ecs::Colonist>(colonist, ecs::Colonist{"Bencher"});
		ecs::joinColony(world, colonist);
		world.addComponent<ecs::AgentRadius>(colonist, ecs::AgentRadius{0.3F, 1.0F});
		return colonist;
	}

	struct UpdateTimes {
		std::vector<double> microseconds;
		bool				allDecided = true;
	};

	// kWarmup and then kDecisions updates, each timed; `prepare` runs before each, `decided` after it.
	template <typename Prepare, typename Decided>
	UpdateTimes timeUpdates(ecs::World& world, ecs::AIDecisionSystem& decisions, Prepare&& prepare, Decided&& decided) {
		UpdateTimes times;
		times.microseconds.reserve(kDecisions);
		for (int index = 0; index < kWarmup + kDecisions && times.allDecided; ++index) {
			prepare();
			const Clock::time_point start = Clock::now();
			world.updateOnly(decisions, kTickSeconds);
			const double elapsed = std::chrono::duration<double, std::micro>(Clock::now() - start).count();
			times.allDecided = decided();
			if (index >= kWarmup) {
				times.microseconds.push_back(elapsed);
			}
		}
		return times;
	}

	void report(benchmark::State& state, const UpdateTimes& times, int colonistCount, const ecs::DecisionTrace& firstTrace) {
		state.counters["colonists"] = colonistCount;
		state.counters["updateMeanUs"] = meanOf(times.microseconds);
		state.counters["updateP99Us"] = atPercentile(times.microseconds, 0.99);
		state.counters["updateMaxUs"] = atPercentile(times.microseconds, 1.0);
		state.counters["perColonistMeanUs"] = meanOf(times.microseconds) / static_cast<double>(colonistCount);
		state.counters["options"] = static_cast<double>(firstTrace.options.size());
	}

	void BM_NeedDecision(benchmark::State& state) {
		constexpr int	kBushes = 8500;
		constexpr int	kPiles = 1000;
		constexpr int	kWaters = 500;
		const int		colonistCount = static_cast<int>(state.range(0));
		const bool		freshPick = state.range(1) == 1;
		const QuietLogs quiet;
		registerDefs();
		if (!ecs::loadShippedPriorityConfig()) {
			state.SkipWithError("priority-tuning.xml did not load");
			return;
		}

		ecs::Memory remembered;
		if (!rememberAround(remembered, kBushDef, kBushes, 41) || !rememberAround(remembered, kBerryDef, kPiles, 43) ||
			!rememberAround(remembered, kWaterDef, kWaters, 47)) {
			state.SkipWithError("could not place every source in its own memory cell");
			return;
		}

		for (auto _ : state) {
			ecs::GoalTaskRegistry::Get().clear();
			ecs::World			   world;
			ecs::AIDecisionSystem* wired = wiredDecisions(world);
			if (wired == nullptr) {
				state.SkipWithError("the shipped chains did not resolve");
				break;
			}
			ecs::AIDecisionSystem&	   decisions = *wired;
			std::vector<ecs::EntityID> colonists;
			std::vector<glm::vec2>	   homes;
			for (int index = 0; index < colonistCount; ++index) {
				const glm::vec2		home{static_cast<float>(index) * 2.0F, 0.0F};
				const ecs::EntityID colonist = addColonist(world, home, remembered);
				auto&				needs = *world.getComponent<ecs::NeedsComponent>(colonist);
				needs.get("hunger").value = 40.0F;
				colonists.push_back(colonist);
				homes.push_back(home);
			}
			world.updateOnly(decisions, kTickSeconds);

			// Each colonist's task instance and the chain it runs after the last update: kept is the same instance,
			// fresh a new one running the same chain.
			const auto chainOf = [](const ecs::Task& task) {
				return task.chain.active() ? task.chain.frames[0].chain.index : UINT32_MAX;
			};
			const uint32_t			   eatAMeal = ecs::testing::shippedEntries().findChain("human/eat_a_meal").index;
			std::vector<std::uint64_t> instances;
			std::vector<uint32_t>	   served;
			for (const ecs::EntityID colonist : colonists) {
				const ecs::Task& task = *world.getComponent<ecs::Task>(colonist);
				instances.push_back(task.instanceId);
				served.push_back(chainOf(task));
			}
			std::vector<double> needVisits;
			std::uint64_t		visitsBefore = 0;
			const UpdateTimes	times = timeUpdates(
				  world, decisions,
				  [&] {
					  for (std::size_t index = 0; index < colonists.size(); ++index) {
						  ecs::setPosition(world, colonists[index], kLanding + homes[index]);
						  ecs::Task& task = *world.getComponent<ecs::Task>(colonists[index]);
						  if (freshPick) {
							  task.clear();
						  }
						  ecs::requestDecision(task);
					  }
#ifdef DEVELOPMENT_BUILD
					visitsBefore = NeedVisits::read(decisions);
#endif
				},
				[&] {
					bool pathHeld = true;
					for (std::size_t index = 0; index < colonists.size(); ++index) {
						const ecs::Task& task = *world.getComponent<ecs::Task>(colonists[index]);
						const bool		 newPick = task.instanceId != 0 && task.instanceId != instances[index];
						const bool		 onThePath = freshPick ? newPick : task.instanceId == instances[index];
						pathHeld = pathHeld && onThePath && chainOf(task) == served[index] &&
								   !std::holds_alternative<std::monostate>(task.chain.stepTarget.identity) &&
								   task.timeSinceEvaluation <= 1.0F;
						instances[index] = task.instanceId;
					}
#ifdef DEVELOPMENT_BUILD
					// Kept: each colonist fetches food and asks only about the bush he heads for. Fresh: the food query
					// walks at least its nearest kNearestOfCount (more, past bushes other colonists hold).
					const std::uint64_t visits = NeedVisits::read(decisions) - visitsBefore;
					const auto			walk = static_cast<std::uint64_t>(ecs::kNearestOfCount);
					const auto			deciders = static_cast<std::uint64_t>(colonists.size());
					const bool allHunger = std::all_of(served.begin(), served.end(), [eatAMeal](uint32_t chain) { return chain == eatAMeal; });
					pathHeld = pathHeld && (freshPick ? visits >= deciders * walk : allHunger && visits == deciders);
					needVisits.push_back(static_cast<double>(visits));
#endif
					return pathHeld;
				}
			);
			if (!times.allDecided) {
				state.SkipWithError(
					freshPick ? "an update did not make every colonist a new pick serving a need"
							  : "an update did not keep every colonist's task serving a need"
				);
				break;
			}
			report(state, times, colonistCount, *world.getComponent<ecs::DecisionTrace>(colonists.front()));
			state.counters["freshPick"] = freshPick ? 1.0 : 0.0;
			state.counters["needVisitsMin"] = needVisits.empty() ? 0.0 : *std::min_element(needVisits.begin(), needVisits.end());
			state.counters["needVisitsMax"] = needVisits.empty() ? 0.0 : *std::max_element(needVisits.begin(), needVisits.end());
			std::size_t hungerServed = 0;
			for (const uint32_t chain : served) {
				hungerServed += chain == eatAMeal ? 1 : 0;
			}
			state.counters["servingHunger"] = static_cast<double>(hungerServed);
			state.counters["edibleSources"] = kBushes + kPiles;
			state.counters["waterSources"] = kWaters;
		}
		ecs::GoalTaskRegistry::Get().clear();
	}

	void BM_IdleDecision(benchmark::State& state) {
		const int		colonistCount = static_cast<int>(state.range(0));
		const int		remembered = static_cast<int>(state.range(1));
		const int		waters = remembered / 10;
		const QuietLogs quiet;
		registerDefs();
		if (!ecs::loadShippedPriorityConfig()) {
			state.SkipWithError("priority-tuning.xml did not load");
			return;
		}

		ecs::Memory memory;
		if (!rememberAround(memory, kTreeDef, remembered - waters, 53) || !rememberAround(memory, kWaterDef, waters, 59)) {
			state.SkipWithError("could not place every entity in its own memory cell");
			return;
		}

		for (auto _ : state) {
			ecs::GoalTaskRegistry::Get().clear();
			ecs::World			   world;
			ecs::AIDecisionSystem* wired = wiredDecisions(world);
			if (wired == nullptr) {
				state.SkipWithError("the shipped chains did not resolve");
				break;
			}
			ecs::AIDecisionSystem&	   decisions = *wired;
			std::vector<ecs::EntityID> colonists;
			for (int index = 0; index < colonistCount; ++index) {
				colonists.push_back(addColonist(world, {static_cast<float>(index) * 2.0F, 0.0F}, memory));
			}
			world.updateOnly(decisions, kTickSeconds);

			const UpdateTimes times = timeUpdates(
				world, decisions,
				[&] {
					for (const ecs::EntityID colonist : colonists) {
						ecs::requestDecision(*world.getComponent<ecs::Task>(colonist));
					}
				},
				[&] {
					return std::all_of(colonists.begin(), colonists.end(), [&](ecs::EntityID colonist) {
						const ecs::Task& task = *world.getComponent<ecs::Task>(colonist);
						return task.timeSinceEvaluation == 0.0F && ecs::testing::isRunning(ecs::testing::shippedEntries(), task, "human/stroll");
					});
				}
			);
			if (!times.allDecided) {
				state.SkipWithError("an update left a colonist undecided or not wandering");
				break;
			}
			report(state, times, colonistCount, *world.getComponent<ecs::DecisionTrace>(colonists.front()));
			state.counters["remembered"] = remembered;
			state.counters["waters"] = waters;
		}
		ecs::GoalTaskRegistry::Get().clear();
	}

	std::string readFile(const std::filesystem::path& path) {
		std::ifstream in(path);
		return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
	}

	// The text of `path`, with `from` replaced by `to`; false when `from` is not in it.
	bool replaceInFile(const std::filesystem::path& path, const std::string& from, const std::string& to) {
		std::string		  text = readFile(path);
		const std::size_t at   = text.find(from);
		if (at == std::string::npos) {
			return false;
		}
		text.replace(at, from.size(), to);
		std::ofstream(path) << text;
		return true;
	}

	// `inside` written just inside the first `<creature` element of `path`, whatever its attributes; false when it has none.
	bool addInsideCreature(const std::filesystem::path& path, const std::string& inside) {
		std::string		  text	= readFile(path);
		const std::size_t open	= text.find("<creature ");
		const std::size_t close = open == std::string::npos ? std::string::npos : text.find('>', open);
		if (close == std::string::npos) {
			return false;
		}
		text.insert(close + 1, inside);
		std::ofstream(path) << text;
		return true;
	}

	struct EpisodeLibrary {
		std::optional<assets::EntryLibrary> library;
		std::string							error;
	};

	// The shipped library with BM_EpisodeRoll's two low-mood behaviors added to the human, under `root`, and the episode
	// tuning that hits at every look loaded; without a library, `error` says what failed.
	EpisodeLibrary episodeLibrary(const std::filesystem::path& root) {
		const std::filesystem::path repo = test_support::repoRoot() / "assets";
		std::filesystem::copy(repo / "config", root / "config", std::filesystem::copy_options::recursive);
		std::filesystem::copy(repo / "world" / "creatures" / "Human", root / "Human", std::filesystem::copy_options::recursive);
		std::filesystem::create_directories(root / "config" / "behaviors" / "bench");
		std::ofstream(root / "config" / "behaviors" / "bench" / "brood.xml") << R"(<behavior id="brood" label="Brooding">
  <lowMood announce="idle_musing" toast="none" tendency="Broods" card="Brooding" rampStart="100" rampFull="0" base="10" cooldownHours="0.5"><effect chain="brood_here"/><ends after="task"/><relief amount="none"/></lowMood>
  <chain id="brood_here"><need id="recreation" change="1"/></chain>
</behavior>)";
		std::ofstream(root / "config" / "behaviors" / "bench" / "walk_off.xml") << R"(<behavior id="walk_off" label="Walking off">
  <lowMood announce="idle_musing" toast="none" tendency="Walks off" card="Walking off" rampStart="100" rampFull="0" base="10" cooldownHours="0.5"><target query="away"/><effect chain="walk_away"/><ends after="task"/><relief amount="none"/></lowMood>
  <chain id="walk_away"><go to="target"/></chain>
  <query id="away" pick="weighted"><from place="around" minRadius="4" radius="12" count="8"/><exclude fact="distance" above="12"/></query>
</behavior>)";
		if (!addInsideCreature(root / "Human" / "Human.xml", R"(<behavior id="bench/brood"/><behavior id="bench/walk_off"/>)")) {
			return {.error = "Human.xml has no <creature> element"};
		}
		if (!replaceInFile(root / "Human" / "mood.xml", R"(maxChance="0.3")", R"(maxChance="1")")) {
			return {.error = "mood.xml has no maxChance=\"0.3\" to raise"};
		}
		if (!assets::MoodConfig::Get().loadFromFile(root / "Human", "mood.xml")) {
			return {.error = "mood.xml did not load"};
		}
		assets::testing::ShippedEntrySources shipped = assets::testing::shippedEntrySources(assets::PriorityConfig::Get().rungs());
		shipped.sources.configRoot = root / "config";
		for (assets::CreatureConfigFiles& creature : shipped.sources.creatures) {
			if (creature.folder.filename() == "Human") {
				creature = assets::creatureConfigFiles(root / "Human");
			}
		}
		assets::EntryLoad load = assets::loadEntries(shipped.sources);
		if (!load.errors.empty()) {
			return {.error = load.errors.front()};
		}
		return {.library = std::move(load.library)};
	}

	void BM_EpisodeRoll(benchmark::State& state) {
		const int		colonistCount = static_cast<int>(state.range(0));
		const bool		looking = state.range(1) == 1;
		const QuietLogs quiet;
		registerDefs();
		if (!ecs::loadShippedPriorityConfig()) {
			state.SkipWithError("priority-tuning.xml did not load");
			return;
		}
		const test_support::TempFolder		 temporary("bench-episode-roll");
		const EpisodeLibrary				 episodes = episodeLibrary(temporary.path());
		if (!episodes.library.has_value()) {
			state.SkipWithError("the bench's episode library did not load: " + episodes.error);
			return;
		}
		const std::optional<assets::EntryLibrary>& library = episodes.library;
		ecs::ActionEntriesLoad actions = ecs::resolveActionEntries(*library);
		ecs::testing::WiredChains wired = ecs::testing::WiredChains::of(*library, actions.actions, &ecs::testing::shippedThoughtTypes(), ecs::testing::shippedVocabulary());
		if (!actions.errors.empty() || !wired.errors.empty()) {
			state.SkipWithError("the bench's episode library did not resolve");
			return;
		}

		for (auto _ : state) {
			ecs::GoalTaskRegistry::Get().clear();
			ecs::World			   world;
			ecs::TimeSystem&	   time = world.registerSystem<ecs::TimeSystem>(ecs::testPlanetClock());
			ecs::AIDecisionSystem& decisions = world.registerSystem<ecs::AIDecisionSystem>(assets::AssetRegistry::Get(), assets::RecipeRegistry::Get());
			world.registerSystem<ecs::ActionSystem>(actions.actions);
			ecs::testing::wireChains(world, *library, wired);
			std::vector<ecs::EntityID> colonists;
			const ecs::Memory		   nothing;
			for (int index = 0; index < colonistCount; ++index) {
				const ecs::EntityID colonist = addColonist(world, {static_cast<float>(index) * 30.0F, 0.0F}, nothing);
				world.addComponent<ecs::Mood>(colonist, ecs::Mood{.value = 0.0F});
				colonists.push_back(colonist);
			}
			world.updateOnly(decisions, kTickSeconds);

			const UpdateTimes times = timeUpdates(
				world, decisions,
				[&] {
					if (looking) {
						time.skipTime(ecs::kSimulationSecondsPerGameHour);
					}
					for (const ecs::EntityID colonist : colonists) {
						ecs::requestDecision(*world.getComponent<ecs::Task>(colonist));
					}
				},
				[] { return true; }
			);
			const bool rolled = std::all_of(colonists.begin(), colonists.end(), [&](ecs::EntityID colonist) {
				const auto* tendencies = world.getComponent<ecs::MoodTendencies>(colonist);
				return tendencies != nullptr && tendencies->lastPicked.valid();
			});
			const bool rolledNone = std::none_of(colonists.begin(), colonists.end(), [&](ecs::EntityID colonist) {
				const auto* tendencies = world.getComponent<ecs::MoodTendencies>(colonist);
				return tendencies == nullptr || tendencies->lastPicked.valid();
			});
			if (looking ? !rolled : !rolledNone) {
				state.SkipWithError(looking ? "a colonist never held an episode though every look hits" : "a colonist rolled with the clock standing still");
				break;
			}
			report(state, times, colonistCount, *world.getComponent<ecs::DecisionTrace>(colonists.front()));
			state.counters["looking"] = looking ? 1.0 : 0.0;
		}
		ecs::GoalTaskRegistry::Get().clear();
		assets::MoodConfig::Get().clear();
	}

} // namespace

BENCHMARK(BM_NeedDecision)->ArgsProduct({{1, 8}, {0, 1}})->Iterations(1)->Unit(benchmark::kMillisecond);
BENCHMARK(BM_IdleDecision)->ArgsProduct({{1, 8}, {1000, 10000}})->Iterations(1)->Unit(benchmark::kMillisecond);
BENCHMARK(BM_EpisodeRoll)->ArgsProduct({{1, 8}, {0, 1}})->Iterations(1)->Unit(benchmark::kMillisecond);
