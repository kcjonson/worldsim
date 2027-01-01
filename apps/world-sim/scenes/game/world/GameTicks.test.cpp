#include "scenes/game/world/GameTicks.h"

#include "headless/ForestGame.test.h"
#include "scenes/game/world/recording/OrderRecorder.h"

#include <construction/ConstructionWorld.h>
#include <ecs/systems/TimeSystem.h>
#include <fields/FieldEntity.h>
#include <world/coordinates/Frame.h>

#include <gtest/gtest.h>
#include <test-support/TempFolder.h>

#include <cstdint>
#include <filesystem>
#include <fstream>
#include <limits>
#include <memory>
#include <string>
#include <vector>

namespace {

	using namespace world_sim;

	/// A recorded game with a field, whose name is the order given here, and two built floors that touch, not yet merged.
	class GameTicksTest : public ::testing::Test {
	  protected:
		static constexpr double kTick = 0.05; // of play
		static constexpr std::uint64_t kUpdatesBefore = 10;

		void SetUp() override {
			ASSERT_EQ(data.errors(), std::vector<std::string>{});
			const HeadlessGame::Args args = world_sim::testing::forestGame(data);
			game = std::make_unique<HeadlessGame>(args);
			for (int step = 0; step < static_cast<int>(kUpdatesBefore); ++step) {
				game->step();
			}
			makeField();
			ASSERT_NO_FATAL_FAILURE(buildFloors());
			recorder = OrderRecorder::begin(
				file(),
				{.start = args.game.start,
				 .world = game->entities(),
				 .construction = game->plans().world(),
				 .fields = game->running().fields(),
				 .worked = game->running().workedGround(),
				 .entries = data.rules().entries}
			);
			ASSERT_NE(recorder, nullptr);
			ticks = std::make_unique<GameTicks>(argsOf());
		}

		[[nodiscard]] GameTicks::Args argsOf(double mostMilliseconds = std::numeric_limits<double>::infinity()) {
			return {
				.simulation = game->running(),
				.drawing = game->plans(),
				.recorder = recorder.get(),
				.mostMilliseconds = mostMilliseconds,
				.placeHerds = [this] { called("herds"); },
				.giveHeldOrders = [this] { called("held orders"); },
				.letGoOfLanding = [this] { called("landing"); },
				.followWalks = [this] { called("walks"); },
				.recordMovers = [this] { note("movers"); },
			};
		}

		void nameField(const std::string& name) {
			fields::FieldStore& fields = game->running().fields();
			ASSERT_EQ(fields.rename(fields.all().front().id, name), "");
		}
		[[nodiscard]] std::size_t floors() const { return game->plans().world().foundations().size(); }
		[[nodiscard]] ecs::TimeSystem& clock() { return game->entities().getSystem<ecs::TimeSystem>(); }

		/// Each order written: when, its verb, and what a field is named by it.
		[[nodiscard]] std::vector<std::string> written() const {
			std::ifstream		text(file());
			const RecordingRead recording = readRecording(text);
			if (!recording.game) {
				return {recording.problem};
			}
			std::vector<std::string> lines;
			for (const RecordedOrder& order : recording.game->orders) {
				lines.push_back("after " + std::to_string(order.updates - kUpdatesBefore) + " " + order.line.verb + (order.line.verb == "field_name" ? " " + std::string(order.line.value("name")) : ""));
			}
			return lines;
		}

		test_support::TempFolder		folder{"game-ticks"}; // outlasts the recorder, which holds a file in it open
		GameData						data;
		std::unique_ptr<HeadlessGame>	game;
		std::unique_ptr<OrderRecorder>	recorder;
		std::unique_ptr<GameTicks>		ticks;
		std::vector<std::string>		calls;		///< each with the updates and the floors there were
		bool							isNaming = false; ///< each hook but the last names the field after itself

	  private:
		[[nodiscard]] std::filesystem::path file() const { return folder.path() / "orders.txt"; }

		void note(const std::string& hook) {
			calls.push_back(hook + ", update " + std::to_string(game->entities().updateNumber()) + ", floors " + std::to_string(floors()));
		}
		void called(const std::string& hook) {
			note(hook);
			if (isNaming) {
				nameField(hook);
			}
		}

		void makeField() {
			for (int south = 0; south < 60 && game->running().fields().all().empty(); ++south) {
				const world::Frame frame = world::Frame::at(game->home() + glm::vec2(20.0F, static_cast<float>(south) - 30.0F));
				(void)fields::makeField(
					game->entities(), game->running().fields(), game->running().drawnAreas(), frame, {{0, 0}, {3000, 0}, {3000, 3000}, {0, 3000}}, 0
				);
			}
			ASSERT_FALSE(game->running().fields().all().empty());
		}

		void buildFloors() {
			construction::ConstructionWorld& built = game->plans().world();
			const world::Frame				 frame = built.frameAt(game->home() + glm::vec2(-24.0F, 0.0F));
			for (const geometry::Ring& ring :
				 {geometry::Ring{{0, 0}, {3000, 0}, {3000, 3000}, {0, 3000}}, geometry::Ring{{3000, 0}, {6000, 0}, {6000, 3000}, {3000, 3000}}}) {
				const auto floor = built.commitFoundation(frame, ring, "Wood");
				ASSERT_TRUE(floor.ok());
				ASSERT_NE(game->plans().foundations().spawnBlueprintEntity(floor.id), ecs::kInvalidEntity);
				ASSERT_TRUE(built.setState(floor.id, construction::FoundationState::Built));
			}
		}
	};

	using Lines = std::vector<std::string>;

	// An order given before the update is written before it, one given after the recorder's second look before the next, and
	// what the update itself does, or a merge after it, is no order.
	TEST_F(GameTicksTest, EachPartOfAnUpdateComesInItsOrder) {
		const std::uint64_t updates = game->entities().updateNumber();
		const std::string	before = ", update " + std::to_string(updates);
		const std::string	after = ", update " + std::to_string(updates + 1);
		isNaming = true;
		EXPECT_EQ(ticks->frame(kTick), 1);
		EXPECT_EQ(
			calls, (Lines{
					   "herds" + before + ", floors 2", "held orders" + before + ", floors 2", "landing" + after + ", floors 2",
					   "walks" + after + ", floors 1", "movers" + after + ", floors 1"
				   })
		);

		isNaming = false;
		EXPECT_EQ(ticks->frame(kTick), 1);
		EXPECT_EQ(written(), (Lines{"after 0 field_name held orders", "after 1 field_name walks"}));
	}

	// A frame has the updates that are due at the speed chosen, and keeps what is left of one for the next.
	TEST_F(GameTicksTest, TheSpeedAndTheFrameOnlyDecideHowManyUpdatesRun) {
		const double before = clock().walkingSeconds();
		EXPECT_EQ(ticks->frame(0.0), 0);
		int updates = 0;
		for (int frame = 0; frame < 60; ++frame) {
			updates += ticks->frame(1.0 / 60.0);
		}
		EXPECT_EQ(updates, 20);
		EXPECT_NEAR(ticks->timesNormalReached(), 1.0, 1e-9);
		clock().setSpeed(ecs::GameSpeed::VeryFast);
		EXPECT_EQ(ticks->frame(0.012), 2);
		EXPECT_NEAR(ticks->owed(), 0.02, 1e-9);
		EXPECT_EQ(ticks->frame(0.003), 1);
		clock().setSpeed(ecs::GameSpeed::Fast);
		EXPECT_EQ(ticks->frame(0.05), 3);
		EXPECT_DOUBLE_EQ(clock().walkingSeconds() - before, 26 * kTick);
	}

	// Out of time, a frame runs one update and drops the rest of the play it was due, but for what is no whole update.
	TEST_F(GameTicksTest, AFrameOutOfTimeRunsFewerUpdates) {
		ticks = std::make_unique<GameTicks>(argsOf(0.0));
		clock().setSpeed(ecs::GameSpeed::VeryFast);
		EXPECT_EQ(ticks->frame(0.022), 1);
		EXPECT_NEAR(ticks->owed(), 0.02, 1e-9);
		EXPECT_EQ(ticks->frame(0.002), 0);
		EXPECT_EQ(ticks->frame(1.0), 1);
		EXPECT_LT(ticks->timesNormalReached(), 0.2);
	}

	TEST_F(GameTicksTest, APauseOnlyWritesDownWhatIsOrdered) {
		clock().pause();
		const std::uint64_t updates = game->entities().updateNumber();
		for (const char* name : {"North", "South"}) {
			nameField(name);
			EXPECT_EQ(ticks->frame(kTick), 0);
		}
		EXPECT_EQ(calls, Lines{});
		EXPECT_EQ(game->entities().updateNumber(), updates);
		EXPECT_EQ(floors(), 2U);
		EXPECT_EQ(written(), (Lines{"after 0 field_name North", "after 0 field_name South"}));
	}

} // namespace
