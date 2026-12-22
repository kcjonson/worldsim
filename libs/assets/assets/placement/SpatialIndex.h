#pragma once

// Spatial Index for Entity Placement
//
// One chunk's placed entities, each stored as where it stands in that chunk (ChunkOffset), filed in square cells of the
// chunk's own frame. The chunk is the index's key in whatever holds it, so the index itself knows no sheet, no grid, and
// no world point (docs/technical/world-coordinates.md section 5): every query is in metres from the chunk's south-west
// corner, and a reader with a world point takes it into the chunk's frame first (metersInChunk).
//
// Key Operations:
// - insert(): O(1) - add entity to appropriate cell
// - remove(): O(n) within cell - remove specific entity by position+defName
// - hasNearby(): O(k) - check if any entity of type exists in radius (k = cells checked)
// - queryRadius(): O(k*m) - get all entities in radius (m = entities per cell)
//
// Used By:
// - PlacementExecutor: relationship checks during spawning, against the chunk's own entities and the border-strip
//   candidates it works out for its neighbours, each in its own chunk's frame
// - VisionSystem: entity discovery queries
// - AI systems: finding nearest resource of type
//
// Memory: One vector per occupied cell. Empty cells use no memory.
// Thread Safety: NOT thread-safe. Use separate instances per thread for parallel generation.

#include "assets/TreeTraits.h"

#include <world/chunk/ChunkCoordinate.h>
#include <world/chunk/ChunkMemory.h>
#include <world/coordinates/WorldGrid.h>
#include <world/coordinates/WorldPoint.h>

#include <cstdint>
#include <optional>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include <glm/vec2.hpp>
#include <glm/vec4.hpp>

namespace assets {

	/// Where a placed entity stands in its chunk: whole micrometres east and north of the chunk's south-west corner, each
	/// in [0, 512 m). Eight bytes; the chunk is the key of the index that holds it.
	class ChunkOffset {
	  public:

		/// The spot `metersInChunk` east and north of the corner, taken to the nanometre as a world point takes it and
		/// floored to the micrometre. None when the spot is outside the chunk on either axis.
		[[nodiscard]] static std::optional<ChunkOffset> fromMeters(glm::dvec2 metersInChunk);

		/// Where `point` stands in its own chunk, point.chunk().
		[[nodiscard]] static ChunkOffset of(world::WorldPoint point);

		[[nodiscard]] glm::dvec2 meters() const;
		[[nodiscard]] uint32_t	 xMicrometers() const { return x; }
		[[nodiscard]] uint32_t	 yMicrometers() const { return y; }

		bool operator==(const ChunkOffset&) const = default;

	  private:
		uint32_t x = 0;
		uint32_t y = 0;
	};
	static_assert(sizeof(ChunkOffset) == 8);

	/// Metres from `chunk`'s south-west corner to `point`, the short way round `grid`: a world point in the chunk's
	/// frame, for a query of the chunk's index. Outside [0, 512) on an axis when the point is not in the chunk.
	[[nodiscard]] glm::dvec2 metersInChunk(const world::WorldGrid& grid, world::ChunkCoordinate chunk, world::WorldPoint point);

	/// A placed entity in the world: what placement makes and a chunk's index files.
	struct PlacedEntity {
		std::string defName;			// Asset definition name
		ChunkOffset offset;				// Where it stands in its chunk
		float		rotation = 0.0F;	// Rotation in radians
		float		scale = 1.0F;		// Scale factor
		glm::vec4	colorTint{1.0F, 1.0F, 1.0F, 1.0F}; // RGBA color tint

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

		/// Where it stands, read with `chunk`, the chunk whose index holds it, on `grid`, the sheet it was placed on:
		/// the one way to a placed entity's point.
		[[nodiscard]] world::WorldPoint point(const world::WorldGrid& grid, world::ChunkCoordinate chunk) const;
	};

	/// The cells a chunk's placed entities are filed in.
	inline constexpr world::CellSize kPlacedCellSize = *world::CellSize::fromMillimeters(4'000);

	/// Grid-based spatial index of one chunk's entities, in the chunk's frame.
	class SpatialIndex {
	  public:
		explicit SpatialIndex(world::CellSize cellSize = kPlacedCellSize);

		/// Insert an entity into the index
		void insert(const PlacedEntity& entity);

		/// The entity with matching defName within 1 mm of `metersInChunk`, the match remove() takes;
		/// null when there is none. Valid until the index changes.
		[[nodiscard]] const PlacedEntity* find(glm::dvec2 metersInChunk, const std::string& defName) const;

		/// Remove the entity find() gives; true if there was one.
		bool remove(glm::dvec2 metersInChunk, const std::string& defName);

		/// The entity of `defName` standing at exactly `offset`; null when there is none. Valid until the index changes.
		[[nodiscard]] const PlacedEntity* at(ChunkOffset offset, const std::string& defName) const;

		/// Draw the entity at() gives with template `templateId` (a marked or unmarked one of its def); true if there
		/// was one. The version moves when the template does: what is kept against the index draws it.
		bool setTemplateId(ChunkOffset offset, const std::string& defName, uint32_t templateId);

		/// True if remove() with the same arguments would find an entity to remove
		[[nodiscard]] bool contains(glm::dvec2 metersInChunk, const std::string& defName) const;

		/// Clear all entities from the index
		void clear();

		/// Get total number of entities in the index
		[[nodiscard]] size_t size() const { return m_entityCount; }

		/// Changes with every insert, remove, clear and template change, and is never shared with another index,
		/// so a caller holding pointers into this one, or drawing what it holds, can tell they may have moved.
		[[nodiscard]] uint64_t version() const { return m_version.value; }

		/// Changes with every insert, remove and clear, never with a template, and is never shared with another index:
		/// what tells a reader the set of entities changed, where a mark drawn or undrawn did not.
		[[nodiscard]] uint64_t membershipVersion() const { return m_membershipVersion.value; }

		/// What the index holds, in bytes (world/chunk/ChunkMemory.h's rules).
		struct Memory {
			size_t cells = 0;	 ///< its table of cells; the index itself is counted by whatever holds it
			size_t entities = 0; ///< the entities filed in the cells
			size_t defNames = 0; ///< each entity's def name, where it outgrew the string's own buffer

			[[nodiscard]] size_t total() const { return cells + entities + defNames; }
		};
		[[nodiscard]] Memory memoryBytes() const;

		/// Every entity in the index, cell by cell. Valid until the index changes.
		[[nodiscard]] std::vector<const PlacedEntity*> all() const;

		/// Calls `visit` with each entity in the index, cell by cell, allocating nothing.
		template <typename Visit> void forEach(Visit&& visit) const {
			for (const auto& [cell, entities] : m_cells) {
				for (const PlacedEntity& entity : entities) {
					visit(entity);
				}
			}
		}

		/// Get all entities in the index for rendering/iteration
		/// @returns Vector of all entities (copies for safe iteration)
		[[nodiscard]] std::vector<PlacedEntity> allEntities() const;

		/// The entities within `radius` metres of `center`, edge included, column by column of cells from the
		/// box round the circle, each cell's in the order they were filed. `center` is in the chunk's frame and may lie
		/// outside its square.
		[[nodiscard]] std::vector<const PlacedEntity*> queryRadius(glm::dvec2 center, float radius) const;

		/// Whether an entity of `defName` lies within `radius` metres of `center`, edge included.
		[[nodiscard]] bool hasNearby(glm::dvec2 center, float radius, const std::string& defName) const;

		/// Whether an entity of any of `defNames` (typically a group's members) lies within `radius` metres of
		/// `center`, edge included.
		[[nodiscard]] bool hasNearbyGroup(glm::dvec2 center, float radius, const std::unordered_set<std::string>& defNames) const;

		/// The entities in the box with low corner `low` and `size` metres east and north, edges included, in the
		/// same order.
		[[nodiscard]] std::vector<const PlacedEntity*> queryBox(glm::dvec2 low, glm::vec2 size) const;

	  private:
		uint32_t m_cellMicrometers;
		int32_t	 m_cellsPerSide;
		size_t	 m_entityCount = 0;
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
		Version m_membershipVersion;

		void membershipChanged() {
			m_version.value = nextVersion();
			m_membershipVersion.value = nextVersion();
		}

		// Keyed by row * m_cellsPerSide + column, both counted from the chunk's corner
		std::unordered_map<uint32_t, std::vector<PlacedEntity>> m_cells;

		/// A version no index has had, from a counter shared by every index and thread.
		[[nodiscard]] static uint64_t nextVersion();

		/// The cell `metersInChunk` lies in, none outside the chunk.
		[[nodiscard]] std::optional<uint32_t> cellOf(glm::dvec2 metersInChunk) const;

		/// Each entity filed in a cell the box from `low` touches, column by column.
		template <typename Visit> void eachInBox(glm::dvec2 low, glm::dvec2 size, Visit&& visit) const;
	};

} // namespace assets
