#include "FieldConfig.h"

#include <assets/ConfigNumber.h>
#include <assets/ConfigXml.h>
#include <core/Vec2i64.h>

#include <pugixml.hpp>

#include <cmath>
#include <cstdint>
#include <initializer_list>
#include <string_view>
#include <utility>

namespace fields {

	namespace {

		constexpr const char* kRoot = "Fields";
		constexpr const char* kMostPoints = "mostPoints";
		constexpr const char* kLeastPointDistance = "leastPointDistanceMeters";
		constexpr const char* kLeastArea = "leastAreaSquareMeters";
		constexpr const char* kStripWidth = "stripWidthMeters";
		constexpr const char* kStripLength = "stripLengthMeters";
		constexpr const char* kGrowthSpeed = "growthSpeed";
		constexpr const char* kRipeHoldFloor = "ripeHoldFloorDays";
		constexpr std::initializer_list<std::string_view> kNumbers{
			kMostPoints, kLeastPointDistance, kLeastArea, kStripWidth, kStripLength, kGrowthSpeed, kRipeHoldFloor
		};

		// A smaller strip is no more than a few of the crumbs that count as done.
		constexpr float kLeastStripMeters = 0.1F;
		constexpr float kMostStripMeters = 64.0F * static_cast<float>(kHalfMetreMm) / static_cast<float>(geometry::kMillimetersPerMeter);

		std::int64_t millimeters(double meters) {
			return std::llround(meters * static_cast<double>(geometry::kMillimetersPerMeter));
		}

	} // namespace

	FieldConfigLoad loadFieldConfig(const std::filesystem::path& file) {
		FieldConfigLoad		 load;
		const std::string	 source = file.filename().string();
		pugi::xml_document	 document;
		const pugi::xml_node root = assets::readRootElement(document, file, kRoot, source, load.errors);
		if (!root) {
			return load;
		}
		assets::ConfigReader reader(source);
		const auto			 moreThanNone = [&](const char* name) {
			  const float number = reader.childNumber(root, kRoot, name);
			  if (number <= 0.0F) {
				  reader.refuseChild(root, kRoot, name, "more than 0");
			  }
			  return static_cast<double>(number);
		};
		const auto stripSide = [&](const char* name) {
			const float number = reader.childNumber(root, kRoot, name);
			if (number < kLeastStripMeters) {
				reader.refuseChild(root, kRoot, name, "at least 0.1");
			}
			return static_cast<double>(number);
		};
		construction::OutlineLimits& outline = load.config.outline;
		outline.maxPoints = reader.childInteger(root, kRoot, kMostPoints, 3);
		const double leastPointDistanceMeters = moreThanNone(kLeastPointDistance);
		outline.leastAreaSquareMeters = moreThanNone(kLeastArea);
		const double stripWidthMeters = stripSide(kStripWidth);
		const double stripLengthMeters = stripSide(kStripLength);
		if (stripLengthMeters > static_cast<double>(kMostStripMeters)) {
			reader.refuseChild(root, kRoot, kStripLength, "at most 32");
		}
		const GrowthRules growth{.speed = moreThanNone(kGrowthSpeed), .ripeHoldFloorDays = moreThanNone(kRipeHoldFloor)};
		assets::onlyChildren(root, kNumbers, std::string("<") + kRoot + ">", source, load.errors);
		for (const std::string_view name : kNumbers) {
			if (root.child(name.data()).next_sibling(name.data())) {
				load.errors.push_back(source + ": <" + std::string(name) + "> is there twice");
			}
		}
		for (std::string& problem : reader.takeProblems()) {
			load.errors.push_back(std::move(problem));
		}
		if (load.errors.empty()) {
			outline.leastPointDistanceMm = millimeters(leastPointDistanceMeters);
			load.config.strips = {.widthMm = millimeters(stripWidthMeters), .lengthMm = millimeters(stripLengthMeters)};
			load.config.growth = growth;
		}
		return load;
	}

} // namespace fields
