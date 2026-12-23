#pragma once

#include "assets/AssetDefinition.h"
#include "assets/placement/InstanceTransform.h"
#include "assets/placement/EntitySprite.h"
#include "assets/placement/WorldDepthSort.h" // computeAnchorY
#include <cedar/graphics/Rect.h>

#include <glm/common.hpp>
#include <glm/vec2.hpp>
#include <glm/vec4.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <string>

// Layout for a loose ground pile (an entity with a ResourceStack): 1 to 5 copies of the
// item's sprite heaped around the entity position, so a 30-wood pile reads bigger than a
// single log. Shared by the dynamic render path, the selection hit-test, the selection
// outline, and the drop footprint so all four agree on the sprites and can't drift.
//
// Each sprite is an instance (rotation 0) with its pivot at entity position + offset, as a
// lone dynamic entity's pivot is at its position, so a pile of one draws where the entity would.

namespace worldview {

	inline constexpr std::size_t kMaxPileSprites = 5;

	struct PileLayout {
		std::array<assets::EntitySprite, kMaxPileSprites> sprites;
		std::size_t										   count = 0;
	};

	/// The item properties a pile's layout reads: its worldHeight (sizes the heap offsets) and
	/// stackSize (0 = unbounded). Defaults stand in for an unknown def.
	struct PileItem {
		float		  worldHeight = 0.6F;
		std::uint32_t stackSize = 0;
	};

	[[nodiscard]] inline PileItem pileItem(const assets::AssetDefinition* def) {
		PileItem item;
		if (def != nullptr) {
			item.worldHeight = def->worldHeight;
			if (def->itemProperties.has_value()) {
				item.stackSize = def->itemProperties->stackSize;
			}
		}
		return item;
	}

	/// How many sprites a pile of `quantity` draws: 1 for a single unit, otherwise the fill
	/// fraction of a stack mapped onto 2..5. An unbounded stack (stackSize 0 or UINT32_MAX)
	/// draws one sprite per unit, up to 5.
	[[nodiscard]] inline std::size_t pileSpriteCount(std::uint32_t quantity, std::uint32_t stackSize) {
		if (quantity <= 1) {
			return 1;
		}
		if (stackSize == 0 || stackSize == UINT32_MAX) {
			return quantity < kMaxPileSprites ? static_cast<std::size_t>(quantity) : kMaxPileSprites;
		}
		const std::uint64_t scaled =
			(static_cast<std::uint64_t>(quantity) * kMaxPileSprites + stackSize - 1) / stackSize; // ceil(fill * 5)
		if (scaled < 2) {
			return 2;
		}
		return scaled > kMaxPileSprites ? kMaxPileSprites : static_cast<std::size_t>(scaled);
	}

	/// `templateId` is the item's template (AssetRegistry::templateId), `itemBounds` its local
	/// bounds in meters (templateBounds).
	[[nodiscard]] inline PileLayout pileLayout(
		glm::vec2				posValue,
		const std::string&		defName,
		std::uint32_t			templateId,
		float					scale,
		glm::vec4				colorTint,
		const cedar::Rect& itemBounds,
		const PileItem&			item,
		std::uint32_t			quantity
	) {
		// Rows stepped in Y, overlapping so each front row covers the bottom of the one behind
		// (reads as a stack, not a scatter), with a small alternating X stagger. Units of the
		// item's worldHeight times `scale`, so a 0.4 m log heaps 5 deep inside ~0.5 m and the
		// whole heap (and its footprint radius) scales linearly with the sprites.
		constexpr float								  kRowStep = 0.3F;
		constexpr std::array<float, kMaxPileSprites> kStagger{0.0F, 0.12F, -0.10F, 0.08F, -0.12F};

		const float		meshMaxY = itemBounds.y + itemBounds.height;

		PileLayout out;
		out.count = pileSpriteCount(quantity, item.stackSize);
		const float unit = item.worldHeight * scale;
		const float firstRow = -0.5F * static_cast<float>(out.count - 1) * kRowStep;
		for (std::size_t i = 0; i < out.count; ++i) {
			const glm::vec2 center{
				posValue.x + kStagger[i] * unit,
				posValue.y + (firstRow + static_cast<float>(i) * kRowStep) * unit,
			};
			assets::EntitySprite& sprite = out.sprites[i];
			sprite.defName = defName;
			sprite.templateId = templateId;
			sprite.position = center;
			sprite.rotation = 0.0F;
			sprite.scale = scale;
			sprite.colorTint = colorTint;
			sprite.anchorY = assets::computeAnchorY(sprite.position.y, meshMaxY, scale);
		}
		return out;
	}

	/// The quantity that draws the fullest pile of this item: a full stack, or every sprite there is when unbounded.
	[[nodiscard]] inline std::uint32_t fullestPile(const PileItem& item) {
		return (item.stackSize == 0 || item.stackSize == UINT32_MAX) ? static_cast<std::uint32_t>(kMaxPileSprites) : item.stackSize;
	}

	/// The rectangle that holds every sprite of a pile of `quantity`, from the pile's position: the ground it covers, which
	/// a drop keeps clear.
	[[nodiscard]] inline cedar::Rect pileBounds(const cedar::Rect& itemBounds, float scale, const PileItem& item, std::uint32_t quantity) {
		const PileLayout pile = pileLayout({0.0F, 0.0F}, std::string{}, 0, scale, {1.0F, 1.0F, 1.0F, 1.0F}, itemBounds, item, quantity);
		glm::vec2		 least{0.0F};
		glm::vec2		 most{0.0F};
		for (std::size_t i = 0; i < pile.count; ++i) {
			const assets::EntitySprite&		sprite = pile.sprites[i];
			const assets::InstanceTransform drawn(sprite.position, sprite.rotation, sprite.scale);
			const glm::vec2					low	 = drawn.toWorld({itemBounds.x, itemBounds.y});
			const glm::vec2					high = drawn.toWorld({itemBounds.x + itemBounds.width, itemBounds.y + itemBounds.height});
			least = i == 0 ? low : glm::min(least, low);
			most = i == 0 ? high : glm::max(most, high);
		}
		return {least.x, least.y, most.x - least.x, most.y - least.y};
	}

} // namespace worldview
