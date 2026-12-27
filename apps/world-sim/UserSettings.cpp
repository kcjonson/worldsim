#include "UserSettings.h"

#include <settings/Settings.h>
#include <cedar/utils/Log.h>

#include <array>
#include <string>
#include <utility>

namespace world_sim {

	namespace {

		constexpr const char* kFoundationToolKey = "drawing.foundationTool";

		const std::array<std::pair<const char*, bool DrawingSettings::*>, 10> kSwitches{{
			{"drawing.angleSteps", &DrawingSettings::angleSteps},
			{"drawing.guidesFromShape", &DrawingSettings::guidesFromShape},
			{"drawing.alignToExistingBuildings", &DrawingSettings::alignToExistingBuildings},
			{"drawing.guidesFromNorthAndSouth", &DrawingSettings::guidesFromNorthAndSouth},
			{"drawing.guideCrossings", &DrawingSettings::guideCrossings},
			{"drawing.commonLengths", &DrawingSettings::commonLengths},
			{"drawing.guideDistances", &DrawingSettings::guideDistances},
			{"drawing.angleReadout", &DrawingSettings::angleReadout},
			{"drawing.roundLengths", &DrawingSettings::roundLengths},
			{"drawing.showKeyGuide", &DrawingSettings::showKeyGuide},
		}};

		// The switches a preset turns all off or all on: every one but Round lengths and Show key guide.
		const std::array<bool DrawingSettings::*, 8> kHelpers{
			&DrawingSettings::angleSteps,
			&DrawingSettings::guidesFromShape,
			&DrawingSettings::alignToExistingBuildings,
			&DrawingSettings::guidesFromNorthAndSouth,
			&DrawingSettings::guideCrossings,
			&DrawingSettings::commonLengths,
			&DrawingSettings::guideDistances,
			&DrawingSettings::angleReadout,
		};

		const std::array<std::pair<const char*, bool LandingSettings::*>, 1> kLandingSwitches{{
			{"landing.showSuggestedSites", &LandingSettings::showSuggestedSites},
		}};

		const std::array<assets::FoundationTool, 2> kFoundationTools{assets::FoundationTool::Rectangle, assets::FoundationTool::Freeform};

	} // namespace

	DrawingSettings withPreset(DrawingSettings settings, DrawingPreset preset) {
		const bool helpers = preset == DrawingPreset::FreeformWithHelpers;
		for (bool DrawingSettings::* helper : kHelpers) {
			settings.*helper = helpers;
		}
		settings.roundLengths = true;
		settings.foundationTool = preset == DrawingPreset::Basic ? assets::FoundationTool::Rectangle : assets::FoundationTool::Freeform;
		return settings;
	}

	const char* foundationToolName(assets::FoundationTool tool) {
		return tool == assets::FoundationTool::Rectangle ? "Rectangle" : "Freeform";
	}

	void UserSettings::load(const app::Settings& file) {
		drawing = registryDefaults();
		for (const auto& [key, field] : kSwitches) {
			drawing.*field = file.get(key, drawing.*field);
		}
		const std::string tool = file.get(kFoundationToolKey, foundationToolName(drawing.foundationTool));
		for (const assets::FoundationTool offered : kFoundationTools) {
			if (tool == foundationToolName(offered)) {
				drawing.foundationTool = offered;
			}
		}
		landing = LandingSettings{};
		for (const auto& [key, field] : kLandingSwitches) {
			landing.*field = file.get(key, landing.*field);
		}
	}

	void UserSettings::store(app::Settings& file) const {
		for (const auto& [key, field] : kSwitches) {
			file.set(key, drawing.*field);
		}
		file.set(kFoundationToolKey, std::string(foundationToolName(drawing.foundationTool)));
		for (const auto& [key, field] : kLandingSwitches) {
			file.set(key, landing.*field);
		}
	}

	void UserSettings::save(app::Settings& file) {
		store(file);
		saveFile(file);
	}

	void UserSettings::saveFile(app::Settings& file) {
		saveFailed = !file.save();
		if (saveFailed) {
			LOG_ERROR(Game, "UserSettings: the settings file couldn't be saved");
		}
	}

} // namespace world_sim
