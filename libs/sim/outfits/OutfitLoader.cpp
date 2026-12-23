#include "OutfitLoader.h"

#include <assets/ConfigFiles.h>
#include <assets/ConfigNumber.h>
#include <assets/ConfigXml.h>

#include <pugixml.hpp>

#include <algorithm>
#include <array>
#include <cstddef>
#include <iterator>
#include <optional>
#include <string_view>
#include <utility>
#include <variant>

namespace outfits {

	namespace {

		constexpr std::array<std::string_view, 3> kWornNames = {"always", "asNeeded", "ifToHand"}; ///< in WornWhen's order

		template <size_t Count>
		std::optional<size_t> indexIn(const std::array<std::string_view, Count>& names, std::string_view name) {
			const auto found = std::ranges::find(names, name);
			return found != names.end() ? std::optional(static_cast<size_t>(found - names.begin())) : std::nullopt;
		}

		template <size_t Count>
		std::string listed(const std::array<std::string_view, Count>& names) {
			std::string list;
			for (const std::string_view name : names) {
				list += (list.empty() ? "" : ", ") + std::string(name);
			}
			return list;
		}

		/// Whether some garment could be of this kind: lower-case words, one space between two.
		bool couldBeKind(const std::string& written) {
			std::string words;
			for (const std::string& word : assets::splitNames(written.c_str())) {
				words += (words.empty() ? "" : " ") + word;
			}
			return words == written && std::ranges::none_of(written, [](char character) { return character >= 'A' && character <= 'Z'; });
		}

		std::string textOf(const Spot& spot) {
			std::string text = "place=\"" + std::string(assets::kGarmentPlaceNames[static_cast<size_t>(spot.place)]) + "\"";
			if (spot.layer.has_value()) {
				text += " layer=\"" + std::string(assets::kGarmentLayerNames[static_cast<size_t>(*spot.layer)]) + "\"";
			}
			return text;
		}

		class FileReader {
		  public:
			FileReader(std::string fileName, const OutfitNames& known, OutfitsLoad& result, bool& haveChoosing)
				: file(std::move(fileName)),
				  numbers(file),
				  names(known),
				  load(result),
				  choosingSeen(haveChoosing) {}

			void read(pugi::xml_node root) {
				assets::onlyAttributes(root, {}, "<Outfits>", file, load.errors);
				assets::onlyChildren(root, {"choosing", "outfit"}, "<Outfits>", file, load.errors);
				for (const pugi::xml_node node : root.children("choosing")) {
					readChoosing(node);
				}
				for (const pugi::xml_node node : root.children("outfit")) {
					readOutfit(node);
				}
				std::ranges::move(numbers.takeProblems(), std::back_inserter(load.errors));
			}

		  private:
			void refuse(const std::string& where, const std::string& problem) { load.errors.push_back(file + ": " + where + " " + problem); }

			void readChoosing(pugi::xml_node node) {
				const std::string where = "<choosing>";
				if (std::exchange(choosingSeen, true)) {
					refuse(where, "is given twice");
					return;
				}
				assets::onlyAttributes(node, {"farthest", "toHand", "ownWorth", "changeWorth"}, where, file, load.errors);
				const auto metres = [&](const char* attribute) {
					const float value = numbers.labeledNumber(where, node, attribute);
					if (value < 0.0F) {
						numbers.refuseAttribute(where, node, attribute, "0 or more");
					}
					return value;
				};
				load.choosing.farthest = metres("farthest");
				load.choosing.toHand = metres("toHand");
				load.choosing.ownWorth = metres("ownWorth");
				load.choosing.changeWorth = metres("changeWorth");
			}

			void readOutfit(pugi::xml_node node) {
				Outfit			  outfit{.id = 0, .name = node.attribute("name").as_string(), .sets = {}};
				const std::string where = "<outfit name=\"" + outfit.name + "\">";
				assets::onlyAttributes(node, {"name"}, where, file, load.errors);
				assets::onlyChildren(node, {"set"}, where, file, load.errors);
				if (outfit.name.empty()) {
					refuse("<outfit>", "name is missing");
				} else if (std::ranges::find(load.outfits, outfit.name, &Outfit::name) != load.outfits.end()) {
					refuse(where, "is given twice");
				}
				for (const pugi::xml_node set : node.children("set")) {
					outfit.sets.push_back(readSet(set, where + " set " + std::to_string(outfit.sets.size() + 1)));
				}
				if (outfit.sets.empty()) {
					refuse(where, "has no <set>");
				}
				load.outfits.push_back(std::move(outfit));
			}

			OutfitSet readSet(pugi::xml_node node, const std::string& where) {
				assets::onlyAttributes(node, {"when", "row", "only"}, where, file, load.errors);
				assets::onlyChildren(node, {"wear"}, where, file, load.errors);
				OutfitSet set;
				set.condition = readCondition(node, where);
				set.only = numbers.labeledBoolean(where, node, "only").value_or(false);
				for (const pugi::xml_node wear : node.children("wear")) {
					std::optional<Entry> entry = readEntry(wear, where);
					if (!entry.has_value()) {
						continue;
					}
					if (set.entryFor(entry->spot) != nullptr) {
						refuse(where + " <wear " + textOf(entry->spot) + ">", "is given twice");
					}
					set.put(std::move(*entry));
				}
				return set;
			}

			Condition readCondition(pugi::xml_node node, const std::string& where) {
				const std::string when = node.attribute("when").as_string();
				const std::string row = node.attribute("row").as_string();
				if (when != "doing" && !node.attribute("row").empty()) {
					refuse(where, "row is only for when=\"doing\"");
				}
				if (when == "always") {
					return WhenAlways{};
				}
				if (when == "sleeping") {
					return WhenSleeping{};
				}
				if (when != "doing") {
					refuse(where, "when must be always, doing, or sleeping, got \"" + when + "\"");
				} else {
					checkName(names.activityRows, row, where, "row", "row of the work table");
				}
				return WhenDoing{.row = row};
			}

			void checkName(std::span<const std::string> known, const std::string& name, const std::string& where, const std::string& what, const std::string& kind) {
				if (std::ranges::find(known, name) == known.end()) {
					refuse(where, what + " \"" + name + "\" names no " + kind);
				}
			}

			std::optional<Entry> readEntry(pugi::xml_node node, const std::string& where) {
				const std::string			place = node.attribute("place").as_string();
				const std::string			layer = node.attribute("layer").as_string();
				const std::string			label = where + " <wear place=\"" + place + "\"" + (layer.empty() ? "" : " layer=\"" + layer + "\"") + ">";
				const std::optional<size_t> placeIndex = indexIn(assets::kGarmentPlaceNames, place);
				const std::optional<size_t> layerIndex = indexIn(assets::kGarmentLayerNames, layer);
				assets::onlyAttributes(node, {"place", "layer", "worn"}, label, file, load.errors);
				assets::onlyChildren(node, {"nothing", "any"}, label, file, load.errors);
				if (!placeIndex.has_value()) {
					refuse(label, "place must be one of " + listed(assets::kGarmentPlaceNames));
					return std::nullopt;
				}

				Entry entry;
				entry.spot.place = static_cast<assets::GarmentPlace>(*placeIndex);
				if (!assets::hasLayers(entry.spot.place)) {
					if (!layer.empty()) {
						refuse(label, "layer: the " + place + " has none");
					}
				} else if (layerIndex.has_value()) {
					entry.spot.layer = static_cast<assets::GarmentLayer>(*layerIndex);
				} else {
					refuse(label, "layer must be one of " + listed(assets::kGarmentLayerNames));
					return std::nullopt;
				}
				if (const pugi::xml_attribute worn = node.attribute("worn")) {
					const std::optional<size_t> index = indexIn(kWornNames, worn.as_string());
					if (!index.has_value()) {
						refuse(label, "worn must be one of " + listed(kWornNames));
					}
					entry.worn = static_cast<WornWhen>(index.value_or(0));
				}

				WearAnyOf anyOf;
				for (const pugi::xml_node any : node.children("any")) {
					anyOf.choices.push_back(readChoice(any, label));
				}
				const bool nothing = !node.child("nothing").empty();
				if (nothing == !anyOf.choices.empty()) {
					refuse(label, "must hold either <nothing/> or one <any> or more");
				}
				if (nothing) {
					assets::onlyAttributes(node.child("nothing"), {}, label + " <nothing>", file, load.errors);
					entry.wear = WearNothing{};
				} else {
					entry.wear = std::move(anyOf);
				}
				return entry;
			}

			Choice readChoice(pugi::xml_node node, const std::string& label) {
				const std::string where = label + " <any>";
				assets::onlyAttributes(node, {"kind", "garment", "material", "color"}, where, file, load.errors);
				Choice choice{
					.kind = node.attribute("kind").as_string(),
					.garment = node.attribute("garment").as_string(),
					.material = node.attribute("material").as_string(),
					.color = node.attribute("color").as_string(),
				};
				for (const pugi::xml_attribute attribute : node.attributes()) {
					if (std::string_view(attribute.as_string()).empty()) {
						refuse(where, std::string(attribute.name()) + " is empty; leave it out to ask for any");
					}
				}
				if (!choice.kind.empty() && !choice.garment.empty()) {
					refuse(where, "takes a kind or a garment, not both");
				}
				if (!couldBeKind(choice.kind)) {
					refuse(where, "kind is lower-case words, one space between two, got \"" + choice.kind + "\"");
				}
				if (!choice.garment.empty()) {
					checkName(names.garments, choice.garment, where, "garment", "garment");
				}
				if (!choice.material.empty()) {
					checkName(names.materials, choice.material, where, "material", "item");
				}
				return choice;
			}

			std::string			 file;
			assets::ConfigReader numbers;
			const OutfitNames&	 names;
			OutfitsLoad&		 load;
			bool&				 choosingSeen;
		};

	} // namespace

	OutfitsLoad loadOutfits(const std::filesystem::path& folder, const OutfitNames& names) {
		OutfitsLoad				  load;
		const assets::ConfigFiles found = assets::configFilesIn(folder);
		if (found.error.has_value()) {
			load.errors.push_back(*found.error);
			return load;
		}
		bool choosingSeen = false;
		for (const std::filesystem::path& path : found.files) {
			const std::string	 file = assets::configFileName(path, folder);
			pugi::xml_document	 document;
			const pugi::xml_node root = assets::readRootElement(document, path, "Outfits", file, load.errors);
			if (root) {
				FileReader(file, names, load, choosingSeen).read(root);
			}
		}
		if (load.errors.empty() && load.outfits.empty()) {
			load.errors.push_back("no file has an <outfit>, and everyone follows one");
		}
		if (load.errors.empty() && !choosingSeen) {
			load.errors.push_back("no file has <choosing>");
		}
		if (!load.errors.empty()) {
			return {.outfits = {}, .choosing = {}, .errors = std::move(load.errors)};
		}
		return load;
	}

} // namespace outfits
