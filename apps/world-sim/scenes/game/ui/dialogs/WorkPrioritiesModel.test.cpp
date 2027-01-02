// The work table's rules: what a press sets, what a cell shows, folding, copying, who has a column, which rows are listed,
// and what each says of the colony's work.

#include "WorkPrioritiesModel.h"

#include <assets/AssetRegistry.h>
#include <assets/RecipeRegistry.h>
#include <ecs/ColonyMembership.h>
#include <ecs/EntityPosition.h>
#include <ecs/GoalTaskRegistry.h>
#include <ecs/ItemCounts.test.h>
#include <ecs/MarkRegistry.h>
#include <ecs/LandingPoints.test.h>
#include <ecs/ShippedConfig.test.h>
#include <ecs/StorageChanges.h>
#include <ecs/TestPlanetClock.test.h>
#include <ecs/WorkPriorities.h>
#include <ecs/components/Appearance.h>
#include <ecs/components/Colonist.h>
#include <ecs/components/DecisionTrace.h>
#include <ecs/components/Inventory.h>
#include <ecs/components/Memory.h>
#include <ecs/components/Mood.h>
#include <ecs/components/Needs.h>
#include <ecs/components/HeldControl.h>
#include <ecs/components/PlayerControlled.h>
#include <ecs/components/Skills.h>
#include <ecs/components/StorageConfiguration.h>
#include <ecs/components/Task.h>
#include <ecs/components/WorkHistory.h>
#include <ecs/components/WorkQueue.h>
#include <ecs/systems/AIDecisionSystem.h>
#include <ecs/systems/ActionSystem.h>
#include <ecs/systems/ChainWiring.test.h>
#include <ecs/systems/CraftingGoalSystem.h>
#include <ecs/systems/TimeSystem.h>
#include <ecs/systems/WorkHistorySystem.h>

#include <gtest/gtest.h>

#include <algorithm>
#include <functional>
#include <initializer_list>
#include <optional>
#include <string>
#include <utility>
#include <vector>
#include <world/coordinates/WorldPointTestSupport.h>

namespace world_sim {

	// A tree that takes an axe, a rock that takes nothing, the axe, and a shelf. The model reads them as it is made.
	struct TableDefinitions {
		TableDefinitions() {
			harvestable("TableTree", "TableAxe", "chop");
			harvestable("TableRock", "", "mine");
			assets::AssetDefinition axe;
			axe.defName = "TableFlintAxe";
			axe.toolType = "TableAxe";
			axe.category = assets::ItemCategory::Tool;
			axe.itemProperties = assets::ItemProperties{};
			axe.capabilities.carryable = assets::CarryableCapability{};
			assets::AssetRegistry::Get().registerTestDefinition(std::move(axe));
			assets::AssetDefinition shelf;
			shelf.defName = "TableShelf";
			shelf.capabilities.storage = assets::StorageCapability{};
			assets::AssetRegistry::Get().registerTestDefinition(std::move(shelf));
		}

		static void harvestable(const char* name, const char* tool, const char* order) {
			assets::AssetDefinition definition;
			definition.defName = name;
			definition.label = name;
			definition.capabilities.harvestable = assets::HarvestableCapability{};
			definition.capabilities.harvestable->requiredToolType = tool;
			definition.capabilities.harvestable->orderKind = order;
			assets::AssetRegistry::Get().registerTestDefinition(std::move(definition));
		}
	};

	class WorkPrioritiesModelTest : public ::testing::Test {
	  protected:
		using Model = WorkPrioritiesModel;
		using Mark = WorkPrioritiesModel::Mark;
		using Row = WorkPrioritiesModel::RowHandle;

		void SetUp() override {
			ecs::GoalTaskRegistry::Get().clear();
			world.registerSystem<ecs::TimeSystem>(ecs::testPlanetClock());
			world.registerSystem<ecs::WorkHistorySystem>().setEntries(&entries);
			ann = colonist("Ann Lee");
			bob = colonist("Bob Reyes");
			(void)model.refresh(world);
		}

		void TearDown() override {
			ecs::GoalTaskRegistry::Get().clear();
			assets::AssetRegistry::Get().clearDefinitions();
		}

		// A structure to take down, which is one piece of open work.
		void structureToTakeDown() {
			ecs::GoalTask goal;
			goal.destinationPosition = world::test::origin();
			goal.type = ecs::GoalType::Deconstruct;
			goal.owner = ecs::GoalOwner::ConstructionGoalSystem;
			goal.destinationEntity = world.createEntity();
			goal.destinationPosition = ecs::test::fromLanding(0.0F, 0.0F);
			ecs::GoalTaskRegistry::Get().createGoal(std::move(goal));
		}

		void passMinutes(int minutes) {
			for (int minute = 0; minute < minutes; ++minute) {
				world.update(ecs::kSimulationSecondsPerGameMinute / ecs::kClockRate);
			}
		}

		// The table closed and opened again.
		void reopen() {
			model.invalidate();
			(void)model.refresh(world);
		}

		// `who` decides, with the rows he has forbidden now, and is offered nothing.
		void findsNothing(ecs::EntityID who) {
			world.removeComponent<ecs::DecisionTrace>(who);
			world.addComponent<ecs::DecisionTrace>(who, ecs::DecisionTrace{.rowsOff = ecs::forbiddenWorkRows(world, who)});
		}

		void mark(const char* kind, const char* thing) {
			marks.mark(entries.findMark(kind), assets::AssetRegistry::Get().getDefNameId(thing), kThere, 0.0);
		}

		ecs::PlaceKey remembers(ecs::EntityID who, const char* thing, const world::WorldPoint& where) {
			const uint32_t id = assets::AssetRegistry::Get().getDefNameId(thing);
			world.getComponent<ecs::Memory>(who)->rememberWorldEntity(where, id, assets::AssetRegistry::Get().getCapabilityMask(id));
			return ecs::placeKey(where, id);
		}

		[[nodiscard]] const Model::Numbers& numbers(const char* id) const { return model.numbers(row(id)); }

		ecs::EntityID colonist(const std::string& name) {
			const ecs::EntityID entity = world.createEntity();
			world.addComponent<ecs::Colonist>(entity, ecs::Colonist{name});
			world.addComponent<ecs::Mood>(entity, ecs::Mood{});
			ecs::joinColony(world, entity);
			return entity;
		}

		[[nodiscard]] Row  row(const char* id) const { return entries.findWorkRow(id); }
		[[nodiscard]] Mark mark(ecs::EntityID column, const char* id) const { return model.cell(world, column, row(id)).mark; }
		[[nodiscard]] int  level(ecs::EntityID column, const char* id) const { return model.cell(world, column, row(id)).level; }
		void			   press(ecs::EntityID column, const char* id) { model.toggle(world, column, row(id)); }

		[[nodiscard]] bool showsRow(const char* id) const {
			return std::ranges::find(model.rows(), id, &Model::Row::id) != model.rows().end();
		}

		[[nodiscard]] std::vector<std::string> rowIds() const {
			std::vector<std::string> ids;
			for (const Model::Row& each : model.rows()) {
				ids.push_back(each.id);
			}
			return ids;
		}

		[[nodiscard]] std::vector<std::string> headings() const {
			std::vector<std::string> shown;
			for (const Model::Column& column : model.columns()) {
				shown.push_back(column.heading);
			}
			return shown;
		}

		void narrowTo(Model::Filter filter) { model.setFilter(world, std::move(filter)); }

		const assets::EntryLibrary& entries = ecs::testing::shippedEntries();
		static inline const world::WorldPoint kThere = ecs::test::fromLanding(20.0F, 0.0F);

		TableDefinitions  definitions;
		ecs::World		  world;
		ecs::MarkRegistry marks;
		Model						model{entries};
		ecs::EntityID				ann = ecs::kInvalidEntity;
		ecs::EntityID				bob = ecs::kInvalidEntity;
	};

	TEST_F(WorkPrioritiesModelTest, SimpleKeepsTheNumbersAndAPressChangesOnlyItsOwnCell) {
		model.setLevel(world, ann, row("supply"), 2);
		model.setLevel(world, ann, row("mine"), 8);
		EXPECT_EQ(mark(ann, "hauling"), Mark::On) << "different numbers, all of them on";
		EXPECT_EQ(mark(ecs::kEveryone, "supply"), Mark::On) << "and Bob's is on too";

		press(ann, "mine");
		EXPECT_EQ(mark(ann, "mine"), Mark::Off);
		press(ann, "mine");
		(void)model.refresh(world);
		model.setMode(Model::Mode::Detailed);
		EXPECT_EQ(level(ann, "mine"), 5) << "the press's own on";
		EXPECT_TRUE(model.refresh(world)) << "the other mode is drawn";
		EXPECT_EQ(level(ann, "supply_workbench"), 2) << "a cell not pressed keeps its number";
		EXPECT_EQ(mark(ann, "hauling"), Mark::Mixed);
		EXPECT_EQ(mark(ecs::kEveryone, "supply"), Mark::Mixed);
		model.setLevel(world, ann, row("supply"), std::nullopt);
		EXPECT_EQ(mark(ann, "supply_workbench"), Mark::Off) << "X";
	}

	TEST_F(WorkPrioritiesModelTest, APressOnAMixedCellTurnsItsWholeBranchOn) {
		press(ann, "hauling");
		press(ann, "supply_workbenches");
		EXPECT_EQ(mark(ann, "hauling"), Mark::Mixed);
		EXPECT_EQ(mark(ann, "supply"), Mark::Mixed);
		EXPECT_EQ(mark(ann, "stock"), Mark::Off);
		EXPECT_EQ(mark(ecs::kEveryone, "stock"), Mark::Mixed) << "Bob still stocks";

		press(ann, "hauling");
		EXPECT_EQ(mark(ann, "hauling"), Mark::On);
		EXPECT_EQ(mark(ann, "stock_food"), Mark::On);

		press(bob, "hauling");
		press(ecs::kEveryone, "hauling");
		EXPECT_EQ(mark(bob, "stock_food"), Mark::On);
		press(ecs::kEveryone, "hauling");
		EXPECT_EQ(mark(ann, "stock_food"), Mark::Off);
	}

	// By the setting the parent itself holds, which work under no row of its own reads, as well as by its cell.
	TEST_F(WorkPrioritiesModelTest, AParentIsSetAsTheRowsUnderItOnceTheyAgree) {
		const auto forbidden = [&](const char* id) { return ecs::workPriorityOf(world, ann, row(id)).setting.forbidden; };
		for (const char* id : {"fell_trees", "mine", "gather_plants"}) {
			EXPECT_FALSE(forbidden("gathering")) << id << " is on still";
			press(ann, id);
		}
		EXPECT_EQ(mark(ann, "gathering"), Mark::Off);
		EXPECT_TRUE(forbidden("gathering"));

		press(ann, "food");
		press(ann, "foraging");
		EXPECT_EQ(mark(ann, "food"), Mark::Mixed);
		press(ann, "plant");
		press(ann, "harvest_crops");
		press(ann, "hunting");
		EXPECT_EQ(mark(ann, "food"), Mark::On);
		EXPECT_FALSE(forbidden("food"));

		press(ann, "clear_site");
		press(ann, "raise_structures");
		press(ann, "furniture_install");
		EXPECT_EQ(mark(ann, "build"), Mark::Off);
		EXPECT_EQ(mark(ann, "construction"), Mark::Mixed);
		press(ann, "dig");
		press(ann, "deconstruct");
		EXPECT_EQ(mark(ann, "construction"), Mark::Off) << "two up";
		EXPECT_EQ(mark(bob, "construction"), Mark::On);

		// All on again, at two numbers.
		model.setMode(Model::Mode::Detailed);
		press(ann, "food");
		model.setLevel(world, ann, row("food"), std::nullopt);
		model.setLevel(world, ann, row("foraging"), 2);
		model.setLevel(world, ann, row("plant"), 2);
		model.setLevel(world, ann, row("harvest_crops"), 2);
		EXPECT_TRUE(forbidden("food"));
		model.setLevel(world, ann, row("hunting"), 7);
		EXPECT_EQ(mark(ann, "food"), Mark::Mixed);
		EXPECT_FALSE(forbidden("food"));
		model.setMode(Model::Mode::Simple);
		EXPECT_EQ(mark(ann, "food"), Mark::On);
		model.setMode(Model::Mode::Detailed);
		EXPECT_EQ(level(ann, "foraging"), 2);
		EXPECT_EQ(level(ann, "hunting"), 7);
	}

	// A chopper, a hauler and a crafter, set up one by one: nobody builds, and the player never touched Everyone.
	TEST_F(WorkPrioritiesModelTest, ANewcomerStartsWithWhatThePlayerSetInEveryoneAndNotWithWhatTheColonistsShare) {
		const auto settings = [&](ecs::EntityID column) {
			std::vector<ecs::WorkPrioritySetting> each;
			for (uint32_t index = 0; index < entries.workRows.size(); ++index) {
				each.push_back(ecs::workPriorityOf(world, column, {index}).setting);
			}
			return each;
		};
		const std::vector<ecs::WorkPrioritySetting> untouched = settings(ecs::kEveryone);
		const ecs::EntityID							cid = colonist("Cid Moss");
		for (const auto& [who, job] : {std::pair(ann, "gathering"), std::pair(bob, "hauling"), std::pair(cid, "crafting")}) {
			for (const char* top : {"food", "crafting", "construction", "gathering", "hauling"}) {
				if (std::string_view(top) != job) {
					press(who, top);
				}
			}
		}
		const uint64_t before = ecs::workPrioritiesRevision(world);
		(void)model.refresh(world);
		EXPECT_EQ(ecs::workPrioritiesRevision(world), before) << "reading the table sets nothing";
		EXPECT_EQ(mark(ecs::kEveryone, "construction"), Mark::Off);
		EXPECT_EQ(mark(ecs::kEveryone, "hauling"), Mark::Mixed);
		const ecs::EntityID dee = colonist("Dee Park");
		EXPECT_EQ(settings(dee), untouched);
		(void)model.refresh(world);
		EXPECT_EQ(mark(ecs::kEveryone, "construction"), Mark::Mixed);

		// Set in Everyone it is everybody's, and the next one's, whatever each is given after.
		const auto switchOffForAll = [&](const char* id) {
			while (mark(ecs::kEveryone, id) != Mark::Off) {
				press(ecs::kEveryone, id);
			}
		};
		switchOffForAll("mine");
		for (const ecs::EntityID who : {ann, bob, cid, dee}) {
			EXPECT_EQ(mark(who, "mine"), Mark::Off);
			press(who, "mine");
		}
		const ecs::EntityID eve = colonist("Eve Stone");
		EXPECT_EQ(mark(eve, "mine"), Mark::Off);
		EXPECT_EQ(mark(eve, "gathering"), Mark::Mixed);
		EXPECT_EQ(mark(eve, "construction"), Mark::On);

		// A group switched off row by row is off for him too, by its own setting.
		(void)model.refresh(world);
		for (const char* id : {"fell_trees", "gather_plants", "mine"}) {
			switchOffForAll(id);
		}
		EXPECT_TRUE(ecs::workPriorityOf(world, colonist("Flo Reed"), row("gathering")).setting.forbidden);
		EXPECT_TRUE(ecs::workPriorityOf(world, ann, row("gathering")).setting.forbidden) << "and Ann's own";

		// A column copied to Everyone is what the next one gets, whole; one copied to a colonist is his alone.
		const auto everyones = settings(ecs::kEveryone);
		model.copy(world, bob, dee);
		EXPECT_EQ(settings(ecs::kEveryone), everyones);
		model.copy(world, bob, ecs::kEveryone);
		EXPECT_EQ(settings(colonist("Gus Hale")), settings(bob));
	}

	TEST_F(WorkPrioritiesModelTest, EveryonesHoverSaysWhatANewcomerStartsWithWhereTheCellShowsOtherwise) {
		const auto says = [&](const char* id) {
			(void)model.refresh(world);
			const Model::Hover hover = model.cellHover(world, ecs::kEveryone, row(id));
			return hover.lines.empty() ? std::string{} : hover.lines.front().says;
		};
		const auto quiet = [&] {
			return std::ranges::all_of(entries.workRows, [&](const assets::WorkRow& each) { return says(each.id.c_str()).empty(); });
		};
		EXPECT_TRUE(quiet()) << "all as it began";

		press(ann, "mine");
		EXPECT_EQ(
			model.cellHover(world, ecs::kEveryone, row("mine")),
			(Model::Hover{"Everyone: Mine", {{"A newcomer", "Starts with it on"}}})
		) << "it shows ~";
		EXPECT_EQ(says("gathering"), "Starts with it on");
		EXPECT_EQ(says("fell_trees"), "");
		press(bob, "mine");
		ASSERT_EQ(mark(ecs::kEveryone, "mine"), Mark::Off);
		EXPECT_EQ(says("mine"), "Starts with it on") << "both are off";
		press(ecs::kEveryone, "mine");
		press(ecs::kEveryone, "mine");
		EXPECT_TRUE(quiet()) << "set in Everyone itself";
		press(ann, "mine");
		press(bob, "mine");
		EXPECT_EQ(says("mine"), "Starts with it off");
		EXPECT_EQ(says("gathering"), "Starts with a mix");

		// A number is no difference in Simple, where the cell shows none.
		model.setLevel(world, ecs::kEveryone, row("hauling"), 3);
		model.setLevel(world, ann, row("hauling"), 7);
		EXPECT_EQ(says("hauling"), "");
		model.setMode(Model::Mode::Detailed);
		EXPECT_EQ(says("hauling"), "Starts with it at 3");
		EXPECT_EQ(says("mine"), "Starts with it off");
		EXPECT_EQ(says("food"), "");
		model.setLevel(world, ann, row("hauling"), 3);
		EXPECT_EQ(says("hauling"), "");

		// With nobody left the cell shows the column itself.
		world.destroyEntity(ann);
		world.destroyEntity(bob);
		EXPECT_TRUE(quiet());
		EXPECT_EQ(mark(ecs::kEveryone, "mine"), Mark::Off);
		EXPECT_EQ(level(ecs::kEveryone, "stock_food"), 3);
	}

	TEST_F(WorkPrioritiesModelTest, WithNobodyInTheColonyEveryoneShowsItsOwnColumn) {
		world.destroyEntity(ann);
		world.destroyEntity(bob);
		(void)model.refresh(world);
		press(ecs::kEveryone, "mine");
		EXPECT_EQ(mark(ecs::kEveryone, "mine"), Mark::Off);
		EXPECT_EQ(mark(ecs::kEveryone, "gathering"), Mark::Mixed);
		EXPECT_EQ(mark(ecs::kEveryone, "food"), Mark::On);
	}

	TEST_F(WorkPrioritiesModelTest, AFoldHidesItsBranchAndKeepsTheFoldsUnderIt) {
		model.setShowsAll(true);
		ASSERT_EQ(model.rows().size(), entries.workRows.size());
		model.toggleFold(row("supply"));
		model.toggleFold(row("hauling"));
		EXPECT_TRUE(model.refresh(world));
		EXPECT_FALSE(model.refresh(world)) << "nothing new to draw";
		EXPECT_TRUE(showsRow("hauling"));
		EXPECT_FALSE(showsRow("stock"));
		EXPECT_TRUE(showsRow("recreation"));

		model.toggleFold(row("hauling"));
		EXPECT_TRUE(showsRow("stock_food"));
		EXPECT_FALSE(showsRow("supply_build_sites")) << "Supply is folded still";
	}

	TEST_F(WorkPrioritiesModelTest, ColumnsFollowWhoIsInTheColony) {
		EXPECT_EQ(headings(), (std::vector<std::string>{"Everyone", "Ann", "Bob"}));
		const ecs::EntityID cid = colonist("Cid Moss");
		const ecs::EntityID other = colonist("Bob Stone");
		EXPECT_TRUE(model.refresh(world));
		EXPECT_EQ(headings(), (std::vector<std::string>{"Everyone", "Ann", "Bob R", "Cid", "Bob S"}));

		world.destroyEntity(ann);
		EXPECT_TRUE(model.refresh(world));
		EXPECT_EQ(headings(), (std::vector<std::string>{"Everyone", "Bob R", "Cid", "Bob S"})) << "the rest keep their places";

		std::vector<ecs::EntityID> targets;
		for (const Model::Column& target : model.copyTargets(cid)) {
			targets.push_back(target.id);
		}
		EXPECT_EQ(targets, (std::vector<ecs::EntityID>{bob, other, ecs::kEveryone}));
	}

	// Cut by character: É is two bytes.
	TEST_F(WorkPrioritiesModelTest, ASharedFirstNameIsToldApartByAsMuchOfTheRestAsItTakes) {
		for (const char* name : {"Ada Lovelace", "Ada Lee", "Ada Leeds", "Ada Byron", "Ada", "Zoe \xC3\x89mile", "Zoe Adams", "Cy Ng", "Cy Ng"}) {
			colonist(name);
		}
		(void)model.refresh(world);
		EXPECT_EQ(
			headings(),
			(std::vector<std::string>{
				"Everyone", "Ann", "Bob", "Ada Lo", "Ada Lee", "Ada Leed", "Ada B", "Ada", "Zoe \xC3\x89", "Zoe A", "Cy", "Cy"
			})
		);
	}

	// Each shipped entry's own skill, its action's work rate, or its action's skill, as the decision scores it.
	TEST_F(WorkPrioritiesModelTest, ARowShowsTheSkillItsWorkIsScoredWith) {
		ecs::Skills skills;
		skills.setLevel("Crafting", 7.6F);
		skills.setLevel("Construction", 4.0F);
		skills.setLevel("Hunting", 3.0F);
		skills.setLevel("Harvesting", 6.0F);
		world.addComponent<ecs::Skills>(ann, std::move(skills));

		const auto skill = [&](ecs::EntityID column, const char* id) { return model.cell(world, column, row(id)).skill; };
		EXPECT_EQ(skill(ann, "woodworking"), 7);
		EXPECT_EQ(skill(ann, "raise_structures"), 4);
		EXPECT_EQ(skill(ann, "hunting"), 3);
		EXPECT_EQ(skill(ann, "clear_site"), 6);
		EXPECT_EQ(skill(bob, "woodworking"), 0) << "untrained";
		EXPECT_EQ(skill(ann, "crafting"), std::nullopt) << "a row with rows under it";
		EXPECT_EQ(skill(ann, "stock_food"), std::nullopt) << "carrying uses none";
		EXPECT_EQ(skill(ecs::kEveryone, "woodworking"), std::nullopt);
	}

	TEST_F(WorkPrioritiesModelTest, OnlyRowsWithWorkOrASettingAreListedAndNoneGoesWhileTheTableIsOpen) {
		using Ids = std::vector<std::string>;
		const Ids top{"food", "crafting", "construction", "gathering", "hauling", "recreation"};
		EXPECT_EQ(rowIds(), top) << "a colony's first morning";
		EXPECT_TRUE(std::ranges::none_of(model.rows(), &Model::Row::hasRowsUnder)) << "nothing to unfold";

		structureToTakeDown();
		press(ann, "stock_food");
		EXPECT_TRUE(model.refresh(world));
		const Ids withBoth{"food", "crafting", "construction", "deconstruct", "gathering", "hauling", "stock", "stock_food", "recreation"};
		EXPECT_EQ(rowIds(), withBoth);
		EXPECT_TRUE(std::ranges::find(model.rows(), "stock", &Model::Row::id)->hasRowsUnder);

		// Put back, and the work gone: they stay under the pointer until the table is opened again.
		press(ann, "stock_food");
		ecs::GoalTaskRegistry::Get().clear();
		(void)model.refresh(world);
		EXPECT_EQ(numbers("deconstruct").open, 0U);
		EXPECT_EQ(rowIds(), withBoth);
		reopen();
		EXPECT_EQ(rowIds(), top);

		// For a newcomer's sake alone.
		ecs::setWorkPriority(world, entries.workRows, ecs::kEveryone, row("mine"), ecs::kWorkForbidden);
		for (const ecs::EntityID each : {ann, bob}) {
			ecs::setWorkPriority(world, entries.workRows, each, row("mine"), ecs::workPriorityOn());
		}
		ecs::setWorkPriority(world, entries.workRows, bob, row("mine"), ecs::workPriorityAt(4));
		reopen();
		EXPECT_TRUE(showsRow("mine"));

		model.setShowsAll(true);
		EXPECT_TRUE(model.refresh(world));
		EXPECT_EQ(model.rows().size(), entries.workRows.size());
		model.setShowsAll(false);
		EXPECT_FALSE(showsRow("deconstruct"));
	}

	TEST_F(WorkPrioritiesModelTest, ARowSomebodyWorkedAtStaysListedForFiveDays) {
		ecs::WorkHistory history;
		history.lastDoneAt.resize(entries.workRows.size());
		history.lastDoneAt[row("hunting").index] = ecs::simulationSeconds(world);
		world.addComponent<ecs::WorkHistory>(ann, std::move(history));
		auto& time = world.getSystem<ecs::TimeSystem>();
		time.skipTime(4.9 * ecs::kSimulationSecondsPerGameDay);
		reopen();
		EXPECT_TRUE(showsRow("hunting"));
		time.skipTime(0.2 * ecs::kSimulationSecondsPerGameDay);
		reopen();
		EXPECT_FALSE(showsRow("hunting"));
	}

	TEST_F(WorkPrioritiesModelTest, ARowWorkedAtBySomebodyWhoHasLeftStaysListedWhileItsHoursDo) {
		ecs::Task mining;
		ASSERT_TRUE(ecs::testing::holdChain(mining, entries, "human/sleep"));
		mining.chain.entryKind = ecs::ChainEntryKind::Work;
		mining.chain.row = row("mine");
		world.addComponent<ecs::Task>(bob, std::move(mining));
		passMinutes(30);
		(void)model.refresh(world);
		for (const char* id : {"mine", "gathering"}) {
			EXPECT_EQ(model.cellHover(world, bob, row(id)).lines.front(), (Model::HoverLine{"Last done", "Now"})) << id;
		}
		EXPECT_EQ(model.cellHover(world, bob, row("fell_trees")).lines.front(), (Model::HoverLine{"Last done", "Never"}));
		world.destroyEntity(bob);
		reopen();
		EXPECT_EQ(numbers("mine").doneTenths, 5U);
		EXPECT_TRUE(showsRow("mine"));
		passMinutes(26 * 60);
		reopen();
		EXPECT_FALSE(showsRow("mine"));
	}

	TEST_F(WorkPrioritiesModelTest, TheNumbersAreReadOnceAMinuteAndAtMostOnceASecondOfThePlayers) {
		uint32_t before = model.readings();
		const auto readIn = [&](int frames, float seconds) {
			for (int frame = 0; frame < frames; ++frame) {
				if (!world.getSystem<ecs::TimeSystem>().isPaused()) {
					world.update(seconds);
				}
				(void)model.refresh(world);
			}
			return model.readings() - std::exchange(before, model.readings());
		};
		constexpr float kFrame = 1.0F / 64.0F;
		EXPECT_EQ(readIn(640, kFrame), 10U) << "ten seconds of play, a game minute each";
		world.getSystem<ecs::TimeSystem>().setSpeed(ecs::GameSpeed::VeryFast);
		EXPECT_EQ(readIn(640, 10.0F * kFrame), 10U) << "ten game minutes each";
		world.getSystem<ecs::TimeSystem>().pause();
		EXPECT_EQ(readIn(640, kFrame), 0U);
		press(ann, "mine");
		EXPECT_EQ(readIn(2, kFrame), 1U) << "a setting changes who is allowed at once";
		EXPECT_EQ(numbers("mine").allowed, 1U);
	}

	TEST_F(WorkPrioritiesModelTest, ARowSaysWhatIsOpenAndWhyItIsNotMoving) {
		EXPECT_EQ(model.headHover(world, bob), (Model::Hover{"Bob Reyes", {{"Idle: no work open", ""}}}));
		structureToTakeDown();
		const ecs::EntityID cid = colonist("Cid Moss");
		ecs::Task asleep;
		ASSERT_TRUE(ecs::testing::holdChain(asleep, entries, "human/sleep"));
		asleep.chain.entryKind = ecs::ChainEntryKind::Need;
		asleep.chain.needs = ecs::testing::shippedNeeds().bitOf("energy");
		world.addComponent<ecs::NeedsComponent>(cid, ecs::testing::shippedNeeds());
		world.addComponent<ecs::Task>(cid, std::move(asleep));
		press(ann, "construction");
		findsNothing(ann);
		passMinutes(120);
		(void)model.refresh(world);
		EXPECT_EQ(numbers("deconstruct").open, 1U);
		EXPECT_EQ(numbers("deconstruct").allowed, 2U);
		EXPECT_EQ(numbers("deconstruct").idle, 1U);
		EXPECT_EQ(numbers("deconstruct").status, "") << "not two hours yet";
		EXPECT_EQ(model.idle(), 2U);
		EXPECT_EQ(model.idleNames(), (std::vector<std::string>{"Ann Lee", "Bob Reyes"}));
		EXPECT_EQ(model.idleNames(row("deconstruct")), std::vector<std::string>{"Bob Reyes"});

		passMinutes(3);
		(void)model.refresh(world);
		EXPECT_TRUE(numbers("deconstruct").held);
		EXPECT_EQ(numbers("deconstruct").status, "") << "Bob may take it up as he decides";
		EXPECT_EQ(model.heldUp(world, row("deconstruct"))[1], (Model::HoverLine{"Bob Reyes", "Hasn't looked yet"}));
		findsNothing(bob);
		model.readNumbers(world);
		EXPECT_EQ(numbers("construction").status, "Those who could are busy") << "Cid, but Bob is idle";
		EXPECT_EQ(numbers("construction").tone, Model::Tone::Quiet);
		EXPECT_EQ(
			model.heldUp(world, row("construction")),
			(std::vector<Model::HoverLine>{{"Ann Lee", "Not allowed"}, {"Bob Reyes", "Can't reach it"}, {"Cid Moss", "Sleeping"}})
		);
		EXPECT_EQ(model.cellHover(world, bob, row("deconstruct")).lines.back(), (Model::HoverLine{"Why not", "Can't reach it"}));
		EXPECT_EQ(model.cellHover(world, cid, row("construction")).lines.back(), (Model::HoverLine{"Why not", "Sleeping"}));
		EXPECT_EQ(model.headHover(world, bob), (Model::Hover{"Bob Reyes", {{"Idle: nothing allowed within reach", ""}}}));
		EXPECT_EQ(model.headHover(world, cid), (Model::Hover{"Cid Moss", {{"Sleeping", ""}}}));
		EXPECT_EQ(model.headHover(world, ecs::kEveryone), Model::Hover{});

		// Taken over in a pause, one has his task and the other counts as idle until the game runs.
		for (const ecs::EntityID taken : {bob, cid}) {
			world.addComponent<ecs::HeldControl>(taken, ecs::HeldControl{.controlled = true});
			EXPECT_EQ(model.headHover(world, taken).lines.front().of, "Drafted");
		}
		EXPECT_EQ(model.cellHover(world, cid, row("construction")).lines.back(), (Model::HoverLine{"Why not", "Drafted"}));
		for (const ecs::EntityID letGo : {bob, cid}) {
			world.addComponent<ecs::PlayerControlled>(letGo, ecs::PlayerControlled{});
			world.getComponent<ecs::HeldControl>(letGo)->controlled = false;
			EXPECT_NE(model.headHover(world, letGo).lines.front().of, "Drafted");
			world.removeComponent<ecs::PlayerControlled>(letGo);
			world.removeComponent<ecs::HeldControl>(letGo);
		}
		press(bob, "construction");
		(void)model.refresh(world);
		EXPECT_EQ(numbers("construction").status, "Everyone's busy");
		press(bob, "construction");

		press(cid, "construction");
		(void)model.refresh(world);
		EXPECT_EQ(numbers("deconstruct").status, "Nobody can reach it");
		EXPECT_EQ(numbers("deconstruct").tone, Model::Tone::Warning);
		press(bob, "construction");
		(void)model.refresh(world);
		EXPECT_EQ(numbers("deconstruct").status, "Nobody allowed");
		EXPECT_EQ(numbers("deconstruct").tone, Model::Tone::Critical);
		EXPECT_EQ(numbers("food").status, "") << "nothing open, nothing to say";

		// Let him do it again before he has decided anything more, as a paused game leaves it.
		findsNothing(bob);
		press(bob, "construction");
		(void)model.refresh(world);
		EXPECT_EQ(numbers("deconstruct").allowed, 1U);
		EXPECT_EQ(numbers("deconstruct").status, "");
		EXPECT_EQ(numbers("deconstruct").tone, Model::Tone::Quiet);

		// The work goes between a reading and the hover.
		EXPECT_EQ(model.cellHover(world, bob, row("deconstruct")).lines.back(), (Model::HoverLine{"Why not", "Hasn't looked yet"}));
		ecs::GoalTaskRegistry::Get().clear();
		ASSERT_TRUE(numbers("deconstruct").held);
		EXPECT_NE(model.cellHover(world, bob, row("deconstruct")).lines.back().of, "Why not");
	}

	TEST_F(WorkPrioritiesModelTest, AGroupNamesTheRowsWithWorkOpenThatNobodyMayDo) {
		mark("chop", "TableTree");
		press(ecs::kEveryone, "fell_trees");
		press(ecs::kEveryone, "gather_plants");
		press(ecs::kEveryone, "mine");
		press(ann, "mine");
		passMinutes(100);
		mark("mine", "TableRock");
		passMinutes(30);
		model.readNumbers(world);
		EXPECT_EQ(numbers("gathering").allowed, 1U);
		EXPECT_EQ(numbers("gathering").status, "Nobody allowed has seen it") << "Ann may mine";
		press(ann, "mine");
		press(ann, "gather_plants");
		(void)model.refresh(world);
		EXPECT_EQ(numbers("mine").status, "") << "half an hour";
		EXPECT_EQ(numbers("fell_trees").status, "Nobody allowed");
		EXPECT_EQ(numbers("fell_trees").tone, Model::Tone::Critical);
		EXPECT_EQ(numbers("gathering").allowed, 1U) << "the plants, of which none are open";
		EXPECT_EQ(numbers("gathering").status, "Fell trees, Mine: not allowed");
		EXPECT_EQ(numbers("gathering").tone, Model::Tone::CriticalUnder);
		press(ann, "gather_plants");
		(void)model.refresh(world);
		EXPECT_EQ(numbers("gathering").status, "Nobody allowed");
		EXPECT_EQ(numbers("gathering").tone, Model::Tone::Critical);
	}

	TEST_F(WorkPrioritiesModelTest, EachColonistsReasonIsInPlainWords) {
		mark("chop", "TableTree");
		const ecs::EntityID cid = colonist("Cid Moss");
		const ecs::EntityID dee = colonist("Dee Okafor");
		const uint32_t		tree = assets::AssetRegistry::Get().getDefNameId("TableTree");
		for (const ecs::EntityID who : {ann, bob, cid, dee}) {
			world.addComponent<ecs::Inventory>(who, ecs::Inventory::createForColonist());
			world.addComponent<ecs::Memory>(who, ecs::Memory{.owner = who});
			if (who != ann) {
				addItem(world, *world.getComponent<ecs::Inventory>(who), "TableFlintAxe", 1);
			}
			if (who != bob) {
				world.getComponent<ecs::Memory>(who)->rememberWorldEntity(kThere, tree, assets::AssetRegistry::Get().getCapabilityMask(tree));
			}
		}
		world.addComponent<ecs::PlayerControlled>(cid, ecs::PlayerControlled{});
		findsNothing(dee);
		ecs::EvaluatedOption offered;
		offered.chainGoalId = marks.all().begin()->second.goalId;
		offered.status = ecs::OptionStatus::Available;
		world.getComponent<ecs::DecisionTrace>(dee)->options = {offered};
		(void)model.refresh(world);
		EXPECT_EQ(
			model.heldUp(world, row("fell_trees")),
			(std::vector<Model::HoverLine>{
				{"Ann Lee", "Has no TableAxe"}, {"Bob Reyes", "Hasn't seen it"}, {"Cid Moss", "Drafted"}, {"Dee Okafor", "Idle"}
			})
		);

		// In their own cells.
		passMinutes(130);
		(void)model.refresh(world);
		const auto whyNot = [&](ecs::EntityID who, const char* id) {
			(void)model.refresh(world);
			const Model::HoverLine last = model.cellHover(world, who, row(id)).lines.back();
			return last.of == "Why not" ? last.says : "";
		};
		EXPECT_EQ(whyNot(ann, "fell_trees"), "Has no TableAxe");
		EXPECT_EQ(whyNot(ann, "gathering"), "Fell trees: has no TableAxe");
		EXPECT_EQ(whyNot(bob, "gathering"), "Fell trees: hasn't seen it");
		EXPECT_EQ(whyNot(cid, "gathering"), "Drafted") << "about him, and not about a row";
		EXPECT_EQ(whyNot(dee, "fell_trees"), "") << "he could, and is at nothing else";
		press(ann, "fell_trees");
		EXPECT_EQ(whyNot(ann, "gathering"), "Fell trees: not allowed");
		press(ann, "gathering");
		press(ann, "gathering");
		EXPECT_EQ(whyNot(ann, "gathering"), "Not allowed") << "any of it";
		press(ann, "gathering");

		// His head: only the tool is between him and all he may do.
		const auto head = [&](ecs::EntityID who) {
			(void)model.refresh(world);
			return model.headHover(world, who).lines.front().of;
		};
		findsNothing(ann);
		EXPECT_EQ(head(ann), "Idle: has no TableAxe");
		press(bob, "fell_trees");
		findsNothing(bob);
		EXPECT_EQ(head(bob), "Idle: nothing allowed within reach") << "he may not fell";
		const uint32_t rock = assets::AssetRegistry::Get().getDefNameId("TableRock");
		const uint64_t mining = marks.mark(entries.findMark("mine"), rock, kThere, 0.0).goalId;
		world.getComponent<ecs::Memory>(ann)->rememberWorldEntity(kThere, rock, assets::AssetRegistry::Get().getCapabilityMask(rock));
		EXPECT_EQ(head(ann), "Idle: nothing allowed within reach") << "nor can she get to the rock";
		EXPECT_EQ(whyNot(ann, "gathering"), "Fell trees: has no TableAxe") << "the first of the reasons, and its row";
		press(ann, "mine");
		findsNothing(ann);
		EXPECT_EQ(head(ann), "Idle: has no TableAxe") << "the rock is no work of hers";
		// Clearing a site is one row, whatever it takes: a tree on it, and then a rock too.
		ecs::GoalTask building;
		building.destinationPosition = world::test::origin();
		building.type = ecs::GoalType::Build;
		building.owner = ecs::GoalOwner::ConstructionGoalSystem;
		building.destinationEntity = world.createEntity();
		building.destinationPosition = ecs::test::fromLanding(30.0F, 0.0F);
		const ecs::MarkRegion site{
			.owner = building.destinationEntity,
			.rootGoalId = ecs::GoalTaskRegistry::Get().createGoal(std::move(building)),
			.footprint = ecs::FootprintBounds{world::PointRing{
				ecs::test::fromLanding(28.0F, -2.0F),
				ecs::test::fromLanding(32.0F, -2.0F),
				ecs::test::fromLanding(32.0F, 2.0F),
				ecs::test::fromLanding(28.0F, 2.0F),
			}},
		};
		const world::WorldPoint		  onSite = ecs::test::fromLanding(30.0F, 0.0F);
		std::vector<ecs::RegionThing> inTheWay;
		press(ann, "raise_structures");
		for (const auto& [kind, thing] : {std::pair("chop", "TableTree"), std::pair("mine", "TableRock")}) {
			remembers(ann, thing, onSite);
			inTheWay.push_back(
				{.kind = entries.findMark(kind), .defNameId = assets::AssetRegistry::Get().getDefNameId(thing), .position = onSite}
			);
			marks.keepRegion(site, inTheWay, 0.0);
			findsNothing(ann);
			passMinutes(160);
			EXPECT_EQ(whyNot(ann, "clear_site"), "Has no TableAxe") << thing;
			EXPECT_EQ(whyNot(ann, "construction"), "Clear site: has no TableAxe") << thing;
			EXPECT_EQ(head(ann), inTheWay.size() == 1 ? "Idle: has no TableAxe" : "Idle: nothing allowed within reach") << thing;
		}
		press(ann, "clear_site");
		findsNothing(ann);
		EXPECT_EQ(head(ann), "Idle: has no TableAxe") << "nor is the site's";
		marks.dropRegion(site.owner);
		ecs::GoalTaskRegistry::Get().removeGoal(*site.rootGoalId);
		press(ann, "mine");
		findsNothing(ann);
		offered.chainGoalId = mining;
		world.getComponent<ecs::DecisionTrace>(ann)->options = {offered};
		(void)model.refresh(world);
		EXPECT_EQ(whyNot(ann, "fell_trees"), "Has no TableAxe");
		EXPECT_EQ(whyNot(ann, "gathering"), "") << "she could mine";
		ecs::Task asleep;
		ASSERT_TRUE(ecs::testing::holdChain(asleep, entries, "human/sleep"));
		asleep.chain.entryKind = ecs::ChainEntryKind::Need;
		asleep.chain.needs = ecs::testing::shippedNeeds().bitOf("energy");
		world.addComponent<ecs::NeedsComponent>(ann, ecs::testing::shippedNeeds());
		world.addComponent<ecs::Task>(ann, std::move(asleep));
		EXPECT_EQ(whyNot(ann, "mine"), "Sleeping");
		EXPECT_EQ(whyNot(ann, "gathering"), "") << "which keeps her from the rock and not from the tree";
	}

	TEST_F(WorkPrioritiesModelTest, ACellsHoverIsOfOneColonistAndAllTheWorkOfTheRow) {
		for (const ecs::EntityID who : {ann, bob}) {
			world.addComponent<ecs::Inventory>(who, ecs::Inventory::createForColonist());
		}
		addItem(world, *world.getComponent<ecs::Inventory>(ann), "TableFlintAxe", 1);
		ecs::Skills skills;
		skills.setLevel("Farming", 3.9F);
		world.addComponent<ecs::Skills>(ann, std::move(skills));
		ecs::WorkHistory history;
		history.lastDoneAt.resize(entries.workRows.size());
		history.lastDoneAt[row("fell_trees").index] = ecs::simulationSeconds(world);
		history.lastDoneAt[row("gathering").index] = ecs::simulationSeconds(world);
		world.addComponent<ecs::WorkHistory>(ann, std::move(history));
		world.getSystem<ecs::TimeSystem>().skipTime(3.2 * ecs::kSimulationSecondsPerGameDay);
		reopen();

		using Lines = std::vector<Model::HoverLine>;
		const auto lines = [&](ecs::EntityID who, const char* id) { return model.cellHover(world, who, row(id)).lines; };
		EXPECT_EQ(
			model.cellHover(world, ann, row("fell_trees")),
			(Model::Hover{"Ann Lee: Fell trees", {{"Last done", "3 days ago"}, {"Tool", "TableAxe, has one"}, {"Skill", "Farming 3, Harvesting 0"}}})
		);
		EXPECT_EQ(lines(bob, "fell_trees"), (Lines{{"Last done", "Never"}, {"Tool", "TableAxe, has none"}, {"Skill", "Farming 0, Harvesting 0"}}));
		EXPECT_EQ(lines(bob, "clear_site"), (Lines{{"Last done", "Never"}, {"Tool", "TableAxe for some of it, has none"}, {"Skill", "Harvesting 0"}}));
		EXPECT_EQ(lines(ann, "gathering"), (Lines{{"Last done", "3 days ago"}})) << "a rock takes no axe, and the skills differ";
		EXPECT_EQ(lines(ann, "crafting"), (Lines{{"Last done", "Never"}, {"Skill", "Crafting 0"}})) << "all of it";
		EXPECT_EQ(model.cellHover(world, ecs::kEveryone, row("fell_trees")), Model::Hover{});

		const auto dimmed = [&](ecs::EntityID who, const char* id) { return model.cell(world, who, row(id)).dimmed; };
		EXPECT_FALSE(dimmed(ann, "fell_trees"));
		EXPECT_TRUE(dimmed(bob, "fell_trees")) << "Ann's axe is hers";
		EXPECT_FALSE(dimmed(bob, "clear_site")) << "a rock on the site he can clear";
		EXPECT_FALSE(dimmed(bob, "gathering"));
		addItem(world, *world.getComponent<ecs::Inventory>(bob), "TableFlintAxe", 1);
		passMinutes(1);
		EXPECT_TRUE(model.refresh(world)) << "drawn again";
		EXPECT_FALSE(dimmed(bob, "fell_trees"));
	}

	// Wherever the axe is, the dimmed cell, the hover's lines, the head, and the row's status say one thing of it. Bob may not
	// fell, so the row is Ann's alone.
	TEST_F(WorkPrioritiesModelTest, TheCellTheHoversAndTheStatusAgreeOnTheTool) {
		mark("chop", "TableTree");
		for (const ecs::EntityID who : {ann, bob}) {
			world.addComponent<ecs::Inventory>(who, ecs::Inventory::createForColonist());
			world.addComponent<ecs::Memory>(who, ecs::Memory{.owner = who});
			world.addComponent<ecs::Task>(who, ecs::Task{});
		}
		remembers(ann, "TableTree", kThere);
		press(bob, "fell_trees");
		findsNothing(ann);
		passMinutes(130);
		// From here no time passes, so neither runs: they are what a claim on a tool is read from.
		auto& decisions = world.registerSystem<ecs::AIDecisionSystem>(assets::AssetRegistry::Get(), assets::RecipeRegistry::Get());
		world.registerSystem<ecs::ActionSystem>(ecs::testing::shippedActions());

		const uint32_t			axe = assets::AssetRegistry::Get().getDefNameId("TableFlintAxe");
		const world::WorldPoint axeSpot = ecs::test::fromLanding(4.0F, 0.0F);
		const world::WorldPoint shelfSpot = ecs::test::fromLanding(0.0F, 6.0F);
		const auto				gives = [&](ecs::EntityID who) { addItem(world, *world.getComponent<ecs::Inventory>(who), "TableFlintAxe", 1); };
		const auto				claims = [&](ecs::EntityID who, std::initializer_list<ecs::Claim> held) {
			 ecs::Task& task = *world.getComponent<ecs::Task>(who);
			 task.instanceId = ecs::GoalTaskRegistry::Get().allocateClaimSeq();
			 for (const ecs::Claim& claim : held) {
				 ASSERT_TRUE(task.claims.push(claim));
			 }
			 decisions.appendClaims(who, task);
		};
		const auto hauls = [&](ecs::EntityID who) {
			gives(who);
			claims(who, {ecs::Claim::inbound(world.createEntity(), axe, 1), ecs::Claim::inFlight(marks.all().begin()->second.goalId, axe, 1)});
		};
		const auto liesLoose = [&] { return remembers(ann, "TableFlintAxe", axeSpot); };
		const auto onAShelf = [&] {
			const ecs::EntityID shelf = world.createEntity();
			ecs::setPosition(world, shelf, shelfSpot);
			world.addComponent<ecs::Appearance>(shelf, ecs::Appearance{"TableShelf"});
			addItem(world, world.addComponent<ecs::Inventory>(shelf, ecs::Inventory::createForStorage()), "TableFlintAxe", 1);
			world.addComponent<ecs::StorageConfiguration>(shelf);
			remembers(ann, "TableShelf", shelfSpot);
			ecs::storageChanged(world);
			return shelf;
		};

		struct Says {
			std::string tool;
			std::string whyNot;
			std::string head;
			std::string status;
			bool		dimmed = false;

			bool operator==(const Says&) const = default;
		};
		const Says hasNone{"TableAxe, has none", "Has no TableAxe", "Idle: has no TableAxe", "Missing TableAxe", true};
		const Says couldGetOne{"TableAxe, could get one", "Can't reach it", "Idle: nothing allowed within reach", "Nobody can reach it", false};
		const Says hasOne{"TableAxe, has one", couldGetOne.whyNot, couldGetOne.head, couldGetOne.status, false};
		struct Case {
			const char*			  where;
			std::function<void()> put;
			Says				  says;
		};
		for (const Case& each : {
				 Case{"nowhere", [] {}, hasNone},
				 Case{"loose", [&] { liesLoose(); }, couldGetOne},
				 Case{"on a shelf", [&] { onAShelf(); }, couldGetOne},
				 Case{"Bob's own", [&] { gives(bob); }, hasNone},
				 Case{"in Bob's load", [&] { hauls(bob); }, hasNone},
				 Case{"in Ann's load", [&] { hauls(ann); }, couldGetOne},
				 Case{"loose, and Bob on his way to it", [&] { claims(bob, {ecs::Claim::sourceQuantity(liesLoose(), axe, 1)}); }, hasNone},
				 Case{"on a shelf, and Bob on his way to it", [&] { claims(bob, {ecs::Claim::sourceQuantity(onAShelf(), axe, 1)}); }, hasNone},
				 Case{"loose, and Bob on his way to another",
					  [&] {
						  claims(bob, {ecs::Claim::sourceQuantity(onAShelf(), axe, 1)});
						  liesLoose();
					  },
					  couldGetOne},
				 Case{"Ann's own", [&] { gives(ann); }, hasOne},
			 }) {
			SCOPED_TRACE(each.where);
			each.put();
			(void)model.refresh(world);
			model.readNumbers(world);
			const std::vector<Model::HoverLine> lines = model.cellHover(world, ann, row("fell_trees")).lines;
			ASSERT_EQ(lines.size(), 4U);
			EXPECT_EQ(lines[1].says, each.says.tool);
			EXPECT_EQ(lines[3].says, each.says.whyNot);
			EXPECT_EQ(model.headHover(world, ann).lines.front().of, each.says.head);
			EXPECT_EQ(numbers("fell_trees").status, each.says.status);
			EXPECT_EQ(model.heldUp(world, row("fell_trees")).front(), (Model::HoverLine{"Ann Lee", each.says.whyNot}));
			EXPECT_EQ(model.cell(world, ann, row("fell_trees")).dimmed, each.says.dimmed);

			std::vector<ecs::EntityID> shelves;
			for (const auto [shelf, configuration] : world.view<ecs::StorageConfiguration>()) {
				shelves.push_back(shelf);
			}
			for (const ecs::EntityID shelf : shelves) {
				world.destroyEntity(shelf);
			}
			for (const ecs::EntityID who : {ann, bob}) {
				*world.getComponent<ecs::Inventory>(who) = ecs::Inventory::createForColonist();
				ecs::Task& task = *world.getComponent<ecs::Task>(who);
				task.claims = {};
				decisions.appendClaims(who, task);
			}
			world.getComponent<ecs::Memory>(ann)->forgetWorldEntity(axeSpot, axe);
			world.getComponent<ecs::Memory>(ann)->forgetWorldEntity(shelfSpot, assets::AssetRegistry::Get().getDefNameId("TableShelf"));
		}
	}

	TEST_F(WorkPrioritiesModelTest, ASearchOpensThePathToEachRowItFindsAndLeavesTheFolds) {
		using Ids = std::vector<std::string>;
		structureToTakeDown();
		press(ann, "stock_food");
		(void)model.refresh(world);
		model.toggleFold(row("hauling"));
		const Ids before = rowIds();
		ASSERT_FALSE(showsRow("stock_food"));

		model.setSearch(" WORKBENCH");
		EXPECT_TRUE(model.refresh(world));
		EXPECT_EQ(rowIds(), (Ids{"hauling", "supply", "supply_workbenches", "supply_workbench"})) << "with nothing going on in any";
		model.toggleFold(row("supply"));
		EXPECT_EQ(rowIds(), (Ids{"hauling", "supply"}));
		model.setSearch("food");
		EXPECT_EQ(rowIds(), (Ids{"food", "hauling", "stock", "stock_food"}));
		model.setSearch("workbenches");
		EXPECT_EQ(rowIds(), (Ids{"hauling", "supply", "supply_workbenches"})) << "a fold made in another search";
		model.setSearch("zebra");
		EXPECT_TRUE(model.rows().empty());
		model.setSearch(" ");
		EXPECT_EQ(rowIds(), before);
		model.setSearch(" fell   trees ");
		EXPECT_EQ(rowIds(), (Ids{"gathering", "fell_trees"}));
		model.setSearch("");

		// A filter of rows does the same.
		narrowTo({.changed = true});
		EXPECT_EQ(rowIds(), (Ids{"hauling", "stock", "stock_food"}));
		model.toggleFold(row("stock"));
		EXPECT_EQ(rowIds(), (Ids{"hauling", "stock"}));
		narrowTo({.openWork = true});
		EXPECT_EQ(rowIds(), (Ids{"construction", "deconstruct"}));
		model.toggleFold(row("construction"));
		narrowTo({.openWork = true, .colonists = {ann}});
		EXPECT_EQ(rowIds(), Ids{"construction"}) << "the columns changed, and not what he looks for";
		narrowTo({.changed = true, .colonists = {ann}});
		EXPECT_EQ(rowIds(), (Ids{"hauling", "stock", "stock_food"}));
		narrowTo({.colonists = {ann}});
		EXPECT_EQ(rowIds(), before) << "columns alone leave the rows and the folds";
	}

	TEST_F(WorkPrioritiesModelTest, FiltersNarrowTheRowsAndTheColumnsTogether) {
		using Ids = std::vector<std::string>;
		structureToTakeDown();
		press(ecs::kEveryone, "mine");
		press(ann, "mine");
		press(bob, "mine");
		(void)model.refresh(world);
		narrowTo({.changed = true});
		EXPECT_EQ(rowIds(), (Ids{"gathering", "mine"})) << "for a newcomer's sake alone";
		narrowTo({.changed = true, .colonists = {ann, bob}});
		EXPECT_TRUE(model.rows().empty()) << "neither differs";
		press(ann, "mine");
		(void)model.refresh(world);
		narrowTo({.openWork = true});
		EXPECT_TRUE(model.refresh(world));
		EXPECT_EQ(rowIds(), (Ids{"construction", "deconstruct"}));
		narrowTo({.changed = true});
		EXPECT_EQ(rowIds(), (Ids{"gathering", "mine"}));
		EXPECT_EQ(model.filterText(), "Changed");
		narrowTo({.openWork = true, .changed = true});
		EXPECT_TRUE(model.rows().empty());
		press(ann, "deconstruct");
		(void)model.refresh(world);
		EXPECT_EQ(rowIds(), (Ids{"construction", "deconstruct"})) << "one added";
		press(ann, "deconstruct");
		ecs::GoalTaskRegistry::Get().clear();
		(void)model.refresh(world);
		EXPECT_EQ(rowIds(), (Ids{"construction", "deconstruct"})) << "and not taken away";

		const ecs::EntityID cid = colonist("Cid Moss");
		press(cid, "mine");
		(void)model.refresh(world);
		narrowTo({.changed = true, .colonists = {bob, cid}});
		EXPECT_EQ(headings(), (std::vector<std::string>{"Everyone", "Bob", "Cid"}));
		EXPECT_TRUE(model.rows().empty()) << "only Ann differs";
		EXPECT_EQ(mark(ecs::kEveryone, "mine"), Mark::Mixed) << "the whole colony still";
		EXPECT_EQ(model.copyTargets(cid).front().id, ann);
		EXPECT_EQ(model.filterText(), "Changed, 2 colonists");
		narrowTo({.changed = true, .colonists = {ann}});
		EXPECT_EQ(rowIds(), (Ids{"gathering", "mine"}));
		model.setSearch("min");
		model.setShowsAll(true);
		EXPECT_EQ(rowIds(), (Ids{"gathering", "mine"}));
		EXPECT_EQ(model.filterText(), "Changed, Ann");

		world.destroyEntity(ann);
		(void)model.refresh(world);
		EXPECT_EQ(headings(), (std::vector<std::string>{"Everyone", "Bob", "Cid"})) << "nobody left to narrow it to";
		EXPECT_EQ(model.filterText(), "Changed");
		model.setShowsAll(false);
		reopen();
		EXPECT_EQ(model.filterText(), "");
		EXPECT_EQ(rowIds(), (Ids{"food", "crafting", "construction", "gathering", "mine", "hauling", "recreation"})) << "Everyone's is off still";
	}

	TEST_F(WorkPrioritiesModelTest, TheStatusNamesWhatIsMissing) {
		assets::AssetRegistry& definitions = assets::AssetRegistry::Get();
		assets::AssetDefinition plank;
		plank.defName = "TablePlank";
		plank.label = "Table Plank";
		plank.category = assets::ItemCategory::RawMaterial;
		plank.itemProperties = assets::ItemProperties{};
		definitions.registerTestDefinition(std::move(plank));
		assets::RecipeDef stool;
		stool.defName = "TableStool";
		stool.skillDefName = "Woodworking";
		stool.inputs = {{.defName = "TablePlank", .count = 4}};
		assets::RecipeRegistry::Get().registerTestRecipe(stool);
		world.registerSystem<ecs::CraftingGoalSystem>();
		const ecs::EntityID bench = world.createEntity();
		ecs::setPosition(world, bench, ecs::test::fromLanding(10.0F, 0.0F));
		world.addComponent<ecs::Appearance>(bench, ecs::Appearance{"Bench"});
		world.addComponent<ecs::Inventory>(bench, ecs::Inventory::createForStorage());
		world.addComponent<ecs::WorkQueue>(bench).addJob("TableStool");

		passMinutes(300);
		(void)model.refresh(world);
		EXPECT_EQ(numbers("woodworking").status, "Missing Table Plank");
		EXPECT_EQ(numbers("woodworking").tone, Model::Tone::Warning);
		EXPECT_EQ(model.heldUp(world, row("woodworking")).front(), (Model::HoverLine{"Ann Lee", "Missing Table Plank"}));
		EXPECT_EQ(model.headHover(world, ann).lines.front().of, "Idle: nothing allowed within reach") << "what the colony lacks is no tool of hers";

		for (const char* name : {"TableOak", "TablePine"}) {
			assets::AssetDefinition board;
			board.defName = name;
			board.category = assets::ItemCategory::RawMaterial;
			board.placement.groups = {"boards"};
			board.capabilities.carryable = assets::CarryableCapability{};
			board.itemProperties = assets::ItemProperties{};
			board.itemProperties->color.emplace();
			definitions.registerTestDefinition(std::move(board));
		}
		assets::RecipeDef shelf;
		shelf.defName = "TableShelf";
		shelf.skillDefName = "Woodworking";
		shelf.inputs = {{.count = 4, .group = "boards"}};
		assets::RecipeRegistry::Get().registerTestRecipe(shelf);
		*world.getComponent<ecs::WorkQueue>(bench) = ecs::WorkQueue{};
		world.getComponent<ecs::WorkQueue>(bench)->addJob("TableShelf");
		passMinutes(300);
		(void)model.refresh(world);
		EXPECT_EQ(numbers("woodworking").status, "Missing Any Boards");
		EXPECT_EQ(model.heldUp(world, row("woodworking")).front(), (Model::HoverLine{"Ann Lee", "Missing Any Boards"}));
	}

	TEST_F(WorkPrioritiesModelTest, TheTrendIsTheMostOpenInEachThreeHoursAndThenNow) {
		structureToTakeDown();
		structureToTakeDown();
		passMinutes(4 * 60);
		ecs::GoalTaskRegistry::Get().clear();
		structureToTakeDown();
		passMinutes(2 * 60);
		(void)model.refresh(world);
		EXPECT_EQ(numbers("deconstruct").trend, (std::vector<uint32_t>{2, 2, 2, 1})) << "the hours of 1 share three with one of 2";
		EXPECT_TRUE(numbers("mine").trend.empty()) << "nothing to draw, and nothing to draw again as the hours pass";
	}

} // namespace world_sim
