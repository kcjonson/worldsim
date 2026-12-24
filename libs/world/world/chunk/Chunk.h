#pragma once

// Chunk - A 512×512 tile region of the world.
// Contains sampled biome data and cached rendering data.
// Tiles are generated procedurally on-demand from the biome data.

#include "world/Biome.h"
#include "world/chunk/ChunkCoordinate.h"
#include "world/chunk/ChunkMemory.h"
#include "world/chunk/ChunkSampleResult.h"
#include "world/chunk/GroundMacro.h"
#include "world/chunk/RenderTiles.h"
#include "world/chunk/TerrainDistanceField.h"
#include "world/chunk/TerrainPolygons.h"
#include "world/chunk/TileBiomes.h"
#include "world/coordinates/WorldGrid.h"
#include "world/coordinates/WorldPoint.h"
#include "world/generation/GroveField.h"

#include <array>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace world {

/// Surface types for terrain rendering. Land surfaces are painted as isolines of
/// per-surface fields (SurfaceField, D16). Water is tile data only: the renderer
/// draws it from the terrain distance field (D10).
enum class Surface : uint8_t {
	Grass,       // 0 - Regular grassland (standard temperate grass)
	Dirt,        // 1 - Exposed dirt/mud
	Sand,        // 2 - Sandy terrain
	Rock,        // 3 - Rocky/stone surface
	Water,       // 4 - Water bodies
	Snow,        // 5 - Snow-covered ground
	Mud,         // 6 - Wet mud (darker than Dirt, appears near water)
	GrassTall,   // 7 - Long grass with seed heads, meadow feel
	GrassShort,  // 8 - Rocky/sparse grass, short stubble
	GrassMeadow, // 9 - Lush meadow variant, thicker coverage
	Count        // 10 - Sentinel value for iteration (must be last)
};

/// Convert Surface enum to string for placement rules and debugging
[[nodiscard]] inline std::string surfaceToString(Surface surface) {
	switch (surface) {
		case Surface::Grass:
			return "Grass";
		case Surface::Dirt:
			return "Dirt";
		case Surface::Sand:
			return "Sand";
		case Surface::Rock:
			return "Rock";
		case Surface::Water:
			return "Water";
		case Surface::Snow:
			return "Snow";
		case Surface::Mud:
			return "Mud";
		case Surface::GrassTall:
			return "GrassTall";
		case Surface::GrassShort:
			return "GrassShort";
		case Surface::GrassMeadow:
			return "GrassMeadow";
		default:
			return "Unknown";
	}
}

/// The Surface named by `name` (as surfaceToString spells it), or nullopt.
[[nodiscard]] inline std::optional<Surface> surfaceFromString(std::string_view name) {
	for (uint8_t i = 0; i < static_cast<uint8_t>(Surface::Count); ++i) {
		const auto surface = static_cast<Surface>(i);
		if (surfaceToString(surface) == name) {
			return surface;
		}
	}
	return std::nullopt;
}

/// Tile data - 8 bytes, stored in flat array per chunk.
/// Designed for single source of truth: computed once, read by all systems.
struct TileData {
	Surface surface = Surface::Grass;   ///< 1 byte - THE definitive terrain type
	Biome primaryBiome = Biome::TemperateGrassland;   ///< 1 byte - dominant biome
	Biome secondaryBiome = Biome::TemperateGrassland; ///< 1 byte - for ecotones (may equal primary)
	uint8_t biomeBlend = 255;           ///< 1 byte - weight of primary (255 = 100% primary)
	uint16_t elevation = 0;             ///< 2 bytes - centimeters above sea level
	uint8_t moisture = 128;             ///< 1 byte - normalized 0-255
	uint8_t waterDepth = 0;             ///< 1 byte - cosmetic water depth (0=land/shallowest, 255=deepest); data only, the renderer paints depth from the distance field
};

class ChunkBiomes;
class ExtendedTiles;
class TerrainPolygonQuery;
struct TilePoint;

/// What only the drawing of a chunk reads: the ground's macro texture and the terrain distance field. Built from the
/// chunk's ground (Chunk::buildView) on a chunk job when the chunk comes into the camera's view, and dropped when it
/// leaves the camera's trail (docs/technical/world-coordinates.md section 9).
struct ChunkView {
	std::vector<uint8_t> groundMacro;		///< kGroundMacroBytes of RGBA8 (GroundMacro.h)
	TerrainDistanceField distanceField;		///< baked from the chunk's terrainPolygons() (D10), at their version
	uint32_t			 groundVersion = 0; ///< the chunk's groundVersion() it was built from
};

namespace generation {
	class PatchNoise;
}

/// A 512×512 region of the world.
/// Tiles are pre-computed during generate() and stored in a flat array.
/// All systems read from the same definitive tile data.
class Chunk {
  public:
	/// Designated-initializer args for the shared tile-compute core (below). Biome
	/// and elevation are passed in already resolved (ChunkNeighborhood) rather
	/// than a sample-data reference, because the caller may be resolving them
	/// from a neighbor chunk's own corners (ApronField), not this chunk's.
	/// `hydrology` supplies riverHalfWidthAt/pondDepthAt; it is always the
	/// generating chunk's own sample data (gathered over the extended AABB, D4),
	/// read at the tile's place in its frame (ChunkSampleResult::hydrologyMeters) on `grid`,
	/// since river/pond geometry is a function of the place and doesn't care which
	/// chunk's sampler gathered it.
	struct TileComputeArgs {
		ChunkCoordinate coord;   ///< Tile's owning chunk (tileHash + world position)
		uint16_t localX = 0;
		uint16_t localY = 0;
		TileBiome biome;
		const generation::PatchNoise* patchNoise = nullptr; ///< the owning chunk's (ChunkNeighborhood)
		float elevationMeters = 0.0F;
		const ChunkSampleResult* hydrology = nullptr;
		const WorldGrid* grid = nullptr; ///< the sheet `hydrology` was sampled on, set with it
		uint64_t worldSeed = 0;
	};

	/// Compute one tile. The one place tile surface/moisture/water logic is
	/// spelled out (docs/technical/organic-terrain/terrain-polygons-architecture.md
	/// D14): both Chunk::generate() (the chunk's own 512x512 tiles) and ApronField
	/// (the apron ring, evaluated against a neighbor's own corners) call through
	/// it, so there is exactly one tile-computation code path.
	[[nodiscard]] static TileData computeTileFrom(const TileComputeArgs& args);

	/// An extended-region (apron) tile index along one axis as a tile in the chunk's own frame, which
	/// TilePostProcessor::finalSurface takes: negative west and north of the chunk, kChunkSize and up
	/// east and south.
	[[nodiscard]] static constexpr int64_t apronTileInChunkFrame(int32_t extendedIndex) { return extendedIndex - kApronTiles; }

	/// Deterministic hash of a tile (its owning chunk and local coordinates) and
	/// a seed: the world tile, whichever chunk asks.
	[[nodiscard]] static uint32_t tileHash(ChunkCoordinate chunk, uint16_t localX, uint16_t localY, uint64_t seed);

	/// Create a chunk with sampled biome data. `grid` is the sheet it is laid on, the sampler's
	/// (IWorldSampler::grid), whose lattices its noise reads. `canopyCover` sets the forest floor in
	/// the ground macro texture (none by default).
	Chunk(ChunkCoordinate coord, ChunkSampleResult biomeData, uint64_t worldSeed, WorldGrid grid, grove::CanopyCover canopyCover = {});

	/// Pre-compute all tiles in this chunk. Call once after construction, on the thread that made it (the chunk
	/// manager's generation job); the chunk is shared with other threads only once this returns.
	void generate();

	/// Start this chunk's versions where `earlier`'s stand, so a chunk built to replace it reads as changed once it
	/// generates, and keep `earlier`'s view until its own is built. Call before generate().
	void continueVersions(const Chunk& earlier);

	/// Get the chunk's grid coordinate
	[[nodiscard]] ChunkCoordinate coordinate() const { return m_coord; }

	/// The sheet the chunk is laid on, whose lattices its generation reads.
	[[nodiscard]] const WorldGrid& worldGrid() const { return grid; }

	/// Get tile data at local coordinates (0-511, 0-511)
	/// Returns pre-computed tile from flat array (requires generate() to have run)
	[[nodiscard]] const TileData& getTile(uint16_t localX, uint16_t localY) const;

	[[nodiscard]] uint64_t worldSeed() const { return m_worldSeed; }

	/// Get the biome data for this chunk (used during generation)
	[[nodiscard]] const ChunkSampleResult& biomeData() const { return m_biomeData; }

	/// Get primary biome (dominant biome at chunk center)
	[[nodiscard]] Biome primaryBiome() const {
		// Return the biome of the center tile
		return m_tiles[256 * kChunkSize + 256].primaryBiome;
	}

	/// The render tiles the land pass paints from (RenderTiles.h, SurfaceField.h): the
	/// chunk square plus kRenderApronTiles on every side, by world tile. The apron holds
	/// the neighbors' own tiles, so a point of the square reads the same field from this
	/// chunk as from any other.
	[[nodiscard]] RenderTileView renderTiles() const { return chunkRenderTiles(m_coord, m_renderData); }

	/// Where a place in or beside this chunk stands on its render tiles, as evaluateSurfaceField takes it.
	[[nodiscard]] TilePoint renderTileAt(WorldPoint point) const;

	/// The render tiles as a raw kRenderTilesSide^2 array, row-major, uploaded as the
	/// chunk's tile-data texture by ChunkRenderer.
	[[nodiscard]] const TileRenderData* renderData() const { return m_renderData.data(); }

	/// The ground's version, bumped by generate(): a GPU cache of the render tiles compares it to see a stale upload.
	[[nodiscard]] uint32_t groundVersion() const { return groundVersionNumber; }

	/// Build the chunk's view from its ground: the macro texture and the distance field. On a chunk job, after generate().
	[[nodiscard]] ChunkView buildView() const;

	/// The chunk's view, or nullptr while it has none: the chunk manager keeps one while the chunk is in view.
	[[nodiscard]] const ChunkView* view() const { return viewData.get(); }

	/// The ground version the chunk's view was built from, 0 while it has none. A GPU cache of the view compares it.
	[[nodiscard]] uint32_t viewVersion() const { return viewData != nullptr ? viewData->groundVersion : 0; }

	/// Give the chunk its view, or take it away. The chunk manager's, on the main thread; a job reading the chunk's
	/// ground never reads its view.
	void setView(std::shared_ptr<const ChunkView> built) { viewData = std::move(built); }
	void dropView() { viewData.reset(); }

	/// Get the chunk's terrain polygon rings (D2): waterline, channel, and pond,
	/// built by TerrainPolygonBuilder in generate(), in the chunk's own frame
	/// (millimetres from its north-west corner) but for the shore points.
	[[nodiscard]] const ChunkTerrainPolygons& terrainPolygons() const { return *m_terrainPolygons; }

	/// The biome of the ground at a world point in this chunk.
	[[nodiscard]] Biome biomeAt(WorldPoint point) const;

	/// The biomes of one of the chunks beside this one (WorldGrid::neighbors), as that chunk picks its own, from what
	/// this chunk was sampled with: it need not be loaded.
	[[nodiscard]] ChunkBiomes neighborBiomes(ChunkCoordinate neighbor) const;

	/// Whether a world point in this chunk lies in its water, and how far it is from the water (up to
	/// `searchMm`): the stored rings read in the chunk's frame, the one way a point reaches them.
	[[nodiscard]] bool   isInsideWater(WorldPoint point) const;
	[[nodiscard]] double distanceToWaterMm(WorldPoint point, double searchMm) const;

	/// The same rings, held for a reader that may outlive the chunk (a placement task).
	[[nodiscard]] std::shared_ptr<const ChunkTerrainPolygons> sharedTerrainPolygons() const { return m_terrainPolygons; }

	/// What the chunk's own data costs, by part.
	[[nodiscard]] ChunkMemory memoryBytes() const;

  private:
	ChunkCoordinate m_coord;
	ChunkSampleResult m_biomeData;
	uint64_t m_worldSeed;
	grove::CanopyCover m_canopyCover;
	WorldGrid grid;

	/// Flat array of pre-computed tiles (512×512 = 262,144 tiles × 8 bytes = 2.0 MB)
	std::array<TileData, kChunkSize * kChunkSize> m_tiles;

	/// Render tiles over the chunk square plus its render apron (518 x 518 x 2 bytes)
	std::array<TileRenderData, static_cast<size_t>(kRenderTilesSide) * kRenderTilesSide> m_renderData;

	uint32_t groundVersionNumber = 0;

	std::shared_ptr<const ChunkView> viewData;

	/// Terrain polygon rings (waterline/channel/pond, D2), installed by generate() via setTerrainPolygons().
	std::shared_ptr<const ChunkTerrainPolygons> m_terrainPolygons = std::make_shared<const ChunkTerrainPolygons>();

	/// Install a freshly built polygon set (TerrainPolygonBuilder::build, in the chunk's frame) and bump its version,
	/// monotonic per chunk like the ground version, so a distance field baked from it later carries that version.
	void setTerrainPolygons(ChunkTerrainPolygons built);

	/// Fill the render tiles from the chunk's post-processed tiles plus the apron,
	/// whose tiles `terrain` (the chunk's own polygons) post-processes.
	void computeRenderData(const ExtendedTiles& extended, const TerrainPolygonQuery& terrain);

	/// Select surface type based on biome using organic noise-based patches, for
	/// any local tile of the chunk whose patch fields `patchNoise` holds, not just
	/// this chunk's own, so it works the same for a chunk's own tiles and for an
	/// apron tile resolved against a neighbor's corners (ApronField).
	[[nodiscard]] static Surface selectSurfaceFor(const generation::PatchNoise& patchNoise, Biome biome, uint16_t localX, uint16_t localY);
};

}  // namespace world
