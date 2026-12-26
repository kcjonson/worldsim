#pragma once

// One thing the entity renderers draw from a record of its own, made each frame: a dynamic entity, a depth strip of a
// parts item, or a sprite of a loose pile or a packaged crate. Its place is in metres from wherever its list is
// measured from (the dynamic entities' origin chunk, a layout's centre), so it is small wherever the camera is.

#include "assets/MotionDef.h"
#include "assets/TreeTraits.h"

#include <glm/vec2.hpp>
#include <glm/vec4.hpp>

#include <cstdint>
#include <string>
#include <vector>

namespace assets {

	struct ItemLayout;
	struct FigureMesh;

	struct EntitySprite {
		std::string defName;
		glm::vec2	position{0.0F, 0.0F};
		float		rotation = 0.0F; // radians
		float		scale = 1.0F;
		glm::vec4	colorTint{1.0F, 1.0F, 1.0F, 1.0F};

		// 2.5D depth key in the same metres as `position`: the bottom-most ground contact's y. Larger draws later.
		float anchorY = 0.0F;

		// The template drawn (AssetRegistry::templateId of defName and traits). 0 = nothing to draw.
		uint32_t templateId = 0;

		// Optional per-part animation transforms (meter/template space), one entry per MeshPart
		// of the template, by index (identity where a part isn't driven). Null = not animated;
		// such sprites render through the fast instanced path. The pointee is owned by the
		// producer (DynamicEntityRenderSystem) for the frame.
		const std::vector<PartTransform>* partTransforms = nullptr;

		// One depth strip of a parts item (rotatable-placed-items 8): the registry's strip layout for the item's
		// template and turn (AssetRegistry::stripLayout) and the strip's index in it, and the registry generation the
		// layout was asked for under: the renderer reads the layout only while the generation is still that one.
		// The turn is in the layout: such a record's rotation is what the item stands turned past it. Null for everything
		// else.
		const ItemLayout* itemLayout = nullptr;
		uint32_t		  strip = 0;
		uint64_t		  layoutGeneration = 0;

		// A skeleton figure's mesh at its pose, in view metres about `position` (skeleton-figures 5.9), drawn as it is,
		// or turned by what the item it rests on stands turned past its layout: no template, scale, or tint. Owned by the producer (worldview::FigureDrawing) until its next frame.
		// Null for everything else.
		const FigureMesh* figureMesh = nullptr;
		// Which slice of that mesh this record draws, for a figure seated in an item, cut among its strips
		// (FigureMesh::slices); kWholeFigure draws all of it.
		// A figure carrying something is two records about the thing's own (FigureMesh::carry): what of him is
		// painted before it, and what after.
		static constexpr uint32_t kWholeFigure = 0xFFFFFFFFU;
		static constexpr uint32_t kUnderCarried = 0xFFFFFFFEU;
		static constexpr uint32_t kOverCarried = 0xFFFFFFFDU;
		uint32_t				  figureSlice = kWholeFigure;

		// Age class and mesh variant.
		TreeTraits traits{};
	};

} // namespace assets
