#pragma once

#include "assets/AssetRegistry.h"
#include "assets/ItemView.h"
#include "assets/MeshSilhouette.h"
#include "assets/placement/InstanceTransform.h"
#include "assets/placement/WorldDepthSort.h"
#include "world/rendering/ViewFrame.h"
#include <cedar/graphics/Rect.h>
#include <cedar/vector/MeshBounds.h>
#include <cedar/vector/Types.h>

#include <assets/ViewConfig.h>
#include <ecs/CreaturePose.h>

#include <cmath>
#include <cstdint>
#include <limits>
#include <optional>
#include <string>
#include <unordered_map>

// Template-local bounds (meters) of an asset's tessellated template, the box every layout
// that sizes or centers a sprite measures. A missing template is a zero rect, which the
// layouts treat as a zero-size sprite at its anchor.

namespace worldview {

	[[nodiscard]] inline cedar::Rect templateBounds(const cedar::TessellatedMesh* mesh) {
		return (mesh != nullptr) ? cedar::computeBounds(*mesh) : cedar::Rect{0.0F, 0.0F, 0.0F, 0.0F};
	}

	/// Template bounds kept by template id, for what reads a sprite's box every frame (a marker over a creature, a mover's
	/// record). The whole cache goes when the registry's generation moves, since ids start over when it clears, and when
	/// the view config's revision does, since AssetRegistry::followViewConfig rebuilds a garment's mesh under the same id.
	class TemplateBoundsCache {
	  public:
		[[nodiscard]] cedar::Rect bounds(const assets::AssetRegistry& registry, uint32_t templateId) {
			forgetStale(registry);
			const auto [found, added] = kept.try_emplace(templateId);
			if (added) {
				found->second = templateBounds(registry.templateRecord(templateId).mesh);
			}
			return found->second;
		}

		/// The box round what a selection silhouette takes in (assets::opaqueBounds), a cast shadow left out.
		[[nodiscard]] cedar::Rect opaqueBounds(const assets::AssetRegistry& registry, uint32_t templateId) {
			forgetStale(registry);
			const auto [found, added] = keptOpaque.try_emplace(templateId);
			if (added) {
				found->second = opaqueBoundsPlaced(registry, templateId, 0.0F, 1.0F);
			}
			return found->second;
		}

		/// How far up (minY) and down (maxY) the screen from its point a thing drawn from the template reaches, a cast
		/// shadow left out. Kept for a thing not turned; a turned one walks the mesh.
		[[nodiscard]] assets::MeshYExtent
		drawnExtent(const assets::AssetRegistry& registry, uint32_t templateId, float rotation, float scale) {
			if (rotation == 0.0F) {
				const cedar::Rect box = opaqueBounds(registry, templateId);
				return {.minY = box.top() * scale, .maxY = box.bottom() * scale};
			}
			const cedar::Rect box = opaqueBoundsPlaced(registry, templateId, rotation, scale);
			return {.minY = box.top(), .maxY = box.bottom()};
		}

	  private:
		[[nodiscard]] static cedar::Rect
		opaqueBoundsPlaced(const assets::AssetRegistry& registry, uint32_t templateId, float rotation, float scale) {
			const cedar::TessellatedMesh* mesh = registry.templateRecord(templateId).mesh;
			return mesh != nullptr ? assets::opaqueBounds(*mesh, assets::InstanceTransform({0.0F, 0.0F}, rotation, scale)) : cedar::Rect{};
		}

		void forgetStale(const assets::AssetRegistry& registry) {
			const uint64_t revision = assets::GameViewConfig::Get().revision();
			if (generation != registry.generation() || viewRevision != revision) {
				generation = registry.generation();
				viewRevision = revision;
				kept.clear();
				keptOpaque.clear();
			}
		}

		uint64_t								  generation = 0;
		uint64_t								  viewRevision = 0;
		std::unordered_map<uint32_t, cedar::Rect> kept;
		std::unordered_map<uint32_t, cedar::Rect> keptOpaque;
	};

	/// The depth key a dynamic entity drawn from one template sorts by: its feet, or a footprint's lower edge (a tree's
	/// trunk foot), from the def named `renderDefName` (base name plus facing suffix) and the template's `bounds`
	/// (templateBounds). DynamicEntityRenderSystem draws by it, selection ranks a click by it, and a selection outline is
	/// keyed by it, so all three must call this and nothing else.
	[[nodiscard]] inline float dynamicDrawKey(
		const assets::AssetRegistry& registry, const std::string& renderDefName, const cedar::Rect& bounds, uint8_t ageClass, float positionY, float scale
	) {
		const assets::MeshYExtent meshY{.minY = bounds.y, .maxY = bounds.y + bounds.height}; // maxY: the feet
		return assets::computeAnchorY(positionY, assets::anchorLocalY(registry.getDefinition(renderDefName), ageClass, meshY, 0.0F), scale);
	}

	/// The depth key of a creature resting on an item (lying on a mattress), with positions measured in `view`:
	/// just in front of the item's front-most depth strip at any turn, since of two solids one above the other the
	/// higher is nearer the viewer (skeleton-figures 5.9). None when it rests on nothing, or the item has no layout.
	[[nodiscard]] inline std::optional<float> restingDrawKey(const ecs::CreaturePose& pose, const ViewFrame& view) {
		if (!pose.restsOn.has_value()) {
			return std::nullopt;
		}
		assets::AssetRegistry&		   registry = assets::AssetRegistry::Get();
		const assets::AssetDefinition* def = registry.getDefinitionById(pose.restsOn->defNameId);
		if (def == nullptr) {
			return std::nullopt;
		}
		const assets::ItemLayout* layout =
			registry.stripLayout(registry.templateId(def->defName, {}), view.at(pose.restsOn->position).itemTurnOf(pose.restsOn->turnRadians));
		if (layout == nullptr || layout->layout.strips.empty()) {
			return std::nullopt;
		}
		// Strips ascend by anchor, so the last is the front-most.
		const float front = assets::computeAnchorY(view.meters(pose.restsOn->position).y, layout->layout.strips.back().anchorLocalY, 1.0F);
		return std::nextafter(front, std::numeric_limits<float>::infinity());
	}

} // namespace worldview
