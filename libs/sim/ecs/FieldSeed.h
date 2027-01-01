#pragma once

// The seed a field's crop takes (docs/technical/crops.md, The field's crop): how much the field wants, and how much of it is
// on hand. On hand is what the shared storage containers hold, read from them whenever it is asked, so tilling and the
// field's panel never say different things.

#include "EntityID.h"

#include <cstdint>
#include <optional>

namespace fields {
	struct Field;
}

namespace ecs {

	class World;

	struct CropSeed {
		std::uint32_t item = 0;
		double		  unitsPerSquareMeter = 0.0; // above 0

		[[nodiscard]] double squareMetersCovered(std::uint32_t units) const { return static_cast<double>(units) / unitsPerSquareMeter; }
		/// The fewest units that cover that much ground.
		[[nodiscard]] std::uint32_t unitsFor(double squareMeters) const;
	};

	/// Of the plant `crop` names; nullopt for 0, or a plant nobody can grow.
	[[nodiscard]] std::optional<CropSeed> seedOf(std::uint32_t crop);

	/// What a field wants of its crop's seed for all of its ground; 0 with no crop.
	[[nodiscard]] std::uint32_t seedWanted(const fields::Field& field);

	/// Whether `container` is a storage container colony work stores in and draws on: a crate isn't set down yet, a station's
	/// store only takes its recipe's bill, and somebody's own is for them.
	[[nodiscard]] bool isSharedStorage(const World& world, EntityID container);

	/// Units of `item` in the shared storage containers. None of what lies about or is carried counts.
	[[nodiscard]] std::uint32_t unitsInStorage(const World& world, std::uint32_t item);

	/// Whether any colonist remembers a pile of `item`, or a plant that yields it.
	[[nodiscard]] bool isSourceKnown(const World& world, std::uint32_t item);

} // namespace ecs
