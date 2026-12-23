#include "AssetMarks.h"

#include "AssetDefinition.h"
#include "CheckedSvg.h"

#include <pugixml.hpp>

#include <algorithm>
#include <fstream>
#include <iterator>
#include <span>
#include <string>

namespace assets {

	std::string_view markKindOfId(std::string_view id) {
		if (!id.starts_with(kMarkGroupPrefix)) {
			return {};
		}
		return id.substr(kMarkGroupPrefix.size());
	}

	namespace {
		void collectMarks(const pugi::xml_node node, std::string_view insideKind, SvgMarks& marks) {
			for (const pugi::xml_node child : node.children()) {
				if (child.type() != pugi::node_element) {
					continue;
				}
				const std::string_view id = child.attribute("id").as_string();
				const std::string_view kind = markKindOfId(id);
				std::string_view	   childInside = insideKind;
				if (!kind.empty()) {
					if (std::ranges::find(marks.kinds, kind) == marks.kinds.end()) {
						marks.kinds.emplace_back(kind);
					}
					childInside = kind;
				} else if (!id.empty() && !insideKind.empty()) {
					marks.strayIds.emplace_back(id);
				}
				collectMarks(child, childInside, marks);
			}
		}
	} // namespace

	SvgMarks svgMarks(const std::filesystem::path& path) {
		SvgMarks		   marks;
		pugi::xml_document document;
		std::ifstream	   file(path, std::ios::binary);
		const std::string  bytes{std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()};
		if (parseSvg(std::as_bytes(std::span(bytes)), document).has_value()) {
			return marks;
		}
		collectMarks(document, {}, marks);
		return marks;
	}

	std::optional<std::vector<std::string>> readMarkKindIds(const std::filesystem::path& configRoot) {
		std::error_code				   error;
		const std::filesystem::path orders = configRoot / "orders";
		if (configRoot.empty() || !std::filesystem::is_directory(orders, error)) {
			return std::nullopt;
		}
		std::vector<std::string> ids;
		for (const std::filesystem::directory_entry& file : std::filesystem::directory_iterator(orders, error)) {
			pugi::xml_document document;
			if (file.path().extension() != ".xml" || !document.load_file(file.path().c_str())) {
				continue;
			}
			for (const pugi::xml_node mark : document.document_element().children("mark")) {
				ids.emplace_back(mark.attribute("id").as_string());
			}
		}
		return ids;
	}

	bool ownMarkReads(const AssetDefinition& def, std::string_view kind, float screenHeight) {
		return screenHeight >= kOwnMarkMinScreenHeight && def.drawsMark(kind);
	}

} // namespace assets
