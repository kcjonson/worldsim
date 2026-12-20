#pragma once

#include "assets/AssetRegistry.h"
#include "assets/placement/WorldDepthSort.h"
#include <cedar/graphics/Rect.h>
#include <cedar/vector/MeshBounds.h>
#include <cedar/vector/Types.h>

#include <cstdint>
#include <string>
#include <unordered_map>

// Template-local bounds (meters) of an asset's tessellated template, the box every layout
// that sizes or centers a sprite measures. A missing template is a zero rect, which the
// layouts treat as a zero-size sprite at its anchor.

namespace worldview {

	[[nodiscard]] inline cedar::Rect templateBounds(const cedar::TessellatedMesh* mesh) {
		return (mesh != nullptr) ? cedar::computeBounds(*mesh) : cedar::Rect{0.0F, 0.0F, 0.0F, 0.0F};
	}

	/// Template bounds kept by template id, for what reads a sprite's box every frame (a marker over a creature). Ids start
	/// over when the registry clears, so the whole cache goes when its generation moves. AssetRegistry::followViewConfig
	/// rebuilds a parts item's mesh under the same id without moving the generation; this cache is for creature and
	/// colonist sprites, which are no parts items, so it never holds one of those.
	class TemplateBoundsCache {
	  public:
		[[nodiscard]] cedar::Rect bounds(const assets::AssetRegistry& registry, uint32_t templateId) {
			if (generation != registry.generation()) {
				generation = registry.generation();
				kept.clear();
			}
			const auto found = kept.find(templateId);
			if (found != kept.end()) {
				return found->second;
			}
			return kept.emplace(templateId, templateBounds(registry.templateRecord(templateId).mesh)).first->second;
		}

	  private:
		uint64_t								  generation = 0;
		std::unordered_map<uint32_t, cedar::Rect> kept;
	};

	/// The depth key a dynamic entity drawn from one template sorts by: its feet, or a footprint's lower edge (a tree's
	/// trunk foot), from the def named `renderDefName` (base name plus facing suffix) and the template's bounds.
	/// DynamicEntityRenderSystem draws by it, selection ranks a click by it, and a selection outline is keyed by it, so
	/// all three must call this and nothing else.
	[[nodiscard]] inline float dynamicDrawKey(
		const assets::AssetRegistry& registry, const std::string& renderDefName, const assets::AssetRegistry::TemplateRecord& record, uint8_t ageClass,
		float positionY, float scale
	) {
		const cedar::Rect bounds = templateBounds(record.mesh);
		const assets::MeshYExtent meshY{.minY = bounds.y, .maxY = bounds.y + bounds.height}; // maxY: the feet
		return assets::computeAnchorY(positionY, assets::anchorLocalY(registry.getDefinition(renderDefName), ageClass, meshY, 0.0F), scale);
	}

} // namespace worldview
