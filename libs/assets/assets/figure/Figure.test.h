#pragma once

// The shipped human figure and its garments, read straight from their files, for the figure tests and bench.

#include "assets/AssetValidator.h"
#include "assets/PartsAsset.h"
#include "assets/ViewConfig.h"
#include "assets/figure/FigureBody.h"
#include "assets/figure/FigureGarments.h"
#include "assets/figure/FigureLoader.h"
#include "assets/figure/FigureLoft.h"
#include "assets/figure/FigureMesh.h"
#include "assets/figure/GarmentCut.h"

#include <glm/vec2.hpp>
#include <pugixml.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <test-support/RepoRoot.h>

#include <filesystem>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace assets {

	struct HumanFigure {
		ValidationReport							   report;
		std::shared_ptr<const FigureDef>			   figure;
		std::map<std::string, std::shared_ptr<const GarmentDef>> garments; ///< every shipped garment, by def name
		std::map<std::string, cedar::Color>						 materials; ///< the colour of every cloth, leather, and the rest, by def name
		std::map<std::string, cedar::Color>						 mains;		///< by garment, the colour of what one is made of when nothing says
		std::vector<FigureWorn>									 settler;
		FigureBody												 body;
		ViewConfig												 view;

		/// `garment` made of what one is when nothing says.
		[[nodiscard]] FigureWorn worn(const std::string& garment) const { return wornGarment(*garments.at(garment), mains.at(garment)); }

		/// One of the named colours of `worn(garment)`.
		[[nodiscard]] cedar::Color colorOf(const std::string& garment, const char* color) const {
			return worn(garment).colors[*garments.at(garment)->colorIndex(color)];
		}

		/// One of the figure's outfits as its def writes it, innermost first.
		[[nodiscard]] std::vector<FigureWorn> wearing(const std::string& outfit) const {
			std::vector<FigureWorn> outfitWorn;
			for (const OutfitWearDef& wear : figure->outfit(outfit)->wears) {
				putOn(outfitWorn, wear.material.empty() ? worn(wear.garment) : wornGarment(*garments.at(wear.garment), materials.at(wear.material)));
			}
			return outfitWorn;
		}

		/// The base body with its girth and muscle at these shares of their ranges.
		[[nodiscard]] FigureBody built(float girthShare, float muscleShare) const {
			BodyParameters parameters = figure->body.base;
			parameters.girth = std::lerp(figure->body.ranges.girth.from, figure->body.ranges.girth.to, girthShare);
			parameters.muscle = std::lerp(figure->body.ranges.muscle.from, figure->body.ranges.muscle.to, muscleShare);
			return resolveBody(*figure, parameters);
		}
	};

	/// `garment` cut for him; what is wrong with its drawings goes in his report.
	inline std::shared_ptr<const GarmentDef> cutForHim(HumanFigure& human, const GarmentDef& garment) {
		std::vector<DrawingIssue>				issues;
		const std::shared_ptr<const GarmentDef> cut = cutGarment(garment, *human.figure, issues);
		for (const DrawingIssue& issue : issues) {
			human.report.add(Severity::Error, "", "garment", issue.message, issue.file);
		}
		return cut;
	}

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
		for (const std::filesystem::directory_entry& folder : std::filesystem::directory_iterator(world / "garments")) {
			const std::string  name = folder.path().filename().string();
			pugi::xml_document garment;
			const std::filesystem::path file = folder.path() / (name + ".xml");
			garment.load_file(file.string().c_str());
			const std::shared_ptr<const GarmentDef> loaded = loadGarment(garment.child("AssetDefinitions").child("AssetDef"), file, name, human.report);
			if (loaded == nullptr) {
				human.figure = nullptr;
				return human;
			}
			human.garments[name] = cutForHim(human, *loaded);
		}
		for (const std::filesystem::directory_entry& folder : std::filesystem::directory_iterator(world / "materials")) {
			const std::string  name = folder.path().filename().string();
			pugi::xml_document material;
			material.load_file((folder.path() / (name + ".xml")).string().c_str());
			human.materials[name] = *parseRgbHexColor(material.child("AssetDefinitions").child("AssetDef").child("item").child_value("color"));
		}
		// A colour of its own for each garment, since a test tells them apart by it and the shipped materials are two.
		for (const auto& [garment, color] :
			 {std::pair{"Shirt", "#C8623F"}, std::pair{"Trousers", "#465068"}, std::pair{"LongCoat", "#6A4F3A"},
			  std::pair{"PaddedJacket", "#6F6048"}, std::pair{"Underclothes", "#D9D2BD"}, std::pair{"Shoes", "#553B2A"},
			  std::pair{"Boots", "#553B2A"}, std::pair{"Backpack", "#8A7A4A"}, std::pair{"Breastplate", "#9AA4AC"},
			  std::pair{"Helmet", "#9AA4AC"}}) {
			human.mains[garment] = *parseRgbHexColor(color);
		}
		human.settler = human.wearing("Settler");
		human.body = resolveBody(*human.figure, human.figure->body.base);
		const ViewConfigRead read = readViewConfig(test_support::repoRoot() / "assets" / "config", kViewConfigFile);
		if (!read.config.has_value()) {
			for (const std::string& problem : read.problems) {
				human.report.add(Severity::Error, "", "view", problem, kViewConfigFile);
			}
			human.figure = nullptr;
			return human;
		}
		human.view = *read.config;
		return human;
	}

	/// The colour painted last at a point of the view.
	inline std::optional<cedar::Color> topColorAt(const FigureMesh& built, glm::vec2 point) {
		std::optional<cedar::Color> top;
		for (size_t corner = 0; corner + 2 < built.mesh.indices.size(); corner += 3) {
			const auto at = [&](size_t which) {
				const cedar::Vec2 vertex = built.mesh.vertices[built.mesh.indices[corner + which]];
				return glm::vec2{vertex.x, vertex.y};
			};
			const auto side = [&](glm::vec2 from, glm::vec2 to) { return (to.x - from.x) * (point.y - from.y) - (to.y - from.y) * (point.x - from.x); };
			const std::array<float, 3> sides = {side(at(0), at(1)), side(at(1), at(2)), side(at(2), at(0))};
			if (std::ranges::all_of(sides, [](float value) { return value > 0.0F; }) || std::ranges::all_of(sides, [](float value) { return value < 0.0F; })) {
				top = built.mesh.colors[built.mesh.indices[corner]];
			}
		}
		return top;
	}

} // namespace assets
