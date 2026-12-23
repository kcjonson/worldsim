#include "assets/figure/HeadCloth.h"

#include "assets/ConvexFill.h"
#include "assets/figure/FigureCloth.h"
#include "assets/figure/GarmentSlots.h"

#include <glm/geometric.hpp>
#include <glm/trigonometric.hpp>

#include <algorithm>
#include <cmath>
#include <numbers>

namespace assets {

	namespace {

		// The template's middle is straight ahead, or straight behind, and its circle the seam a quarter turn from there.
		constexpr float kSeamRadius = 100.0F;
		constexpr float kRadiansPerUnit = std::numbers::pi_v<float> / 2.0F / kSeamRadius;
		// A direction this near the seam is on both drawings. It is looked up this far in, clear of the edge they end on,
		// where rounding would say which has it.
		constexpr float kNearSeam = 0.5F;

		/// Whether a side's drawing has cloth at a place on it.
		bool covers(const ClothCut& cut, size_t side, glm::vec2 at) {
			const uint16_t	 row = cellAt(cut.grid.rows, at.y);
			const uint16_t	 column = cellAt(cut.grid.columns, at.x);
			const ClothSide& drawn = cut.sides[side];
			return drawn.full[cut.grid.cell(row, column)] != 0 || std::ranges::any_of(drawn.pieces, [&](const ClothPiece& piece) {
				return piece.row == row && piece.column == column && insideConvex(piece.ring, 1.0F, at);
			});
		}

	} // namespace

	std::vector<HeadClothLayer> dressHead(std::span<const FigureWorn> outfit, uint8_t level, const ClipDef& clip) {
		std::vector<HeadClothLayer>			layers;
		std::vector<const GarmentSlotDef*> slots;
		for (const FigureWorn& worn : outfit) {
			const auto slot = std::ranges::find(worn.garment->slots, GarmentSlot::Head, &GarmentSlotDef::slot);
			if (slot == worn.garment->slots.end() || level >= slot->cuts.size() || !worn.garment->wornDuring(clip) ||
				std::ranges::all_of(slot->cuts[level]->sides, [](const ClothSide& side) { return side.pieces.empty(); })) {
				continue;
			}
			float loose = slot->looseStart;
			for (size_t under = 0; under < layers.size(); ++under) {
				if (slots[under]->drawnFrom < slot->drawnTo && slots[under]->drawnTo > slot->drawnFrom) {
					loose = std::max(loose, layers[under].loose + kLayerClearance);
				}
			}
			layers.push_back({.worn = &worn, .cut = slot->cuts[level].get(), .loose = loose, .covered = {}});
			slots.push_back(&*slot);
		}
		std::vector<WornCut> cuts;
		for (const HeadClothLayer& layer : layers) {
			cuts.push_back({.cut = layer.cut});
		}
		for (size_t layer = 0; layer < layers.size(); ++layer) {
			layers[layer].covered = coveredCells(cuts[layer], std::span(cuts).subspan(layer + 1));
		}
		return layers;
	}

	float headTip(const FaceDef& face, float strength) {
		return glm::radians(face.lift * strength);
	}

	glm::vec3 headDirectionAt(const HeadPlace& place, float tip) {
		const glm::vec2 out = place.at - kSeamRadius;
		const float		reach = glm::length(out);
		const float		angle = reach * kRadiansPerUnit;
		const glm::vec2 around = reach > 0.0F ? out * (std::sin(angle) / reach) : glm::vec2{0.0F};
		// Each side is drawn as somebody facing it sees it: the wearer's left is at a front's right edge.
		const float		facing = place.side == SlotSide::Front ? 1.0F : -1.0F;
		const glm::vec3 level{facing * around.x, facing * std::cos(angle), -around.y};
		return {level.x, level.y * std::cos(tip) - level.z * std::sin(tip), level.y * std::sin(tip) + level.z * std::cos(tip)};
	}

	HeadPlace headPlaceAt(glm::vec3 direction) {
		const SlotSide	side = direction.y >= 0.0F ? SlotSide::Front : SlotSide::Back;
		const glm::vec2 around{side == SlotSide::Front ? direction.x : -direction.x, -direction.z};
		const float		size = glm::length(around);
		const float		reach = std::atan2(size, std::abs(direction.y)) / kRadiansPerUnit;
		return {.side = side, .at = glm::vec2{kSeamRadius} + (size > 0.0F ? around * (reach / size) : glm::vec2{0.0F})};
	}

	bool underHeadCloth(std::span<const HeadClothLayer> layers, glm::vec3 direction) {
		const HeadPlace place = headPlaceAt(direction);
		const glm::vec2 out = place.at - kSeamRadius;
		const float		reach = glm::length(out);
		const bool		onSeam = reach > kSeamRadius - kNearSeam;
		const glm::vec2 at = onSeam ? kSeamRadius + out * ((kSeamRadius - kNearSeam) / reach) : place.at;
		return std::ranges::any_of(layers, [&](const HeadClothLayer& layer) {
			const auto side = static_cast<size_t>(place.side);
			return covers(*layer.cut, side, at) && (!onSeam || covers(*layer.cut, 1 - side, {2.0F * kSeamRadius - at.x, at.y}));
		});
	}

} // namespace assets
