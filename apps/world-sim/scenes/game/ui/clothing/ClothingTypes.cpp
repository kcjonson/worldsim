#include "ClothingTypes.h"

#include <algorithm>
#include <cctype>
#include <cstddef>
#include <functional>
#include <string_view>

namespace world_sim {

	namespace {

		using outfits::TickState;
		using outfits::TypePath;

		TypePath pathUnder(const TypePath& branch, const assets::GarmentType& type) {
			TypePath path = branch;
			if (type.garment.empty()) {
				path.branches.push_back(type.name);
			} else {
				path.garment = type.garment;
			}
			return path;
		}

		/// `visit` says whether to go on to what is under the type.
		using Visit = std::function<bool(const assets::GarmentType& type, const TypePath& at, int depth)>;

		void walk(const assets::GarmentType& type, const TypePath& at, int depth, const Visit& visit) {
			if (!visit(type, at, depth)) {
				return;
			}
			for (const assets::GarmentType& child : type.children) {
				walk(child, pathUnder(at, child), depth + 1, visit);
			}
		}

	} // namespace

	std::vector<ClothingTypeRow> clothingTypeRows(const assets::GarmentType& types, const outfits::TypeTicks& ticks) {
		std::vector<ClothingTypeRow> rows{
			{.at = std::nullopt, .label = "Nothing", .state = ticks.nothing() ? TickState::Ticked : TickState::Unticked}
		};
		walk(types, {}, 0, [&](const assets::GarmentType& type, const TypePath& at, int depth) {
			rows.push_back(
				{.at = at, .label = type.name, .state = ticks.stateOf(at), .depth = depth, .hasTypesUnder = !type.children.empty()}
			);
			return true;
		});
		return rows;
	}

	std::vector<std::string> tickedTypes(const assets::GarmentType& types, const outfits::TypeTicks& ticks) {
		std::vector<std::string> names;
		walk(types, {}, 0, [&](const assets::GarmentType& type, const TypePath& at, int /*depth*/) {
			const TickState state = ticks.stateOf(at);
			if (state == TickState::Ticked) {
				names.push_back(type.name);
			}
			return state == TickState::Mixed;
		});
		return names;
	}

	std::string tickedLine(const assets::GarmentType& types, const outfits::TypeTicks& ticks) {
		std::vector<std::string> names = tickedTypes(types, ticks);
		if (ticks.nothing()) {
			names.emplace_back("Nothing");
		}
		std::string line;
		for (const std::string& name : names) {
			line += (line.empty() ? "" : ", ") + name;
		}
		return line;
	}

	std::string askedForText(std::vector<std::string> types) {
		constexpr std::string_view kAll = "All "; // "All outerwear" is what a whole slot is called
		constexpr std::size_t	   kMostNamed = 3;
		for (std::string& type : types) {
			if (type.starts_with(kAll)) {
				type.erase(0, kAll.size());
			}
			std::ranges::transform(type, type.begin(), [](unsigned char letter) { return static_cast<char>(std::tolower(letter)); });
		}
		if (types.size() > kMostNamed) {
			const std::size_t more = types.size() - (kMostNamed - 1);
			types.resize(kMostNamed - 1);
			types.push_back(std::to_string(more) + " more");
		}
		std::string text;
		for (std::size_t index = 0; index < types.size(); ++index) {
			if (index > 0) {
				text += index + 1 < types.size() ? ", " : types.size() > 2 ? ", or " : " or ";
			}
			text += types[index];
		}
		return text;
	}

} // namespace world_sim
