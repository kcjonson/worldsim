// What tells the player a colonist is in a mood episode: the marker over his head in the world and the badge on his
// roster card, both read from the episode he holds. See /docs/design/game-systems/colonists/mood.md (Where it shows in
// the UI).

#include "EpisodeMarkers.h"

#include "scenes/game/ui/adapters/ColonistAdapter.h"
#include "scenes/game/world/HumanFigureFixture.test.h"

#include <world/rendering/DrawnFrame.test.h>
#include <world/rendering/DynamicEntityRenderSystem.h>
#include <world/rendering/TurnedView.test.h>

#include <ecs/EntityPosition.h>
#include <ecs/ColonyMembership.h>
#include <ecs/LandingPoints.test.h>
#include <ecs/PlaceRounding.test.h>
#include <ecs/World.h>
#include <ecs/components/Action.h>
#include <ecs/components/AgentRadius.h>
#include <ecs/components/Colonist.h>
#include <ecs/components/Task.h>
#include <ecs/components/LowMood.h>
#include <ecs/components/Mood.h>
#include <ecs/components/Transform.h>
#include <ecs/systems/TimeSystem.h>
#include <ecs/TestPlanetClock.test.h>

#include <gtest/gtest.h>

#include <algorithm>
#include <numbers>

namespace world_sim {

	namespace {
		const world::GroundTurn kGround = worldview::test::groundRound(ecs::test::kLanding);

		ecs::EntityID colonistAt(ecs::World& world, const char* name, glm::vec2 at) {
			const ecs::EntityID colonist = world.createEntity();
			ecs::setPosition(world, colonist, ecs::test::pointFromLanding(at));
			world.addComponent<ecs::Colonist>(colonist, ecs::Colonist{.name = name});
			world.addComponent<ecs::Mood>(colonist, ecs::Mood{.value = 20.0F});
			world.addComponent<ecs::AgentRadius>(colonist, ecs::AgentRadius{});
			ecs::joinColony(world, colonist);
			return colonist;
		}

	} // namespace

	// A marker stands over each colony member holding an episode, at his position, and over nobody else: not a colonist
	// with no episode, and not one who has left the colony.
	TEST(EpisodeMarkersTest, AMarkerStandsOverEachMemberHoldingAnEpisode) {
		ecs::World			world;
		worldview::DrawnMovers movers;
		const worldview::FigureDrawing figures{};
		worldview::TemplateBoundsCache boxes;
		const ecs::EntityID sulking = colonistAt(world, "Bob", {3.0F, 4.0F});
		colonistAt(world, "Mara", {6.0F, 1.0F});
		const ecs::EntityID gone = colonistAt(world, "Rin", {9.0F, 2.0F});
		world.addComponent<ecs::LowMoodEpisode>(sulking, ecs::LowMoodEpisode{});
		world.addComponent<ecs::LowMoodEpisode>(gone, ecs::LowMoodEpisode{});
		ecs::leaveColony(world, gone);
		worldview::test::showNow(world, movers);

		const std::vector<EpisodeMarker> markers = episodeMarkers(world, movers, figures, boxes, kGround);
		ASSERT_EQ(markers.size(), 1U);
		EXPECT_EQ(markers.front().colonist, sulking);
		EXPECT_NEAR(ecs::test::metersFromLanding(markers.front().headEnd).x, 3.0F, ecs::test::kPlaceRoundingMeters);
		EXPECT_LE(ecs::test::metersFromLanding(markers.front().headEnd).y, 4.0F + ecs::test::kPlaceRoundingMeters) << "at or above where he stands";

		const double before = movers.latest();
		world.addComponent<ecs::Velocity>(sulking, ecs::Velocity{{1.0F, 0.0F}});
		ecs::setPosition(world, sulking, ecs::test::pointFromLanding({4.0F, 4.0F}));
		movers.record(world, 1.0);
		movers.showAt(before);
		const std::vector<EpisodeMarker> behind = episodeMarkers(world, movers, figures, boxes, kGround);
		EXPECT_EQ(behind.front().headEnd, markers.front().headEnd) << "over him as he is drawn";

		world.removeComponent<ecs::LowMoodEpisode>(sulking);
		EXPECT_TRUE(episodeMarkers(world, movers, figures, boxes, kGround).empty()) << "the marker goes as the episode ends";
	}

	// By a skeleton figure the marker stands clear of his head as his pose draws it (skeleton-figures.md, section 5.12):
	// above it while he stands or works, and beyond it the way it points once he lies asleep.
	TEST(EpisodeMarkersTest, TheMarkerStandsOnAFiguresCrown) {
		const testing::HumanFigureAssets human;
		ASSERT_TRUE(human.loaded);
		ecs::World world;
		worldview::TemplateBoundsCache boxes;
		world.registerSystem<ecs::TimeSystem>(ecs::testPlanetClock());
		worldview::DynamicEntityRenderSystem render;
		worldview::DrawnMovers				 movers;
		const worldview::FigureDrawing&		 figures = render.figureDrawing();
		worldview::test::lookAt(render, ecs::test::kLanding);
		const ecs::EntityID sulking = colonistAt(world, "Bob", {3.0F, 4.0F});
		testing::drawAsHuman(world, sulking);
		world.addComponent<ecs::LowMoodEpisode>(sulking, ecs::LowMoodEpisode{});
		worldview::test::drawFrame(world, movers, render, 0.016F);

		const glm::vec2 standing = ecs::test::metersFromLanding(episodeMarkers(world, movers, figures, boxes, kGround).front().headEnd);
		EXPECT_NEAR(standing.x, 3.0F, 0.1F);
		EXPECT_LT(standing.y, 4.0F - 0.6F) << "his 1.72 m is 0.6 m up the screen";
		EXPECT_GT(standing.y, 4.0F - 0.9F);
		EXPECT_EQ(episodeMarkers(world, movers, figures, boxes, kGround).front().away, glm::vec2(0.0F, -1.0F));

		// Asleep where he stood, heading +x: he lies with his head behind his hips.
		const ecs::ActionValues sleeping{.asleep = true, .motion = "sleep"};
		world.getComponent<ecs::Rotation>(sulking)->radians = 0.0F;
		world.addComponent<ecs::Action>(sulking, ecs::Action{});
		world.addComponent<ecs::Task>(sulking, ecs::Task{});
		world.getComponent<ecs::Action>(sulking)->values = &sleeping;
		world.getComponent<ecs::Task>(sulking)->state = ecs::TaskState::Arrived;
		worldview::test::drawFrame(world, movers, render, 0.016F);
		const glm::vec2 lying = ecs::test::metersFromLanding(episodeMarkers(world, movers, figures, boxes, kGround).front().headEnd);
		EXPECT_LT(lying.x, 3.0F - 0.5F) << "over his head, not his hips";
		EXPECT_GT(lying.y, 4.0F - 0.35F) << "his head is on the ground";

		EXPECT_NEAR(episodeMarkers(world, movers, figures, boxes, kGround).front().away.x, -1.0F, 0.05F);

		// Posed from his first frame, so he is at his heading at once. Asleep, the marker goes the way his head points,
		// which is opposite to his heading; at work on his feet it goes up.
		const ecs::ActionValues working{.motion = "work"};
		const auto posed = [&](const char* name, glm::vec2 at, float heading, const ecs::ActionValues& values) {
			const ecs::EntityID colonist = colonistAt(world, name, at);
			testing::drawAsHuman(world, colonist);
			world.getComponent<ecs::Rotation>(colonist)->radians = heading;
			world.addComponent<ecs::LowMoodEpisode>(colonist, ecs::LowMoodEpisode{});
			world.addComponent<ecs::Action>(colonist, ecs::Action{});
			world.addComponent<ecs::Task>(colonist, ecs::Task{});
			world.getComponent<ecs::Action>(colonist)->values = &values;
			world.getComponent<ecs::Task>(colonist)->state = ecs::TaskState::Arrived;
			return colonist;
		};
		constexpr float		kQuarterTurn = std::numbers::pi_v<float> / 2.0F;
		const ecs::EntityID headDown = posed("Mara", {6.0F, 4.0F}, -kQuarterTurn, sleeping);
		const ecs::EntityID headUp = posed("Rin", {9.0F, 4.0F}, kQuarterTurn, sleeping);
		const ecs::EntityID diagonal = posed("Ada", {12.0F, 4.0F}, -kQuarterTurn / 2.0F, sleeping);
		const ecs::EntityID worker = posed("Grace", {15.0F, 4.0F}, -kQuarterTurn, working);
		worldview::test::drawFrame(world, movers, render, 0.016F);
		const std::vector<EpisodeMarker> markers = episodeMarkers(world, movers, figures, boxes, kGround);
		const auto markerOf = [&markers](ecs::EntityID colonist) { return *std::ranges::find(markers, colonist, &EpisodeMarker::colonist); };
		const auto endOf = [&markerOf](ecs::EntityID colonist) { return ecs::test::metersFromLanding(markerOf(colonist).headEnd); };

		EXPECT_NEAR(markerOf(headDown).away.y, 1.0F, 0.05F);
		EXPECT_GT(endOf(headDown).y, 4.0F + 0.5F) << "past his head, not at his chin";
		EXPECT_NEAR(markerOf(headUp).away.y, -1.0F, 0.05F);
		EXPECT_LT(endOf(headUp).y, 4.0F - 0.5F);
		EXPECT_NEAR(markerOf(diagonal).away.x, -0.707F, 0.2F);
		EXPECT_NEAR(markerOf(diagonal).away.y, 0.707F, 0.2F);
		EXPECT_LT(endOf(diagonal).x, 12.0F - 0.3F);
		EXPECT_GT(endOf(diagonal).y, 4.0F + 0.3F);
		EXPECT_EQ(markerOf(worker).away, glm::vec2(0.0F, -1.0F));
		EXPECT_LT(endOf(worker).y, 4.0F - 0.3F) << "above him, whatever he leans";
	}

	// The marker flashes as each burst of an episode in bursts begins, for a fixed real time from the frame that first
	// sees it, whatever the game's speed: the game clock standing still (paused) does not hold it, and a burst that began
	// long ago in game time (fast forward) still flashes its whole real time. An episode with no burst begun never flashes.
	TEST(EpisodeMarkersTest, TheMarkerFlashesAsABurstBegins) {
		ecs::World			world;
		worldview::DrawnMovers movers;
		const worldview::FigureDrawing figures{};
		worldview::TemplateBoundsCache boxes;
		const ecs::EntityID venting = colonistAt(world, "Bob", {0.0F, 0.0F});
		world.addComponent<ecs::LowMoodEpisode>(venting, ecs::LowMoodEpisode{.bursts = 6});
		worldview::test::showNow(world, movers);
		EpisodeMarkers markers;
		const auto	   flashing = [&](double realSeconds) {
			  const std::vector<EpisodeMarker> drawn = markers.frame(world, movers, figures, realSeconds, boxes, kGround);
			  return drawn.size() == 1 && drawn.front().flashing;
		};
		EXPECT_FALSE(flashing(100.0)) << "no burst begun";
		world.getComponent<ecs::LowMoodEpisode>(venting)->burstBeganAt = 30.0;
		EXPECT_TRUE(flashing(101.0)) << "the first frame to see it";
		EXPECT_TRUE(flashing(101.0 + (kBurstFlashRealSeconds * 0.5)));
		EXPECT_FALSE(flashing(101.0 + kBurstFlashRealSeconds)) << "over in real time, though the game clock stood still";
		EXPECT_FALSE(flashing(200.0));
		world.getComponent<ecs::LowMoodEpisode>(venting)->burstBeganAt = 30.25;
		EXPECT_TRUE(flashing(200.0)) << "again at the next burst";
		EXPECT_TRUE(flashing(200.0 + (kBurstFlashRealSeconds * 0.9))) << "its whole real time at any speed";
		EXPECT_EQ(episodeMarkers(world, movers, figures, boxes, kGround).front().flashing, false) << "the plain list flashes nothing";
	}

	// The roster card reads the episode as its badge: on while he holds one, off once it ends.
	TEST(EpisodeMarkersTest, TheCardsBadgeFollowsTheEpisode) {
		ecs::World			world;
		const ecs::EntityID sulking = colonistAt(world, "Bob", {0.0F, 0.0F});
		const ecs::EntityID content = colonistAt(world, "Mara", {2.0F, 0.0F});
		world.addComponent<ecs::LowMoodEpisode>(sulking, ecs::LowMoodEpisode{});
		const auto badgeOf = [&world](ecs::EntityID colonist) {
			const std::vector<adapters::ColonistData> cards = adapters::getColonists(world);
			const auto card = std::ranges::find(cards, colonist, &adapters::ColonistData::id);
			return card != cards.end() && card->inEpisode;
		};
		EXPECT_TRUE(badgeOf(sulking));
		EXPECT_FALSE(badgeOf(content));
		world.removeComponent<ecs::LowMoodEpisode>(sulking);
		EXPECT_FALSE(badgeOf(sulking));
	}

	// An episode's action shows no progress on the card or the panel, which read it alike: an hours-long mood is no meter
	// filling. The same action out of an episode shows how far along it is.
	TEST(EpisodeMarkersTest, AnEpisodeShowsNoProgress) {
		ecs::World			world;
		const ecs::EntityID sulking = colonistAt(world, "Bob", {0.0F, 0.0F});
		ecs::Task			task;
		task.chain.depth = 1;
		task.chain.entryKind = ecs::ChainEntryKind::Need;
		world.addComponent<ecs::Task>(sulking, task);
		const ecs::ActionValues sulk{.id = "sulk", .label = "Sulk", .seconds = 10.0F};
		ecs::Action				action = ecs::Action::fromEntry(sulk);
		action.duration = 10.0F;
		action.elapsed = 5.0F;
		world.addComponent<ecs::Action>(sulking, action);
		EXPECT_FLOAT_EQ(adapters::getColonistActivity(world, sulking).progress, 0.5F);
		world.addComponent<ecs::LowMoodEpisode>(sulking, ecs::LowMoodEpisode{});
		EXPECT_LT(adapters::getColonistActivity(world, sulking).progress, 0.0F);
	}

} // namespace world_sim
