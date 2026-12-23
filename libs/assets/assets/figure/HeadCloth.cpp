#include "assets/figure/HeadCloth.h"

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
		// The cut cloth ends on a many-sided figure inside the circle, so a direction on the seam is looked up this far in.
		constexpr float kInsideSeam = 0.5F;

		size_t cellAt(const std::vector<float>& lines, float at) {
			const auto past = std::ranges::upper_bound(lines, at);
			return static_cast<size_t>(std::clamp<std::ptrdiff_t>(past - lines.begin() - 1, 0, static_cast<std::ptrdiff_t>(lines.size()) - 2));
		}

		bool inRing(const std::vector<glm::vec2>& ring, glm::vec2 point) {
			bool left = false;
			bool right = false;
			for (size_t corner = 0; corner < ring.size(); ++corner) {
				const glm::vec2 along = ring[(corner + 1) % ring.size()] - ring[corner];
				const glm::vec2 to = point - ring[corner];
				const float		turn = along.x * to.y - along.y * to.x;
				left = left || turn > 0.0F;
				right = right || turn < 0.0F;
			}
			return !left || !right;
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

	HeadPlace headPlaceAt(glm::vec3 direction, float tip) {
		const glm::vec3 unit = glm::normalize(direction);
		const glm::vec3 level{unit.x, unit.y * std::cos(tip) + unit.z * std::sin(tip), unit.z * std::cos(tip) - unit.y * std::sin(tip)};
		const SlotSide	side = level.y >= 0.0F ? SlotSide::Front : SlotSide::Back;
		const glm::vec2 around{side == SlotSide::Front ? level.x : -level.x, -level.z};
		const float		size = glm::length(around);
		const float		reach = std::atan2(size, std::abs(level.y)) / kRadiansPerUnit;
		return {.side = side, .at = glm::vec2{kSeamRadius} + (size > 0.0F ? around * (reach / size) : glm::vec2{0.0F})};
	}

	HeadCover::HeadCover(std::span<const HeadClothLayer> layers, float newTip)
		: tip(newTip) {
		for (const HeadClothLayer& layer : layers) {
			Layer& added = cloth.emplace_back();
			added.cut = layer.cut;
			for (size_t side = 0; side < added.pieces.size(); ++side) {
				const ClothSide& drawn = layer.cut->sides[side];
				added.pieces[side].resize(drawn.full.size());
				for (size_t piece = 0; piece < drawn.pieces.size(); ++piece) {
					if (const size_t cell = layer.cut->grid.cell(drawn.pieces[piece].row, drawn.pieces[piece].column); drawn.full[cell] == 0) {
						added.pieces[side][cell].push_back(piece);
					}
				}
			}
		}
	}

	bool HeadCover::covers(glm::vec3 direction) const {
		return coversPlace(headPlaceAt(direction, tip));
	}

	bool HeadCover::coversGrowth(glm::vec3 direction) const {
		return coversPlace(headPlaceAt(direction, 0.0F));
	}

	bool HeadCover::coversPlace(const HeadPlace& place) const {
		const glm::vec2 out = place.at - kSeamRadius;
		const float		reach = glm::length(out);
		const glm::vec2 at = reach > kSeamRadius - kInsideSeam ? kSeamRadius + out * ((kSeamRadius - kInsideSeam) / reach) : place.at;
		const auto		side = static_cast<size_t>(place.side);
		return std::ranges::any_of(cloth, [&](const Layer& layer) {
			const ClothSide& drawn = layer.cut->sides[side];
			const size_t	 cell = layer.cut->grid.cell(cellAt(layer.cut->grid.rows, at.y), cellAt(layer.cut->grid.columns, at.x));
			return !drawn.pieces.empty() && (drawn.full[cell] != 0 || std::ranges::any_of(layer.pieces[side][cell], [&](size_t piece) { return inRing(drawn.pieces[piece].ring, at); }));
		});
	}

} // namespace assets
