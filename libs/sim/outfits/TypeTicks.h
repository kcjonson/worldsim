#pragma once

// What is ticked in one clothing slot's tree of types (assets/figure/GarmentTypes.h). Ticking a branch ticks everything
// under it, now and later, and what is under it can be unticked again.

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
		/// Ticks or unticks `at` and everything under it.
		void set(const TypePath& at, bool ticked);

		/// Whether the garment `garment`, under `branches`, is ticked.
		[[nodiscard]] bool includes(std::span<const std::string> branches, std::string_view garment) const;

		/// How the checkbox at `at` reads: mixed when something under it was set otherwise.
		[[nodiscard]] TickState stateOf(const TypePath& at) const;

		[[nodiscard]] bool nothingTicked() const;

		/// Whether the slot itself is ticked, so what is said is only what was unticked under it: anything but the straw hat.
		[[nodiscard]] bool wholeSlotTicked() const { return includes({}, {}); }

	  private:
		struct Mark {
			TypePath at;
			bool	 ticked = false;
		};
		/// The places the player set. The nearest one at or above a place decides it; with none it is unticked.
		std::vector<Mark> marks;
	};

} // namespace outfits
