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

		constexpr std::array<std::pair<const char*, float OutfitWeights::*>, 11> kNumbers = {{
			{"farthest", &OutfitWeights::farthest},
			{"notTheirs", &OutfitWeights::notTheirs},
			{"alreadyOn", &OutfitWeights::alreadyOn},
			{"askedOfThem", &OutfitWeights::askedOfThem},
			{"askedByCondition", &OutfitWeights::askedByCondition},
			{"forAnotherTime", &OutfitWeights::forAnotherTime},
			{"margin", &OutfitWeights::margin},
			{"eachShort", &OutfitWeights::eachShort},
			{"extreme", &OutfitWeights::extreme},
			{"eachExtreme", &OutfitWeights::eachExtreme},
			{"eachPast", &OutfitWeights::eachPast},
		}};

		/// What has to be more than what, for the rules in docs/technical/outfits.md to come out.
		void refuseOutOfOrder(const OutfitWeights& weights, const std::string& source, std::vector<std::string>& errors) {
			const float fetching = weights.farthest + weights.notTheirs + weights.alreadyOn;
			const auto	refuseUnless = [&](bool isSo, const char* what) {
				if (!isSo) {
					errors.push_back(source + ": " + what);
				}
			};
			refuseUnless(weights.notTheirs > weights.farthest, "<notTheirs> must be more than <farthest>");
			refuseUnless(weights.forAnotherTime > fetching, "<forAnotherTime> must be more than <farthest>, <notTheirs>, and <alreadyOn> together");
			refuseUnless(
				weights.askedByCondition > weights.extreme * weights.eachShort + fetching,
				"<askedByCondition> must be more than <extreme> times <eachShort>, with <farthest>, <notTheirs>, and <alreadyOn>"
			);
			refuseUnless(weights.askedOfThem > weights.askedByCondition, "<askedOfThem> must be more than <askedByCondition>");
			refuseUnless(weights.eachExtreme > weights.eachShort, "<eachExtreme> must be more than <eachShort>");
			refuseUnless(
				std::ranges::all_of(weights.bare, [&](float bare) { return bare == 0.0F || bare > weights.forAnotherTime; }),
				"a <bare> must be more than <forAnotherTime>"
			);
		}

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
			for (pugi::xml_node earlier = node.previous_sibling(node.name()); earlier; earlier = earlier.previous_sibling(node.name())) {
				if (node.type() == pugi::node_element && std::string_view(earlier.attribute("slot").as_string()) == node.attribute("slot").as_string()) {
					load.errors.push_back(source + ": <" + std::string(element) + "> is there twice");
					break;
				}
			}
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
		if (load.errors.empty()) {
			refuseOutOfOrder(load.weights, source, load.errors);
		}
		return load;
	}

} // namespace outfits
