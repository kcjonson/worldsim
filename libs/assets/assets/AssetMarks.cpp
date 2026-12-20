#include "AssetMarks.h"

#include "AssetDefinition.h"

#include <pugixml.hpp>

#include <algorithm>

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
		if (!document.load_file(path.c_str())) {
			return marks;
		}
		collectMarks(document, {}, marks);
		return marks;
	}

	bool ownMarkReads(const AssetDefinition& def, std::string_view kind, float screenHeight) {
		return screenHeight >= kOwnMarkMinScreenHeight && def.drawsMark(kind);
	}

} // namespace assets
