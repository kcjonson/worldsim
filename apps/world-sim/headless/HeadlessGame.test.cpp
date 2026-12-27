// A whole game, recorded as it is played and played again from the recording.

#include "HeadlessGame.h"
#include "MadeUpWork.h"

#include "scenes/game/world/recording/OrderRecorder.h"

#include <ecs/MarkRegistry.h>
#include <ecs/components/Colonist.h>
#include <ecs/systems/AIDecisionSystem.h>
#include <ecs/systems/MarkSystem.h>
#include <ecs/systems/NavigationSystem.h>
#include <ecs/systems/TimeSystem.h>
#include <world/coordinates/WorldGrid.h>
#include <world/coordinates/WorldPointTestSupport.h>
#include <world/globe/GroundTestWorld.h>
#include <worldgen/data/Biome.h>
#include <worldgen/data/WorldData.h>
#include <worldgen/globe/PlaceLatLon.h>
#include <worldgen/orbit/PlanetClock.h>

#include <gtest/gtest.h>
#include <test-support/TempFolder.h>

#include <algorithm>
#include <cstdint>
#include <fstream>
#include <map>
#include <memory>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

namespace {

	using namespace world_sim;

	std::shared_ptr<const worldgen::GeneratedWorld> forest() {
		using worldgen::WorldField;
		auto made = world::globe::test_support::makeUniform(world::WorldGrid::active().planet(), worldgen::Biome::TemperateDeciduousForest);
		made->validFields |= static_cast<std::uint32_t>(WorldField::FlowAccum) | static_cast<std::uint32_t>(WorldField::Downhill) |
							 static_cast<std::uint32_t>(WorldField::Precipitation);
		return made;
	}

	RecordedStart startOn(const worldgen::GeneratedWorld& planet) {
		const world::WorldPoint drop = world::test::origin();
		const worldgen::LatLon	origin = worldgen::globe::latLonOf(drop.place());
		return {
			.sessionSeed = 7,
			.worldSeed = planet.params.seed,
			.drop = drop,
			.clockStart = worldgen::startClock(planet.orbit, worldgen::landingOrbitFraction(planet.orbit, origin), origin),
			.party = {{.name = "Ann = 1%", .skills = {{"Construction", 7.1F}}}, {.name = "Bo", .skills = {}}},
		};
	}

	TEST(RecordedGameTest, ReadsBackAsItWasWritten) {
		const std::shared_ptr<const worldgen::GeneratedWorld> planet = forest();
		const RecordedStart									  start = startOn(*planet);
		const RecordedOrder order{.seconds = 0.1 + 0.2, .line = {.verb = "craft", .values = {{"thing", "A = 50% b"}, {"only", ""}}}};

		std::istringstream	text(textOf(start) + textOf(order));
		const RecordingRead read = readRecording(text);
		ASSERT_TRUE(read.game.has_value()) << read.problem;
		EXPECT_EQ(textOf(read.game->start), textOf(start));
		EXPECT_EQ(read.game->start.party[0].name, "Ann = 1%");
		EXPECT_EQ(read.game->start.clockStart.clockSecondsAtStart, start.clockStart.clockSecondsAtStart);
		ASSERT_EQ(read.game->orders.size(), 1U);
		EXPECT_EQ(read.game->orders[0].seconds, order.seconds);
		EXPECT_EQ(read.game->orders[0].line.values, order.line.values);

		std::istringstream noStart("1 speed to=2\n");
		EXPECT_FALSE(readRecording(noStart).game.has_value());
	}

	TEST(HeadlessGameTest, ARecordedGameIsPlayedAgain) {
		const GameData data;
		ASSERT_EQ(data.errors(), std::vector<std::string>{});
		const std::shared_ptr<const worldgen::GeneratedWorld> planet = forest();
		const RecordedStart									  start = startOn(*planet);
		const auto											  args = [&](RecordedGame recorded) {
			   return HeadlessGame::Args{.data = data, .planet = planet, .game = std::move(recorded), .workers = Workers::WaitedFor};
		};
		constexpr int kSteps = 150;

		const test_support::TempFolder		 folder("recorded-game");
		const auto							 file = folder.path() / "orders.txt";
		std::vector<ecs::SimulationChecksum> played;
		{
			HeadlessGame  game(args({.start = start, .orders = {}}));
			OrderRecorder recorder(
				{.file = file,
				 .start = start,
				 .world = game.entities(),
				 .construction = game.plans().world(),
				 .entries = data.rules().entries}
			);
			auto&				entities = game.entities();
			auto&				decisions = entities.getSystem<ecs::AIDecisionSystem>();
			const ecs::EntityID first = [&] {
				ecs::EntityID lowest = ecs::kInvalidEntity;
				entities.visitEach<ecs::Colonist>([&](ecs::EntityID entity, const ecs::Colonist&) {
					lowest = lowest == ecs::kInvalidEntity ? entity : std::min(lowest, entity);
					return true;
				});
				return lowest;
			}();
			for (int step = 0; step < kSteps; ++step) {
				if (step == 10) {
					ASSERT_EQ(giveWork(game, {.colonists = 2}), "");
				} else if (step == 30) {
					entities.getSystem<ecs::TimeSystem>().setSpeed(ecs::GameSpeed::VeryFast);
				} else if (step == 60) {
					ecs::MarkRegistry& marks = entities.getSystem<ecs::MarkSystem>().registry();
					ASSERT_TRUE(marks.unmark(marks.all().begin()->first));
					ASSERT_EQ(decisions.enterControl(first), ecs::AIDecisionSystem::OrderRefusal::None);
					const auto goal =
						entities.getSystem<ecs::NavigationSystem>().nearestPathablePoint(game.home() + glm::vec2(12.0F, 5.0F));
					ASSERT_TRUE(goal && decisions.issuePlayerMoveOrder(first, *goal));
				} else if (step == 100) {
					decisions.releaseControl(first);
					ASSERT_FALSE(game.plans().world().foundations().empty());
					ASSERT_TRUE(game.plans().demolishFoundation(game.plans().world().foundations().front().id).given);
				}
				recorder.beforeUpdate();
				game.step();
				recorder.afterUpdate(1.0F / 60.0F);
				played.push_back(game.checksum());
			}
		}

		std::ifstream		written(file);
		const RecordingRead recording = readRecording(written);
		ASSERT_TRUE(recording.game.has_value()) << recording.problem;
		std::map<std::string, int> given;
		for (const RecordedOrder& order : recording.game->orders) {
			++given[order.line.verb];
			EXPECT_NE(order.line.verb, kUnrecordedVerb) << textOf(order);
		}
		EXPECT_EQ(given["foundation"], 1);
		EXPECT_EQ(given["place"], 1);
		EXPECT_EQ(given["speed"], 1);
		EXPECT_EQ(given["unmark"], 1);
		EXPECT_EQ(given["control"], 1);
		EXPECT_EQ(given["move"], 1);
		EXPECT_EQ(given["release"], 1);
		EXPECT_EQ(given["demolish"], 1);
		EXPECT_GT(given["mark"], 10);

		const Playthrough again = playThrough(args(*recording.game), kSteps);
		EXPECT_EQ(again.refusals, std::vector<std::string>{});
		bool same = true;
		for (std::size_t step = 0; same && step < played.size(); ++step) {
			for (const ecs::ChecksumPart part : played[step].partsUnlike(again.sums[step])) {
				ADD_FAILURE() << ecs::checksumPartName(part) << " first differs at step " << step + 1;
				same = false;
			}
		}
	}

} // namespace
