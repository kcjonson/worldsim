#pragma once

#include "assets/AssetDefinition.h"
#include "assets/placement/InstanceTransform.h"
#include "assets/placement/EntitySprite.h"
#include "assets/placement/WorldDepthSort.h" // computeAnchorY
#include "world/rendering/LooseItem.h"
#include <cedar/graphics/Rect.h>

#include <glm/common.hpp>
#include <glm/geometric.hpp>
#include <glm/vec2.hpp>
#include <glm/vec4.hpp>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <string>

// Layout for a loose ground pile (an entity with a ResourceStack): 1 to 5 copies of the
// item's sprite heaped around the entity position, so a 30-wood pile reads bigger than a
// single log. Shared by the dynamic render path, the selection hit-test, the selection
// outline, and the drop footprint so all four agree on the sprites and can't drift.
//
// Each sprite is an instance with its pivot at entity position + offset, as a lone dynamic
// entity's pivot is at its position, so a pile of one draws where the entity would. A garment
// lies flat at a turn of its own (LooseItem.h); everything else is square on.

namespace worldview {

	inline constexpr std::size_t kMaxPileSprites = 5;

	struct PileLayout {
		std::array<assets::EntitySprite, kMaxPileSprites> sprites;
		std::size_t										   count = 0;
	};

	/// The item properties a pile's layout reads: its worldHeight (sizes the heap offsets) and
	/// stackSize (0 = unbounded), and whether it lies flat, under all that stands on it. Defaults stand in for an
	/// unknown def.
	struct PileItem {
		float		  worldHeight = 0.6F;
		std::uint32_t stackSize = 0;
		bool		  flat = false;
	};

	[[nodiscard]] inline PileItem pileItem(const assets::AssetDefinition* def) {
		PileItem item;
		if (def != nullptr) {
			item.worldHeight = def->worldHeight;
			item.flat = def->garment != nullptr;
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

	/// The rectangle an instance's bounds are in once it is turned and scaled, about its pivot.
	[[nodiscard]] inline cedar::Rect turnedBounds(const cedar::Rect& bounds, float turnRadians, float scale) {
		const assets::InstanceTransform turned({0.0F, 0.0F}, turnRadians, scale);
		glm::vec2						least = turned.toWorld({bounds.x, bounds.y});
		glm::vec2						most = least;
		for (const glm::vec2 corner : {glm::vec2{bounds.x + bounds.width, bounds.y}, glm::vec2{bounds.x, bounds.y + bounds.height},
									   glm::vec2{bounds.x + bounds.width, bounds.y + bounds.height}}) {
			least = glm::min(least, turned.toWorld(corner));
			most = glm::max(most, turned.toWorld(corner));
		}
		return {least.x, least.y, most.x - least.x, most.y - least.y};
	}

	/// `look` is the item's template and turn (looseItem), `itemBounds` its template's local
	/// bounds in meters (templateBounds).
	[[nodiscard]] inline PileLayout pileLayout(
		glm::vec2				posValue,
		const std::string&		defName,
		const LooseItem&		look,
		float					scale,
		glm::vec4				colorTint,
		const cedar::Rect& itemBounds,
		const PileItem&			item,
		std::uint32_t			quantity
	) {
		// Rows stepped in Y, overlapping so each front row covers the bottom of the one behind
		// (reads as a stack, not a scatter), with a small alternating X stagger. Units of the
		// item's worldHeight times `scale`, so a 0.4 m log heaps 5 deep inside ~0.5 m and the
		// whole heap (and the ground it covers) scales linearly with the sprites.
		constexpr float								  kRowStep = 0.3F;
		constexpr std::array<float, kMaxPileSprites> kStagger{0.0F, 0.12F, -0.10F, 0.08F, -0.12F};

		// What lies flat is behind all that stands on it, so its key is its far edge; what has height is keyed at its near one.
		const cedar::Rect drawn = turnedBounds(itemBounds, look.turnRadians, 1.0F);
		const float		  contactY = item.flat ? drawn.y : drawn.y + drawn.height;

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
			sprite.templateId = look.templateId;
			sprite.position = center;
			sprite.rotation = look.turnRadians;
			sprite.scale = scale;
			sprite.colorTint = colorTint;
			sprite.anchorY = assets::computeAnchorY(sprite.position.y, contactY, scale);
		}
		return out;
	}

	/// The quantity that draws the fullest pile of this item: a full stack, or every sprite there is when unbounded.
	[[nodiscard]] inline std::uint32_t fullestPile(const PileItem& item) {
		return (item.stackSize == 0 || item.stackSize == UINT32_MAX) ? static_cast<std::uint32_t>(kMaxPileSprites) : item.stackSize;
	}

	/// The rectangle that holds every sprite of a pile of `quantity`, from the pile's position: the ground it covers, which
	/// a drop keeps clear. It holds what lies flat at any turn.
	[[nodiscard]] inline cedar::Rect pileBounds(const cedar::Rect& itemBounds, float scale, const PileItem& item, std::uint32_t quantity) {
		const PileLayout pile = pileLayout({0.0F, 0.0F}, std::string{}, {}, scale, {1.0F, 1.0F, 1.0F, 1.0F}, itemBounds, item, quantity);
		cedar::Rect		 covered = turnedBounds(itemBounds, 0.0F, scale);
		if (item.flat) {
			const float across = glm::length(glm::vec2{covered.width, covered.height});
			covered = {covered.x + (covered.width - across) / 2.0F, covered.y + (covered.height - across) / 2.0F, across, across};
		}
		glm::vec2		 least{0.0F};
		glm::vec2		 most{0.0F};
		for (std::size_t i = 0; i < pile.count; ++i) {
			const glm::vec2 low = pile.sprites[i].position + glm::vec2{covered.x, covered.y};
			const glm::vec2 high = low + glm::vec2{covered.width, covered.height};
			least = i == 0 ? low : glm::min(least, low);
			most = i == 0 ? high : glm::max(most, high);
		}
		return {least.x, least.y, most.x - least.x, most.y - least.y};
	}

} // namespace worldview
