#pragma once

// The seed a crop takes (docs/technical/crops.md, The field's crop), and how much of it is on hand: what the shared storage
// containers hold. StripSystem shares it among the fields, and knows what each of them wants.

#include "EntityID.h"

#include <cstdint>
#include <map>
#include <optional>

namespace ecs {

	class World;

	struct CropSeed {
		std::uint32_t item = 0;
		double		  unitsPerSquareMeter = 0.0; // above 0

		/// A rate written 0.1 is a hair over it, which must not ask for one unit more, or leave one over.
		static constexpr double kSlackUnits = 1.0e-3;

		/// The fewest units that cover that much ground.
		[[nodiscard]] std::uint32_t unitsFor(double squareMeters) const;
	};

	/// Of the plant `crop` names; nullopt for 0, or a plant nobody can grow.
	[[nodiscard]] std::optional<CropSeed> seedOf(std::uint32_t crop);

	/// Whether `container` is a storage container colony work stores in and draws on: a crate isn't set down yet, a station's
	/// store only takes its recipe's bill, and somebody's own is for them.
	[[nodiscard]] bool isSharedStorage(const World& world, EntityID container);

	/// Units of `item` in the shared storage containers. None of what lies about or is carried counts.
	[[nodiscard]] std::uint32_t unitsInStorage(const World& world, std::uint32_t item);
	/// The same of each item `units` has, over the containers once.
	void countInStorage(const World& world, std::map<std::uint32_t, std::uint32_t>& units);

	/// Whether any colonist remembers a pile of `item`, or a plant that yields it.
	[[nodiscard]] bool isSourceKnown(const World& world, std::uint32_t item);

} // namespace ecs
