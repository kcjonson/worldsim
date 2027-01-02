#include "MarkRegistry.h"

#include "LandingPoints.test.h"
#include "systems/FootprintRectangle.test.h"
#include "systems/MarkSystem.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <optional>
#include <vector>
#include <world/coordinates/WorldPointTestSupport.h>

namespace ecs::test {

	namespace {

		constexpr assets::EntryHandle<assets::MarkEntry> kChop{0};
		constexpr assets::EntryHandle<assets::MarkEntry> kHarvest{1};
		constexpr uint32_t								 kBush = 7;
		constexpr EntityID								 kLowSite = 5;
		constexpr EntityID								 kHighSite = 9;

	} // namespace

	class MarkRegistryTest : public ::testing::Test {
	  protected:
		void SetUp() override { GoalTaskRegistry::Get().clear(); }
		void TearDown() override {
			registry.clear();
			GoalTaskRegistry::Get().clear();
		}

		static uint64_t buildRoot(GoalType type = GoalType::Build) {
			GoalTask root;
			root.destinationPosition = kLanding;
			root.type = type;
			root.owner = GoalOwner::ConstructionGoalSystem;
			return GoalTaskRegistry::Get().createGoal(std::move(root));
		}

		static MarkRegion region(EntityID owner, uint64_t root, glm::vec2 min = {0.0F, 0.0F}, glm::vec2 max = {10.0F, 10.0F}) {
			return MarkRegion{.owner = owner, .rootGoalId = root, .footprint = rectangleFootprint(min, max)};
		}

		static std::vector<RegionThing> bushesAt(std::initializer_list<glm::vec2> places) {
			std::vector<RegionThing> things;
			for (const glm::vec2 at : places) {
				things.push_back({.kind = kHarvest, .defNameId = kBush, .position = kLanding + at});
			}
			return things;
		}

		[[nodiscard]] const Mark* markAt(glm::vec2 at) const { return registry.find(placeKey(kLanding + at, kBush)); }

		static const GoalTask* goalOf(const Mark* mark) { return mark != nullptr ? GoalTaskRegistry::Get().getGoal(mark->goalId) : nullptr; }

		MarkRegistry registry;
	};

	// A thing a region has carried off is bound for where it is set down, which follows what the region last named; with
	// nowhere named its goal stands on the region.
	TEST_F(MarkRegistryTest, AMarksGoalFollowsWhereItsRegionSetsTheThingDown) {
		const glm::vec2			 at{2.0F, 2.0F};
		const MarkRegion		 site = region(kLowSite, buildRoot());
		std::vector<RegionThing> things = bushesAt({at});
		things.front().setDownAt = kLanding + glm::vec2{-0.5F, 2.0F};
		registry.keepRegion(site, things, 0.0);
		ASSERT_NE(goalOf(markAt(at)), nullptr);
		const uint64_t goalId = markAt(at)->goalId;
		EXPECT_EQ(goalOf(markAt(at))->destinationPosition, *things.front().setDownAt);

		things.front().setDownAt = kLanding + glm::vec2{2.0F, -0.5F};
		(void)registry.takeUnread();
		registry.keepRegion(site, things, 1.0);
		EXPECT_EQ(markAt(at)->goalId, goalId);
		EXPECT_EQ(goalOf(markAt(at))->destinationPosition, *things.front().setDownAt);
		EXPECT_EQ(registry.takeUnread().size(), 1U) << "its wait is read again";
		registry.keepRegion(site, things, 2.0);
		EXPECT_TRUE(registry.takeUnread().empty());

		things.front().setDownAt.reset();
		registry.keepRegion(site, things, 3.0);
		EXPECT_EQ(goalOf(markAt(at))->destinationPosition, site.footprint.interiorPoint());
	}

	// Two crates of one kind on one spot have one key: one is marked, whichever the scan lists first, and the other once that
	// one is gone, under a goal of its own.
	TEST_F(MarkRegistryTest, OfTwoCratesOnOneSpotOneIsMarkedAtATime) {
		const glm::vec2			 at{2.0F, 2.0F};
		const MarkRegion		 site = region(kLowSite, buildRoot());
		std::vector<RegionThing> things = bushesAt({at, at});
		things[0].crate = 21;
		things[1].crate = 22;
		registry.keepRegion(site, things, 0.0);
		const uint64_t goalId = markAt(at)->goalId;
		EXPECT_EQ(goalOf(markAt(at))->destinationEntity, 21U);

		std::ranges::reverse(things);
		registry.keepRegion(site, things, 1.0);
		EXPECT_EQ(markAt(at)->goalId, goalId) << "he may be carrying it";

		things.pop_back();
		registry.keepRegion(site, things, 2.0);
		EXPECT_EQ(goalOf(markAt(at))->destinationEntity, 22U);
		EXPECT_EQ(registry.size(), 1U);
		EXPECT_EQ(registry.regionMarkCount(kLowSite), 1U);
	}

	// Two things a few centimetres apart may lie at one place and on two parts. Without it the mark goes with the first of
	// them, or stays on a crate that is gone.
	TEST_F(MarkRegistryTest, APlaceOnTwoPartsIsMarkedWhileEitherHoldsAThing) {
		const glm::vec2			 at{2.0F, 2.0F};
		const MarkRegion		 field = region(kLowSite, buildRoot(GoalType::Field));
		std::vector<RegionThing> things = bushesAt({at});
		registry.keepRegion(field, things, 0.0, 0);
		registry.keepRegion(field, things, 0.0, 1);
		EXPECT_EQ(registry.regionMarkCount(kLowSite), 1U);
		const uint64_t goalId = markAt(at)->goalId;
		registry.keepRegion(field, {}, 1.0, 0);
		ASSERT_NE(markAt(at), nullptr);
		EXPECT_EQ(markAt(at)->goalId, goalId);
		registry.keepRegion(field, {}, 1.0, 1);
		EXPECT_EQ(markAt(at), nullptr);

		const auto keepCrate = [&](EntityID crate, std::size_t part) {
			things[0].crate = crate;
			registry.keepRegion(field, things, 2.0, part);
			return goalOf(markAt(at))->destinationEntity;
		};
		EXPECT_EQ(keepCrate(21, 0), 21U);
		EXPECT_EQ(keepCrate(22, 1), 21U);
		EXPECT_EQ(keepCrate(23, 0), 23U) << "the first is gone, and another lies there";
	}

	// Without it two fields, each with a crate at the line between them, take the mark from each other at every look, and whoever
	// carries one off loses his goal each time.
	TEST_F(MarkRegistryTest, OfTwoCratesOnOneSpotOfTwoRegionsOneIsMarkedAtATime) {
		const glm::vec2	 at{2.0F, 2.0F};
		const MarkRegion low = region(kLowSite, buildRoot(GoalType::Field));
		const MarkRegion high = region(kHighSite, buildRoot(GoalType::Field));
		const auto		 look = [&](const MarkRegion& field, EntityID crate) {
			std::vector<RegionThing> things = bushesAt({at});
			things.front().crate = crate;
			registry.keepRegion(field, things, 0.0);
			return goalOf(markAt(at));
		};
		ASSERT_NE(look(low, 21), nullptr);
		const uint64_t goalId = markAt(at)->goalId;
		for (int round = 0; round < 2; ++round) {
			ASSERT_NE(look(high, 22), nullptr);
			EXPECT_EQ(markAt(at)->goalId, goalId);
			EXPECT_EQ(goalOf(markAt(at))->destinationEntity, 21U);
			ASSERT_NE(look(low, 21), nullptr);
			EXPECT_EQ(markAt(at)->goalId, goalId);
		}
		registry.keepRegion(low, {}, 1.0);
		const GoalTask* const next = look(high, 22);
		ASSERT_NE(next, nullptr);
		EXPECT_EQ(next->destinationEntity, 22U) << "the first is gone";
		EXPECT_EQ(registry.regionMarkCount(kHighSite), 1U);
	}

	// A region joining a mark the player placed keeps his kind and moves the mark's goal under the region's root in place:
	// the same goal, so a cut under way on it carries on. Its wait is read again for its new owner.
	TEST_F(MarkRegistryTest, ARegionJoiningThePlayersMarkKeepsHisKindAndItsGoal) {
		const glm::vec2 at{2.0F, 2.0F};
		const uint64_t	goalId = registry.mark(kChop, kBush, kLanding + at, 0.0).goalId;
		registry.setWait(placeKey(kLanding + at, kBush), MarkWait::NotRipe);
		const uint64_t root = buildRoot();
		EXPECT_EQ(registry.takeUnread(), std::vector<MarkTarget>{placeKey(kLanding + at, kBush)}) << "a new mark is read at once";

		registry.keepRegion(region(kLowSite, root), bushesAt({at}), 1.0);

		const Mark* mark = markAt(at);
		ASSERT_NE(mark, nullptr);
		EXPECT_EQ(mark->kind, kChop) << "the player's kind";
		EXPECT_TRUE(mark->byPlayer);
		EXPECT_EQ(mark->owner(), MarkOwner::Region);
		EXPECT_EQ(mark->goalId, goalId) << "re-parented in place";
		EXPECT_EQ(registry.takeUnread(), std::vector<MarkTarget>{placeKey(kLanding + at, kBush)}) << "its wait is read again";
		const GoalTask* goal = goalOf(mark);
		ASSERT_NE(goal, nullptr);
		EXPECT_EQ(goal->parentGoalId, std::optional(root));
		EXPECT_TRUE(goal->marked->region.has_value());
		EXPECT_EQ(GoalTaskRegistry::Get().rootOf(goalId), root);
		ASSERT_EQ(GoalTaskRegistry::Get().getChildGoals(root).size(), 1U);
	}

	// What is drawn follows a thing being marked at all, whoever owns the mark: a region's mark is drawn, the player
	// joining or leaving it changes nothing drawn, and the last owner leaving undraws it.
	TEST_F(MarkRegistryTest, AThingIsDrawnMarkedWhileAnyoneMarksIt) {
		const glm::vec2 at{2.0F, 2.0F};
		const uint64_t	root = buildRoot();
		const auto		drawnKinds = [&] {
			 std::vector<assets::EntryHandle<assets::MarkEntry>> kinds;
			 for (const MarkRegistry::Change& change : registry.takeChanges()) {
				 EXPECT_EQ(change.defNameId, kBush);
				 kinds.push_back(change.kind);
			 }
			 return kinds;
		};

		registry.keepRegion(region(kLowSite, root), bushesAt({at}), 0.0);
		EXPECT_EQ(drawnKinds(), std::vector{kHarvest}) << "a region's mark is drawn";

		registry.mark(kHarvest, kBush, kLanding + at, 1.0);
		EXPECT_TRUE(registry.unmark(placeKey(kLanding + at, kBush)));
		EXPECT_TRUE(drawnKinds().empty()) << "the player joining and leaving the region's mark draws nothing new";

		registry.dropRegion(kLowSite);
		EXPECT_EQ(drawnKinds(), std::vector<assets::EntryHandle<assets::MarkEntry>>{{}}) << "no owner left: drawn unmarked";

		registry.mark(kChop, kBush, kLanding + at, 2.0);
		registry.keepRegion(region(kLowSite, root), bushesAt({at}), 3.0);
		registry.dropRegion(kLowSite);
		EXPECT_EQ(drawnKinds(), std::vector{kChop}) << "the player's mark is drawn, and the region passing through moves nothing";
	}

	// The region going leaves the player's mark standing, his own again, its goal the same one with no parent.
	TEST_F(MarkRegistryTest, ThePlayersMarkSurvivesTheRegionLeaving) {
		const glm::vec2 kept{2.0F, 2.0F};
		const glm::vec2 dropped{4.0F, 4.0F};
		const uint64_t	goalId = registry.mark(kChop, kBush, kLanding + kept, 0.0).goalId;
		const uint64_t	root = buildRoot();
		registry.keepRegion(region(kLowSite, root), bushesAt({kept, dropped}), 1.0);

		registry.keepRegion(region(kLowSite, root), bushesAt({dropped}), 2.0);
		const Mark* mark = markAt(kept);
		ASSERT_NE(mark, nullptr) << "the scan no longer finding it leaves the player's";
		EXPECT_EQ(mark->owner(), MarkOwner::Player);
		EXPECT_EQ(mark->goalId, goalId);
		EXPECT_EQ(goalOf(mark)->parentGoalId, std::nullopt);
		EXPECT_FALSE(goalOf(mark)->marked->region.has_value());

		registry.dropRegion(kLowSite);
		EXPECT_EQ(markAt(dropped), nullptr) << "the region's alone goes with it";
		ASSERT_NE(markAt(kept), nullptr);
		EXPECT_EQ(markAt(kept)->goalId, goalId);
		EXPECT_TRUE(GoalTaskRegistry::Get().getChildGoals(root).empty());
	}

	// Two regions on one thing: the lower entity leads, and its leaving hands the goal, the same one, to the other.
	TEST_F(MarkRegistryTest, TheLowerRegionLeadsAndItsLeavingHandsTheGoalOn) {
		const glm::vec2 at{2.0F, 2.0F};
		const uint64_t	highRoot = buildRoot();
		const uint64_t	lowRoot = buildRoot();
		registry.keepRegion(region(kHighSite, highRoot), bushesAt({at}), 0.0);
		const uint64_t goalId = markAt(at)->goalId;
		EXPECT_EQ(goalOf(markAt(at))->parentGoalId, std::optional(highRoot));

		registry.keepRegion(region(kLowSite, lowRoot), bushesAt({at}), 1.0);
		ASSERT_EQ(markAt(at)->regions, (std::vector<EntityID>{kLowSite, kHighSite}));
		EXPECT_EQ(markAt(at)->goalId, goalId);
		EXPECT_EQ(goalOf(markAt(at))->parentGoalId, std::optional(lowRoot)) << "the lower leads";
		EXPECT_EQ(goalOf(markAt(at))->marked->region, std::optional(kLowSite));

		registry.dropRegion(kLowSite);
		ASSERT_NE(markAt(at), nullptr);
		EXPECT_EQ(markAt(at)->goalId, goalId);
		EXPECT_EQ(goalOf(markAt(at))->parentGoalId, std::optional(highRoot));
		EXPECT_EQ(goalOf(markAt(at))->marked->region, std::optional(kHighSite));
		EXPECT_TRUE(GoalTaskRegistry::Get().getChildGoals(lowRoot).empty());

		registry.dropRegion(kHighSite);
		EXPECT_EQ(markAt(at), nullptr);
		EXPECT_EQ(GoalTaskRegistry::Get().getGoal(goalId), nullptr);
	}

	// A footprint cut smaller lets go the mark it no longer covers, its goal with it (a cut walking to it is withdrawn),
	// and the mark it keeps follows the new outline with the same goal.
	TEST_F(MarkRegistryTest, AReshapeLetsGoTheMarkItNoLongerCovers) {
		const glm::vec2 inside{2.0F, 2.0F};
		const glm::vec2 cutOff{8.0F, 8.0F};
		const uint64_t	root = buildRoot();
		registry.keepRegion(region(kLowSite, root), bushesAt({inside, cutOff}), 0.0);
		const uint64_t keptGoal = markAt(inside)->goalId;
		const uint64_t walkedTo = markAt(cutOff)->goalId;

		const MarkRegion smaller = region(kLowSite, root, {0.0F, 0.0F}, {5.0F, 5.0F});
		registry.keepRegion(smaller, bushesAt({inside}), 1.0);
		EXPECT_EQ(markAt(cutOff), nullptr);
		EXPECT_EQ(GoalTaskRegistry::Get().getGoal(walkedTo), nullptr) << "its goal goes, so the cut under way stops";
		ASSERT_NE(markAt(inside), nullptr);
		EXPECT_EQ(markAt(inside)->goalId, keptGoal);
		EXPECT_EQ(goalOf(markAt(inside))->destinationPosition, smaller.footprint.interiorPoint());

		const uint64_t version = registry.version();
		registry.keepRegion(smaller, bushesAt({inside}), 2.0);
		EXPECT_EQ(registry.version(), version);
	}

	// A hole opened in the region's floor is a change of its outline: its marks' goals lead to ground it still has.
	TEST_F(MarkRegistryTest, AHoleInTheRegionMovesWhereItsGoalsLead) {
		const uint64_t root = buildRoot();
		MarkRegion	   site = region(kLowSite, root);
		registry.keepRegion(site, bushesAt({{1.0F, 1.0F}}), 0.0);
		const world::WorldPoint before = goalOf(markAt({1.0F, 1.0F}))->destinationPosition;
		const world::Frame		frame = world::Frame::at(kLanding);
		site.footprint = FootprintBounds{
			site.footprint.ring, std::vector<world::PointRing>{frame.ring({{4000, 4000}, {4000, 6000}, {6000, 6000}, {6000, 4000}})}
		};
		ASSERT_NE(site.footprint.interiorPoint(), before);
		registry.keepRegion(site, bushesAt({{1.0F, 1.0F}}), 1.0);
		EXPECT_EQ(goalOf(markAt({1.0F, 1.0F}))->destinationPosition, site.footprint.interiorPoint());
	}

	// The count is the things the region marks, and a pass that finds what the last one did touches nothing.
	TEST_F(MarkRegistryTest, RegionMarkCountAndAnUnchangedPass) {
		const uint64_t root = buildRoot();
		EXPECT_EQ(registry.regionMarkCount(kLowSite), 0U);
		registry.keepRegion(region(kLowSite, root), bushesAt({{1.0F, 1.0F}, {2.0F, 2.0F}, {3.0F, 3.0F}}), 0.0);
		EXPECT_EQ(registry.regionMarkCount(kLowSite), 3U);
		EXPECT_EQ(registry.regionMarkCount(kHighSite), 0U);

		const uint64_t version = registry.version();
		registry.keepRegion(region(kLowSite, root), bushesAt({{1.0F, 1.0F}, {2.0F, 2.0F}, {3.0F, 3.0F}}), 1.0);
		EXPECT_EQ(registry.version(), version);

		registry.keepRegion(region(kLowSite, root), bushesAt({{1.0F, 1.0F}}), 2.0);
		EXPECT_EQ(registry.regionMarkCount(kLowSite), 1U);
		registry.dropRegion(kLowSite);
		EXPECT_EQ(registry.regionMarkCount(kLowSite), 0U);
		EXPECT_TRUE(registry.empty());
	}

	// The player's mark taken on by a site or a field, then left by it, is filed by what it is for all along, and is gone when it goes.
	TEST_F(MarkRegistryTest, AMarkIsFiledByWhatItIsForAsItsOwnersChange) {
		const auto filed = [&] {
			std::vector<MarkedFor> purposes;
			GoalTaskRegistry::Get().forEachMarkedPlaceGroup(kChop, [&](MarkedPlaceGroup group, const GoalTask&) { purposes.push_back(group.purpose); });
			return purposes;
		};
		struct Taken {
			std::optional<GoalType> root;
			MarkedFor				purpose;
		};
		for (const Taken& taken :
			 {Taken{GoalType::Build, MarkedFor::BuildSite},
			  Taken{GoalType::Deconstruct, MarkedFor::FloorRemoval},
			  Taken{GoalType::Field, MarkedFor::Field},
			  Taken{GoalType::PlacePackaged, MarkedFor::Placement},
			  Taken{std::nullopt, MarkedFor::Doorway}}) {
			MarkRegion site = region(kLowSite, 0);
			site.rootGoalId = taken.root.has_value() ? std::optional(buildRoot(*taken.root)) : std::nullopt;
			(void)registry.mark(kChop, kBush, kLanding + glm::vec2{1.0F, 1.0F}, 0.0);
			EXPECT_EQ(filed(), std::vector{MarkedFor::Player});
			registry.keepRegion(site, bushesAt({{1.0F, 1.0F}}), 0.0);
			EXPECT_EQ(filed(), std::vector{taken.purpose});
			registry.dropRegion(kLowSite);
			EXPECT_EQ(filed(), std::vector{MarkedFor::Player});
			registry.unmarkAll();
			EXPECT_TRUE(filed().empty());
		}
	}

	// A region with no root, a doorway: its marks' goals have no parent, and stay while others' goals go, until it is dropped.
	TEST_F(MarkRegistryTest, ARegionWithNoRootKeepsItsMarksUntilItIsDropped) {
		MarkRegion doorway = region(kLowSite, 0);
		doorway.rootGoalId.reset();
		const uint64_t other = buildRoot();
		registry.keepRegion(doorway, bushesAt({{1.0F, 1.0F}}), 0.0);
		const GoalTask* goal = goalOf(markAt({1.0F, 1.0F}));
		ASSERT_NE(goal, nullptr);
		EXPECT_FALSE(goal->parentGoalId.has_value());
		EXPECT_EQ(markedFor(*goal), MarkedFor::Doorway);

		GoalTaskRegistry::Get().removeGoalWithChildren(other);
		registry.forgetOrphans();
		EXPECT_NE(goalOf(markAt({1.0F, 1.0F})), nullptr);

		registry.dropRegion(kLowSite);
		EXPECT_TRUE(registry.empty());
		EXPECT_EQ(GoalTaskRegistry::Get().goalCount(), 0U);

		// Joined by a site, it is the first owner's work, and its own again once that one leaves.
		const uint64_t root = buildRoot();
		registry.keepRegion(region(kLowSite, root), bushesAt({{1.0F, 1.0F}}), 1.0);
		doorway.owner = kHighSite;
		registry.keepRegion(doorway, bushesAt({{1.0F, 1.0F}}), 1.0);
		EXPECT_EQ(markedFor(*goalOf(markAt({1.0F, 1.0F}))), MarkedFor::BuildSite);
		registry.dropRegion(kLowSite);
		EXPECT_EQ(markedFor(*goalOf(markAt({1.0F, 1.0F}))), MarkedFor::Doorway);
	}

	// A harvest that removes the thing completes its mark for every owner. One that leaves it standing to regrow completes
	// only the player's: a region's mark stays, the same goal, until the thing is cleared.
	TEST_F(MarkRegistryTest, AHarvestSettlesARegionsMarkOnlyWhenItRemovesTheThing) {
		MarkSystem		system;
		MarkRegistry&	marks = system.registry();
		const glm::vec2 playerOnly{2.0F, 2.0F};
		const glm::vec2 shared{4.0F, 4.0F};
		const PlaceKey	playerKey = placeKey(kLanding + playerOnly, kBush);
		const PlaceKey	sharedKey = placeKey(kLanding + shared, kBush);
		const uint64_t	root = buildRoot();
		const auto		markBoth = [&] {
			marks.mark(kHarvest, kBush, kLanding + playerOnly, 0.0);
			marks.mark(kHarvest, kBush, kLanding + shared, 0.0);
			marks.keepRegion(region(kLowSite, root), bushesAt({shared}), 0.0);
		};

		markBoth();
		const uint64_t sharedGoal = marks.find(sharedKey)->goalId;
		system.harvested(playerKey, false);
		EXPECT_EQ(marks.find(playerKey), nullptr) << "a regrowth harvest completes the player's own mark";
		system.harvested(sharedKey, false);
		ASSERT_NE(marks.find(sharedKey), nullptr) << "a regrowth harvest leaves the region's mark";
		EXPECT_FALSE(marks.find(sharedKey)->byPlayer) << "the player's ask is done";
		EXPECT_EQ(marks.find(sharedKey)->goalId, sharedGoal);
		EXPECT_EQ(marks.regionMarkCount(kLowSite), 1U);

		marks.clear();
		markBoth();
		system.harvested(playerKey, true);
		EXPECT_EQ(marks.find(playerKey), nullptr);
		system.harvested(sharedKey, true);
		EXPECT_EQ(marks.find(sharedKey), nullptr) << "removed: done for every owner";
		EXPECT_EQ(marks.regionMarkCount(kLowSite), 0U);
		marks.clear();
	}

	// A site's root goal removed with its children takes its marks' goals with it: the marks are forgotten, and the
	// player's own mark elsewhere, whose goal has no parent, stays.
	TEST_F(MarkRegistryTest, ASiteRootRemovedWithItsChildrenForgetsItsMarks) {
		const glm::vec2 own{20.0F, 20.0F};
		registry.mark(kChop, kBush, kLanding + own, 0.0);
		const uint64_t root = buildRoot();
		registry.keepRegion(region(kLowSite, root), bushesAt({{2.0F, 2.0F}, {4.0F, 4.0F}}), 1.0);
		registry.forgetOrphans();
		ASSERT_EQ(registry.size(), 3U);

		GoalTaskRegistry::Get().removeGoalWithChildren(root);
		registry.forgetOrphans();
		EXPECT_EQ(registry.size(), 1U);
		EXPECT_NE(markAt(own), nullptr);
		EXPECT_EQ(registry.regionMarkCount(kLowSite), 0U);
	}

	// The goal registry cleared (a new game: goal ids start over) forgets every mark, the player's and a region's.
	TEST_F(MarkRegistryTest, AGoalRegistryClearForgetsEveryMark) {
		registry.mark(kChop, kBush, kLanding + glm::vec2(20.0F, 20.0F), 0.0);
		registry.keepRegion(region(kLowSite, buildRoot()), bushesAt({{2.0F, 2.0F}}), 1.0);
		registry.forgetOrphans();
		ASSERT_EQ(registry.size(), 2U);

		GoalTaskRegistry::Get().clear();
		// A goal made since takes the first id again, which a mark's goal had.
		buildRoot();
		registry.forgetOrphans();
		EXPECT_TRUE(registry.empty());
	}

} // namespace ecs::test
