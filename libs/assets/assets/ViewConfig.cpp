#include "assets/ViewConfig.h"

#include "assets/ConfigNumber.h"
#include "assets/ConfigXml.h"
#include "assets/DetailLevels.h"
#include "assets/PartsAsset.h"

#include <cedar/utils/Log.h>

#include <pugixml.hpp>

#include <algorithm>
#include <cmath>
#include <limits>
#include <optional>
#include <utility>

namespace assets {

	namespace {
		constexpr std::size_t kMinimumToneAnchors = 2;
		constexpr std::size_t kMaximumToneAnchors = 16;
	} // namespace

	namespace {
		// The colour's red, green, or blue differs; alpha is each key's own business.
		bool colorChanged(const cedar::Color& from, const cedar::Color& to) {
			return from.r != to.r || from.g != to.g || from.b != to.b;
		}
	} // namespace

	float ViewConfig::outlineHalfWidthMeters() const {
		return std::max(outlineWidthMeters, outlineTopWidthMeters) * 0.5F;
	}

	float ViewConfig::lineMinimumMeters(float pixelsPerMeter) const {
		return outlineMinimumPixels / pixelsPerMeter;
	}

	float ViewConfig::heldWidthMeters(float widthMeters, float pixelsPerMeter) const {
		return std::max(widthMeters, lineMinimumMeters(pixelsPerMeter));
	}

	bool ViewConfig::holdsLines(float pixelsPerMeter) const {
		return pixelsPerMeter >= outlineHeldFromPixelsPerMeter;
	}

	float ViewConfig::lineWidthMeters(float widthMeters, float pixelsPerMeter) const {
		return holdsLines(pixelsPerMeter) ? heldWidthMeters(widthMeters, pixelsPerMeter) : widthMeters;
	}

	float ViewConfig::outlineReachMeters(std::span<const float> detailLevels) const {
		const float written = std::max(outlineWidthMeters, outlineTopWidthMeters);
		float		widest = written;
		for (const float level : detailLevels) {
			widest = std::max(widest, lineWidthMeters(written, level));
		}
		return widest * 0.5F;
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
		const auto child = [&](const char* name, float low, bool inclusive, float high, const std::string& expected) {
			return bounded(reader.childNumber(root, "WorldView", name), root, name, nullptr, low, inclusive, high, expected);
		};
		const auto attribute = [&](const char* elementName, const char* name, float low, bool inclusive, float high, const std::string& expected) {
			const pugi::xml_node element = root.child(elementName);
			return bounded(reader.attributeNumber(element, elementName, name), element, elementName, name, low, inclusive, high, expected);
		};
		const auto color = [&](const char* elementName, const char* name) {
			const pugi::xml_node				   element = root.child(elementName);
			const std::optional<cedar::Color> parsed = parseRgbHexColor(element.attribute(name).as_string());
			if (!parsed.has_value()) {
				reader.refuseAttribute(ConfigReader::describe(element, elementName), element, name, "a colour, #RRGGBB");
				return cedar::Color{};
			}
			return *parsed;
		};

		// Every key is bounded above as well as below, so a slip of a digit is refused rather than drawn.
		read.heightRatio = child("heightRatio", 0.0F, false, 2.0F, "above 0 and at most 2");
		read.lightAzimuthDegrees = attribute("light", "azimuthDegrees", 0.0F, true, 360.0F, "from 0 to 360");
		read.toneReferenceAzimuthDegrees = attribute("faceTone", "referenceAzimuthDegrees", 0.0F, true, 360.0F, "from 0 to 360");
		std::vector<std::string> anchorProblems;
		const pugi::xml_node	 faceTone = root.child("faceTone");
		for (const pugi::xml_node anchor : faceTone.children("anchor")) {
			const std::string label = "<faceTone> anchor " + std::to_string(read.toneAnchors.size() + 1);
			const float		  bearing = reader.labeledNumber(label, anchor, "bearingDegrees");
			const float		  tone = reader.labeledNumber(label, anchor, "tone");
			if (!std::isnan(bearing)) {
				const bool afterPrevious = read.toneAnchors.empty() || std::isnan(read.toneAnchors.back().bearingDegrees) ||
										   bearing > read.toneAnchors.back().bearingDegrees;
				if (bearing < 0.0F || bearing > 360.0F) {
					reader.refuseAttribute(label, anchor, "bearingDegrees", "from 0 to 360");
				} else if (!afterPrevious) {
					reader.refuseAttribute(label, anchor, "bearingDegrees", "above the anchor before it");
				}
			}
			if (!std::isnan(tone) && (tone < 0.0F || tone > 1.0F)) {
				reader.refuseAttribute(label, anchor, "tone", "from 0 to 1");
			}
			read.toneAnchors.push_back({.bearingDegrees = bearing, .tone = tone});
		}
		if (faceTone && (read.toneAnchors.size() < kMinimumToneAnchors || read.toneAnchors.size() > kMaximumToneAnchors)) {
			anchorProblems.push_back(
				source + ": <faceTone> must have " + std::to_string(kMinimumToneAnchors) + " to " + std::to_string(kMaximumToneAnchors) +
				" <anchor> elements, has " + std::to_string(read.toneAnchors.size())
			);
		}
		read.outlineColor = color("partOutline", "color");
		read.outlineWidthMeters = attribute("partOutline", "widthMeters", 0.0F, false, 0.5F, "above 0 and at most 0.5");
		read.outlineTopColor = color("partOutline", "topColor");
		read.outlineTopWidthMeters = attribute("partOutline", "topWidthMeters", 0.0F, false, 0.5F, "above 0 and at most 0.5");
		read.outlineTopColor.a = attribute("partOutline", "topOpacity", 0.0F, true, 1.0F, "from 0 to 1");
		read.outlineMinimumPixels = attribute("partOutline", "minimumPixels", 1.0F, true, 16.0F, "from 1 to 16");
		read.outlineHeldFromPixelsPerMeter = attribute("partOutline", "heldFromPixelsPerMeter", 0.0F, true, 1000.0F, "from 0 to 1000");
		read.aspectToleranceRelative = attribute("drawings", "aspectTolerance", 0.0F, false, 0.5F, "above 0 and at most 0.5");
		read.curveToleranceMeters = attribute("drawings", "curveToleranceMeters", 0.0F, false, 0.1F, "above 0 and at most 0.1");
		read.overflowMeters = attribute("drawings", "overflowMeters", 0.0F, true, 1.0F, "from 0 to 1");
		read.faceDetailMinWidthMeters = attribute("drawings", "faceDetailMinWidthMeters", 0.0F, true, 1.0F, "from 0 to 1");
		read.depthStripWidthMeters = child("depthStripWidthMeters", 0.0F, false, 10.0F, "above 0 and at most 10");
		read.depthStripRiseMeters = child("depthStripRiseMeters", 0.0F, false, 10.0F, "above 0 and at most 10");
		read.depthStripMergeMeters = child("depthStripMergeMeters", 0.0F, true, 1.0F, "from 0 to 1");
		WallViewConfig& walls = read.walls;
		walls.shortLift = attribute("walls", "shortLift", 0.0F, false, std::numeric_limits<float>::max(), "above 0 and at most heightRatio");
		if (!std::isnan(walls.shortLift) && !std::isnan(read.heightRatio) && walls.shortLift > read.heightRatio) {
			const pugi::xml_node element = root.child("walls");
			reader.refuseAttribute(ConfigReader::describe(element, "walls"), element, "shortLift", "above 0 and at most heightRatio");
		}
		walls.taperFraction = attribute("walls", "taperFraction", 0.0F, false, 0.45F, "above 0 and at most 0.45");
		walls.heightStepMeters = attribute("walls", "heightStepMeters", 0.01F, true, 1.0F, "from 0.01 to 1");
		walls.faceMinimumPixels = attribute("walls", "faceMinimumPixels", 1.0F, true, 16.0F, "from 1 to 16");
		walls.capMinimumPixels = attribute("walls", "capMinimumPixels", 1.0F, true, 16.0F, "from 1 to 16");
		walls.notchMinimumPixels = attribute("walls", "notchMinimumPixels", 1.0F, true, 16.0F, "from 1 to 16");
		walls.lineOutlineMix = attribute("walls", "lineOutlineMix", 0.0F, true, 1.0F, "from 0 to 1");
		walls.strokeWallFraction = attribute("walls", "strokeWallFraction", 0.0F, false, 0.5F, "above 0 and at most 0.5");
		{
			const pugi::xml_node			  element = root.child("walls");
			std::optional<std::vector<float>> levels = parseDetailLevels(element.attribute("detailLevels").as_string());
			if (levels.has_value()) {
				walls.detailLevels = std::move(*levels);
			} else {
				reader.refuseAttribute(ConfigReader::describe(element, "walls"), element, "detailLevels", kDetailLevelsRule);
			}
		}
		walls.highlightWidthFraction = attribute("wallHighlight", "widthFraction", 0.0F, false, 1.0F, "above 0, with insetFraction + widthFraction / 2 at most 0.5");
		walls.highlightInsetFraction = attribute("wallHighlight", "insetFraction", 0.0F, false, 0.5F, "above 0, with insetFraction + widthFraction / 2 at most 0.5");
		if (!std::isnan(walls.highlightWidthFraction) && !std::isnan(walls.highlightInsetFraction) &&
			walls.highlightInsetFraction + walls.highlightWidthFraction * 0.5F > 0.5F) {
			const pugi::xml_node element = root.child("wallHighlight");
			reader.refuseAttribute(
				ConfigReader::describe(element, "wallHighlight"), element, "insetFraction", "above 0, with insetFraction + widthFraction / 2 at most 0.5"
			);
		}
		walls.highlightLighten = attribute("wallHighlight", "lighten", 0.0F, true, 1.0F, "from 0 to 1");

		// A joint held at the line minimum takes at most half a board.
		constexpr const char* kBoardMinimumRule = "at least twice partOutline minimumPixels and at most 32";
		read.floors.boardMinimumPixels = attribute("floors", "boardMinimumPixels", 0.0F, false, 32.0F, kBoardMinimumRule);
		if (!std::isnan(read.floors.boardMinimumPixels) && !std::isnan(read.outlineMinimumPixels) &&
			read.floors.boardMinimumPixels < 2.0F * read.outlineMinimumPixels) {
			const pugi::xml_node element = root.child("floors");
			reader.refuseAttribute(ConfigReader::describe(element, "floors"), element, "boardMinimumPixels", kBoardMinimumRule);
		}

		// The shade stops short of opaque so the ground and colonists read at the darkest of night. It is darkest somewhere
		// from just under the horizon to the end of astronomical twilight.
		constexpr const char* kNightElevationRule = "from -18 to below 0";
		read.night.color = color("night", "color");
		read.night.darkestOpacity = attribute("night", "darkestOpacity", 0.0F, true, 0.9F, "from 0 to 0.9");
		read.night.nightElevationDegrees = attribute("night", "nightElevationDegrees", -18.0F, true, 0.0F, kNightElevationRule);
		if (read.night.nightElevationDegrees == 0.0F) {
			const pugi::xml_node element = root.child("night");
			reader.refuseAttribute(ConfigReader::describe(element, "night"), element, "nightElevationDegrees", kNightElevationRule);
		}

		out.problems = reader.takeProblems();
		out.problems.insert(out.problems.end(), anchorProblems.begin(), anchorProblems.end());
		// A misspelt key would otherwise be read as missing at best, or pass unread beside a valid one.
		onlyAttributes(root, {}, "<WorldView>", source, out.problems);
		onlyChildren(
			root,
			{"heightRatio", "light", "faceTone", "partOutline", "drawings", "depthStripWidthMeters", "depthStripRiseMeters", "depthStripMergeMeters",
			 "walls", "wallHighlight", "floors", "night"},
			"<WorldView>", source, out.problems
		);
		onlyAttributes(
			root.child("walls"),
			{"shortLift",
			 "taperFraction",
			 "heightStepMeters",
			 "faceMinimumPixels",
			 "capMinimumPixels",
			 "notchMinimumPixels",
			 "lineOutlineMix",
			 "strokeWallFraction",
			 "detailLevels"},
			"<walls>",
			source,
			out.problems
		);
		onlyAttributes(root.child("wallHighlight"), {"widthFraction", "insetFraction", "lighten"}, "<wallHighlight>", source, out.problems);
		onlyAttributes(root.child("floors"), {"boardMinimumPixels"}, "<floors>", source, out.problems);
		onlyAttributes(root.child("night"), {"color", "darkestOpacity", "nightElevationDegrees"}, "<night>", source, out.problems);
		onlyAttributes(root.child("light"), {"azimuthDegrees"}, "<light>", source, out.problems);
		onlyAttributes(faceTone, {"referenceAzimuthDegrees"}, "<faceTone>", source, out.problems);
		onlyChildren(faceTone, {"anchor"}, "<faceTone>", source, out.problems);
		for (const pugi::xml_node anchor : faceTone.children("anchor")) {
			onlyAttributes(anchor, {"bearingDegrees", "tone"}, "<faceTone> <anchor>", source, out.problems);
		}
		onlyAttributes(root.child("partOutline"), {"color", "widthMeters", "topColor", "topWidthMeters", "topOpacity", "minimumPixels", "heldFromPixelsPerMeter"},
			"<partOutline>", source, out.problems
		);
		onlyAttributes(
			root.child("drawings"), {"aspectTolerance", "curveToleranceMeters", "overflowMeters", "faceDetailMinWidthMeters"}, "<drawings>", source,
			out.problems
		);
		for (const char* number : {"heightRatio", "depthStripWidthMeters", "depthStripRiseMeters", "depthStripMergeMeters"}) {
			onlyAttributes(root.child(number), {}, std::string("<") + number + ">", source, out.problems);
		}
		if (out.problems.empty()) {
			out.config = read;
		}
		return out;
	}

	std::vector<ViewConfigDifference> differences(const ViewConfig& from, const ViewConfig& to) {
		std::vector<ViewConfigDifference> found;
		constexpr const char* kTakenLive = "";
		constexpr const char* kCutsStrips = "it moves where depth strips are cut";
		constexpr const char* kActsAtLoad = "it acts as definitions load";
		const auto			  number = [&](const char* key, float ViewConfig::* field, const char* atLoadReason) {
			 if (from.*field != to.*field) {
				 found.push_back({.key = key, .atLoadReason = atLoadReason});
			 }
		};
		const auto rgb = [&](const char* key, cedar::Color ViewConfig::* field) {
			if (colorChanged(from.*field, to.*field)) {
				found.push_back({.key = key});
			}
		};
		number("heightRatio", &ViewConfig::heightRatio, kTakenLive);
		number("light azimuthDegrees", &ViewConfig::lightAzimuthDegrees, kTakenLive);
		number("faceTone referenceAzimuthDegrees", &ViewConfig::toneReferenceAzimuthDegrees, kTakenLive);
		if (from.toneAnchors != to.toneAnchors) {
			found.push_back({.key = "faceTone anchor"});
		}
		rgb("partOutline color", &ViewConfig::outlineColor);
		// The outline's reach is where depth strip bands start and end (section 6.7), and the least and where it holds
		// widen it.
		number("partOutline widthMeters", &ViewConfig::outlineWidthMeters, kCutsStrips);
		rgb("partOutline topColor", &ViewConfig::outlineTopColor);
		number("partOutline topWidthMeters", &ViewConfig::outlineTopWidthMeters, kCutsStrips);
		if (from.outlineTopColor.a != to.outlineTopColor.a) {
			found.push_back({.key = "partOutline topOpacity"});
		}
		number("partOutline minimumPixels", &ViewConfig::outlineMinimumPixels, kCutsStrips);
		number("partOutline heldFromPixelsPerMeter", &ViewConfig::outlineHeldFromPixelsPerMeter, kCutsStrips);
		// Drawings are flattened and checked against these as their definitions load (section 6.1).
		number("drawings aspectTolerance", &ViewConfig::aspectToleranceRelative, kActsAtLoad);
		number("drawings curveToleranceMeters", &ViewConfig::curveToleranceMeters, kActsAtLoad);
		number("drawings overflowMeters", &ViewConfig::overflowMeters, kActsAtLoad);
		number("drawings faceDetailMinWidthMeters", &ViewConfig::faceDetailMinWidthMeters, kTakenLive);
		number("depthStripWidthMeters", &ViewConfig::depthStripWidthMeters, kCutsStrips);
		number("depthStripRiseMeters", &ViewConfig::depthStripRiseMeters, kCutsStrips);
		number("depthStripMergeMeters", &ViewConfig::depthStripMergeMeters, kCutsStrips);
		const auto wall = [&](const char* key, float WallViewConfig::* field) {
			if (from.walls.*field != to.walls.*field) {
				found.push_back({.key = key});
			}
		};
		wall("walls shortLift", &WallViewConfig::shortLift);
		wall("walls taperFraction", &WallViewConfig::taperFraction);
		wall("walls heightStepMeters", &WallViewConfig::heightStepMeters);
		wall("walls faceMinimumPixels", &WallViewConfig::faceMinimumPixels);
		wall("walls capMinimumPixels", &WallViewConfig::capMinimumPixels);
		wall("walls notchMinimumPixels", &WallViewConfig::notchMinimumPixels);
		wall("walls lineOutlineMix", &WallViewConfig::lineOutlineMix);
		wall("walls strokeWallFraction", &WallViewConfig::strokeWallFraction);
		if (from.walls.detailLevels != to.walls.detailLevels) {
			found.push_back({.key = "walls detailLevels"});
		}
		wall("wallHighlight widthFraction", &WallViewConfig::highlightWidthFraction);
		wall("wallHighlight insetFraction", &WallViewConfig::highlightInsetFraction);
		wall("wallHighlight lighten", &WallViewConfig::highlightLighten);
		if (from.floors.boardMinimumPixels != to.floors.boardMinimumPixels) {
			found.push_back({.key = "floors boardMinimumPixels"});
		}
		if (colorChanged(from.night.color, to.night.color)) {
			found.push_back({.key = "night color"});
		}
		if (from.night.darkestOpacity != to.night.darkestOpacity) {
			found.push_back({.key = "night darkestOpacity"});
		}
		if (from.night.nightElevationDegrees != to.night.nightElevationDegrees) {
			found.push_back({.key = "night nightElevationDegrees"});
		}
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
