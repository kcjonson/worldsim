#pragma once

// Reads a figure def's `<figure>` and the files it names, and a garment def's `<garment>`
// (docs/technical/rendering/skeleton-figures.md, section 4). Every problem goes into the validation report the
// asset manager shows; a figure or garment is returned only when it has none, so whoever poses or draws one may
// take every name in it as resolved.

#include "assets/AssetValidator.h"
#include "assets/figure/FigureDef.h"

#include <pugixml.hpp>

#include <filesystem>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

namespace assets {

	struct AssetDefinition;

	/// The body lengths the length rule derives (section 4.3), by the names a skeleton and a section write.
	inline constexpr std::array<std::string_view, 12> kBodyLengthNames = {
		"headScale", "thigh", "shin", "neck", "spine", "upperArm", "forearm", "hand", "foot", "shoulderOffset", "hipHalf", "hipOffset"
	};

	/// The figure a def's `<figure>` and `<outfit>`s describe, its files read from `folder`. Null when anything
	/// about it is wrong, each problem reported against `defName`.
	[[nodiscard]] std::shared_ptr<const FigureDef>
	loadFigure(pugi::xml_node defNode, const std::filesystem::path& folder, const std::string& defName, ValidationReport& report);

	/// The garment a def's `<garment>` describes, read from `file`, which its problems name. Null when anything about
	/// it is wrong.
	[[nodiscard]] std::shared_ptr<const GarmentDef>
	loadGarment(pugi::xml_node defNode, const std::filesystem::path& file, const std::string& defName, ValidationReport& report);

	/// The files a def's `<figure>` names, as written; empty for a def with none.
	[[nodiscard]] std::vector<std::string> figureFileNames(pugi::xml_node defNode);

	/// What one def needs of another, checked once every def has loaded: a garment fits a figure def and its plates
	/// name that figure's bones, an outfit's garments are garment defs that fit the figure wearing them and don't clash,
	/// and what a garment may be made of is an item with a colour.
	void checkFigureReferences(const std::unordered_map<std::string, AssetDefinition>& definitions, ValidationReport& report);

} // namespace assets
