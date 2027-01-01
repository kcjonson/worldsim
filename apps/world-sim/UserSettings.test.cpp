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
		.guidesFromNorthAndSouth = !start.guidesFromNorthAndSouth,
		.guideCrossings = !start.guideCrossings,
		.commonLengths = !start.commonLengths,
		.guideDistances = !start.guideDistances,
		.angleReadout = !start.angleReadout,
		.roundLengths = !start.roundLengths,
		.showKeyGuide = !start.showKeyGuide,
		.foundationMode =
			start.foundationMode == assets::DrawingMode::Rectangle ? assets::DrawingMode::Freeform : assets::DrawingMode::Rectangle,
		.fieldMode = start.fieldMode == assets::DrawingMode::Paint ? assets::DrawingMode::Freeform : assets::DrawingMode::Paint,
		.brushShape = start.brushShape == geometry::BrushShape::Circle ? geometry::BrushShape::Square : geometry::BrushShape::Circle,
		.brushWidthMeters = start.brushWidthMeters + 1.3F,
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
	file.set("drawing.foundationMode", "Wall");
	file.set("drawing.brushShape", "Triangle");
	file.set("drawing.brushWidthMeters", 5000.0F);
	file.set("landing.showSuggestedSites", "yes");
	settings.landing.showSuggestedSites = true;

	settings.load(file);
	EXPECT_EQ(settings.drawing, expected);
	EXPECT_FALSE(settings.landing.showSuggestedSites);
}

TEST_F(UserSettingsFile, AFoundationIsNeverPainted) {
	const world_sim::DrawingSettings start = defaults();
	app::Settings					 file;
	file.set("drawing.foundationMode", "Paint");
	file.set("drawing.fieldMode", "Paint");

	world_sim::UserSettings& settings = world_sim::UserSettings::Get();
	settings.load(file);
	EXPECT_EQ(settings.drawing.foundationMode, start.foundationMode);
	EXPECT_EQ(settings.drawing.fieldMode, assets::DrawingMode::Paint);
}

// Basic and Freeform turn every helper off, with helpers turns them on; each turns Round lengths on and
// names its tool, and none touches Show key guide.
TEST(DrawingPresets, EachPresetSetsTheHelpersRoundLengthsAndTheToolAndNothingElse) {
	using world_sim::DrawingPreset;
	using world_sim::DrawingSettings;
	struct Case {
		DrawingPreset		   preset;
		bool				   helpers;
		assets::DrawingMode	   tool;
	};
	const Case cases[] = {
		{DrawingPreset::Basic, false, assets::DrawingMode::Rectangle},
		{DrawingPreset::Freeform, false, assets::DrawingMode::Freeform},
		{DrawingPreset::FreeformWithHelpers, true, assets::DrawingMode::Freeform},
	};
	for (const Case& test : cases) {
		for (const bool keyGuide : {false, true}) {
			const bool			  startHelpers = !test.helpers;
			const DrawingSettings start{
				.angleSteps = startHelpers,
				.guidesFromShape = startHelpers,
				.alignToExistingBuildings = startHelpers,
				.guidesFromNorthAndSouth = startHelpers,
				.guideCrossings = startHelpers,
				.commonLengths = startHelpers,
				.guideDistances = startHelpers,
				.angleReadout = startHelpers,
				.roundLengths = false,
				.showKeyGuide = keyGuide,
				.foundationMode =
					test.tool == assets::DrawingMode::Rectangle ? assets::DrawingMode::Freeform : assets::DrawingMode::Rectangle,
				.fieldMode = assets::DrawingMode::Paint,
				.brushShape = geometry::BrushShape::Square,
				.brushWidthMeters = 7.0F,
			};
			const DrawingSettings expected{
				.angleSteps = test.helpers,
				.guidesFromShape = test.helpers,
				.alignToExistingBuildings = test.helpers,
				.guidesFromNorthAndSouth = test.helpers,
				.guideCrossings = test.helpers,
				.commonLengths = test.helpers,
				.guideDistances = test.helpers,
				.angleReadout = test.helpers,
				.roundLengths = true,
				.showKeyGuide = keyGuide,
				.foundationMode = test.tool,
				.fieldMode = test.tool,
				.brushShape = geometry::BrushShape::Square,
				.brushWidthMeters = 7.0F,
			};
			EXPECT_EQ(world_sim::withPreset(start, test.preset), expected) << static_cast<int>(test.preset) << " key guide " << keyGuide;
		}
	}
}
