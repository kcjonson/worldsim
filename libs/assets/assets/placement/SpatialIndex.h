#pragma once

// Spatial Index for Entity Placement
//
// A spatial hash of one chunk's placed entities, keyed on WorldGrid cells.
// This is a critical performance optimization for entity placement, where each
// potential spawn position must check for nearby entities to evaluate
// relationship-based probability modifiers.
//
// How It Works:
// - Cells are WorldGrid::cell(point, cellSize), 4 m by default; neighbours come from WorldGrid too, so
//   they wrap with the sheet (docs/technical/world-coordinates.md 3.1)
// - Every query reads each entity relative to the query's own point
//
// Key Operations:
// - insert(): O(1) - add entity to appropriate cell
// - remove(): O(n) within cell - remove specific entity by position+defName
// - hasNearby(): O(k) - check if any entity of type exists in radius (k = cells checked)
// - queryRadius(): O(k*m) - get all entities in radius (m = entities per cell)
//
// Used By:
// - PlacementExecutor: relationship checks during spawning, against the chunk's own entities and the border-strip
//   candidates it works out for its neighbours
// - VisionSystem: entity discovery queries
// - AI systems: finding nearest resource of type
//
// Memory: One vector per occupied cell. Empty cells use no memory.
// Thread Safety: NOT thread-safe. Use separate instances per thread for parallel generation.

#include "assets/TreeTraits.h"

#include <world/coordinates/WorldGrid.h>
#include <world/coordinates/WorldPoint.h>

#include <cstdint>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include <glm/vec2.hpp>
#include <glm/vec4.hpp>

namespace assets {

	/// A placed entity in the world: what placement makes and a chunk's index files.
	struct PlacedEntity {
		std::string		  defName;			// Asset definition name
		world::WorldPoint point;			// Where it stands
		float			  rotation = 0.0F;	// Rotation in radians
		float			  scale = 1.0F;		// Scale factor
		glm::vec4		  colorTint{1.0F, 1.0F, 1.0F, 1.0F}; // RGBA color tint

		// 2.5D depth key, as metres north of the point: where the mesh's bottom-most ground contact is drawn
		// (computeAnchorY from 0). A drawn copy's key is its y in the frame it is drawn in plus this. Computed
		// once at placement (PlacementExecutor) so WorldDepthGather reads it instead of re-deriving it per frame.
		float anchorRise = 0.0F;

		// True when this static's def routes tall (AssetRegistry::isTallDef: its mature
		// variant 0 is at least kShortFloraMaxHeight and it is not groundcover). These are
		// the statics WorldDepthGather pulls off the baked/instanced background to
		// interleave with actors in the Y-sorted stream; short flora stays baked and
		// groundcover renders instanced. Set once at placement; the bake skips exactly
		// these.
		bool isTallOccluder = false;

		// The template this instance draws (AssetRegistry::templateId of defName and traits),
		// resolved once where the entity is made so the renderers key meshes and instanced runs
		// by an integer. 0 = nothing to draw.
		uint32_t templateId = 0;

		// Age class and mesh variant (computeTreeTraits), set where the entity is made.
		TreeTraits traits{};

		// The candidate placement made it from, numbered within its chunk and def: what its draws, its removal record,
		// and its first resource roll are keyed on (docs/technical/world-coordinates.md section 8).
		uint32_t candidate = 0;
	};

	/// The cells a chunk's placed entities are filed in.
	inline constexpr world::CellSize kPlacedCellSize = *world::CellSize::fromMillimeters(4'000);

	/// Grid-based spatial index for efficient neighbor queries.
	/// Cells are square with configurable size.
	class SpatialIndex {
	  public:
		explicit SpatialIndex(world::CellSize cellSize = kPlacedCellSize);

		/// Insert an entity into the index
		void insert(const PlacedEntity& entity);

		/// The entity with matching defName within 1 mm of `point`, the match remove() takes;
		/// null when there is none. Valid until the index changes.
		[[nodiscard]] const PlacedEntity* find(world::WorldPoint point, const std::string& defName) const;

		/// Remove the entity find() gives; true if there was one.
		bool remove(world::WorldPoint point, const std::string& defName);

		/// True if remove() with the same arguments would find an entity to remove
		[[nodiscard]] bool contains(world::WorldPoint point, const std::string& defName) const;

		/// Clear all entities from the index
		void clear();

		/// Get total number of entities in the index
		[[nodiscard]] size_t size() const { return m_entityCount; }

		/// Changes with every insert, remove and clear, and is never shared with another index,
		/// so a caller holding pointers into this one can tell they may have moved.
		[[nodiscard]] uint64_t version() const { return m_version.value; }

		/// Every entity in the index, cell by cell. Valid until the index changes.
		[[nodiscard]] std::vector<const PlacedEntity*> all() const;

		/// Get all entities in the index for rendering/iteration
		/// @returns Vector of all entities (copies for safe iteration)
		[[nodiscard]] std::vector<PlacedEntity> allEntities() const;

		/// The entities within `radius` metres of `center`, edge included, column by column of cells from the
		/// box round the circle, each cell's in the order they were filed.
		[[nodiscard]] std::vector<const PlacedEntity*> queryRadius(world::WorldPoint center, float radius) const;

		/// Whether an entity of `defName` lies within `radius` metres of `center`, edge included.
		[[nodiscard]] bool hasNearby(world::WorldPoint center, float radius, const std::string& defName) const;

		/// Whether an entity of any of `defNames` (typically a group's members) lies within `radius` metres of
		/// `center`, edge included.
		[[nodiscard]] bool hasNearbyGroup(world::WorldPoint center, float radius, const std::unordered_set<std::string>& defNames) const;

		/// The entities in the box with low corner `low` and `size` metres east and north, edges included, in the
		/// same order.
		[[nodiscard]] std::vector<const PlacedEntity*> queryBox(world::WorldPoint low, glm::vec2 size) const;

	  private:
		world::CellSize m_cellSize;
		size_t			m_entityCount = 0;
		// A copied or moved index holds new storage, so it takes a new version too.
		struct Version {
			uint64_t value = nextVersion();
			Version() = default;
			Version(const Version& /*other*/) {}
			Version& operator=(const Version& /*other*/) {
				value = nextVersion();
				return *this;
			}
			~Version() = default;
		};
		Version m_version;

		std::unordered_map<world::WorldCell, std::vector<PlacedEntity>> m_cells;

		/// A version no index has had, from a counter shared by every index and thread.
		[[nodiscard]] static uint64_t nextVersion();

		[[nodiscard]] world::WorldCell cellOf(world::WorldPoint point) const;

		/// Each entity filed in a cell the box from `low` touches, column by column.
		template <typename Visit> void eachInBox(world::WorldPoint low, glm::dvec2 size, Visit&& visit) const;
	};

} // namespace assets
