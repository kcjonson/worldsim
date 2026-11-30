#include "UserSettings.h"

#include <settings/Settings.h>

#include <gtest/gtest.h>
#include <nlohmann/json.hpp>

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
		.foundationTool = start.foundationTool == assets::FoundationTool::Rectangle ? assets::FoundationTool::Freeform
																					: assets::FoundationTool::Rectangle,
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
/// leaves out reads as its default: the suggested-site markers off. A --no-settings launch loads an empty file. A
// key no setting reads any more (the rectangle tool's old grid spacing) is ignored.
TEST_F(UserSettingsFile, MalformedOrUnofferedValuesKeepTheDefaults) {
	world_sim::UserSettings& settings = world_sim::UserSettings::Get();
	settings.landing.showSuggestedSites = true;
	const world_sim::DrawingSettings expected = defaults();
	EXPECT_FALSE(settings.landing.showSuggestedSites) << "an empty file, as a --no-settings launch loads";

	app::Settings file;
	file.set("drawing.angleSteps", "yes");
	file.set("drawing.rectangleGridSpacingMeters", 0.5F);
	file.set("drawing.foundationTool", "Wall");
	file.set("landing.showSuggestedSites", "yes");
	settings.landing.showSuggestedSites = true;

	settings.load(file);
	EXPECT_EQ(settings.drawing, expected);
	EXPECT_FALSE(settings.landing.showSuggestedSites);
}

// Basic and Freeform turn every helper off, with helpers turns them on; each turns Round lengths on and
// names its tool, and none touches Show key guide.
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
				.foundationTool =
					test.tool == assets::FoundationTool::Rectangle ? assets::FoundationTool::Freeform : assets::FoundationTool::Rectangle,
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
				.foundationTool = test.tool,
			};
			EXPECT_EQ(world_sim::withPreset(start, test.preset), expected) << static_cast<int>(test.preset) << " key guide " << keyGuide;
		}
	}
}

// A file from before version 2 saved the eight helpers when they defaulted off: the migration drops them, so
// they load as the defaults, on, and every other key loads as it was.
TEST_F(UserSettingsFile, AVersionOneFileLosesItsHelperValuesAndKeepsEverythingElse) {
	nlohmann::json values = {
		{"drawing",
		 {{"angleSteps", false},
		  {"guidesFromShape", false},
		  {"alignToExistingBuildings", false},
		  {"guidesFromWorldAxes", false},
		  {"guideCrossings", false},
		  {"commonLengths", false},
		  {"guideDistances", false},
		  {"angleReadout", false},
		  {"roundLengths", false},
		  {"showKeyGuide", false},
		  {"foundationTool", "Freeform"}}},
		{"landing", {{"showSuggestedSites", true}}},
	};
	world_sim::migrateSettings(values, 1);

	app::Settings file;
	for (const auto& [key, value] : values.at("drawing").items()) {
		file.set("drawing." + key, value);
	}
	file.set("landing.showSuggestedSites", values.at("landing").at("showSuggestedSites").get<bool>());
	world_sim::UserSettings& settings = world_sim::UserSettings::Get();
	settings.load(file);
	const world_sim::DrawingSettings& drawing = settings.drawing;
	for (const bool helper :
		 {drawing.angleSteps,
		  drawing.guidesFromShape,
		  drawing.alignToExistingBuildings,
		  drawing.guidesFromWorldAxes,
		  drawing.guideCrossings,
		  drawing.commonLengths,
		  drawing.guideDistances,
		  drawing.angleReadout}) {
		EXPECT_TRUE(helper);
	}
	EXPECT_FALSE(drawing.roundLengths);
	EXPECT_FALSE(drawing.showKeyGuide);
	EXPECT_EQ(drawing.foundationTool, assets::FoundationTool::Freeform);
	EXPECT_TRUE(settings.landing.showSuggestedSites);
}

// A file already at version 2 keeps the helpers the player saved, off included.
TEST(UserSettingsMigration, AVersionTwoFileKeepsItsHelperValues) {
	EXPECT_EQ(world_sim::kSettingsVersion, 2);
	nlohmann::json		 values = {{"drawing", {{"angleSteps", false}, {"commonLengths", false}, {"roundLengths", true}}}};
	const nlohmann::json saved = values;
	world_sim::migrateSettings(values, world_sim::kSettingsVersion);
	EXPECT_EQ(values, saved);
}
