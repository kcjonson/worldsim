#include "SimulationChecksum.h"

#include "ActionEntries.h"
#include "EntityPosition.h"
#include "FieldSeed.test.h"
#include "GoalTaskRegistry.h"
#include "LandingPoints.test.h"
#include "ShippedConfig.test.h"
#include "TestClimate.test.h"
#include "TestPlanetClock.test.h"
#include "WorkPriorities.h"
#include "World.h"
#include "components/Action.h"
#include "components/Attributes.h"
#include "components/ClothesChange.h"
#include "components/DecisionTrace.h"
#include "components/Inventory.h"
#include "components/Knowledge.h"
#include "components/LowMood.h"
#include "components/Memory.h"
#include "components/MinimumsBeingMet.h"
#include "components/Mood.h"
#include "components/Movement.h"
#include "components/NavPath.h"
#include "components/Needs.h"
#include "components/Posture.h"
#include "components/ResourceStack.h"
#include "components/Skills.h"
#include "components/SourceReachMemo.h"
#include "components/StorageConfiguration.h"
#include "components/StructureBlueprint.h"
#include "components/Task.h"
#include "components/Thoughts.h"
#include "components/Traits.h"
#include "components/WorkHistory.h"
#include "components/WorkQueue.h"
#include "systems/ActionSystem.h"
#include "systems/CropSystem.h"
#include "systems/StripSystem.h"
#include "systems/TimeSystem.h"
#include "systems/WeatherSystem.h"

#include <construction/ConstructionPoints.test.h>
#include <construction/ConstructionWorld.h>
#include <fields/FieldStore.h>
#include <fields/WorkedGround.h>
#include <fields/FieldTestSupport.h>

#include <gtest/gtest.h>

#include <array>
#include <functional>
#include <iterator>
#include <span>
#include <string>
#include <utility>
#include <vector>

namespace ecs {
	namespace {

		using test::pointFromLanding;

		constexpr std::array<glm::vec2, 3> kPlaces{{{1.0F, 2.0F}, {-30.0F, 4.0F}, {250.0F, -90.0F}}};

		class SimulationChecksumTest : public ::testing::Test {
		  protected:
			void SetUp() override { GoalTaskRegistry::Get().clear(); }
			void TearDown() override { GoalTaskRegistry::Get().clear(); }

			/// Three movers and a floor, their components added in the order `filled` names them.
			void build(World& world, const std::array<std::size_t, 3>& filled) {
				world.registerSystem<TimeSystem>(testPlanetClock());
				world.registerSystem<ActionSystem>(actions);
				world.registerSystem<StripSystem>();
				world.registerSystem<CropSystem>();
				std::array<EntityID, 3> movers{};
				for (EntityID& mover : movers) {
					mover = world.createEntity();
				}
				for (const std::size_t index : filled) {
					const EntityID mover = movers[index];
					setPosition(world, mover, pointFromLanding(kPlaces[index]));
					world.addComponent<MovementTarget>(mover, MovementTarget{pointFromLanding({5.0F, 5.0F}), 2.0F, true});
					world.addComponent<NeedsComponent>(mover, testing::shippedNeeds());
					world.addComponent<Inventory>(mover, Inventory::createForColonist());
					world.addComponent<Task>(mover, Task{});
					Memory& memory = world.addComponent<Memory>(mover, Memory{.owner = mover});
					for (const std::size_t place : filled) {
						memory.rememberWorldEntity(pointFromLanding(kPlaces[place]), 3, 1);
						memory.rememberSegment(place + 1);
					}
					for (const glm::vec2 place : kPlaces) { // seen again, all in one order: which was seen last matters
						memory.rememberWorldEntity(pointFromLanding(place), 3, 1);
					}
				}
			}

			ActionEntries actions;
		};

		TEST_F(SimulationChecksumTest, StorageOrderIsNothingToIt) {
			World one;
			World other;
			build(one, {0, 1, 2});
			build(other, {2, 0, 1});
			EXPECT_TRUE(checksumOf(one, nullptr, nullptr, nullptr).partsUnlike(checksumOf(other, nullptr, nullptr, nullptr)).empty());
		}

		// Without it two games that count seed at different updates, or have counted other amounts, read as one.
		TEST_F(SimulationChecksumTest, TheSeedLastCountedIsPartOfIt) {
			World				 world;
			fields::FieldStore	 store(fields::test::kRules);
			fields::WorkedGround worked;
			const auto			 added = store.add(construction::test::landingFrame(), {{0, 0}, {4000, 0}, {4000, 4000}, {0, 4000}}, 0);
			ASSERT_EQ(added.refusal, "");
			ASSERT_EQ(store.setCrop(added.id, test::defineCrop()), "");
			store.setEntity(added.id, world.createEntity());
			const EntityID container = test::seedStoreAt(world, pointFromLanding({0.0F, -5.0F}), 5);
			auto&		   strips = world.registerSystem<StripSystem>();
			strips.setFields(&store, &worked);
			strips.setGroundTaken([](EntityID) { return std::span<const TileGround>(); });
			const auto after = [&](int updates) {
				for (int update = 0; update < updates; ++update) {
					strips.update(0.0F);
				}
				return checksumOf(world, nullptr, &store, &worked).of(ChecksumPart::Fields);
			};
			constexpr int kRound = StripSystem::SeedCount::kUpdatesBetweenCounts;
			const auto	  counted = after(2); // the second finds the container, and counts again for it
			EXPECT_NE(after(1), counted) << "nearer the next count";
			EXPECT_EQ(after(kRound - 1), counted);
			test::setSeedIn(world, container, 6);
			EXPECT_NE(after(kRound), counted);
			assets::AssetRegistry::Get().clearDefinitions();
		}

		// Without it two games read as one in which the next sower brings another amount of seed.
		TEST_F(SimulationChecksumTest, WhatAFieldIsOwedOfItsSeedIsPartOfIt) {
			const auto afterSowingWith = [](int units) {
				GoalTaskRegistry::Get().clear();
				World				 world;
				fields::FieldStore	 store(fields::test::kRules);
				fields::WorkedGround worked;
				const geometry::Ring ring{{0, 0}, {4000, 0}, {4000, 1000}, {0, 1000}};
				const auto			 added = store.add(construction::test::landingFrame(), ring, 0);
				EXPECT_EQ(added.refusal, "");
				EXPECT_EQ(store.setCrop(added.id, test::defineCrop()), "");
				const EntityID field = world.createEntity();
				store.setEntity(added.id, field);
				worked.join(fields::axesOf(*store.get(added.id)), {{ring, {}}});
				world.registerSystem<TimeSystem>(testPlanetClock());
				world.registerSystem<WeatherSystem>(test::planetAt(120, 0));
				world.registerSystem<CropSystem>().setFields(&store, &worked);
				const std::array<TileGround, 1> ground{{{.corners = construction::test::landingFrame().ring(ring), .known = true}}};
				auto&							strips = world.registerSystem<StripSystem>();
				strips.setFields(&store, &worked);
				strips.setGroundTaken([&ground](EntityID) { return std::span<const TileGround>(ground); });
				const auto run = [&strips] {
					for (int update = 0; update < 10; ++update) {
						strips.update(0.0F);
					}
				};
				run();
				const fields::StripKey key{.field = field, .work = fields::StripWork::Sow};
				const EntityID		   sower = world.createEntity();
				EXPECT_TRUE(world.addComponent<Task>(sower).claims.push(Claim::use(key)));
				EXPECT_TRUE(strips.beginStretch(sower, key, pointFromLanding({0.0F, 0.5F}), 5));
				for (int unit = 0; unit < units; ++unit) {
					strips.spendSeed(key);
				}
				EXPECT_TRUE(strips.moveOn(sower, key, 1.0e9));
				world.getComponent<Task>(sower)->claims.clear();
				run();
				EXPECT_TRUE(worked.stretches().empty());
				return checksumOf(world, nullptr, &store, &worked).of(ChecksumPart::Fields);
			};
			const auto owedOne = afterSowingWith(3);
			EXPECT_EQ(afterSowingWith(3), owedOne);
			EXPECT_NE(afterSowingWith(4), owedOne);
			assets::AssetRegistry::Get().clearDefinitions();
		}

		// Without it two games read as one that will give the next planting other ids, and so end them in another order.
		TEST_F(SimulationChecksumTest, APlantingThatCameAndWentIsPartOfIt) {
			assets::AssetDefinition plant;
			plant.defName = "Test_Crop";
			plant.cultivation.emplace().lossPerDay = 1.0F;
			assets::AssetRegistry::Get().registerTestDefinition(std::move(plant));
			World				 world;
			fields::FieldStore	 store(fields::test::kRules);
			fields::WorkedGround worked;
			world.registerSystem<TimeSystem>(testPlanetClock());
			auto& crops = world.registerSystem<CropSystem>();
			crops.setFields(&store, &worked);
			const geometry::Ring ring{{0, 0}, {4000, 0}, {4000, 4000}, {0, 4000}};
			ASSERT_EQ(store.add(construction::test::landingFrame(), ring, 0).refusal, "");
			ASSERT_EQ(store.setCrop(1, assets::AssetRegistry::Get().getDefNameId("Test_Crop")), "");
			const auto before = checksumOf(world, nullptr, &store, &worked);
			crops.setGrowth(crops.sow(*store.get(1), {{ring, {}}}), {.daysSinceRipe = 1000.0});
			crops.update(0.0F);
			EXPECT_TRUE(crops.plantings().all().empty());
			EXPECT_EQ(checksumOf(world, nullptr, &store, &worked).partsUnlike(before), std::vector{ChecksumPart::Fields});
			assets::AssetRegistry::Get().clearDefinitions();
		}

		TEST_F(SimulationChecksumTest, EachChangeShowsInItsOwnPart) {
			World world;
			build(world, {0, 1, 2});
			construction::ConstructionWorld construction;
			fields::FieldStore				store(fields::test::kRules);
			fields::WorkedGround			worked;
			const auto						till = [&worked](std::int32_t rowMillidegrees) {
				 worked.join(
					 {.frame = construction::test::landingFrame(), .origin = {}, .rowMillidegrees = rowMillidegrees},
					 {{{{0, 0}, {4000, 0}, {4000, 1000}, {0, 1000}}, {}}}
				 );
			};
			// The same ground each time, but for what it is used for.
			const auto						use = [&worked, &till](const fields::GroundUse& now) {
				 worked = {};
				 till(0);
				 const fields::RowAxes rows = worked.patches().front().rows;
				 const auto			   ground = worked.patches().front().ground;
				 worked.move(rows, ground, {.state = fields::GroundState::Tilled}, now);
			};
			EntityID						mover = kInvalidEntity;
			world.visitEach<Task>([&mover](EntityID entity, const Task& /*task*/) {
				mover = entity;
				return false;
			});
			const geometry::Ring strip{{0, 0}, {10'000, 0}, {10'000, 1000}, {0, 1000}};
			fields::Stretch		 stretch{
				.strip = {.field = 7},
				.worker = mover,
				.rows = {.frame = construction::test::landingFrame(), .origin = {}, .rowMillidegrees = 0},
				.ground = {strip, {}},
				.outline = strip,
				.to = 10'000,
			};
			const auto begin = [&] {
				worked = {};
				worked.begin(stretch);
			};
			std::vector<std::pair<ChecksumPart, std::function<void()>>> changes = {
				{ChecksumPart::Clock, [&] { world.getSystem<TimeSystem>().skipTime(1.0); }},
				{ChecksumPart::Routes, [&] { world.getComponent<MovementTarget>(mover)->active = false; }},
				{ChecksumPart::Positions, [&] { setPosition(world, mover, pointFromLanding({1.001F, 2.0F})); }},
				{ChecksumPart::Memories,
				 [&] { world.getComponent<Memory>(mover)->rememberWorldEntity(pointFromLanding({9.0F, 9.0F}), 3, 1); }},
				{ChecksumPart::Needs, [&] { world.getComponent<NeedsComponent>(mover)->get("hunger").value -= 0.001F; }},
				{ChecksumPart::Tasks, [&] { world.getComponent<Task>(mover)->state = TaskState::Arrived; }},
				{ChecksumPart::Inventories,
				 [&] { world.getComponent<Inventory>(mover)->leftHand = ItemStack{.defName = "Berry", .quantity = 1}; }},
				{ChecksumPart::Goals, [&] { world.addComponent<WorkQueue>(mover, WorkQueue{}).addJob("Recipe_Test", 1, 0); }},
				{ChecksumPart::Goals, [&] { world.getSystem<ActionSystem>().cutWork().start(placeKey(pointFromLanding(kPlaces[0]), 3)); }},
				{ChecksumPart::Goals,
				 [&] { world.getSystem<ActionSystem>().cutWork().add(placeKey(pointFromLanding(kPlaces[0]), 3), 1.0F); }},
				{ChecksumPart::Construction,
				 [&] {
					 ASSERT_TRUE(construction.commitFoundation(construction::test::landingFrame(), {{0, 0}, {4000, 0}, {4000, 4000}, {0, 4000}}, "Wood")
									 .ok());
				 }},
				// A placed item's order to be taken apart, which has no Structure.
				{ChecksumPart::Construction, [&] { world.addComponent<StructureBlueprint>(mover, StructureBlueprint{}).workDone = 5.0F; }},
				{ChecksumPart::Construction, [&] { world.getComponent<StructureBlueprint>(mover)->demolishing = true; }},
				{ChecksumPart::Construction, [&] { world.getComponent<StructureBlueprint>(mover)->teardownBegun = true; }},
				{ChecksumPart::Construction, [&] { world.removeComponent<StructureBlueprint>(mover); }},
				{ChecksumPart::Fields,
				 [&] {
					 ASSERT_EQ(store.add(construction::test::landingFrame(), {{0, 0}, {4000, 0}, {4000, 4000}, {0, 4000}}, 0).refusal, "");
				 }},
				{ChecksumPart::Fields, [&] { ASSERT_EQ(store.setRows(1, 1), ""); }},
				{ChecksumPart::Fields, [&] { ASSERT_EQ(store.rename(1, "By the creek"), ""); }},
				{ChecksumPart::Fields, [&] { ASSERT_EQ(store.setCrop(1, 1), ""); }},
				{ChecksumPart::Fields, [&] { store.setEntity(1, mover); }},
				{ChecksumPart::Fields,
				 [&] {
					 auto& crops = world.getSystem<CropSystem>();
					 crops.setFields(&store, &worked);
					 EXPECT_EQ(crops.sow(*store.get(1), {{strip, {}}}), 1U); // none of it is Tilled yet, so the ground stays as it is
				 }},
				{ChecksumPart::Fields, [&] { world.getSystem<CropSystem>().setGrowth(1, {.degreeDays = 0.001}); }},
				{ChecksumPart::Fields, [&] { world.getSystem<CropSystem>().setGrowth(1, {.degreeDays = 0.001, .daysSinceRipe = 1.0}); }},
				{ChecksumPart::Fields, [&] { ASSERT_EQ(store.remove(1), ""); }},
				{ChecksumPart::Fields, [&] { --world.getSystem<StripSystem>().groundAsks().left; }},
				{ChecksumPart::Fields,
				 [&] {
					 auto& strips = world.getSystem<StripSystem>();
					 strips.setFields(&store, &worked);
					 strips.setTakenNow([](EntityID, const world::PointRing&) {
						 return std::vector<GroundTaken>{{.position = pointFromLanding({0.2F, 0.5F}), .outline = {}}};
					 });
					 EXPECT_FALSE(strips.enterHalfMetre(stretch, 0));
				 }},
				{ChecksumPart::Ground, [&] { till(0); }},
				{ChecksumPart::Ground,
				 [&] {
					 worked = {};
					 till(1);
				 }},
				{ChecksumPart::Ground, [&] { use({.state = fields::GroundState::Worked}); }},
				{ChecksumPart::Ground, [&] { use({.state = fields::GroundState::Sown, .planting = 1}); }},
				{ChecksumPart::Ground, [&] { use({.state = fields::GroundState::Sown, .planting = 2}); }},
				{ChecksumPart::Ground, [&] { worked.begin(stretch); }},
				{ChecksumPart::Ground, begin}, // the patch goes, and then one thing at a time is another
				{ChecksumPart::Ground,
				 [&] {
					 ++stretch.worker;
					 begin();
				 }},
				{ChecksumPart::Ground,
				 [&] {
					 stretch.from = 1;
					 begin();
				 }},
				{ChecksumPart::Ground,
				 [&] {
					 --stretch.to;
					 begin();
				 }},
				{ChecksumPart::Ground,
				 [&] {
					 stretch.seedUnits = 1.0;
					 begin();
				 }},
				{ChecksumPart::Ground,
				 [&] {
					 stretch.reapedSquareMeters = 1.0;
					 begin();
				 }},
				{ChecksumPart::Ground,
				 [&] {
					 stretch.unitsPerSquareMeter = 1.0;
					 begin();
				 }},
				{ChecksumPart::Ground,
				 [&] {
					 stretch.outline.push_back({0, 500});
					 begin();
				 }},
				{ChecksumPart::Ground, [&] { EXPECT_TRUE(worked.moveOn(stretch.worker, {.field = 7}, 0.001)); }},
				{ChecksumPart::Ground, [&] { worked.end({.field = 7}); }},
			};
			const auto edits = [&]<typename T>(ChecksumPart part, std::vector<void (*)(T&)> each) {
				if (!world.hasComponent<T>(mover)) {
					world.addComponent<T>(mover, T{});
				}
				for (const auto edit : each) {
					changes.emplace_back(part, [&world, &mover, edit] { edit(*world.getComponent<T>(mover)); });
				}
			};
			edits.operator()<Skills>(ChecksumPart::People, {[](Skills& skills) { skills.levels["Construction"] = 2.0F; }});
			edits.operator()<Attributes>(ChecksumPart::People, {[](Attributes& attributes) { attributes.strength += 1.0F; }});
			edits.operator()<Traits>(ChecksumPart::People, {[](Traits& traits) { traits.ids.emplace_back("trait"); }});
			edits.operator()<WorkHistory>(ChecksumPart::People, {[](WorkHistory& history) { history.lastDoneAt.push_back(1.0); }});
			edits.operator()<Knowledge>(ChecksumPart::Memories, {[](Knowledge& knowledge) { knowledge.knownDefs.insert(5); }});
			edits.operator()<Memory>(
				ChecksumPart::Memories,
				{[](Memory& memory) { memory.rememberWorldEntity(pointFromLanding(kPlaces[0]), 3, 1); }, // no longer the first to go
				 [](Memory& memory) { memory.knownGone.push_back(placeKey(pointFromLanding(kPlaces[0]), 3)); },
				 [](Memory& memory) { memory.knownGone.back().defNameId = 4; },
				 [](Memory& memory) { memory.knownCrates[7] = placeKey(pointFromLanding(kPlaces[0]), 3); },
				 [](Memory& memory) { memory.ownToolPlaces.push_back({.tool = 7, .place = placeKey(pointFromLanding(kPlaces[0]), 3)}); },
				 [](Memory& memory) { memory.lastPlaces.idle.emplace(); },
				 [](Memory& memory) { memory.sightRadius += 1.0F; }}
			);
			edits.operator()<Mood>(ChecksumPart::Needs, {[](Mood& mood) { mood.easedAt += 1.0; }});
			edits.operator()<Thoughts>(
				ChecksumPart::Needs,
				{[](Thoughts& thoughts) { thoughts.record.emplace_back(); },
				 [](Thoughts& thoughts) { thoughts.record.back().expiresAt = 9.0; },
				 [](Thoughts& thoughts) { thoughts.heldIds.push_back(1); }}
			);
			edits.operator()<LowMoodEpisode>(
				ChecksumPart::Needs,
				{[](LowMoodEpisode& episode) { episode.landed += 1; }, [](LowMoodEpisode& episode) { episode.receivers.emplace_back(); }}
			);
			edits.operator()<MoodTendencies>(ChecksumPart::Needs, {[](MoodTendencies& tendencies) { tendencies.cooldownEndsAt = 5.0; }});
			edits.operator()<Posture>(ChecksumPart::Needs, {[](Posture& posture) { posture.forced = "lying"; }});
			edits.operator()<MovementTarget>(ChecksumPart::Routes, {[](MovementTarget& target) { target.progress.askedAgain = true; }});
			edits.operator()<SourceReachMemo>(
				ChecksumPart::Routes,
				{[](SourceReachMemo& memo) { memo.waysToProve.emplace_back(); },
				 [](SourceReachMemo& memo) { memo.waysToProve.back().container = 7; },
				 [](SourceReachMemo& memo) { memo.waysToProve.back().at = pointFromLanding(kPlaces[0]); },
				 [](SourceReachMemo& memo) { memo.waysToProve.back().ticket = 7; },
				 [](SourceReachMemo& memo) { memo.waysToProve.back().beliefVersion = 7; },
				 [](SourceReachMemo& memo) { memo.waysToProve.back().askedFrom = pointFromLanding(kPlaces[0]); },
				 [](SourceReachMemo& memo) { static_cast<void>(memo.noteRefusal({}, 0)); },
				 [](SourceReachMemo& memo) { memo.recordGround({}); },
				 [](SourceReachMemo& memo) { memo.recordGround({.at = pointFromLanding(kPlaces[0])}); },
				 [](SourceReachMemo& memo) { memo.recordGround({.at = pointFromLanding(kPlaces[0]), .tick = 7}); },
				 [](SourceReachMemo& memo) {
					 memo.recordGround({.at = pointFromLanding(kPlaces[0]), .tick = 7, .extent = geometry::globe::GroundExtent{}});
				 },
				 [](SourceReachMemo& memo) {
					 geometry::globe::GroundExtent extent;
					 extent.add({1.0, 0.0});
					 memo.recordGround({.at = pointFromLanding(kPlaces[0]), .tick = 7, .extent = extent});
				 },
				 [](SourceReachMemo& memo) { static_cast<void>(memo.noteTried({}, pointFromLanding(kPlaces[0]), 0)); },
				 [](SourceReachMemo& memo) { memo.putOffField(7, 0); },
				 [](SourceReachMemo& memo) { memo.putOffField(7, 1); },
				 [](SourceReachMemo& memo) { memo.recordFieldEnds(7, pointFromLanding(kPlaces[0]), 0, {}); },
				 [](SourceReachMemo& memo) { memo.recordFieldEnds(7, pointFromLanding(kPlaces[0]), 7, {}); },
				 [](SourceReachMemo& memo) {
					 memo.recordFieldEnds(7, pointFromLanding(kPlaces[0]), 7, {pointFromLanding(kPlaces[0])});
				 },
				 [](SourceReachMemo& memo) { memo.noteOnFieldsGround(7, pointFromLanding(kPlaces[1]), 7); }}
			);
			edits.operator()<StorageConfiguration>(
				ChecksumPart::Goals,
				{[](StorageConfiguration& storage) { storage.takeCategory(assets::ItemCategory::Food); },
				 [](StorageConfiguration& storage) { storage.refuseItem("Berry", assets::ItemCategory::Food); },
				 [](StorageConfiguration& storage) {
					 storage.setRule({.defName = "*", .category = assets::ItemCategory::Tool, .priority = StoragePriority::High});
				 }}
			);
			edits.operator()<MinimumsBeingMet>(
				ChecksumPart::Goals,
				{[](MinimumsBeingMet& met) { met.minimums.emplace_back(); },
				 [](MinimumsBeingMet& met) { met.minimums[0].item = 7; },
				 [](MinimumsBeingMet& met) { met.minimums[0].category = assets::ItemCategory::Food; },
				 [](MinimumsBeingMet& met) { met.minimums[0].units = 7; },
				 [](MinimumsBeingMet& met) { met.minimums[0].mostMissing = 0.5F; }}
			);
			edits.operator()<DecisionTrace>(
				ChecksumPart::Tasks,
				{[](DecisionTrace& trace) { trace.next = DecisionTrace::NextWork{}; },
				 [](DecisionTrace& trace) { trace.next->rootGoalId = 7; },
				 [](DecisionTrace& trace) { trace.next->item = 7; },
				 [](DecisionTrace& trace) { trace.next->units = 7; },
				 [](DecisionTrace& trace) { trace.next->source.defNameId = 7; }}
			);
			edits.operator()<ResourceStack>(ChecksumPart::Inventories, {[](ResourceStack& pile) { pile.waitingSince = 7.0; }, [](ResourceStack& pile) { pile.boundFor = 7; }, [](ResourceStack& pile) { pile.askedFor = true; }});
			changes.emplace_back(ChecksumPart::Tasks, [&] {
				world.getComponent<DecisionTrace>(mover)->needsOff = {.needs = 1, .tableRevision = workPrioritiesRevision(world)};
			});
			// Worked out at another state of the work table, they forbid nothing.
			changes.emplace_back(ChecksumPart::Tasks, [&] { world.getComponent<DecisionTrace>(mover)->needsOff.tableRevision += 1; });
			edits.operator()<ClothesChange>(ChecksumPart::Tasks, {[](ClothesChange& change) { change.steps.emplace_back(); }});
			edits.operator()<Task>(ChecksumPart::Routes, {[](Task& task) { task.routeAskedFrom = pointFromLanding(kPlaces[0]); }});
			edits.operator()<Task>(
				ChecksumPart::Tasks,
				{[](Task& task) { task.searchMisses += 1; },
				 [](Task& task) { task.boundForSleep = !task.boundForSleep; },
				 [](Task& task) { task.criticalNeedsAtDecision += 1; },
				 [](Task& task) { task.abandoned.emplace_back(); },
				 [](Task& task) { task.abandonedThing = 7; },
				 [](Task& task) { task.abandonedThingOwner = 7; },
				 [](Task& task) { task.chain.goal.uniqueItem = 7; },
				 [](Task& task) { task.chain.goal.owner = 7; },
				 [](Task& task) { task.chain.stepStartedAt += 1.0; },
				 [](Task& task) { task.chain.liesDown = !task.chain.liesDown; },
				 [](Task& task) { task.chain.goal.expectedYield += 1; }}
			);
			edits.operator()<Task>(
				ChecksumPart::Goals,
				{[](Task& task) { task.load.push_back({.itemDefNameId = 7}); },
				 [](Task& task) { task.load.push_back({.itemDefNameId = 8}); },
				 [](Task& task) { std::swap(task.load[0], task.load[1]); },
				 [](Task& task) { task.load[1].letGo = true; },
				 [](Task& task) { (void)task.claims.push(Claim::use(fields::StripKey{.field = 7, .segment = 1})); },
				 [](Task& task) { *std::prev(task.claims.end()) = Claim::use(fields::StripKey{.field = 7, .segment = 2}); }}
			);
			edits.operator()<Action>(
				ChecksumPart::Tasks,
				{[](Action& action) { action.restored += 1.0F; },
				 [](Action& action) { action.rowTarget = TakeSource{}; },
				 [](Action& action) { std::get<TakeSource>(action.rowTarget).quantity += 1; },
				 [](Action& action) { action.rowTarget = WorkedStrip{.strip = {.field = 7}}; },
				 [](Action& action) { action.workedStrip()->stand = pointFromLanding({0.5F, 0.5F}); },
				 [](Action& action) { action.workedStrip()->standMm = 100.0; },
				 [](Action& action) { action.workedStrip()->halfMetre = 1; },
				 [](Action& action) { action.workedStrip()->isAtStart = true; },
				 [](Action& action) { action.workedStrip()->millimetersPerSecond = 2.0; },
				 [](Action& action) { action.workedStrip()->millimetersPerSeed = 2000.0; },
				 [](Action& action) { action.workedStrip()->metersToStart = 1.0; }}
			);
			SimulationChecksum before = checksumOf(world, &construction, &store, &worked);
			for (const auto& [part, change] : changes) {
				change();
				const SimulationChecksum after = checksumOf(world, &construction, &store, &worked);
				EXPECT_EQ(after.partsUnlike(before), std::vector{part}) << checksumPartName(part);
				before = after;
			}
		}

		TEST_F(SimulationChecksumTest, TheSessionsSeedAndTheUpdateCountShow) {
			World one(7);
			World other(8);
			World later(7);
			later.update(0.0F);
			EXPECT_EQ(checksumOf(one, nullptr, nullptr, nullptr).partsUnlike(checksumOf(other, nullptr, nullptr, nullptr)), std::vector{ChecksumPart::Random});
			EXPECT_EQ(checksumOf(one, nullptr, nullptr, nullptr).partsUnlike(checksumOf(later, nullptr, nullptr, nullptr)), std::vector{ChecksumPart::Random});
		}

	} // namespace
} // namespace ecs
