#pragma once

// What is ticked in one clothing slot's tree of types (assets/figure/GarmentTypes.h). Ticking a branch ticks everything
// under it, now and later, and what is under it can be unticked again. Nothing is one more box at the top of every slot's
// tree: with it ticked, the slot may be bare. The boxes are an "or".

#include <assets/figure/FigureDef.h>
#include <assets/figure/GarmentTypes.h>

#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace outfits {

	/// A place in the tree: a branch, or a garment under one. With no branch and no garment it is the whole slot.
	struct TypePath {
		std::vector<std::string> branches; ///< broadest first, as GarmentDef::type
		std::string				 garment;  ///< a def name

		[[nodiscard]] bool operator==(const TypePath&) const = default;
	};

	enum class TickState : uint8_t { Unticked, Ticked, Mixed };

	class TypeTicks {
	  public:
		/// How a slot starts when the player takes it off Auto: everything is ticked, and Nothing too, except in Underwear,
		/// Tops, Bottoms, and Footwear, which don't just come off.
		[[nodiscard]] static TypeTicks startOf(assets::ClothingSlot slot);

		/// Ticks or unticks `at` and everything under it, which isn't Nothing. `types` is the slot's tree
		/// (assets::garmentTypes): a branch in it with every garment under it ticked is ticked itself, and with every one
		/// unticked is unticked, the whole slot included, so going one at a time comes to the same as setting the branch.
		void set(const TypePath& at, bool ticked, const assets::GarmentType& types);
		void setNothing(bool ticked) { isNothingTicked = ticked; }

		/// Whether the garment `garment`, under `branches`, is ticked.
		[[nodiscard]] bool includes(std::span<const std::string> branches, std::string_view garment) const;

		/// How the checkbox at `at` reads: mixed when something under it was set otherwise.
		[[nodiscard]] TickState stateOf(const TypePath& at) const;

		/// Whether Nothing is ticked.
		[[nodiscard]] bool nothing() const { return isNothingTicked; }

		/// Whether no box is ticked, Nothing included, which says nothing about the slot.
		[[nodiscard]] bool noneTicked() const;

	  private:
		struct Mark {
			TypePath at;
			bool	 ticked = false;
		};
		void mark(const TypePath& at, bool ticked);
		/// What the garments under a branch are.
		struct Under {
			bool anyTicked = false;
			bool anyUnticked = false;
		};
		/// Sets `type`, which is at `at`, and each branch under it as the garments under it are, where those are all the same.
		Under settle(const assets::GarmentType& type, const TypePath& at);

		/// The places the player set. The nearest one at or above a place decides it; with none it is unticked.
		std::vector<Mark> marks;
		bool			  isNothingTicked = false;
	};

} // namespace outfits
