#include "UserSettings.h"
#include <construction/ConstructionPoints.test.h>
#include "scenes/game/world/construction/DrawingSystem.h"
#include "scenes/game/world/construction/DrawingSystemFixture.test.h"

#include <construction/ConstructionWorld.h>
#include <construction/SnapEngine.h>

#include <gtest/gtest.h>

#include <iterator>
#include <span>
#include <string>
#include <vector>

using world_sim::testing::DrawingWallChainTest;
using world_sim::testing::testedSettings;
using ecs::test::pointFromLanding;
using world_sim::testing::landingMeters;

// Rooms clicked by hand along a foundation's edges, as played with the drawing helpers off. A pointer near a corner
// but past its catch lands where Round lengths puts it, a few millimetres outside the inset line of the edge ahead;
// the wall to it fits, but the next wall, along that edge, would hang over it. Staying on the foundation is no
// helper, so the point goes onto the inset line whatever the helpers are set to.
class DrawingByHandAlongAFoundationTest : public DrawingWallChainTest {
  protected:
	// 120 px per metre: the corner catch is 0.133 m and the edge catch 0.1 m, Round lengths rounds to 0.1 m.
	static constexpr float kCloseZoom = 15.0F;

	// The chain room: 5 m by 5 m at 28.7 degrees round (-5, -30), and the pointers of the room's one chain.
	static constexpr glm::vec2 kChainRoomCentre{-5.0F, -30.0F};
	static constexpr glm::vec2 kChainRoomRing[] = {{-5.992F, -33.393F}, {-1.607F, -30.992F}, {-4.008F, -26.607F}, {-8.393F, -29.008F}};
	static constexpr glm::vec2 kChainRoomPointers[] =
		{{-4.014F, -26.691F}, {-8.211F, -29.071F}, {-5.86F, -33.256F}, {-1.736F, -30.887F}, {-4.1F, -26.709F}};

	// The Drawing Settings `settings`, a fresh tool, and a built foundation `ring` shown close up round `centre`,
	// with the wall tool on.
	void startRoom(const world_sim::DrawingSettings& settings, glm::vec2 centre, std::span<const glm::vec2> ring) {
		world_sim::UserSettings::Get().drawing = settings;
		seen.camera.setCenter(pointFromLanding(centre));
		seen.camera.setZoom(kCloseZoom);
		seen.visibility.revealLanding(pointFromLanding(centre), 15.0F);
		restartDrawing();
		const auto foundation = construction::test::commitFoundation(drawing->world(), construction::test::pointsAtMeters(std::vector<cedar::Vec2>(ring.begin(), ring.end())), "Wood");
		ASSERT_TRUE(foundation.ok());
		drawing->world().setState(foundation.id, construction::FoundationState::Built);
		drawing->activateWallTool();
	}

	// Hovers and clicks each pointer, a chain at a time (Alt held when `freeform`), and gives each refusal the hover
	// shows.
	std::vector<std::string> drawChains(const std::vector<std::vector<glm::vec2>>& chains, bool freeform = false) {
		std::vector<std::string> refusals;
		for (const std::vector<glm::vec2>& chain : chains) {
			for (const glm::vec2 pointer : chain) {
				if (freeform) {
					hoverFreeform(pointer);
				} else {
					hover(pointer);
				}
				if (!drawing->status().valid) {
					refusals.push_back(
						"(" + std::to_string(pointer.x) + ", " + std::to_string(pointer.y) + "): " + drawing->status().message
					);
				}
				if (freeform) {
					clickFreeform(pointer);
				} else {
					click(pointer);
				}
			}
			drawing->finishChain();
		}
		return refusals;
	}

	[[nodiscard]] std::vector<std::string> drawChainRoom(bool freeform = false) {
		return drawChains({{std::begin(kChainRoomPointers), std::end(kChainRoomPointers)}}, freeform);
	}

	static world_sim::DrawingSettings basic() { return world_sim::withPreset(testedSettings(), world_sim::DrawingPreset::Basic); }
};

TEST_F(DrawingByHandAlongAFoundationTest, BothRoomsArePlacedWholeWithTheHelpersOff) {
	startRoom(basic(), kChainRoomCentre, kChainRoomRing);
	EXPECT_EQ(drawChainRoom(), std::vector<std::string>{});
	EXPECT_EQ(drawing->world().segments().size(), 4U) << "the chain room";

	// 6 m by 3.5 m at 45 degrees round (28, -40), drawn a wall at a time. The third wall's pointer rounds to 5.8 m,
	// 2 mm outside the inset line of the edge the fourth wall runs along.
	startRoom(
		basic(), {28.0F, -40.0F}, std::vector<glm::vec2>{{27.116F, -43.359F}, {31.359F, -39.116F}, {28.884F, -36.641F}, {24.641F, -40.884F}}
	);
	const glm::vec2 west{24.70F, -40.88F};
	const glm::vec2 south{28.88F, -36.73F};
	const glm::vec2 east{31.27F, -39.116F};
	const glm::vec2 north{27.079F, -43.1395F};
	EXPECT_EQ(drawChains({{west, south}, {south, east}, {east, north}, {north, west}}), std::vector<std::string>{});
	EXPECT_EQ(drawing->world().segments().size(), 4U) << "the wall by wall room";
}

// A Heavy wall's inset line is 0.152 m in, so the chain room's pointers, 0.13 m to 0.14 m from the edges, are in the
// strip beside them: the room is placed whole with the helpers off, and with Alt held, where no length rounds.
TEST_F(DrawingByHandAlongAFoundationTest, AHeavyRoomIsPlacedWholeWithTheHelpersOffAndWithAltHeld) {
	for (const bool freeform : {false, true}) {
		startRoom(basic(), kChainRoomCentre, kChainRoomRing);
		drawing->setActiveThicknessPreset("Heavy");
		EXPECT_EQ(drawChainRoom(freeform), std::vector<std::string>{}) << (freeform ? "Alt held" : "helpers off");
		EXPECT_EQ(drawing->world().segments().size(), 4U) << (freeform ? "Alt held" : "helpers off");
	}
}

// An L, drawn by hand along its edges round its inner corner with the helpers off: every point is taken.
TEST_F(DrawingByHandAlongAFoundationTest, AnLIsPlacedWholeAlongItsEdgesRoundItsInnerCorner) {
	const std::vector<glm::vec2> ring{{-3.0F, -3.0F}, {3.1F, -3.0F}, {3.1F, 0.1F}, {0.0F, 0.1F}, {0.0F, 3.0F}, {-3.0F, 3.0F}};
	startRoom(basic(), {0.0F, 0.0F}, ring);
	const std::vector<std::string> refusals = drawChains(
		{{{-2.88F, -2.88F}, {2.98F, -2.88F}, {2.98F, -0.02F}, {-0.12F, -0.02F}, {-0.12F, 2.88F}, {-2.88F, 2.88F}, {-2.88F, -2.88F}}}
	);
	EXPECT_EQ(refusals, std::vector<std::string>{});
	EXPECT_EQ(drawing->world().segments().size(), 6U) << lastToast();
}

// Every on and off of the nine Drawing Settings switches over the chain room: every point is taken.
TEST_F(DrawingByHandAlongAFoundationTest, TheChainRoomIsPlacedWholeUnderEverySettingOfTheHelpers) {
	int refused = 0;
	for (unsigned mask = 0; mask < 512U; ++mask) {
		const auto switchedOn = [mask](unsigned bit) {
			return (mask & (1U << bit)) != 0U;
		};
		world_sim::DrawingSettings settings = testedSettings();
		settings.angleSteps = switchedOn(0);
		settings.guidesFromShape = switchedOn(1);
		settings.alignToExistingBuildings = switchedOn(2);
		settings.guidesFromNorthAndSouth = switchedOn(3);
		settings.guideCrossings = switchedOn(4);
		settings.commonLengths = switchedOn(5);
		settings.guideDistances = switchedOn(6);
		settings.angleReadout = switchedOn(7);
		settings.roundLengths = switchedOn(8);
		startRoom(settings, kChainRoomCentre, kChainRoomRing);
		const std::vector<std::string> refusals = drawChainRoom();
		if (!refusals.empty() && refused == 0) {
			ADD_FAILURE() << "switches " << mask << ": " << refusals.front();
		}
		refused += static_cast<int>(refusals.size());
		EXPECT_EQ(drawing->world().segments().size(), 4U) << "switches " << mask;
	}
	EXPECT_EQ(refused, 0);
}

// Inside the inset line a point lands where the pointer is; off the foundation it is refused as before. Round lengths
// is off, since a rounded length would move the point inside.
TEST_F(DrawingByHandAlongAFoundationTest, APointInsideStaysAndOneOffTheFoundationIsRefused) {
	world_sim::DrawingSettings unrounded = basic();
	unrounded.roundLengths = false;
	startRoom(unrounded, kChainRoomCentre, kChainRoomRing);
	click(kChainRoomPointers[0]);
	ASSERT_EQ(drawing->status().pointCount, 1);

	const glm::vec2 inside{-5.1F, -28.7F};
	hover(inside);
	const world_sim::DrawingSnapshot shown = drawing->snapshot();
	const auto						 proposed = shown.snap;
	ASSERT_TRUE(proposed.has_value());
	EXPECT_EQ(proposed->kind, construction::SnapKind::None);
	EXPECT_EQ(geometry::quantize(landingMeters(shown, proposed->point)), geometry::quantize(cedar::Vec2{inside.x, inside.y}));
	EXPECT_TRUE(drawing->status().valid) << drawing->status().message;

	// 0.15 m off the foundation past the middle of its north-west edge, beyond the edge catch.
	const glm::vec2 outside{-7.324F, -31.272F};
	hover(outside);
	EXPECT_FALSE(drawing->status().valid);
	EXPECT_NE(drawing->status().message.find("wall off the foundation"), std::string::npos) << drawing->status().message;
}
