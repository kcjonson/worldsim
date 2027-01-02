#include "StripSystem.h"

#include "../EntityPosition.h"
#include "../FieldSeed.test.h"
#include "../GoalTaskRegistry.h"
#include "../ItemCounts.test.h"
#include "../LandingPoints.test.h"
#include "../World.h"
#include "../components/Packaged.h"
#include "../components/StorageConfiguration.h"
#include "../components/Task.h"

#include <boolean/RingBoolean.h>
#include <construction/ConstructionPoints.test.h>
#include <core/Vec2i64.h>
#include <fields/FieldStore.h>
#include <fields/FieldTestSupport.h>
#include <fields/WorkedGround.h>
#include <polygon/Region.h>

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <map>
#include <memory>
#include <random>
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

		std::vector<geometry::Ring> ringsOf(const geometry::RegionPolygon& polygon) {
			const geometry::RegionRings rings(polygon);
			return {rings.begin(), rings.end()};
		}

		double areaOf(const std::vector<geometry::RegionPolygon>& ground) {
			double area = 0.0;
			for (const geometry::RegionPolygon& polygon : ground) {
				area += geometry::regionAreaSquareMeters(polygon);
			}
			return area;
		}

		/// What was worked of it, by the ground it began with and how far it came.
		double areaWorked(const fields::Stretch& stretch) {
			const auto [low, high] = std::minmax({stretch.from, stretch.reached()});
			if (low == high) {
				return 0.0;
			}
			const std::int64_t	 near = stretch.strip.band * fields::StripSize{}.widthMm;
			const geometry::Ring done = rectangle(low, near, high, near + fields::StripSize{}.widthMm);
			return areaOf(geometry::regionOfFills(geometry::snapRounded({ringsOf(stretch.ground), {done}}), {}));
		}

		/// A field with a crop, whose ground taken is the test's to set, and no seed in storage. Its rows run east from the landing, so
		/// millimetres in the landing's frame are those of the rows until they are turned.
		class StripSystemTest : public ::testing::Test {
		  protected:
			void SetUp() override {
				GoalTaskRegistry::Get().clear();
				crop = defineCrop();
				strips = &world->registerSystem<StripSystem>();
				strips->setFields(&store, &worked);
				strips->setGroundTaken([this](EntityID field) { return std::span<const TileGround>(tiles[field]); });
			}
			void TearDown() override {
				world.reset();
				GoalTaskRegistry::Get().clear();
				assets::AssetRegistry::Get().clearDefinitions();
			}

			/// 40 m along the rows and 4 m across, on two tiles that meet 25 m along: the third segment lies on both.
			EntityID drawField() {
				return drawField(rectangle(0, 0, 40'000, 4000), 0, {rectangle(0, 0, 25'000, 4000), rectangle(25'000, 0, 40'000, 4000)});
			}

			EntityID drawField(geometry::Ring ring, std::int32_t rowMillidegrees, const std::array<geometry::Ring, 2>& onTiles) {
				const fields::FieldStore::Added added = store.add(frame, std::move(ring), rowMillidegrees);
				EXPECT_EQ(added.refusal, "");
				EXPECT_EQ(store.setCrop(added.id, crop), "");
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
					{.corners = frame.ring(onTiles[0]), .known = true},
					{.corners = frame.ring(onTiles[1]), .known = true},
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
				return {.field = field, .rowMillidegrees = rows, .band = band, .segment = fields::segmentNumber(segment)};
			}

			[[nodiscard]] float metersAlong(const world::WorldPoint& place) const { return frame.meters(place).x; }

			/// Somebody who claims that strip and works it from the end nearer `from`.
			EntityID workerOn(const StripKey& key, const world::WorldPoint& from) {
				const EntityID worker = world->createEntity();
				EXPECT_TRUE(world->addComponent<Task>(worker).claims.push(Claim::use(key)));
				EXPECT_TRUE(strips->beginStretch(worker, key, from));
				return worker;
			}

			void letGo(EntityID worker) { world->getComponent<Task>(worker)->claims.clear(); }

			[[nodiscard]] double squareMetersWorked() const {
				double area = 0.0;
				for (const fields::GroundPatch& patch : worked.patches()) {
					area += areaOf(patch.ground);
				}
				return area;
			}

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
			std::uint32_t								crop = 0;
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

	// Without it the player reads a share before it is known, 100% with ground left, or nothing of the work going on.
	TEST_F(StripSystemTest, TheShareWorkedCountsWhatIsClosedAsLeftAndWhatIsBeingWorkedAsDone) {
		const EntityID field = drawField(); // 160 square metres
		take(field, 0, {{.position = frame.point(geometry::Vec2i64{200, 500})}});
		step(1);
		EXPECT_EQ(strips->percentWorked(field), std::nullopt) << "it isn't all cut yet";
		settle();
		EXPECT_EQ(strips->percentWorked(field), 0);

		const fields::RowAxes rows = fields::axesOf(store.all().front());
		worked.join(rows, {{rectangle(20'000, 0, 40'000, 4000), {}}});
		settle();
		EXPECT_EQ(strips->percentWorked(field), 50);
		const StripKey key = keyOf(field, 3, 1);
		const EntityID worker = workerOn(key, strips->find(key)->firstEnd);
		ASSERT_TRUE(strips->moveOn(worker, key, 5000.0)); // 5 of the 160
		EXPECT_EQ(strips->percentWorked(field), 53);

		letGo(worker);
		settle();
		worked.join(rows, {{rectangle(500, 0, 20'000, 4000), {}}, {rectangle(0, 1000, 500, 4000), {}}});
		settle();
		EXPECT_EQ(strips->percentWorked(field), 99) << "all but what lies there";
		take(field, 0, {});
		worked.join(rows, {{rectangle(0, 0, 500, 1000), {}}});
		settle();
		EXPECT_EQ(strips->percentWorked(field), 100);
	}

	// Without it nobody can tell where to go on with a strip somebody left, or the next strip's work is taken for its own.
	TEST_F(StripSystemTest, AStripKnowsAtWhichEndItsWorkStopped) {
		const EntityID field = drawField();
		// All of the first segment, and parts of strips in the second and the fourth.
		worked.join(
			fields::axesOf(store.all().front()),
			{{rectangle(0, 0, 10'000, 4000), {}},
			 {rectangle(10'000, 1000, 13'000, 2000), {}},
			 {rectangle(16'000, 2000, 20'000, 3000), {}},
			 {rectangle(30'000, 3000, 33'000, 4000), {}},
			 {rectangle(38'000, 3000, 40'000, 4000), {}}}
		);
		take(field, 0, {{.position = frame.point(geometry::Vec2i64{15'700, 2500})}});
		settle();
		const auto expect = [&](std::int32_t band, std::int32_t segment, bool isWorkedToFirst, bool isWorkedToLast) {
			SCOPED_TRACE(band * 10 + segment);
			const OpenStrip* strip = strips->find(keyOf(field, band, segment));
			ASSERT_NE(strip, nullptr);
			EXPECT_EQ(strip->isWorkedToFirst, isWorkedToFirst);
			EXPECT_EQ(strip->isWorkedToLast, isWorkedToLast);
		};
		expect(0, 1, false, false); // beside the next segment's alone
		expect(1, 1, true, false);
		expect(2, 1, false, false); // what lies there is between
		expect(3, 3, true, true);
		take(field, 0, {});
		settle();
		expect(2, 1, false, true);
	}

	// Without it what somebody did is lost when he is called away, dies, or has his field changed under him.
	TEST_F(StripSystemTest, WhatIsDoneOfAStretchIsKeptHoweverItEnds) {
		enum class Ending : std::uint8_t { LetGo, TakenByAnother, Death, RowsTurned, FieldRemoved };
		for (const Ending ending : {Ending::LetGo, Ending::TakenByAnother, Ending::Death, Ending::RowsTurned, Ending::FieldRemoved}) {
			SCOPED_TRACE(static_cast<int>(ending));
			const EntityID field = drawField();
			const auto	   id = store.all().back().id;
			settle();
			const fields::RowAxes rows = fields::axesOf(store.all().back());
			const StripKey		  key = keyOf(field, 1, 1);
			const EntityID		  worker = workerOn(key, kLanding);
			const EntityID		  another = world->createEntity();
			EXPECT_FALSE(strips->beginStretch(another, key, kLanding)) << "it is being worked";
			EXPECT_TRUE(worked.moveOn(worker, key, 4000.0));
			EXPECT_TRUE(strips->beginStretch(worker, key, kLanding)) << "it is his own";
			EXPECT_EQ(worked.stretches().front().reached(), 14'000);
			settle();
			ASSERT_EQ(worked.stretches().size(), 1U);
			EXPECT_TRUE(worked.patches().empty());
			ASSERT_NE(strips->find(key), nullptr) << "he would be sent elsewhere";

			switch (ending) {
				case Ending::LetGo:
					letGo(worker);
					break;
				case Ending::TakenByAnother:
					letGo(worker);
					ASSERT_TRUE(world->addComponent<Task>(another).claims.push(Claim::use(key)));
					EXPECT_FALSE(strips->beginStretch(another, key, kLanding)) << "the first's work on it isn't joined";
					break;
				case Ending::Death:
					world->destroyEntity(worker);
					break;
				case Ending::RowsTurned:
					ASSERT_EQ(store.setRows(id, 90'000), "");
					break;
				case Ending::FieldRemoved:
					ASSERT_EQ(store.remove(id), "");
					break;
			}
			step(1);
			EXPECT_TRUE(worked.stretches().empty());
			EXPECT_FALSE(worked.moveOn(worker, key, 1.0)) << "his next tick comes after the update that ended it";
			ASSERT_EQ(worked.patches().size(), 1U);
			EXPECT_EQ(worked.patches().front().rows, rows);
			EXPECT_NEAR(squareMetersWorked(), 4.0, kRounding);
			if (ending != Ending::RowsTurned && ending != Ending::FieldRemoved) {
				ASSERT_NE(strips->find(key), nullptr);
				EXPECT_NEAR(metersAlong(strips->find(key)->firstEnd), 14.0F, kRounding) << "where he stopped";
			}
			if (ending == Ending::TakenByAnother) {
				ASSERT_TRUE(strips->beginStretch(another, key, strips->find(key)->firstEnd));
				EXPECT_EQ(worked.stretches().front().worker, another);
				EXPECT_EQ(worked.stretches().front().from, 14'000);
			}
			if (ending != Ending::FieldRemoved) {
				ASSERT_EQ(store.remove(id), "");
				step(1);
			}
			worked = {};
		}
	}

	// Without it he is sent off his strip when the ground beside it goes unknown, or what changed there meanwhile is never seen.
	TEST_F(StripSystemTest, AStripBeingWorkedStaysAsItIsUntilItIsLetGo) {
		const EntityID field = drawField();
		settle();
		const StripKey key = keyOf(field, 0, 3);
		const EntityID worker = workerOn(key, kLanding);
		EXPECT_TRUE(worked.moveOn(worker, key, 4000.0));
		take(field, 1, {{.position = frame.point(geometry::Vec2i64{39'700, 500})}});
		settle();
		ASSERT_NE(strips->find(key), nullptr);
		EXPECT_NEAR(metersAlong(strips->find(key)->lastEnd), 40.0F, kRounding);
		tiles[field][1].known = false;
		settle();
		EXPECT_NE(strips->find(key), nullptr);
		EXPECT_EQ(strips->find(keyOf(field, 1, 3)), nullptr);

		letGo(worker);
		step(1);
		EXPECT_EQ(strips->find(key), nullptr);
		EXPECT_NEAR(squareMetersWorked(), 4.0, kRounding);
		tiles[field][1].known = true;
		settle();
		ASSERT_NE(strips->find(key), nullptr);
		EXPECT_NEAR(metersAlong(strips->find(key)->firstEnd), 34.0F, kRounding);
		EXPECT_NEAR(metersAlong(strips->find(key)->lastEnd), 39.5F, kRounding);
	}

	// Without it all who stop at once are joined in one update, others are given the ground they did, or the field's goal goes.
	TEST_F(StripSystemTest, StretchesEndedAtOnceAreJoinedOneAnUpdate) {
		const EntityID field = drawField();
		seedStoreAt(*world, kLanding, 1000);
		worked.join(
			fields::axesOf(store.all().front()), {{rectangle(10'000, 0, 40'000, 4000), {}}, {rectangle(0, 3000, 10'000, 4000), {}}}
		);
		settle();
		ASSERT_EQ(strips->openStrips(field).size(), 3U);
		ASSERT_NE(tillGoal(), nullptr);
		const std::uint64_t	  goal = tillGoal()->id;
		const double		  before = squareMetersWorked();
		std::vector<EntityID> workers;
		for (std::int32_t band = 0; band < 3; ++band) {
			workers.push_back(workerOn(keyOf(field, band, 0), kLanding));
			EXPECT_TRUE(worked.moveOn(workers.back(), keyOf(field, band, 0), band == 0 ? 1.0e9 : 4000.0));
		}
		std::ranges::for_each(workers, [this](EntityID worker) { letGo(worker); });
		take(field, 0, {{.position = frame.point(geometry::Vec2i64{200, 3500})}});
		const std::array<double, 3> joined{10.0, 14.0, 18.0};
		for (std::size_t update = 0; update < joined.size(); ++update) {
			const std::size_t cut = strips->stripsCut();
			step(1);
			EXPECT_EQ(strips->stripsCut(), cut + 1) << "its own strip, and the one something lies on now waits";
			EXPECT_NEAR(squareMetersWorked() - before, joined[update], kRounding);
			EXPECT_EQ(strips->openStrips(field).size(), update);
			ASSERT_NE(tillGoal(), nullptr);
			EXPECT_EQ(tillGoal()->id, goal);
			EXPECT_EQ(worked.stretches().size(), 2U - update);
			if (update < 2) {
				EXPECT_FALSE(strips->beginStretch(workers[0], keyOf(field, 2, 0), kLanding)) << "what was done there is not joined yet";
			}
		}
		const std::size_t cut = strips->stripsCut();
		step(1);
		EXPECT_EQ(strips->stripsCut(), cut + 1);
	}

	// Without it a planting's end and a join fall on one update, which is a hitch.
	TEST_F(StripSystemTest, AStretchIsJoinedInAnUpdateOfItsOwn) {
		const EntityID		  field = drawField();
		const fields::RowAxes rows = fields::axesOf(store.all().front());
		constexpr fields::GroundUse kSown{.state = fields::GroundState::Sown, .planting = 1};
		worked.join(rows, {{rectangle(0, 2000, 40'000, 4000), {}}});
		worked.move(rows, {{rectangle(0, 2000, 40'000, 4000), {}}}, {.state = fields::GroundState::Tilled}, kSown);
		settle();
		ASSERT_EQ(strips->openStrips(field).size(), 8U);
		const StripKey key = keyOf(field, 0, 0);
		const EntityID worker = workerOn(key, kLanding);
		ASSERT_TRUE(strips->moveOn(worker, key, 4000.0));
		letGo(worker);
		worked.endPlanting(1);
		const std::size_t cut = strips->stripsCut();
		step(1);
		EXPECT_EQ(worked.stretches().size(), 1U);
		EXPECT_EQ(strips->stripsCut(), cut);
		step(1);
		EXPECT_TRUE(worked.stretches().empty());
		settle();
		EXPECT_EQ(strips->openStrips(field).size(), 16U) << "where the crop stood may be tilled again";
	}

	// Without it ground is tilled over what stands in it, or none is once that has gone, or seed is gathered and kept for what is
	// sown already.
	TEST_F(StripSystemTest, SownGroundIsNeitherOpenNorWantsSeedUntilItIsWorked) {
		const EntityID		  field = drawField(); // 160 square metres
		const fields::RowAxes rows = fields::axesOf(store.all().front());
		const std::uint32_t	  item = assets::AssetRegistry::Get().getDefNameId(kSeed);
		const auto			  covered = [&] { return strips->seedShareOf(store.all().front())->squareMeters; };
		const EntityID		  seed = seedStoreAt(*world, kLanding, 10); // for 20
		const geometry::Ring  first = rectangle(0, 0, 10'000, 4000);
		worked.join(rows, {{first, {}}});
		settle();
		EXPECT_EQ(strips->seedWanted(field, item), 80U) << "it is tilled and still to be sown";
		EXPECT_FALSE(strips->mayBeginStrip(field)) << "40 is tilled";

		worked.move(rows, {{first, {}}}, {.state = fields::GroundState::Tilled}, {.state = fields::GroundState::Sown, .planting = 1});
		settle();
		EXPECT_EQ(strips->percentWorked(field), 25);
		EXPECT_EQ(strips->openStrips(field).size(), 12U);
		EXPECT_EQ(strips->seedWanted(field, item), 60U);
		EXPECT_TRUE(strips->mayBeginStrip(field)) << "none is tilled and unsown";
		EXPECT_NEAR(covered(), 20.0, 0.01);
		setSeedIn(*world, seed, 1000);
		settle();
		EXPECT_NEAR(covered(), 120.0, 0.01);

		worked.endPlanting(1);
		settle();
		EXPECT_EQ(strips->percentWorked(field), 0);
		EXPECT_EQ(strips->openStrips(field).size(), 16U);
		EXPECT_EQ(strips->seedWanted(field, item), 80U);

		worked.join(rows, {{first, {}}});
		settle();
		EXPECT_EQ(strips->percentWorked(field), 25);
		EXPECT_NEAR(squareMetersWorked(), 40.0, kRounding) << "tilled, and no longer Worked as well";
	}

	// Without it a field sown all over wants a last unit of seed for good, for the rounding along its edge.
	TEST_F(StripSystemTest, AFieldSownAllOverWantsNoSeed) {
		const geometry::Ring  askew{{1500, 700}, {22'000, 1900}, {21'400, 10'900}, {2600, 9800}};
		const EntityID		  field = drawField(askew, 17'000, {rectangle(0, 0, 12'000, 12'000), rectangle(12'000, 0, 24'000, 12'000)});
		const fields::RowAxes rows = fields::axesOf(store.all().front());
		const auto all = fields::movedToRows({.frame = frame, .origin = {}, .rowMillidegrees = 0}, rows, store.all().front().ring);
		ASSERT_TRUE(all.has_value());
		worked.join(rows, {*all});
		worked.move(rows, {*all}, {.state = fields::GroundState::Tilled}, {.state = fields::GroundState::Sown, .planting = 1});
		step(60);
		EXPECT_EQ(strips->percentWorked(field), 100);
		EXPECT_EQ(strips->seedWanted(field, assets::AssetRegistry::Get().getDefNameId(kSeed)), 0U);
	}

	// Without it ground is lost, worked twice, or shut for good after some order of events nobody thought of.
	TEST_F(StripSystemTest, EveryBitOfAFieldIsWorkedOnceHoweverWorkIsBrokenOff) {
		const std::array<geometry::Ring, 2> outlines{{
			{{0, 0}, {23'700, 0}, {23'700, 5200}, {11'300, 5200}, {11'300, 11'400}, {0, 11'400}},
			{{1500, 700}, {22'000, 1900}, {21'400, 10'900}, {2600, 9800}},
		}};
		const std::array<geometry::Ring, 2> onTiles{rectangle(0, 0, 12'000, 12'000), rectangle(12'000, 0, 24'000, 12'000)};
		for (std::uint32_t round = 0; round < 6; ++round) {
			SCOPED_TRACE(round);
			std::mt19937 random(round);
			const auto	 below = [&random](std::uint32_t end) {
				  return static_cast<std::uint32_t>(random() % end);
			};
			const auto draw = [&] {
				const geometry::Ring& outline = outlines[below(2)];
				return drawField(outline, static_cast<std::int32_t>(below(180'000)), onTiles);
			};
			const auto addWorker = [&] {
				const EntityID worker = world->createEntity();
				world->addComponent<Task>(worker);
				return worker;
			};
			const auto stretchOf = [&](EntityID worker) -> const fields::Stretch* {
				const auto found = std::ranges::find_if(worked.stretches(), [worker](const fields::Stretch& stretch) {
					return stretch.worker == worker && !stretch.isEnded;
				});
				return found != worked.stretches().end() ? &*found : nullptr;
			};
			EntityID				field = draw();
			std::array<EntityID, 4> workers{addWorker(), addWorker(), addWorker(), addWorker()};
			int						begun = 0;
			const auto				takeOne = [&](EntityID worker) {
				 const std::span<const OpenStrip> open = strips->openStrips(field);
				 if (open.empty()) {
					 return;
				 }
				 const OpenStrip strip = open[below(static_cast<std::uint32_t>(open.size()))];
				 if (worked.stretchOn(strip.key) != nullptr) {
					 return;
				 }
				 ASSERT_TRUE(world->getComponent<Task>(worker)->claims.push(Claim::use(strip.key)));
				 if (strips->beginStretch(worker, strip.key, below(2) == 0 ? strip.firstEnd : strip.lastEnd)) {
					 ++begun;
				 } else {
					 letGo(worker);
				 }
			};
			const auto stepAndCheck = [&] {
				const std::vector<fields::Stretch> before = worked.stretches();
				const double					   areaBefore = squareMetersWorked();
				step(1);
				double joined = 0.0;
				int	   gone = 0;
				for (const fields::Stretch& stretch : before) {
					if (worked.stretchOn(stretch.strip) == nullptr) {
						joined += areaWorked(stretch);
						++gone;
					}
				}
				EXPECT_LE(gone, 1);
				// Less by a stop moved to a corner and the rounding of the edges, more by what was too small to leave.
				const double added = squareMetersWorked() - areaBefore;
				EXPECT_GT(added, joined - 0.1);
				EXPECT_LT(added, joined + 0.3);
				for (const fields::Stretch& stretch : worked.stretches()) {
					EXPECT_EQ(strips->find(stretch.strip) == nullptr, stretch.isEnded);
				}
			};

			for (int update = 0; update < 300; ++update) {
				for (EntityID& worker : workers) {
					const fields::Stretch* stretch = stretchOf(worker);
					if (stretch == nullptr) {
						letGo(worker); // his field is gone or turned
						takeOne(worker);
						continue;
					}
					if (below(100) == 0) {
						world->destroyEntity(worker);
						worker = addWorker();
						continue;
					}
					EXPECT_TRUE(worked.moveOn(worker, stretch->strip, 0.37 + below(400)));
					if (stretch->reached() == stretch->to || below(12) == 0) {
						letGo(worker);
					}
				}
				if (below(6) == 0) {
					std::vector<GroundTaken> piles(below(4));
					for (GroundTaken& pile : piles) {
						const auto along = static_cast<std::int64_t>(below(24'000));
						pile.position = frame.point(geometry::Vec2i64{along, static_cast<std::int64_t>(below(12'000))});
					}
					take(field, below(2), std::move(piles));
				}
				if (below(15) == 0) {
					TileGround& tile = tiles[field][below(2)];
					tile.known = !tile.known;
				}
				if (below(50) == 0) {
					ASSERT_EQ(store.setRows(store.all().front().id, static_cast<std::int32_t>(below(180'000))), "");
				}
				if (below(70) == 0) {
					ASSERT_EQ(store.remove(store.all().front().id), "");
					field = draw();
				}
				stepAndCheck();
			}
			EXPECT_GT(begun, 30);

			std::ranges::for_each(workers, [this](EntityID worker) { letGo(worker); });
			for (std::size_t tile = 0; tile < onTiles.size(); ++tile) {
				tiles[field][tile].known = true;
				take(field, tile, {});
			}
			for (int update = 0; update < 2000; ++update) {
				stepAndCheck();
				if (strips->openStrips(field).empty() && worked.stretches().empty()) {
					settle();
					if (strips->openStrips(field).empty()) {
						break;
					}
				}
				takeOne(workers[0]);
				if (const fields::Stretch* stretch = stretchOf(workers[0]); stretch != nullptr) {
					EXPECT_TRUE(worked.moveOn(workers[0], stretch->strip, 1.0e9));
				}
				letGo(workers[0]);
			}
			EXPECT_TRUE(worked.stretches().empty());
			EXPECT_EQ(tillGoal(), nullptr);

			const fields::Field&					 drawn = store.all().front();
			const fields::RowAxes					 rows = fields::axesOf(drawn);
			std::vector<std::vector<geometry::Ring>> byPatch;
			double									 perimeterMeters = 0.0;
			for (const fields::GroundPatch& patch : worked.patches()) {
				byPatch.emplace_back();
				for (const geometry::RegionPolygon& polygon : patch.ground) {
					for (const geometry::Ring& ring : ringsOf(fields::movedToRows(patch.rows, rows, polygon).value())) {
						for (std::size_t corner = 0; corner < ring.size(); ++corner) {
							const geometry::Vec2i64 run = ring[(corner + 1) % ring.size()] - ring[corner];
							perimeterMeters += std::hypot(static_cast<double>(run.x), static_cast<double>(run.y)) / 1000.0;
						}
						byPatch.back().push_back(ring);
					}
				}
			}
			const std::vector<geometry::Ring> outline =
				ringsOf(fields::movedToRows({.frame = drawn.frame, .origin = {}, .rowMillidegrees = 0}, rows, drawn.ring).value());
			const double once = areaOf(geometry::unionOfFills(geometry::snapRounded(byPatch), geometry::OutlineDetail::Exact));
			EXPECT_NEAR(squareMetersWorked(), once, 0.002 * perimeterMeters) << "worked twice";
			byPatch.push_back(outline);
			byPatch = geometry::snapRounded(std::move(byPatch));
			const std::vector<geometry::Ring> whole = std::move(byPatch.back());
			byPatch.pop_back();
			// Each strip may leave a crumb; a strip left out is 10 square metres.
			EXPECT_LT(areaOf(geometry::regionOfFills({whole}, byPatch)), 4.0) << "never worked";

			ASSERT_EQ(store.remove(drawn.id), "");
			std::ranges::for_each(workers, [this](EntityID worker) { world->destroyEntity(worker); });
			step(1);
			worked = {};
		}
	}

	// Without it there is no work to offer on a field, or some is left where nothing is to be done.
	TEST_F(StripSystemTest, AFieldHasOneTillGoalWhileAStripIsOpen) {
		const EntityID field = drawField();
		seedStoreAt(*world, kLanding, 1000);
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
		seedStoreAt(*world, kLanding, 1000);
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
		seedStoreAt(*world, kLanding, 1000);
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

	// Without it a field nobody has picked a crop for is tilled, or one there is no seed for.
	TEST_F(StripSystemTest, AFieldIsTilledOnceItHasACropAndSeedForIt) {
		const EntityID field = drawField();
		const auto	   id = store.all().front().id;
		const EntityID seed = seedStoreAt(*world, kLanding, 0);
		const auto	   isOffered = [&] {
			settle();
			EXPECT_EQ(strips->openStrips(field).size(), 16U) << "its strips are kept either way";
			EXPECT_EQ(tillGoal() != nullptr, strips->mayBeginStrip(field));
			return strips->mayBeginStrip(field);
		};
		EXPECT_FALSE(isOffered()) << "no seed";
		setSeedIn(*world, seed, 1);
		EXPECT_TRUE(isOffered());
		ASSERT_EQ(store.setCrop(id, 0), "");
		EXPECT_FALSE(isOffered()) << "no crop";
		ASSERT_EQ(store.setCrop(id, crop), "");
		EXPECT_TRUE(isOffered());
		while (strips->seedCount().updatesLeft < 2) {
			step(1);
		}
		world->addComponent<Packaged>(seed, Packaged{});
		step(1);
		EXPECT_FALSE(strips->mayBeginStrip(field)) << "in a crate, and seen at once";
		EXPECT_EQ(tillGoal(), nullptr);
	}

	// Without it ground is tilled that no seed is left for, or whoever is at work on a strip loses it at the limit.
	TEST_F(StripSystemTest, NoStripIsBegunPastWhatTheSeedCovers) {
		const EntityID field = drawField();
		const EntityID seed = seedStoreAt(*world, kLanding, 20); // for 40 square metres
		worked.join(fields::axesOf(store.all().front()), {{rectangle(0, 0, 31'000, 1000), {}}});
		settle();
		const StripKey key = keyOf(field, 1, 0);
		const EntityID worker = workerOn(key, kLanding);
		ASSERT_TRUE(strips->moveOn(worker, key, 5000.0));
		step(1);
		EXPECT_TRUE(strips->mayBeginStrip(field)) << "36 of 40";
		ASSERT_TRUE(worked.moveOn(worker, key, 1.0e9));
		step(1);
		EXPECT_FALSE(strips->mayBeginStrip(field)) << "41";
		EXPECT_NE(tillGoal(), nullptr) << "his";
		letGo(worker);
		settle();
		EXPECT_EQ(tillGoal(), nullptr);
		EXPECT_FALSE(strips->openStrips(field).empty());
		setSeedIn(*world, seed, 21);
		settle();
		EXPECT_TRUE(strips->mayBeginStrip(field));
		EXPECT_NE(tillGoal(), nullptr);
	}

	// Without it somebody at work loses his strip when a log lands on the field, or the next is begun with it lying there.
	TEST_F(StripSystemTest, AStretchGoesOnWhenItsFieldIsNoLongerClearAndNoOtherIsBegun) {
		const EntityID field = drawField();
		seedStoreAt(*world, kLanding, 1000);
		bool isClear = true;
		strips->setIsClear([&isClear](EntityID) { return isClear; });
		settle();
		ASSERT_TRUE(strips->mayBeginStrip(field));
		const StripKey key = keyOf(field, 1, 0);
		const StripKey next = keyOf(field, 2, 0);
		const EntityID worker = workerOn(key, kLanding);
		const EntityID onHisWay = world->createEntity();
		ASSERT_TRUE(world->addComponent<Task>(onHisWay).claims.push(Claim::use(next)));
		EXPECT_TRUE(strips->mayKeepStrip(onHisWay, next));

		isClear = false;
		step(1);
		EXPECT_FALSE(strips->mayBeginStrip(field));
		EXPECT_FALSE(strips->mayKeepStrip(onHisWay, next));
		EXPECT_FALSE(strips->beginStretch(onHisWay, next, kLanding));
		letGo(onHisWay);
		EXPECT_TRUE(strips->mayKeepStrip(worker, key));
		EXPECT_TRUE(strips->beginStretch(worker, key, kLanding)) << "it is his own";
		EXPECT_TRUE(strips->moveOn(worker, key, 1.0e9));
		step(1);
		EXPECT_NE(tillGoal(), nullptr) << "his";
		letGo(worker);
		settle();
		EXPECT_NEAR(squareMetersWorked(), 10.0, kRounding);
		EXPECT_EQ(tillGoal(), nullptr);

		isClear = true;
		step(1);
		EXPECT_TRUE(strips->mayBeginStrip(field));
		EXPECT_NE(tillGoal(), nullptr);
	}

	// Without it ground tilled before its rows were turned is tilled past the seed while its strips are cut again.
	TEST_F(StripSystemTest, NoStripOfAFieldIsBegunUntilItIsAllCut) {
		const EntityID field = drawField();
		seedStoreAt(*world, kLanding, 1000);
		tiles[field][1].known = false;
		settle();
		EXPECT_FALSE(strips->openStrips(field).empty());
		EXPECT_FALSE(strips->mayBeginStrip(field));
		EXPECT_EQ(tillGoal(), nullptr);
		tiles[field][1].known = true;
		settle();
		EXPECT_TRUE(strips->mayBeginStrip(field));
		EXPECT_NE(tillGoal(), nullptr);
	}

	// Without it a small field waits for every strip of a large new one, whichever was drawn first.
	TEST_F(StripSystemTest, AFieldIsBegunOnceItsOwnStripsAreCut) {
		const EntityID little = drawField();
		const EntityID large = drawField(
			rectangle(0, 10'000, 200'000, 110'000),
			0,
			{rectangle(0, 10'000, 100'000, 110'000), rectangle(100'000, 10'000, 200'000, 110'000)}
		);
		const EntityID later = drawField(
			rectangle(0, 120'000, 40'000, 124'000), 0, {rectangle(0, 120'000, 25'000, 124'000), rectangle(25'000, 120'000, 40'000, 124'000)}
		);
		seedStoreAt(*world, kLanding, 1000);
		settle();
		EXPECT_TRUE(strips->mayBeginStrip(little));
		EXPECT_FALSE(strips->mayBeginStrip(large)) << "most of it is still to be cut";
		EXPECT_EQ(strips->percentWorked(large), std::nullopt);
		EXPECT_EQ(strips->openStrips(later).size(), 16U);
		EXPECT_EQ(strips->percentWorked(later), 0) << "every strip of it is cut";
	}

	// Without it a field whose rows turn while somebody is at work on it has no seed until storage is next counted.
	TEST_F(StripSystemTest, AFieldWithItsRowsTurnedHasItsSeedAsSoonAsItIsCut) {
		const EntityID field = drawField();
		seedStoreAt(*world, kLanding, 1000);
		strips->setStripsCutPerUpdate(1000);
		settle();
		const StripKey key = keyOf(field, 1, 1);
		const EntityID worker = workerOn(key, kLanding);
		ASSERT_TRUE(strips->moveOn(worker, key, 4000.0));
		ASSERT_EQ(store.setRows(store.all().front().id, 90'000), "");
		step(1);
		ASSERT_TRUE(worked.stretches().empty());
		ASSERT_TRUE(strips->openStrips(field).empty()) << "joining took the whole update";
		step(1);
		EXPECT_TRUE(strips->mayBeginStrip(field));
	}

	// Without it each of two fields is tilled for all the seed there is, or the later one for seed the earlier is to have.
	TEST_F(StripSystemTest, FieldsOfACropHaveItsSeedInTheOrderTheyWereDrawn) {
		const EntityID first = drawField(); // 160 square metres each
		const EntityID second = drawField(
			rectangle(0, 10'000, 40'000, 14'000), 0, {rectangle(0, 10'000, 25'000, 14'000), rectangle(25'000, 10'000, 40'000, 14'000)}
		);
		const fields::FieldId firstId = store.all().front().id;
		const fields::FieldId secondId = store.all().back().id;
		const auto			  covered = [&](fields::FieldId id) {
			   return strips->seedShareOf(*store.get(id))->squareMeters;
		};
		const EntityID seed = seedStoreAt(*world, kLanding, 120); // for 240
		tiles[first][1].known = false;
		settle();
		EXPECT_NEAR(covered(firstId), 160.0, 0.01) << "it has its place before it is all cut";
		EXPECT_NEAR(covered(secondId), 80.0, 0.01);
		EXPECT_FALSE(strips->mayBeginStrip(first));
		EXPECT_TRUE(strips->mayBeginStrip(second));
		tiles[first][1].known = true;
		settle();
		EXPECT_TRUE(strips->mayBeginStrip(first));

		worked.join(fields::axesOf(store.all().front()), {{rectangle(0, 10'000, 20'000, 14'000), {}}});
		settle();
		EXPECT_NEAR(covered(firstId), 160.0, 0.01);
		EXPECT_NEAR(covered(secondId), 80.0, 0.01);
		EXPECT_TRUE(strips->mayBeginStrip(first));
		EXPECT_FALSE(strips->mayBeginStrip(second)) << "all it has seed for is tilled";

		setSeedIn(*world, seed, 60); // for 120
		settle();
		EXPECT_NEAR(covered(firstId), 40.0, 0.01);
		EXPECT_NEAR(covered(secondId), 80.0, 0.01) << "what is tilled comes before the first's open ground";
		EXPECT_TRUE(strips->mayBeginStrip(first));
		setSeedIn(*world, seed, 30); // for 60
		settle();
		EXPECT_NEAR(covered(firstId), 0.0, 0.01);
		EXPECT_NEAR(covered(secondId), 60.0, 0.01);
		EXPECT_FALSE(strips->mayBeginStrip(first));
		EXPECT_FALSE(strips->mayBeginStrip(second));

		setSeedIn(*world, seed, 120);
		ASSERT_EQ(store.remove(firstId), "");
		step(1);
		EXPECT_NEAR(covered(secondId), 160.0, 0.01);
		EXPECT_TRUE(strips->mayBeginStrip(second)) << "the other's seed is for it now";
	}

	// Without it nothing is gathered for a field, or something it has no use for is.
	TEST_F(StripSystemTest, AFieldWantsItsCropsSeedForAllItsGround) {
		const EntityID field = drawField(); // 160 square metres
		const auto&	   registry = assets::AssetRegistry::Get();
		EXPECT_EQ(strips->seedWanted(field, registry.getDefNameId(kSeed)), 80U);
		EXPECT_EQ(strips->seedWanted(field, crop), 0U);
		ASSERT_EQ(store.setCrop(store.all().front().id, 0), "");
		EXPECT_EQ(strips->seedWanted(field, registry.getDefNameId(kSeed)), 0U);
	}

	// Without it seed a field waits for is left where it lies far off, or hauled from there with enough in storage.
	TEST_F(StripSystemTest, SeedIsAwaitedWhileStorageHoldsLessThanTheFieldsWant) {
		const std::uint32_t item = assets::AssetRegistry::Get().getDefNameId(kSeed);
		const EntityID		container = seedStoreAt(*world, kLanding, 79);
		EXPECT_FALSE(strips->isSeedAwaited(item)) << "nothing is counted yet";
		settle();
		EXPECT_FALSE(strips->isSeedAwaited(item)) << "no field";
		drawField(); // wants 80
		makeLoosePile(*world, world->createEntity(), item, kLanding + glm::vec2{1.0F, 0.0F}, 20);
		settle();
		EXPECT_TRUE(strips->isSeedAwaited(item)) << "one short, whatever lies beside the container";
		EXPECT_FALSE(strips->isSeedAwaited(crop));
		setSeedIn(*world, container, 80);
		settle();
		EXPECT_FALSE(strips->isSeedAwaited(item));

		drawField(
			rectangle(0, 10'000, 40'000, 14'000), 0, {rectangle(0, 10'000, 25'000, 14'000), rectangle(25'000, 10'000, 40'000, 14'000)}
		);
		settle();
		EXPECT_TRUE(strips->isSeedAwaited(item)) << "two fields want 160";
		setSeedIn(*world, container, 160);
		settle();
		EXPECT_FALSE(strips->isSeedAwaited(item));
		setSeedIn(*world, container, 0);
		settle();
		EXPECT_TRUE(strips->isSeedAwaited(item));
		ASSERT_EQ(store.setCrop(store.all().front().id, 0), "");
		ASSERT_EQ(store.setCrop(store.all().back().id, 0), "");
		step(1);
		EXPECT_FALSE(strips->isSeedAwaited(item)) << "no crop";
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
