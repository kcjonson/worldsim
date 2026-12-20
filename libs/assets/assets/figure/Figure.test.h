#pragma once

// The shipped human figure and its Settler outfit, read straight from their files, for the figure tests and bench.

#include "assets/AssetValidator.h"
#include "assets/ViewConfig.h"
#include "assets/figure/FigureBody.h"
#include "assets/figure/FigureLoader.h"
#include "assets/figure/FigureLoft.h"

#include <pugixml.hpp>
#include <test-support/RepoRoot.h>

#include <filesystem>
#include <memory>
#include <string>
#include <vector>

namespace assets {

	struct HumanFigure {
		ValidationReport							   report;
		std::shared_ptr<const FigureDef>			   figure;
		std::vector<std::shared_ptr<const GarmentDef>> garments;
		std::vector<FigureWorn>						   settler;
		FigureBody									   body;
		ViewConfig									   view;
	};

	/// Null members and a report with errors when a file does not load.
	inline HumanFigure loadHumanFigure() {
		HumanFigure					human;
		const std::filesystem::path world = test_support::repoRoot() / "assets" / "world";
		pugi::xml_document			document;
		document.load_file((world / "creatures" / "Human" / "Human.xml").string().c_str());
		const pugi::xml_node def = document.child("AssetDefinitions").find_child([](pugi::xml_node node) {
			return std::string(node.child_value("defName")) == "Human";
		});
		human.figure = loadFigure(def, world / "creatures" / "Human", "Human", human.report);
		if (human.figure == nullptr) {
			return human;
		}
		const OutfitDef* outfit = human.figure->outfit("Settler");
		for (const OutfitWearDef& wear : outfit->wears) {
			pugi::xml_document garment;
			garment.load_file((world / "garments" / wear.garment / (wear.garment + ".xml")).string().c_str());
			human.garments.push_back(loadGarment(garment.child("AssetDefinitions").child("AssetDef"), wear.garment, human.report));
			if (human.garments.back() == nullptr) {
				return human;
			}
			human.settler.push_back(wornGarment(*human.garments.back(), wear));
		}
		human.body = resolveBody(*human.figure, human.figure->body.base);
		if (const ViewConfigRead read = readViewConfig(test_support::repoRoot() / "assets" / "config", kViewConfigFile); read.config.has_value()) {
			human.view = *read.config;
		}
		return human;
	}

} // namespace assets
