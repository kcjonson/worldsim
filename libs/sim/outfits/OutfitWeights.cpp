#include "OutfitWeights.h"

#include <assets/ConfigNumber.h>
#include <assets/ConfigXml.h>

#include <pugixml.hpp>

#include <algorithm>
#include <array>
#include <cstddef>
#include <optional>
#include <string_view>
#include <utility>

namespace outfits {

	namespace {

		constexpr const char* kRoot = "OutfitWeights";

		constexpr std::array<std::pair<const char*, float OutfitWeights::*>, 9> kNumbers = {{
			{"farthest", &OutfitWeights::farthest},
			{"notTheirs", &OutfitWeights::notTheirs},
			{"alreadyOn", &OutfitWeights::alreadyOn},
			{"askedFor", &OutfitWeights::askedFor},
			{"nextAsk", &OutfitWeights::nextAsk},
			{"forAnotherTime", &OutfitWeights::forAnotherTime},
			{"margin", &OutfitWeights::margin},
			{"eachShort", &OutfitWeights::eachShort},
			{"eachPast", &OutfitWeights::eachPast},
		}};

	} // namespace

	OutfitWeightsLoad loadOutfitWeights(const std::filesystem::path& file) {
		OutfitWeightsLoad	 load;
		const std::string	 source = file.filename().string();
		pugi::xml_document	 document;
		const pugi::xml_node root = assets::readRootElement(document, file, kRoot, source, load.errors);
		if (!root) {
			return load;
		}
		assets::ConfigReader reader(source);
		for (const auto& [name, number] : kNumbers) {
			load.weights.*number = reader.childNumber(root, kRoot, name);
			if (load.weights.*number < 0.0F) {
				reader.refuseChild(root, kRoot, name, "0 or more");
			}
		}
		for (const pugi::xml_node node : root.children()) {
			const std::string_view element = node.name();
			if (element == "bare") {
				const std::string_view	   slot = node.attribute("slot").as_string();
				const auto				   found = std::ranges::find(assets::kClothingSlotNames, slot);
				const std::optional<float> number = assets::parseConfigNumber(assets::ConfigReader::textOf(node));
				if (found == assets::kClothingSlotNames.end() || !number.has_value() || *number < 0.0F) {
					load.errors.push_back(source + ": <bare> needs a clothing slot as its 'slot' and a number, 0 or more");
					continue;
				}
				load.weights.bare[static_cast<size_t>(found - assets::kClothingSlotNames.begin())] = *number;
			} else if (node.type() == pugi::node_element && std::ranges::none_of(kNumbers, [&](const auto& known) { return element == known.first; })) {
				load.errors.push_back(source + ": <" + kRoot + ">: unknown element <" + std::string(element) + ">");
			}
		}
		for (std::string& problem : reader.takeProblems()) {
			load.errors.push_back(std::move(problem));
		}
		return load;
	}

} // namespace outfits
