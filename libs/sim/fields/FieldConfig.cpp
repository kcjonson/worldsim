#include "FieldConfig.h"

#include <assets/ConfigNumber.h>
#include <assets/ConfigXml.h>
#include <core/Vec2i64.h>

#include <pugixml.hpp>

#include <cmath>
#include <utility>

namespace fields {

	namespace {

		constexpr const char* kRoot = "Fields";
		constexpr const char* kMostPoints = "mostPoints";
		constexpr const char* kLeastPointDistance = "leastPointDistanceMeters";
		constexpr const char* kLeastArea = "leastAreaSquareMeters";
		constexpr const char* kRowLineSpacing = "rowLineSpacingMeters";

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
		construction::OutlineLimits& outline = load.config.outline;
		outline.maxPoints = reader.childInteger(root, kRoot, kMostPoints, 3);
		const double leastPointDistanceMeters = moreThanNone(kLeastPointDistance);
		outline.leastAreaSquareMeters = moreThanNone(kLeastArea);
		load.config.rowLineSpacingMeters = moreThanNone(kRowLineSpacing);
		assets::onlyChildren(
			root, {kMostPoints, kLeastPointDistance, kLeastArea, kRowLineSpacing}, std::string("<") + kRoot + ">", source, load.errors
		);
		for (const char* name : {kMostPoints, kLeastPointDistance, kLeastArea, kRowLineSpacing}) {
			if (root.child(name).next_sibling(name)) {
				load.errors.push_back(source + ": <" + name + "> is there twice");
			}
		}
		for (std::string& problem : reader.takeProblems()) {
			load.errors.push_back(std::move(problem));
		}
		if (load.errors.empty()) {
			outline.leastPointDistanceMm = std::llround(leastPointDistanceMeters * static_cast<double>(geometry::kMillimetersPerMeter));
		}
		return load;
	}

} // namespace fields
