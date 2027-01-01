#include "StripSystem.h"

#include "../EntityPosition.h"
#include "../GoalTaskRegistry.h"
#include "../LandingPoints.test.h"
#include "../World.h"
#include "../components/Packaged.h"
#include "../components/StorageConfiguration.h"
#include "../components/Task.h"

#include <construction/ConstructionPoints.test.h>
#include <core/Vec2i64.h>
#include <fields/FieldStore.h>
#include <fields/FieldTestSupport.h>
#include <fields/WorkedGround.h>

#include <gtest/gtest.h>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <map>
#include <memory>
#include <span>
#include <tuple>
#include <utility>
#include <vector>

namespace ecs::test {

	namespace {

		using fields::StripKey;

		constexpr float kRounding = 0.01F;

		geometry::Ring rectangle(std::int64_t lowX, std::int64_t lowY, std::int64_t highX, std::int64_t highY) {
			return {{lowX, lowY}, {highX, lowY}, {highX, highY}, {lowX, highY}};
		}

		/// A field whose ground taken is the test's to set. Its rows run east from the landing, so millimetres in the
		/// landing's frame are those of the rows until they are turned.
		class StripSystemTest : public ::testing::Test {
		  protected:
			void SetUp() override {
				GoalTaskRegistry::Get().clear();
				strips = &world->registerSystem<StripSystem>();
				strips->setFields(&store, &worked);
				strips->setGroundTaken([this](EntityID field) { return std::span<const TileGround>(tiles[field]); });
			}
			void TearDown() override {
				world.reset();
				GoalTaskRegistry::Get().clear();
			}

			/// 40 m along the rows and 4 m across, on two tiles that meet 25 m along: the third segment lies on both.
			EntityID drawField() {
				const fields::FieldStore::Added added = store.add(frame, rectangle(0, 0, 40'000, 4000), 0);
				EXPECT_EQ(added.refusal, "");
				const EntityID entity = world->createEntity();
				store.setEntity(added.id, entity);
				GoalTask goal;
				goal.type = GoalType::Field;
				goal.owner = GoalOwner::ConstructionGoalSystem;
				goal.destinationEntity = entity;
				goal.destinationPosition = kLanding;
				goal.status = GoalStatus::Blocked;
				root = GoalTaskRegistry::Get().createGoal(std::move(goal));
				tiles[entity] = {
					{.corners = frame.ring(rectangle(0, 0, 25'000, 4000)), .known = true},
					{.corners = frame.ring(rectangle(25'000, 0, 40'000, 4000)), .known = true},
				};
				return entity;
			}

			void step(int updates) {
				for (int update = 0; update < updates; ++update) {
					strips->update(0.0F);
				}
			}

			/// Enough for every strip there is.
			void settle() { step(30); }

			void take(EntityID field, std::size_t tile, std::vector<GroundTaken> taken) {
				tiles[field][tile].taken = std::move(taken);
				++tiles[field][tile].revision;
			}

			static StripKey keyOf(EntityID field, std::int32_t band, std::int32_t segment, std::int32_t rows = 0) {
				return {.field = field, .rowMillidegrees = rows, .band = band, .segment = segment};
			}

			[[nodiscard]] float metersAlong(const world::WorldPoint& place) const { return frame.meters(place).x; }

			static const GoalTask* tillGoal() {
				const std::vector<const GoalTask*> goals = GoalTaskRegistry::Get().getGoalsOfType(GoalType::Till);
				EXPECT_LE(goals.size(), 1U);
				return goals.empty() ? nullptr : goals.front();
			}

			world::Frame								frame = construction::test::landingFrame();
			fields::FieldStore							store{fields::test::kRules};
			fields::WorkedGround						worked;
			std::map<EntityID, std::vector<TileGround>> tiles;
			std::uint64_t								root = 0;
			std::unique_ptr<World>						world = std::make_unique<World>();
			StripSystem*								strips = nullptr;
		};

	} // namespace

	// Without it a new field is all open at first, its trees and boulders with it.
	TEST_F(StripSystemTest, AStripIsOpenOnceAllItsGroundIsKnown) {
		const EntityID field = drawField();
		tiles[field][1].known = false;
		settle();
		EXPECT_EQ(strips->openStrips(field).size(), 8U);
		ASSERT_NE(strips->find(keyOf(field, 3, 1)), nullptr);
		EXPECT_NEAR(strips->find(keyOf(field, 3, 1))->squareMeters, strips->wholeStripSquareMeters(), kRounding);
		EXPECT_EQ(strips->find(keyOf(field, 3, 2)), nullptr) << "half of it is on the tile not read";
		tiles[field][1].known = true;
		settle();
		EXPECT_EQ(strips->openStrips(field).size(), 16U);
		EXPECT_TRUE(std::ranges::is_sorted(strips->openStrips(field), {}, &OpenStrip::key));
		const std::uint64_t before = strips->stripsToChoose(field)->version();
		tiles[field][0].known = false;
		step(1);
		EXPECT_EQ(strips->openStrips(field).size(), 4U) << "gone at once";
		EXPECT_NE(strips->stripsToChoose(field)->version(), before);
	}

	// Without it one log stops a strip for hours, or the half metre it lay on is never tilled.
	TEST_F(StripSystemTest, WhatLiesOnAStripClosesItsHalfMetreUntilItIsGone) {
		const EntityID field = drawField();
		take(field, 0, {{.position = frame.point(geometry::Vec2i64{200, 1500})}});
		settle();
		ASSERT_NE(strips->find(keyOf(field, 1, 0)), nullptr);
		EXPECT_NEAR(metersAlong(strips->find(keyOf(field, 1, 0))->firstEnd), 0.5F, kRounding);
		EXPECT_NEAR(metersAlong(strips->find(keyOf(field, 1, 0))->lastEnd), 10.0F, kRounding);
		EXPECT_NEAR(metersAlong(strips->find(keyOf(field, 0, 0))->firstEnd), 0.0F, kRounding);
		EXPECT_NEAR(strips->find(keyOf(field, 1, 0))->squareMeters, 9.5F, kRounding);

		const std::size_t	cut = strips->stripsCut();
		const std::uint64_t version = strips->stripsToChoose(field)->version();
		take(field, 0, {});
		settle();
		EXPECT_NE(strips->stripsToChoose(field)->version(), version);
		EXPECT_NEAR(metersAlong(strips->find(keyOf(field, 1, 0))->firstEnd), 0.0F, kRounding);
		EXPECT_EQ(strips->stripsCut(), cut + 1) << "only the strip it lay on";

		// A wall of things across it from end to end.
		take(field, 0, {{.position = kLanding, .outline = frame.ring(rectangle(-500, 1100, 10'400, 1900))}});
		settle();
		EXPECT_EQ(strips->find(keyOf(field, 1, 0)), nullptr);
		EXPECT_NEAR(metersAlong(strips->find(keyOf(field, 1, 1))->firstEnd), 10.5F, kRounding);
	}

	// Without it two machines cut different strips, or a slow one leaves others out.
	TEST_F(StripSystemTest, TheSameStripsOpenHoweverManyAreCutAnUpdate) {
		const EntityID field = drawField();
		take(field, 0, {{.position = frame.point(geometry::Vec2i64{12'200, 2500})}});
		const auto cutAt = [&](std::size_t count) {
			StripSystem system;
			system.setWorld(world.get());
			system.setFields(&store, &worked);
			system.setGroundTaken([this](EntityID of) { return std::span<const TileGround>(tiles[of]); });
			system.setStripsCutPerUpdate(count);
			for (int update = 0; update < 30; ++update) {
				const std::size_t before = system.stripsCut();
				system.update(0.0F);
				EXPECT_LE(system.stripsCut() - before, count);
			}
			std::vector<std::tuple<StripKey, world::WorldPoint, world::WorldPoint>> open;
			for (const OpenStrip& strip : system.openStrips(field)) {
				open.emplace_back(strip.key, strip.firstEnd, strip.lastEnd);
			}
			return open;
		};
		const auto slowly = cutAt(1);
		EXPECT_EQ(slowly.size(), 16U);
		EXPECT_EQ(cutAt(100), slowly);
	}

	// Without it a field nothing happens on costs what a new one does.
	TEST_F(StripSystemTest, NothingIsCutWhileNothingChanges) {
		const EntityID field = drawField();
		settle();
		const std::size_t	cut = strips->stripsCut();
		const std::uint64_t version = strips->stripsToChoose(field)->version();
		EXPECT_GE(cut, 16U);
		ASSERT_EQ(store.rename(store.all().front().id, "By the creek"), "");
		settle();
		EXPECT_EQ(strips->stripsCut(), cut);
		EXPECT_EQ(strips->stripsToChoose(field)->version(), version);
		EXPECT_EQ(strips->openStrips(field).size(), 16U);
	}

	// Without it a stretch done anywhere has the whole field cut again, or a strip begun is offered from its old end.
	TEST_F(StripSystemTest, WorkedGroundCutsTheStripsUnderItAgain) {
		const EntityID field = drawField();
		settle();
		std::size_t			  cut = strips->stripsCut();
		const fields::RowAxes rows = fields::axesOf(store.all().front());
		worked.join(rows, {{rectangle(10'000, 1000, 14'000, 2000), {}}});
		settle();
		EXPECT_EQ(strips->stripsCut(), cut + 1);
		ASSERT_NE(strips->find(keyOf(field, 1, 1)), nullptr);
		EXPECT_NEAR(metersAlong(strips->find(keyOf(field, 1, 1))->firstEnd), 14.0F, kRounding);

		cut = strips->stripsCut();
		worked.join(rows, {{rectangle(14'000, 1000, 20'000, 2000), {}}});
		worked.join(rows, {{rectangle(0, 90'000, 1000, 91'000), {}}}); // off the field
		settle();
		EXPECT_EQ(strips->stripsCut(), cut + 1);
		EXPECT_EQ(strips->find(keyOf(field, 1, 1)), nullptr);
		EXPECT_EQ(strips->openStrips(field).size(), 15U);
	}

	// Without it there is no work to offer on a field, or some is left where nothing is to be done.
	TEST_F(StripSystemTest, AFieldHasOneTillGoalWhileAStripIsOpen) {
		const EntityID field = drawField();
		settle();
		const GoalTask* goal = tillGoal();
		ASSERT_NE(goal, nullptr);
		EXPECT_EQ(goal->parentGoalId, root);
		EXPECT_EQ(goal->destinationEntity, field);
		EXPECT_EQ(goal->status, GoalStatus::Available);
		const std::uint64_t first = goal->id;
		settle();
		ASSERT_NE(tillGoal(), nullptr);
		EXPECT_EQ(tillGoal()->id, first);

		worked.join(fields::axesOf(store.all().front()), {{rectangle(0, 0, 40'000, 4000), {}}});
		settle();
		EXPECT_TRUE(strips->openStrips(field).empty());
		EXPECT_EQ(tillGoal(), nullptr);
		EXPECT_NE(GoalTaskRegistry::Get().getGoal(root), nullptr);
	}

	// Without it whoever takes the last strip loses it on getting there, or a claim on rows since turned keeps work going.
	TEST_F(StripSystemTest, AGoalLastsWhileAStripOfItIsClaimed) {
		for (const bool isTurned : {false, true}) {
			SCOPED_TRACE(isTurned);
			const EntityID field = drawField();
			const auto	   id = store.all().back().id;
			settle();
			ASSERT_NE(tillGoal(), nullptr);
			const std::uint64_t goal = tillGoal()->id;
			const EntityID		worker = world->createEntity();
			ASSERT_TRUE(world->addComponent<Task>(worker).claims.push(Claim::use(keyOf(field, 0, 1))));
			tiles[field][0].known = false;
			tiles[field][1].known = false;
			settle();
			ASSERT_TRUE(strips->openStrips(field).empty());
			ASSERT_NE(tillGoal(), nullptr);
			EXPECT_EQ(tillGoal()->id, goal);
			if (isTurned) {
				ASSERT_EQ(store.setRows(id, 90'000), "");
			} else {
				world->getComponent<Task>(worker)->claims.clear();
			}
			step(1);
			EXPECT_EQ(tillGoal(), nullptr);
			ASSERT_EQ(store.remove(id), "");
		}
	}

	// Without it work goes on in rows, or on a field, that is no longer there.
	TEST_F(StripSystemTest, TurnedRowsOrAFieldRemovedEndItsGoal) {
		const EntityID field = drawField();
		settle();
		ASSERT_NE(tillGoal(), nullptr);
		const std::uint64_t first = tillGoal()->id;
		ASSERT_EQ(store.setRows(store.all().front().id, 90'000), "");
		step(1);
		EXPECT_EQ(GoalTaskRegistry::Get().getGoal(first), nullptr);
		EXPECT_EQ(strips->find(keyOf(field, 0, 0)), nullptr);
		settle();
		ASSERT_NE(tillGoal(), nullptr);
		EXPECT_NE(tillGoal()->id, first);
		ASSERT_FALSE(strips->openStrips(field).empty());
		for (const OpenStrip& strip : strips->openStrips(field)) {
			EXPECT_EQ(strip.key.rowMillidegrees, 90'000);
		}

		ASSERT_EQ(store.remove(store.all().front().id), "");
		step(1);
		EXPECT_EQ(tillGoal(), nullptr);
		EXPECT_TRUE(strips->openStrips(field).empty());
	}

	// Without it a field is not worked outward from where its harvest will go.
	TEST_F(StripSystemTest, AStripKnowsHowFarStorageIs) {
		const EntityID field = drawField();
		settle();
		const auto meters = [&](std::int32_t segment) { return strips->find(keyOf(field, 0, segment))->storageMeters; };
		EXPECT_EQ(meters(0), 0.0F) << "there is none";

		const auto containerAt = [&](std::int64_t along) {
			const EntityID container = world->createEntity();
			ecs::setPosition(*world, container, frame.point(geometry::Vec2i64{along, 500}));
			world->addComponent<StorageConfiguration>(container, StorageConfiguration{});
			return container;
		};
		const std::uint64_t version = strips->stripsToChoose(field)->version();
		const EntityID		west = containerAt(-5000);
		world->addComponent<Packaged>(containerAt(5000), Packaged{});
		step(1);
		EXPECT_NE(strips->stripsToChoose(field)->version(), version);
		EXPECT_NEAR(meters(0), 5.0F, kRounding);
		EXPECT_NEAR(meters(3), 35.0F, kRounding);
		ecs::setPosition(*world, west, frame.point(geometry::Vec2i64{45'000, 500}));
		step(1);
		EXPECT_NEAR(meters(0), 35.0F, kRounding);
		EXPECT_NEAR(meters(3), 5.0F, kRounding);
		world->destroyEntity(west);
		step(1);
		EXPECT_EQ(meters(3), 0.0F);
	}

} // namespace ecs::test
