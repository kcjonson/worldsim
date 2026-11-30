#include "UserSettings.h"

#include <settings/Settings.h>
#include <utils/Log.h>

#include <nlohmann/json.hpp>

#include <array>
#include <string>
#include <string_view>
#include <utility>

namespace world_sim {

	namespace {

		constexpr const char* kFoundationToolKey = "drawing.foundationTool";

		const std::array<std::pair<const char*, bool DrawingSettings::*>, 10> kSwitches{{
			{"drawing.angleSteps", &DrawingSettings::angleSteps},
			{"drawing.guidesFromShape", &DrawingSettings::guidesFromShape},
			{"drawing.alignToExistingBuildings", &DrawingSettings::alignToExistingBuildings},
			{"drawing.guidesFromWorldAxes", &DrawingSettings::guidesFromWorldAxes},
			{"drawing.guideCrossings", &DrawingSettings::guideCrossings},
			{"drawing.commonLengths", &DrawingSettings::commonLengths},
			{"drawing.guideDistances", &DrawingSettings::guideDistances},
			{"drawing.angleReadout", &DrawingSettings::angleReadout},
			{"drawing.roundLengths", &DrawingSettings::roundLengths},
			{"drawing.showKeyGuide", &DrawingSettings::showKeyGuide},
		}};

		// The switches a preset turns all off or all on: every one but Round lengths and Show key guide, the
		// first eight of kSwitches.
		const std::array<bool DrawingSettings::*, 8> kHelpers{
			&DrawingSettings::angleSteps,
			&DrawingSettings::guidesFromShape,
			&DrawingSettings::alignToExistingBuildings,
			&DrawingSettings::guidesFromWorldAxes,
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

	void migrateSettings(nlohmann::json& values, int fromVersion) {
		if (fromVersion >= 2) {
			return;
		}
		const auto drawing = values.find("drawing");
		if (drawing == values.end() || !drawing->is_object()) {
			return;
		}
		constexpr std::string_view kSection = "drawing.";
		for (std::size_t index = 0; index < kHelpers.size(); ++index) {
			drawing->erase(std::string(std::string_view(kSwitches[index].first).substr(kSection.size())));
		}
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

	void UserSettings::save(app::Settings& file) const {
		store(file);
		if (!file.save()) {
			LOG_ERROR(Game, "UserSettings: the settings file couldn't be saved");
		}
	}

} // namespace world_sim
