#pragma once

// Drawn cloth on the head (docs/technical/rendering/garment-slots.md, sections 2 and 6): the map between the `head`
// template and the directions of a head, the layers an outfit puts on it, and what of the head they cover.

#include "assets/figure/FigureDef.h"
#include "assets/figure/FigureLoft.h"

#include <glm/vec2.hpp>
#include <glm/vec3.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace assets {

	/// One garment's `head` drawing as it is worn.
	struct HeadClothLayer {
		const FigureWorn* worn = nullptr;
		const ClothCut*	  cut = nullptr;
		float			  loose = 0.0F; ///< off the head, clear of what is under it
		CoveredCells	  covered;		///< what the layers over it hide
	};

	/// The drawn cloth `outfit` (innermost garment first) has on the head at a detail level, innermost first, but for the
	/// garments put by during `clip`.
	[[nodiscard]] std::vector<HeadClothLayer> dressHead(std::span<const FigureWorn> outfit, uint8_t level, const ClipDef& clip);

	/// How far up the head its cloth is tipped, in radians: as far as the face is lifted at most, so an opening stays over it.
	[[nodiscard]] float headTip(const FaceDef& face, float strength);

	/// A place on the `head` template.
	struct HeadPlace {
		SlotSide  side = SlotSide::Front;
		glm::vec2 at{0.0F};
	};

	/// The direction from the head's middle, on its own axes, a place on the template is in. Past a side's circle it runs
	/// on into the other's. The whole drawing is tipped up the head by `tip` radians, as the face is.
	[[nodiscard]] glm::vec3 headDirectionAt(const HeadPlace& place, float tip);

	/// The place on the template a direction is at.
	[[nodiscard]] HeadPlace headPlaceAt(glm::vec3 direction, float tip);

	/// Which directions from the head's middle have cloth over them.
	class HeadCover {
	  public:
		HeadCover() = default;
		/// The cuts have to outlive it.
		HeadCover(std::span<const HeadClothLayer> layers, float newTip);

		/// Whether cloth, as it is tipped, is over a place on the head's surface.
		[[nodiscard]] bool covers(glm::vec3 direction) const;
		/// Whether an ear, or a mass of hair that grows there, is under the cloth. That is the drawing's to say and not the
		/// tip's, which goes as the head turns from the viewer: a bob would come and go with it.
		[[nodiscard]] bool coversGrowth(glm::vec3 direction) const;

	  private:
		[[nodiscard]] bool coversPlace(const HeadPlace& place) const;

		struct Layer {
			const ClothCut* cut = nullptr;
			std::array<std::vector<std::vector<size_t>>, 2> pieces; ///< by side and cell, those in a cell no shape fills
		};
		std::vector<Layer> cloth;
		float			   tip = 0.0F;
	};

} // namespace assets
