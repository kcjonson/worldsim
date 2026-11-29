#include "UserSettings.h"

#include <settings/Settings.h>

#include <gtest/gtest.h>

namespace {

	class UserSettingsFile : public ::testing::Test {
	  protected:
		void SetUp() override {
			playerDrawing = world_sim::UserSettings::Get().drawing;
			playerLanding = world_sim::UserSettings::Get().landing;
		}
		void TearDown() override {
			world_sim::UserSettings::Get().drawing = playerDrawing;
			world_sim::UserSettings::Get().landing = playerLanding;
		}

		static world_sim::DrawingSettings defaults() {
			world_sim::UserSettings& settings = world_sim::UserSettings::Get();
			settings.load(app::Settings{});
			return settings.drawing;
		}

		world_sim::DrawingSettings playerDrawing;
		world_sim::LandingSettings playerLanding;
	};

} // namespace

// Every switch flipped from its default, so a key stored to the wrong field reads back wrong.
TEST_F(UserSettingsFile, SettingsComeBackAsTheyWereStored) {
	world_sim::UserSettings&		 settings = world_sim::UserSettings::Get();
	const world_sim::DrawingSettings start = defaults();
	const world_sim::DrawingSettings stored{
		.angleSteps = !start.angleSteps,
		.guidesFromShape = !start.guidesFromShape,
		.alignToExistingBuildings = !start.alignToExistingBuildings,
		.guidesFromWorldAxes = !start.guidesFromWorldAxes,
		.guideCrossings = !start.guideCrossings,
		.commonLengths = !start.commonLengths,
		.guideDistances = !start.guideDistances,
		.angleReadout = !start.angleReadout,
		.roundLengths = !start.roundLengths,
		.showKeyGuide = !start.showKeyGuide,
		.rectangleGridSpacingMeters = start.rectangleGridSpacingMeters == 1.0F ? 0.5F : 1.0F,
		.foundationTool = start.foundationTool == assets::FoundationTool::Rectangle ? assets::FoundationTool::Freeform : assets::FoundationTool::Rectangle,
	};
	const world_sim::LandingSettings storedLanding{.showSuggestedSites = true};
	settings.drawing = stored;
	settings.landing = storedLanding;
	app::Settings file;
	settings.store(file);

	settings.load(file);
	EXPECT_EQ(settings.drawing, stored);
	EXPECT_EQ(settings.landing, storedLanding);
}

// A load resets every value before reading it, so whatever was on before, a value the file gets wrong or
// leaves out reads as its default: the suggested-site markers off. A --no-settings launch loads an empty file.
TEST_F(UserSettingsFile, MalformedOrUnofferedValuesKeepTheDefaults) {
	world_sim::UserSettings& settings = world_sim::UserSettings::Get();
	settings.landing.showSuggestedSites = true;
	const world_sim::DrawingSettings expected = defaults();
	EXPECT_FALSE(settings.landing.showSuggestedSites) << "an empty file, as a --no-settings launch loads";

	app::Settings file;
	file.set("drawing.angleSteps", "yes");
	file.set("drawing.rectangleGridSpacingMeters", 0.25F);
	file.set("drawing.foundationTool", "Wall");
	file.set("landing.showSuggestedSites", "yes");
	settings.landing.showSuggestedSites = true;

	settings.load(file);
	EXPECT_EQ(settings.drawing, expected);
	EXPECT_FALSE(settings.landing.showSuggestedSites);

	file.set("drawing.foundationTool", "Freeform");
	settings.load(file);
	EXPECT_EQ(settings.drawing.foundationTool, assets::FoundationTool::Freeform) << "the file's word for a tool is read";
}

// Basic and Freeform turn every helper off, with helpers turns them on; each turns Round lengths on and
// names its tool, and none touches Show key guide or the grid spacing.
TEST(DrawingPresets, EachPresetSetsTheHelpersRoundLengthsAndTheToolAndNothingElse) {
	using world_sim::DrawingPreset;
	using world_sim::DrawingSettings;
	struct Case {
		DrawingPreset		   preset;
		bool				   helpers;
		assets::FoundationTool tool;
	};
	const Case cases[] = {
		{DrawingPreset::Basic, false, assets::FoundationTool::Rectangle},
		{DrawingPreset::Freeform, false, assets::FoundationTool::Freeform},
		{DrawingPreset::FreeformWithHelpers, true, assets::FoundationTool::Freeform},
	};
	for (const Case& test : cases) {
		for (const bool keyGuide : {false, true}) {
			const bool			  startHelpers = !test.helpers;
			const DrawingSettings start{
				.angleSteps = startHelpers,
				.guidesFromShape = startHelpers,
				.alignToExistingBuildings = startHelpers,
				.guidesFromWorldAxes = startHelpers,
				.guideCrossings = startHelpers,
				.commonLengths = startHelpers,
				.guideDistances = startHelpers,
				.angleReadout = startHelpers,
				.roundLengths = false,
				.showKeyGuide = keyGuide,
				.rectangleGridSpacingMeters = 0.5F,
				.foundationTool = test.tool == assets::FoundationTool::Rectangle ? assets::FoundationTool::Freeform : assets::FoundationTool::Rectangle,
			};
			const DrawingSettings expected{
				.angleSteps = test.helpers,
				.guidesFromShape = test.helpers,
				.alignToExistingBuildings = test.helpers,
				.guidesFromWorldAxes = test.helpers,
				.guideCrossings = test.helpers,
				.commonLengths = test.helpers,
				.guideDistances = test.helpers,
				.angleReadout = test.helpers,
				.roundLengths = true,
				.showKeyGuide = keyGuide,
				.rectangleGridSpacingMeters = 0.5F,
				.foundationTool = test.tool,
			};
			EXPECT_EQ(world_sim::withPreset(start, test.preset), expected) << static_cast<int>(test.preset) << " key guide " << keyGuide;
		}
	}
}
