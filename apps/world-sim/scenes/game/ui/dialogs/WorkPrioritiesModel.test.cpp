// The work table's rules: what a press sets, what a cell shows, folding, copying, and who has a column.

#include "WorkPrioritiesModel.h"

#include <ecs/ColonyMembership.h>
#include <ecs/ShippedConfig.test.h>
#include <ecs/WorkPriorities.h>
#include <ecs/components/Colonist.h>
#include <ecs/components/Mood.h>
#include <ecs/components/Skills.h>

#include <gtest/gtest.h>

#include <algorithm>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace world_sim {

	class WorkPrioritiesModelTest : public ::testing::Test {
	  protected:
		using Model = WorkPrioritiesModel;
		using Mark = WorkPrioritiesModel::Mark;
		using Row = WorkPrioritiesModel::RowHandle;

		void SetUp() override {
			ann = colonist("Ann Lee");
			bob = colonist("Bob Reyes");
			(void)model.refresh(world);
		}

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

		[[nodiscard]] std::vector<std::string> headings() const {
			std::vector<std::string> shown;
			for (const Model::Column& column : model.columns()) {
				shown.push_back(column.heading);
			}
			return shown;
		}

		const assets::EntryLibrary& entries = ecs::testing::shippedEntries();
		ecs::World					world;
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
		model.setMode(Model::Mode::Detailed);
		EXPECT_EQ(level(ann, "mine"), 5) << "the press's own on";
		EXPECT_EQ(level(ann, "supply_workbench"), 2) << "a cell not pressed keeps its number";
		EXPECT_EQ(mark(ann, "hauling"), Mark::Mixed);
		EXPECT_EQ(mark(ecs::kEveryone, "supply"), Mark::Mixed);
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

	TEST_F(WorkPrioritiesModelTest, AFoldHidesItsBranchAndKeepsTheFoldsUnderIt) {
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

	// Each shipped entry's own skill, its action's work rate, or its action's skill, as the decision scores it.
	TEST_F(WorkPrioritiesModelTest, ARowShowsTheSkillItsWorkIsScoredWith) {
		ecs::Skills skills;
		skills.setLevel("Crafting", 7.6F);
		skills.setLevel("Construction", 4.0F);
		world.addComponent<ecs::Skills>(ann, std::move(skills));

		const auto skill = [&](ecs::EntityID column, const char* id) { return model.cell(world, column, row(id)).skill; };
		EXPECT_EQ(skill(ann, "woodworking"), 7);
		EXPECT_EQ(skill(ann, "raise_structures"), 4);
		EXPECT_EQ(skill(bob, "woodworking"), 0) << "untrained";
		EXPECT_EQ(skill(ann, "crafting"), std::nullopt) << "a row with rows under it";
		EXPECT_EQ(skill(ann, "stock_food"), std::nullopt) << "carrying uses none";
		EXPECT_EQ(skill(ecs::kEveryone, "woodworking"), std::nullopt);
	}

} // namespace world_sim
