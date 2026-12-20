#pragma once

#include "assets/AssetRegistry.h"
#include "assets/placement/WorldDepthSort.h"
#include <cedar/graphics/Rect.h>
#include <cedar/vector/MeshBounds.h>
#include <cedar/vector/Types.h>

#include <string>

// Template-local bounds (meters) of an asset's tessellated template, the box every layout
// that sizes or centers a sprite measures. A missing template is a zero rect, which the
// layouts treat as a zero-size sprite at its anchor.

namespace worldview {

	[[nodiscard]] inline cedar::Rect templateBounds(const cedar::TessellatedMesh* mesh) {
		return (mesh != nullptr) ? cedar::computeBounds(*mesh) : cedar::Rect{0.0F, 0.0F, 0.0F, 0.0F};
	}

	/// The depth key a dynamic entity drawn from one template sorts by: its feet, or a footprint's lower edge (a tree's
	/// trunk foot), from the def named `renderDefName` (base name plus facing suffix) and the template's bounds.
	/// DynamicEntityRenderSystem draws by it, selection ranks a click by it, and a selection outline is keyed by it, so
	/// all three must call this and nothing else. `atPosition` (ecs::CreaturePose::sortsAtPoint) keys it at its position
	/// instead.
	[[nodiscard]] inline float dynamicDrawKey(
		const assets::AssetRegistry& registry, const std::string& renderDefName, const assets::AssetRegistry::TemplateRecord& record, uint8_t ageClass,
		float positionY, float scale, bool atPosition
	) {
		if (atPosition) {
			return positionY;
		}
		const cedar::Rect bounds = templateBounds(record.mesh);
		const assets::MeshYExtent meshY{.minY = bounds.y, .maxY = bounds.y + bounds.height}; // maxY: the feet
		return assets::computeAnchorY(positionY, assets::anchorLocalY(registry.getDefinition(renderDefName), ageClass, meshY, 0.0F), scale);
	}

} // namespace worldview
