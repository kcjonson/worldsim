#pragma once

#include "assets/AssetDefinition.h"
#include "assets/placement/PlacementTypes.h"

#include <world/Biome.h>
#include <world/Surface.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace assets {
	class AssetRegistry;
}

namespace assets::globe {

	// How a kind of plant or rock grows, out of its asset definition, in the terms placement goes by. A kind is known by its
	// number in the spawn order. What stands near a spot is what earlier kinds have there, and its own.
	struct PlantRule {
		struct Near {
			world::Surface surface = world::Surface::Mud;
			double		   meters = 0.0;
		};
		struct Growth {
			const BiomePlacement* placement = nullptr;
			std::optional<Near>	  near;
		};
		struct Relation {
			RelationshipKind		   kind = RelationshipKind::Affinity;
			double					   meters = 0.0;
			float					   factor = 1.0F; // of the chance, where one of `kinds` is near
			std::vector<std::uint32_t> kinds;
		};

		const AssetDefinition* def = nullptr;
		std::uint64_t		   nameKey = 0;

		std::array<Growth, static_cast<std::size_t>(world::Biome::Count)> growths; // no placement where it doesn't grow
		std::vector<Relation>											  relations;

		float  mostBoost = 1.0F;	   // the most its relations raise its chance
		double mostChance = 0.0;	   // of any biome, raised so
		bool   choosesMembers = false; // whether a relation can leave out single plants of a clump
		double clumpReach = 0.0;	   // how far from its middle a clump goes
		double ownReach = 0.0;		   // how far off one of its own kind has a say, clumps' middles aside

		const Growth& growthIn(world::Biome biome) const { return growths[static_cast<std::size_t>(biome)]; }
	};

	// The definitions' numbers were set with squares: a clump's plants lay over one, and mud was looked for in one, so that a
	// slanting bank grew reeds further out than a level one. Here both are rounds of the same area.
	inline constexpr double kRoundOfSquare = 1.1283791670955126; // 2 / sqrt(pi)

	std::vector<PlantRule> plantRules(const AssetRegistry& registry, std::span<const std::string> spawnOrder);

} // namespace assets::globe
