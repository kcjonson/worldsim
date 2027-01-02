#pragma once

// Measures the trees on an area of ground: count and density per def, canopy cover, and
// expected wood. The dev flora view (DevCommandHandler) is a thin caller; the maths
// is here so it is testable without a renderer or a running game.
//
// A tree is a placed static with isTallOccluder set, the renderer's own tall/short
// rule (FloraRouting.h), whose def is in the kTreeGroup placement group. Other
// tall occluders (reeds, big rocks) are counted apart, outside the totals and the
// cover. Canopy cover is the area of the union of the trees' silhouettes, each its own
// variant's, clipped to the measured area, so crowns that overlap are counted once.
// Trees of a def with age classes are also counted per age class, from
// PlacedEntity::traits.

#include "assets/placement/PlacementExecutor.h" // PlacedHit
#include "assets/placement/SpatialIndex.h"		// PlacedEntity

#include <polygon/Polygon.h> // geometry::Ring

#include <glm/vec2.hpp>

#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>
#include <unordered_map>
#include <vector>

namespace assets {

	struct AssetDefinition;

	// The placement group every tree def declares.
	inline constexpr const char* kTreeGroup = "trees";

	// Largest rect measured in one call, along each side.
	inline constexpr double kFloraMaxSpanMeters = 500.0;

	// Most trees one nearest-of-age query lists.
	inline constexpr size_t kFloraNearestMax = 20;

	// What the measure needs from a def: whether it is a tree (isTreeDef), the wood one
	// tree yields, and its age class names in index order (empty when it has none).
	struct FloraDefTraits {
		bool					 isTree = false;
		double					 woodPerTree = 0.0;
		std::vector<std::string> ageClassNames;
	};

	// One tree's crown: the silhouette rings of the template it draws, all wound counter-clockwise, in
	// the template-local millimetre frame (AssetSilhouette::rings), or null when it has none.
	using CrownLookup = std::function<const std::vector<geometry::Ring>*(const PlacedEntity&)>;

	struct FloraAgeMeasure {
		std::string name;
		uint32_t	count = 0;
		double		perThousandM2 = 0.0;
	};

	struct FloraDefMeasure {
		std::string defName;
		uint32_t	count = 0;
		double		perThousandM2 = 0.0;
		double		woodPerTree = 0.0;
		double		woodPerThousandM2 = 0.0;
		std::vector<FloraAgeMeasure> ageClasses; // one per age class of the def, in its order; empty when it has none
	};

	// One tree a nearest-of-age query found.
	struct FloraTreeSighting {
		std::string		  defName;
		world::WorldPoint point;
		std::string		  ageClass;
		uint16_t		  variant = 0;
		double			  distance = 0.0;
	};

	struct FloraMeasurement {
		double areaM2 = 0.0;
		// The part of the area inside loaded chunks; densities and cover are over this.
		double						 measuredAreaM2 = 0.0;
		uint32_t					 treeCount = 0;
		double						 treesPerThousandM2 = 0.0;
		double						 canopyCover = 0.0; // fraction of the measured area, 0 to 1
		double						 woodPerThousandM2 = 0.0;
		std::vector<FloraDefMeasure> defs;				 // trees, by defName
		std::vector<FloraDefMeasure> otherTallOccluders; // the rest, by defName; not in the totals or the cover
	};

	// Whether the def is in the kTreeGroup placement group.
	[[nodiscard]] bool isTreeDef(const AssetDefinition& def);

	// The wood one tree of this def yields: the midpoint of its resource pool when it has
	// one, else of its per-harvest amount; 0 when it does not yield Wood.
	[[nodiscard]] double woodPerTree(const AssetDefinition& def);

	// Measures the trees of `entities` on `area`, a ring of corners in millimetres east and south of `middle`, a place in or
	// by it, as `loaded` is: the outlines of the chunks placement holds data for, apart from each other. Only the part of
	// the area on them is measured. `entities` are of those chunks alone.
	// Entities that are not tall occluders are skipped. A tall occluder is counted when it stands on the area, in `defs`
	// when its def is a tree and in `otherTallOccluders` otherwise. Every tree passed adds its crown to the cover, so pass
	// the trees near the area, not only on it. A def missing from `traits` is not a tree.
	[[nodiscard]] FloraMeasurement measureFlora(
		world::WorldPoint									   middle,
		const geometry::Ring&								   area,
		const std::vector<geometry::Ring>&					   loaded,
		const std::vector<PlacementExecutor::PlacedHit>&	   entities,
		const std::unordered_map<std::string, FloraDefTraits>& traits,
		const CrownLookup&									   crowns
	);

	// The trees among `entities` whose age class is named `ageClass`, nearest to `near` first,
	// at most `limit`. With `defName` set, only trees of that def. A tree is what measureFlora
	// counts as one.
	[[nodiscard]] std::vector<FloraTreeSighting> nearestTreesOfAge(
		world::WorldPoint									   near,
		const std::string&									   ageClass,
		const std::string&									   defName,
		size_t											   limit,
		const std::vector<PlacementExecutor::PlacedHit>&	   entities,
		const std::unordered_map<std::string, FloraDefTraits>& traits
	);

} // namespace assets
