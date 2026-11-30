#include "assets/ViewConfig.h"

#include "assets/ConfigNumber.h"
#include "assets/ConfigXml.h"
#include "assets/PartsAsset.h"

#include <utils/Log.h>

#include <pugixml.hpp>

#include <algorithm>
#include <cmath>
#include <optional>
#include <utility>

namespace assets {

	float ViewConfig::outlineHalfWidthMeters() const {
		return std::max(outlineWidthMeters, outlineTopWidthMeters) * 0.5F;
	}

	ViewConfigRead readViewConfig(const std::filesystem::path& configRoot, const std::filesystem::path& file) {
		ViewConfigRead		 out;
		const std::string	 source = file.generic_string();
		pugi::xml_document	 document;
		const pugi::xml_node root = readRootElement(document, configRoot / file, "WorldView", source, out.problems);
		if (!root) {
			return out;
		}

		ConfigReader reader(source);
		ViewConfig	 read;
		// A number that must be above `low` (or at least it, when `inclusive`) and at most `high`.
		const auto	 bounded = [&](float value, const pugi::xml_node& element, const char* elementName, const char* attribute, float low, bool inclusive,
								   float high, const std::string& expected) {
			  if (std::isnan(value)) {
				  return value; // already reported as missing or malformed
			  }
			  const bool aboveLow = inclusive ? value >= low : value > low;
			  if (!aboveLow || value > high) {
				  if (attribute == nullptr) {
					  reader.refuseChild(root, "WorldView", elementName, expected);
				  } else {
					  reader.refuseAttribute(ConfigReader::describe(element, elementName), element, attribute, expected);
				  }
			  }
			  return value;
		};
		constexpr float kAny = 1.0e30F;
		const auto		child = [&](const char* name, float low, bool inclusive, const std::string& expected) {
			   return bounded(reader.childNumber(root, "WorldView", name), root, name, nullptr, low, inclusive, kAny, expected);
		};
		const auto attribute = [&](const char* elementName, const char* name, float low, bool inclusive, float high, const std::string& expected) {
			const pugi::xml_node element = root.child(elementName);
			return bounded(reader.attributeNumber(element, elementName, name), element, elementName, name, low, inclusive, high, expected);
		};
		const auto color = [&](const char* elementName, const char* name) {
			const pugi::xml_node				   element = root.child(elementName);
			const std::optional<Foundation::Color> parsed = parseRgbHexColor(element.attribute(name).as_string());
			if (!parsed.has_value()) {
				reader.refuseAttribute(ConfigReader::describe(element, elementName), element, name, "a colour, #RRGGBB");
				return Foundation::Color{};
			}
			return *parsed;
		};

		read.heightRatio = child("heightRatio", 0.0F, false, "above 0");
		read.lightAzimuthDegrees = attribute("light", "azimuthDegrees", 0.0F, true, 360.0F, "from 0 to 360");
		read.lightElevationDegrees = attribute("light", "elevationDegrees", 0.0F, true, 90.0F, "from 0 to 90");
		read.ambient = attribute("sideShading", "ambient", 0.0F, true, kAny, "at least 0");
		read.diffuse = attribute("sideShading", "diffuse", 0.0F, true, kAny, "at least 0");
		read.wrap = attribute("sideShading", "wrap", 0.0F, true, kAny, "at least 0");
		read.outlineColor = color("partOutline", "color");
		read.outlineWidthMeters = attribute("partOutline", "widthMeters", 0.0F, false, kAny, "above 0");
		read.outlineTopColor = color("partOutline", "topColor");
		read.outlineTopWidthMeters = attribute("partOutline", "topWidthMeters", 0.0F, false, kAny, "above 0");
		read.outlineTopColor.a = attribute("partOutline", "topOpacity", 0.0F, true, 1.0F, "from 0 to 1");
		read.aspectToleranceRelative = attribute("drawings", "aspectTolerance", 0.0F, false, kAny, "above 0");
		read.curveToleranceMeters = attribute("drawings", "curveToleranceMeters", 0.0F, false, kAny, "above 0");
		read.overflowMeters = attribute("drawings", "overflowMeters", 0.0F, true, kAny, "at least 0");
		read.faceDetailMinWidthMeters = attribute("drawings", "faceDetailMinWidthMeters", 0.0F, true, kAny, "at least 0");
		read.depthStripWidthMeters = child("depthStripWidthMeters", 0.0F, false, "above 0");
		read.depthStripRiseMeters = child("depthStripRiseMeters", 0.0F, false, "above 0");
		read.depthStripMergeMeters = child("depthStripMergeMeters", 0.0F, true, "at least 0");

		out.problems = reader.takeProblems();
		if (out.problems.empty()) {
			out.config = read;
		}
		return out;
	}

	std::vector<ViewConfigDifference> differences(const ViewConfig& from, const ViewConfig& to) {
		std::vector<ViewConfigDifference> found;
		const auto number = [&](const char* key, float ViewConfig::* field, bool atLoadOnly) {
			if (from.*field != to.*field) {
				found.push_back({.key = key, .atLoadOnly = atLoadOnly});
			}
		};
		const auto rgb = [&](const char* key, Foundation::Color ViewConfig::* field) {
			const Foundation::Color& left = from.*field;
			const Foundation::Color& right = to.*field;
			if (left.r != right.r || left.g != right.g || left.b != right.b) {
				found.push_back({.key = key, .atLoadOnly = false});
			}
		};
		number("heightRatio", &ViewConfig::heightRatio, false);
		number("light azimuthDegrees", &ViewConfig::lightAzimuthDegrees, false);
		number("light elevationDegrees", &ViewConfig::lightElevationDegrees, false);
		number("sideShading ambient", &ViewConfig::ambient, false);
		number("sideShading diffuse", &ViewConfig::diffuse, false);
		number("sideShading wrap", &ViewConfig::wrap, false);
		rgb("partOutline color", &ViewConfig::outlineColor);
		// The outline's half width is where depth strip bands start and end (section 6.7).
		number("partOutline widthMeters", &ViewConfig::outlineWidthMeters, true);
		rgb("partOutline topColor", &ViewConfig::outlineTopColor);
		number("partOutline topWidthMeters", &ViewConfig::outlineTopWidthMeters, true);
		if (from.outlineTopColor.a != to.outlineTopColor.a) {
			found.push_back({.key = "partOutline topOpacity", .atLoadOnly = false});
		}
		// Drawings are flattened and checked against these as their definitions load (section 6.1).
		number("drawings aspectTolerance", &ViewConfig::aspectToleranceRelative, true);
		number("drawings curveToleranceMeters", &ViewConfig::curveToleranceMeters, true);
		number("drawings overflowMeters", &ViewConfig::overflowMeters, true);
		number("drawings faceDetailMinWidthMeters", &ViewConfig::faceDetailMinWidthMeters, false);
		number("depthStripWidthMeters", &ViewConfig::depthStripWidthMeters, true);
		number("depthStripRiseMeters", &ViewConfig::depthStripRiseMeters, true);
		number("depthStripMergeMeters", &ViewConfig::depthStripMergeMeters, true);
		return found;
	}

	const ViewConfig GameViewConfig::kNone{};

	GameViewConfig& GameViewConfig::Get() {
		static GameViewConfig instance;
		return instance;
	}

	bool GameViewConfig::loadFromFile(const std::filesystem::path& configRoot, const std::filesystem::path& file) {
		ViewConfigRead read = readViewConfig(configRoot, file);
		const std::string source = file.generic_string();
		problemList = std::move(read.problems);
		if (!read.config.has_value()) {
			LOG_ERROR(Engine, "View config %s has %zu problem(s); %s", source.c_str(), problemList.size(), loaded() ? "the running one stays" : "none is running");
			return false;
		}
		run(*read.config);
		LOG_INFO(Engine, "Loaded view config from %s", source.c_str());
		return true;
	}

	void GameViewConfig::reportUnread(const std::string& problem) {
		problemList = {problem};
	}

	void GameViewConfig::run(const ViewConfig& config) {
		const ViewConfig* running = live.load(std::memory_order_acquire);
		if (running != nullptr && differences(*running, config).empty()) {
			return;
		}
		std::lock_guard<std::mutex> lock(keptMutex);
		kept.push_back(config);
		live.store(&kept.back(), std::memory_order_release);
		revisionNumber.fetch_add(1, std::memory_order_acq_rel);
	}

	const ViewConfig& GameViewConfig::config() const {
		const ViewConfig* running = live.load(std::memory_order_acquire);
		return running != nullptr ? *running : kNone;
	}

} // namespace assets
