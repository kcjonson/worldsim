#pragma once

#include "assets/AssetRegistry.h"
#include "assets/ItemView.h"
#include "assets/placement/WorldDepthSort.h"
#include <cedar/graphics/Rect.h>
#include <cedar/vector/MeshBounds.h>
#include <cedar/vector/Types.h>

#include <assets/TurnQuanta.h>
#include <ecs/CreaturePose.h>
#include <world/coordinates/WorldPoint.h>

#include <cmath>
#include <limits>
#include <optional>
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
	/// all three must call this and nothing else.
	[[nodiscard]] inline float dynamicDrawKey(
		const assets::AssetRegistry& registry, const std::string& renderDefName, const assets::AssetRegistry::TemplateRecord& record, uint8_t ageClass,
		float positionY, float scale
	) {
		const cedar::Rect bounds = templateBounds(record.mesh);
		const assets::MeshYExtent meshY{.minY = bounds.y, .maxY = bounds.y + bounds.height}; // maxY: the feet
		return assets::computeAnchorY(positionY, assets::anchorLocalY(registry.getDefinition(renderDefName), ageClass, meshY, 0.0F), scale);
	}

	/// The depth key of a creature resting on an item (lying on a mattress), with positions measured from `origin`:
	/// just in front of the item's front-most depth strip at any turn, since of two solids one above the other the
	/// higher is nearer the viewer (skeleton-figures 5.9). None when it rests on nothing, or the item has no layout.
	[[nodiscard]] inline std::optional<float> restingDrawKey(const ecs::CreaturePose& pose, const world::WorldPoint& origin) {
		if (!pose.restsOn.has_value()) {
			return std::nullopt;
		}
		assets::AssetRegistry&		   registry = assets::AssetRegistry::Get();
		const assets::AssetDefinition* def = registry.getDefinitionById(pose.restsOn->defNameId);
		if (def == nullptr) {
			return std::nullopt;
		}
		const assets::ItemLayout* layout =
			registry.stripLayout(registry.templateId(def->defName, {}), assets::turnQuantaFromRadians(pose.restsOn->turnRadians));
		if (layout == nullptr || layout->layout.strips.empty()) {
			return std::nullopt;
		}
		// Strips ascend by anchor, so the last is the front-most.
		const float front = assets::computeAnchorY(world::offset(origin, pose.restsOn->position).y, layout->layout.strips.back().anchorLocalY, 1.0F);
		return std::nextafter(front, std::numeric_limits<float>::infinity());
	}

} // namespace worldview
