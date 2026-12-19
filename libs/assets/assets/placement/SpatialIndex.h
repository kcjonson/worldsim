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
// - The point queries read every entity relative to the query's own point. The float queries take
//   play-frame metres, for the readers that have not moved to points (sight, placement, the draw
//   caches); world-coordinates.md 13, step 16 deletes them
//
// Key Operations:
// - insert(): O(1) - add entity to appropriate cell
// - remove(): O(n) within cell - remove specific entity by position+defName
// - hasNearby(): O(k) - check if any entity of type exists in radius (k = cells checked)
// - queryRadius(): O(k*m) - get all entities in radius (m = entities per cell)
//
// Used By:
// - PlacementExecutor: relationship checks during spawning
// - VisionSystem: entity discovery queries
// - AI systems: finding nearest resource of type
//
// Memory: One vector per occupied cell. Empty cells use no memory.
// Thread Safety: NOT thread-safe. Use separate instances per thread for parallel generation.

#include "assets/MotionDef.h"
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

	struct ItemLayout;

	/// A placed entity in the world
	struct PlacedEntity {
		std::string defName;		// Asset definition name
		glm::vec2	position;		// Play-frame metres, what placement makes; point() is the place it names
		float		rotation = 0.0F; // Rotation in radians
		float		scale = 1.0F;	// Scale factor
		glm::vec4	colorTint{1.0F, 1.0F, 1.0F, 1.0F}; // RGBA color tint

		// 2.5D depth key: the bottom-most (max) ground-contact world-Y of this
		// renderable's mesh, in world meters. Larger draws later, so it appears in
		// front (screen-Y linearly encodes world-Y under the scaled ortho camera).
		// Produced for dynamic entities by DynamicEntityRenderSystem; for static
		// occluders it is computed once at placement time (PlacementExecutor) and
		// stored on the index copies, so WorldDepthGather reads it instead of
		// re-deriving it per frame. Not baked into the per-chunk mesh.
		float		anchorY = 0.0F;

		// True when this static's def routes tall (AssetRegistry::isTallDef: its mature
		// variant 0 is at least kShortFloraMaxHeight and it is not groundcover). These are
		// the statics WorldDepthGather pulls off the baked/instanced background to
		// interleave with actors in the Y-sorted stream; short flora stays baked and
		// groundcover renders instanced. Set once at placement; the bake skips exactly
		// these. Always false for dynamic entities: they are gathered unconditionally and
		// must never be taken for a static occluder.
		bool		isTallOccluder = false;

		// The template this instance draws (AssetRegistry::templateId of defName and traits),
		// resolved once where the entity is made so the renderers key meshes and instanced runs
		// by an integer. 0 = nothing to draw.
		uint32_t	templateId = 0;

		// Optional per-part animation transforms (meter/template space), one entry per MeshPart
		// of this entity's template, by index (identity where a part isn't driven). Null = not
		// animated; such entities render through the fast instanced path. The pointee is owned by
		// the producer (DynamicEntityRenderSystem) for the frame; PlacedEntity only references it.
		const std::vector<PartTransform>* partTransforms = nullptr;

		// One depth strip of a parts item (rotatable-placed-items 8): the registry's strip layout for the item's
		// template and turn (AssetRegistry::stripLayout) and the strip's index in it, and the registry generation the
		// layout was asked for under: the renderer reads the layout only while the generation is still that one.
		// The turn is in the layout, so such a record's rotation is 0. Null for everything else.
		const ItemLayout* itemLayout = nullptr;
		uint32_t		  strip = 0;
		uint64_t		  layoutGeneration = 0;

		// Age class and mesh variant (computeTreeTraits), set where the entity is made.
		TreeTraits traits{};

		// The world point the position names.
		[[nodiscard]] world::WorldPoint point() const;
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

		/// The entity with matching defName within 1 mm of `position`, the match remove() takes;
		/// null when there is none. Valid until the index changes.
		[[nodiscard]] const PlacedEntity* find(glm::vec2 position, const std::string& defName) const;

		/// Remove an entity at specific position with matching defName
		/// @param position Entity position to remove
		/// @param defName Asset definition name to match
		/// @return true if entity was found and removed
		bool remove(glm::vec2 position, const std::string& defName);

		/// True if remove() with the same arguments would find an entity to remove
		[[nodiscard]] bool contains(glm::vec2 position, const std::string& defName) const;

		/// Clear all entities from the index
		void clear();

		/// Get total number of entities in the index
		[[nodiscard]] size_t size() const { return m_entityCount; }

		/// Changes with every insert, remove and clear, and is never shared with another index,
		/// so a caller holding pointers into this one can tell they may have moved.
		[[nodiscard]] uint64_t version() const { return m_version.value; }

		/// Find all entities within radius of center
		/// @param center Query center position
		/// @param radius Search radius in tiles
		/// @returns Pointers to entities within radius (valid until next modification)
		[[nodiscard]] std::vector<const PlacedEntity*> queryRadius(glm::vec2 center, float radius) const;

		/// Find all entities of specific defName within radius
		/// @param center Query center position
		/// @param radius Search radius in tiles
		/// @param defName Asset definition name to filter by
		[[nodiscard]] std::vector<const PlacedEntity*> queryRadius(glm::vec2 center, float radius,
																   const std::string& defName) const;

		/// Find all entities belonging to any of the specified defNames within radius
		/// @param center Query center position
		/// @param radius Search radius in tiles
		/// @param defNames Set of asset definition names (typically a group's members)
		[[nodiscard]] std::vector<const PlacedEntity*> queryRadiusGroup(
			glm::vec2 center, float radius, const std::unordered_set<std::string>& defNames) const;

		/// Check if any entity of specified defName exists within radius
		/// @param center Query center position
		/// @param radius Search radius in tiles
		/// @param defName Asset definition name to check for
		[[nodiscard]] bool hasNearby(glm::vec2 center, float radius, const std::string& defName) const;

		/// Check if any entity from the specified defNames exists within radius
		/// @param center Query center position
		/// @param radius Search radius in tiles
		/// @param defNames Set of asset definition names to check for
		[[nodiscard]] bool hasNearbyGroup(glm::vec2 center, float radius,
										  const std::unordered_set<std::string>& defNames) const;

		/// Get all entities in the index for rendering/iteration
		/// @returns Vector of all entities (copies for safe iteration)
		[[nodiscard]] std::vector<PlacedEntity> allEntities() const;

		/// The entities within `radius` metres of `center`, edge included, column by column of cells from the
		/// box round the circle, each cell's in the order they were filed.
		[[nodiscard]] std::vector<const PlacedEntity*> queryRadius(world::WorldPoint center, float radius) const;

		/// Whether an entity of `defName` lies within `radius` metres of `center`, edge included.
		[[nodiscard]] bool hasNearby(world::WorldPoint center, float radius, const std::string& defName) const;

		/// The entities in the box with low corner `low` and `size` metres east and north, edges included, in the
		/// same order.
		[[nodiscard]] std::vector<const PlacedEntity*> queryBox(world::WorldPoint low, glm::vec2 size) const;

		/// Query all entities within an axis-aligned bounding box
		/// @param minX Minimum X coordinate in tiles
		/// @param minY Minimum Y coordinate in tiles
		/// @param maxX Maximum X coordinate in tiles
		/// @param maxY Maximum Y coordinate in tiles
		/// @returns Pointers to entities within bounds (valid until next modification)
		[[nodiscard]] std::vector<const PlacedEntity*> queryRect(float minX, float minY,
																 float maxX, float maxY) const;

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

		// The play-frame box of every position inserted since the last clear (min > max: none); removals leave it as
		// is. A float query is clipped to it, so a box far larger than the index looks up only cells that can hold anything.
		glm::vec2 m_lowest{1.0F, 1.0F};
		glm::vec2 m_highest{0.0F, 0.0F};

		std::unordered_map<world::WorldCell, std::vector<PlacedEntity>> m_cells;

		/// A version no index has had, from a counter shared by every index and thread.
		[[nodiscard]] static uint64_t nextVersion();

		[[nodiscard]] world::WorldCell cellOf(glm::vec2 position) const;

		/// Each entity filed in a cell of the play-frame box, clipped to what the index holds, column by column.
		template <typename Visit> void eachInRect(glm::vec2 lowest, glm::vec2 highest, Visit&& visit) const;
		/// Each entity filed in a cell the box from `low` touches, column by column.
		template <typename Visit> void eachInBox(world::WorldPoint low, glm::dvec2 size, Visit&& visit) const;
	};

} // namespace assets
