#include "Chunk.h"

#include "world/chunk/ApronField.h"
#include "world/chunk/GroundMacro.h"
#include "world/chunk/SurfaceField.h"
#include "world/chunk/TerrainPolygonBuilder.h"
#include "world/chunk/TerrainPolygonQuery.h"
#include "world/chunk/TileBiomes.h"
#include "world/chunk/TilePostProcessor.h"
#include "world/coordinates/Frame.h"
#include "world/generation/BiomeDispatcher.h"

#include <cedar/utils/Log.h>

#include <algorithm>
#include <cassert>
#include <chrono>
#include <utility>
#include <vector>

namespace world {

	namespace {
		// Cosmetic water depth kept as tile data (D1); the renderer paints depth from
		// the distance field instead. 255 = deepest.
		constexpr uint8_t kDeepWaterDepth = 255;

		// Map a channel's full width (meters) to a depth byte: narrow streams
		// shallow, wide rivers deep. A floor keeps even the thinnest stream
		// distinct from a shallow lake edge.
		uint8_t waterDepthFromWidth(float fullWidthMeters) {
			constexpr float kShallowAt = 1.5F;   // <= this is fully shallow (a trickle)
			constexpr float kDeepAt = 14.0F;     // >= this reads fully deep; keeps stream-vs-river contrast
			constexpr float kMinDepth = 80.0F;   // shallowest stream still distinct from land
			float t = std::clamp((fullWidthMeters - kShallowAt) / (kDeepAt - kShallowAt), 0.0F, 1.0F);
			t = t * t * (3.0F - 2.0F * t); // smoothstep
			float d = kMinDepth + t * (255.0F - kMinDepth);
			return static_cast<uint8_t>(std::clamp(d, 0.0F, 255.0F));
		}
	} // namespace

	Chunk::Chunk(ChunkCoordinate coord, ChunkSampleResult biomeData, uint64_t worldSeed, WorldGrid sheetGrid, grove::CanopyCover canopyCover)
		: m_coord(coord),
		  m_biomeData(std::move(biomeData)),
		  m_worldSeed(worldSeed),
		  m_canopyCover(canopyCover),
		  grid(sheetGrid),
		  m_tiles{} {}

	void Chunk::generate() {
		using Clock			= std::chrono::steady_clock;
		const auto start	= Clock::now();
		auto	   stageEnd = start;
		auto	   stageMs	= [&stageEnd]() {
			  const auto now = Clock::now();
			  const auto ms	 = std::chrono::duration<double, std::milli>(now - stageEnd).count();
			  stageEnd		 = now;
			  return ms;
		};

		// Pre-compute all tiles in the chunk. The tile raster (here and in the apron
		// below) reads only the segments near the chunk via this hydrology-only
		// result; the builder reads the whole gather off m_biomeData directly.
		const ChunkSampleResult raster = m_biomeData.rasterHydrology(grid, m_coord);
		ChunkNeighborhood		neighborhood(m_coord, m_biomeData, m_worldSeed, grid);
		const ChunkBiomes&		biomes = neighborhood.biomes(0, 0);
		const generation::PatchNoise& patchNoise = neighborhood.patchNoise(0, 0);
		for (uint16_t y = 0; y < kChunkSize; ++y) {
			for (uint16_t x = 0; x < kChunkSize; ++x) {
				m_tiles[y * kChunkSize + x] = computeTileFrom({
					.coord = m_coord,
					.localX = x,
					.localY = y,
					.biome = biomes.at(x, y),
					.patchNoise = &patchNoise,
					.elevationMeters = neighborhood.tileElevation(0, 0, x, y),
					.hydrology = &raster,
					.grid = &grid,
					.worldSeed = m_worldSeed,
				});
			}
		}
		const double tilesMs = stageMs();

		// Terrain polygon rings from the raw tiles plus the apron (D4, D11 order):
		// before post-processing, so these tiles match what a neighbor's apron
		// computes for them. The apron lives on to fill the render tiles' apron below.
		const ApronField	apron = ApronField::build(neighborhood, raster);
		const ExtendedTiles extended(*this, apron);
		const double		apronMs = stageMs();
		double				polygonsMs = 0.0;
		{
			// Biome water over the extended region is its tiles' (already picked); beyond it, where
			// river mouths reach, the neighborhood picks the same tile. The builder names tiles in the
			// chunk's frame, the neighborhood by the chunk's own numbering.
			const int64_t		 cornerX = static_cast<int64_t>(m_coord.column()) * kChunkSize;
			const int64_t		 cornerY = static_cast<int64_t>(m_coord.row()) * kChunkSize;
			const std::vector<worldgen::RiverNetwork2D::Segment> rivers = m_biomeData.riverSegmentsIn(grid, m_coord);
			const std::vector<worldgen::PondNetwork2D::Pond>	 ponds = m_biomeData.pondBlobsIn(grid, m_coord);
			ChunkTerrainPolygons polygons = TerrainPolygonBuilder::build(
				m_coord,
				m_worldSeed,
				[&extended](int32_t ex, int32_t ey) -> const TileData& { return extended.at(ex, ey); },
				[&](int64_t tx, int64_t ty) {
					const int64_t ex = tx + kApronTiles;
					const int64_t ey = ty + kApronTiles;
					if (ex >= 0 && ey >= 0 && ex < kExtendedSize && ey < kExtendedSize) {
						return isBiomeWater(extended.at(static_cast<int32_t>(ex), static_cast<int32_t>(ey)));
					}
					return neighborhood.isBiomeWaterAt(cornerX + tx, cornerY + ty);
				},
				rivers,
				ponds,
				grid
			);
			setTerrainPolygons(std::move(polygons));
			polygonsMs = stageMs();
		}

		// Final surfaces, point-bar sand then mud by distance to water (D11, D12).
		// The shore points came with the polygons.
		const TerrainPolygonQuery terrain(*m_terrainPolygons);
		TilePostProcessor::process(m_tiles, {.coord = m_coord, .terrain = &terrain, .worldSeed = m_worldSeed, .grid = grid});
		const double surfacesMs = stageMs();

		computeRenderData(extended, terrain);
		const double renderMs = stageMs();
		// Permanent worker-thread generation cost by stage. DEBUG: dev-tools log server.
		LOG_DEBUG(
			World,
			"[ChunkGen] (%d, %d) %.1f ms: tiles %.1f, apron %.1f, polygons %.1f, surfaces %.1f, render tiles %.1f",
			m_coord.column(),
			m_coord.row(),
			std::chrono::duration<double, std::milli>(stageEnd - start).count(),
			tilesMs,
			apronMs,
			polygonsMs,
			surfacesMs,
			renderMs
		);

		++groundVersionNumber;
	}

	ChunkView Chunk::buildView() const {
		using Clock = std::chrono::steady_clock;
		const auto start = Clock::now();
		ChunkView  view;
		view.groundVersion = groundVersionNumber;
		view.distanceField = TerrainDistanceField::bake(*m_terrainPolygons);
		const auto baked = Clock::now();

		// Each macro texel's biome is its tile's, the one placement reads there; the last row and column are the
		// neighbors' first, whose own chunks pick the same.
		ChunkNeighborhood  neighborhood(m_coord, m_biomeData, m_worldSeed, grid);
		const int64_t	   originX = static_cast<int64_t>(m_coord.column()) * kChunkSize;
		const int64_t	   originY = static_cast<int64_t>(m_coord.row()) * kChunkSize;
		std::vector<float> cover(static_cast<size_t>(kGroundMacroSide) * kGroundMacroSide);
		for (int32_t j = 0; j < kGroundMacroSide; ++j) {
			for (int32_t i = 0; i < kGroundMacroSide; ++i) {
				const Biome biome = neighborhood.tileBiomeAt(originX + i * kGroundMacroMetersPerTexel, originY + j * kGroundMacroMetersPerTexel).primary;
				cover[static_cast<size_t>(j) * kGroundMacroSide + static_cast<size_t>(i)] = m_canopyCover.at(biome);
			}
		}
		view.groundMacro.resize(kGroundMacroBytes);
		fillGroundMacro(grid, m_coord, m_worldSeed, cover, view.groundMacro);
		// Permanent worker-thread view cost. DEBUG: dev-tools log server.
		LOG_DEBUG(
			World,
			"[ChunkView] (%d, %d) %.1f ms: distance field %.1f, macro %.1f",
			m_coord.column(),
			m_coord.row(),
			std::chrono::duration<double, std::milli>(Clock::now() - start).count(),
			std::chrono::duration<double, std::milli>(baked - start).count(),
			std::chrono::duration<double, std::milli>(Clock::now() - baked).count()
		);
		return view;
	}

	void Chunk::computeRenderData(const ExtendedTiles& extended, const TerrainPolygonQuery& terrain) {
		// buildRenderTiles reads paint surfaces over the render window grown by the
		// interior reach, and paintSurfaces reads tiles one bed reach further; all of
		// it lies in the apron. The apron's raw tiles get the final surface their own
		// chunk gives them (D11), so they are the neighbors' own tiles.
		constexpr int32_t kPaintMargin	 = kRenderApronTiles + kInteriorReachTiles;
		constexpr int32_t kSurfaceMargin = kRenderSurfaceReachTiles;
		static_assert(kSurfaceMargin <= kApronTiles, "the render tiles must be built from the apron");
		constexpr int32_t kPaintSide   = kChunkSize + 2 * kPaintMargin;
		constexpr int32_t kSurfaceSide = kChunkSize + 2 * kSurfaceMargin;

		std::vector<uint8_t> surfaces(static_cast<size_t>(kSurfaceSide) * kSurfaceSide);
		for (int32_t y = 0; y < kSurfaceSide; ++y) {
			for (int32_t x = 0; x < kSurfaceSide; ++x) {
				const int32_t	ex	 = kApronTiles - kSurfaceMargin + x;
				const int32_t	ey	 = kApronTiles - kSurfaceMargin + y;
				const TileData& tile = extended.at(ex, ey);
				const bool		own	 = ex >= kApronTiles && ey >= kApronTiles && ex < kApronTiles + kChunkSize && ey < kApronTiles + kChunkSize;
				const Surface	surface =
					own ? tile.surface
						: TilePostProcessor::finalSurface(
							  {.raw = tile.surface,
							   .chunk = m_coord,
							   .tileX = apronTileInChunkFrame(ex),
							   .tileY = apronTileInChunkFrame(ey),
							   .terrain = &terrain,
							   .worldSeed = m_worldSeed,
							   .grid = grid}
						  );
				surfaces[static_cast<size_t>(y) * kSurfaceSide + static_cast<size_t>(x)] = static_cast<uint8_t>(surface);
			}
		}
		const std::vector<uint8_t>		  paint = paintSurfaces(surfaces, kPaintSide, kPaintSide);
		const std::vector<TileRenderData> tiles = buildRenderTiles(paint, kRenderTilesSide, kRenderTilesSide);
		std::copy(tiles.begin(), tiles.end(), m_renderData.begin());
	}

	const TileData& Chunk::getTile(uint16_t localX, uint16_t localY) const {
		return m_tiles[localY * kChunkSize + localX];
	}

	TileData Chunk::computeTileFrom(const TileComputeArgs& args) {
		TileData tile;

		tile.primaryBiome = args.biome.primary;
		tile.secondaryBiome = args.biome.secondary;
		tile.biomeBlend = args.biome.blend;

		// Elevation in meters -> centimeters, clamped to uint16_t
		float elevCm = args.elevationMeters * 100.0F;
		tile.elevation = static_cast<uint16_t>(std::clamp(elevCm, 0.0F, 65535.0F));

		// Select surface type based on primary biome (uses spatial clustering)
		tile.surface = selectSurfaceFor(*args.patchNoise, tile.primaryBiome, args.localX, args.localY);

		// Water depth byte (cosmetic tile data, not drawn). Biome water
		// (ocean/lake/wetland) reads deep; river channels set depth from their width
		// below so streams render shallow and trunks deep.
		uint8_t depth = (tile.surface == Surface::Water) ? kDeepWaterDepth : 0;

		// This tile's place in the frame the gathered rivers and ponds are in, shared by the water overrides.
		const ChunkPlace tilePlace{
			args.coord, static_cast<double>(args.localX) * static_cast<double>(kTileSize), static_cast<double>(args.localY) * static_cast<double>(kTileSize)
		};
		const glm::dvec2 tileMeters = args.hydrology != nullptr ? args.hydrology->hydrologyMeters(*args.grid, tilePlace) : glm::dvec2(0.0);

		// River channels from the coarse 3D drainage graph override the biome
		// surface. Continuous across chunk seams: the channel geometry is a
		// deterministic function of the place, gathered per chunk (extended by
		// the apron, so apron tiles see the same channels a neighbor chunk would).
		if (args.hydrology != nullptr && !args.hydrology->riverSegments.empty()) {
			const float halfWidth = args.hydrology->riverHalfWidthAt(tileMeters.x, tileMeters.y);
			if (halfWidth > 0.0F) {
				tile.surface = Surface::Water;
				depth = waterDepthFromWidth(2.0F * halfWidth);
			}
		}

		// Sparse hydrology-driven ponds (and desert oases) turn land to water, after
		// rivers so a channel crossing a pond cell keeps its river; existing water
		// (river/ocean/lake) is left untouched.
		if (args.hydrology != nullptr && !args.hydrology->pondBlobs.empty() && tile.surface != Surface::Water) {
			const uint8_t pondDepth = args.hydrology->pondDepthAt(tileMeters.x, tileMeters.y);
			if (pondDepth > 0) {
				tile.surface = Surface::Water;
				depth = pondDepth;
			}
		}

		// Generate deterministic moisture from hash
		uint32_t		hash = tileHash(args.coord, args.localX, args.localY, args.worldSeed);
		constexpr float kNormalize = 1.0F / static_cast<float>(UINT32_MAX);
		float			moistureBase = static_cast<float>(hash) * kNormalize;

		// Adjust moisture based on biome
		if (tile.primaryBiome == Biome::HotDesert || tile.primaryBiome == Biome::ColdDesert ||
		    tile.primaryBiome == Biome::SemiDesert || tile.primaryBiome == Biome::XericShrubland ||
		    tile.primaryBiome == Biome::PolarDesert) {
			moistureBase *= 0.2F;
		} else if (tile.primaryBiome == Biome::TemperateWetland || tile.primaryBiome == Biome::TropicalWetland ||
		           tile.primaryBiome == Biome::Ocean || tile.primaryBiome == Biome::Lake) {
			moistureBase = 0.8F + moistureBase * 0.2F;
		}

		// Convert to uint8_t (0-255)
		tile.moisture = static_cast<uint8_t>(std::min(255.0F, moistureBase * 255.0F));

		tile.waterDepth = depth;

		return tile;
	}

	Surface Chunk::selectSurfaceFor(const generation::PatchNoise& patchNoise, Biome biome, uint16_t localX, uint16_t localY) {
		// Delegate to biome-specific generators via dispatcher
		generation::GenerationContext ctx{
			.localX = localX,
			.localY = localY,
			.noise = &patchNoise,
			.biome = biome,
		};

		return generation::BiomeDispatcher::generate(ctx);
	}

	void Chunk::continueVersions(const Chunk& earlier) {
		ChunkTerrainPolygons start;
		start.version = earlier.m_terrainPolygons->version;
		m_terrainPolygons = std::make_shared<const ChunkTerrainPolygons>(std::move(start));
		groundVersionNumber = earlier.groundVersionNumber;
		viewData = earlier.viewData;
	}

	void Chunk::setTerrainPolygons(ChunkTerrainPolygons built) {
		built.version = m_terrainPolygons->version + 1;
		m_terrainPolygons = std::make_shared<const ChunkTerrainPolygons>(std::move(built));
	}

	Biome Chunk::biomeAt(WorldPoint point) const {
		assert(point.chunk() == m_coord && "a chunk answers for its own ground");
		const glm::dvec2 inChunk = point.metersFromCorner();
		return getTile(static_cast<uint16_t>(inChunk.x), static_cast<uint16_t>(inChunk.y)).primaryBiome;
	}

	ChunkBiomes Chunk::neighborBiomes(ChunkCoordinate neighbor) const {
		for (int32_t rowSteps = -1; rowSteps <= 1; ++rowSteps) {
			for (int32_t columnSteps = -1; columnSteps <= 1; ++columnSteps) {
				if ((columnSteps != 0 || rowSteps != 0) && grid.neighbor(m_coord, columnSteps, rowSteps) == neighbor) {
					return {grid, neighbor, m_biomeData.neighborCornerBiomes(columnSteps, rowSteps), m_worldSeed};
				}
			}
		}
		assert(false && "a chunk holds biomes only for the chunks beside it");
		return {grid, m_coord, m_biomeData.cornerBiomes, m_worldSeed};
	}

	TilePoint Chunk::renderTileAt(WorldPoint point) const {
		// The render tiles are numbered by whole tiles on the sheet: the point's metres in the chunk find its tile there,
		// and the chunk's corner tile is added in integers.
		const glm::dvec2 inChunk = grid.metersFromCorner(m_coord, point);
		TilePoint		 at = tilePointOf(inChunk.x, inChunk.y);
		at.x += static_cast<int64_t>(m_coord.column()) * kChunkSize;
		at.y += static_cast<int64_t>(m_coord.row()) * kChunkSize;
		return at;
	}

	bool Chunk::isInsideWater(WorldPoint point) const {
		return world::isInsideWater(TerrainPolygonQuery(*m_terrainPolygons), m_coord, point);
	}

	double Chunk::distanceToWaterMm(WorldPoint point, double searchMm) const {
		return TerrainPolygonQuery(*m_terrainPolygons).distanceToWaterMm(Frame::atCorner(m_coord).millimeters(point), searchMm);
	}

	ChunkMemory Chunk::memoryBytes() const {
		ChunkMemory memory;
		memory.tiles = sizeof(m_tiles);
		memory.renderTiles = sizeof(m_renderData);
		if (viewData != nullptr) {
			memory.groundMacro = vectorBytes(viewData->groundMacro);
			memory.distanceField = sizeof(ChunkView) - sizeof(viewData->groundMacro) + viewData->distanceField.heapBytes();
		}
		memory.terrainPolygons = sizeof(ChunkTerrainPolygons) + m_terrainPolygons->heapBytes();
		memory.hydrology = sizeof(m_biomeData) + vectorBytes(m_biomeData.riverSegments) + vectorBytes(m_biomeData.pondBlobs);
		memory.other = sizeof(Chunk) - memory.tiles - memory.renderTiles - sizeof(m_biomeData);
		return memory;
	}

	uint32_t Chunk::tileHash(ChunkCoordinate chunk, uint16_t localX, uint16_t localY, uint64_t seed) {
		// Combine all coordinates into a deterministic hash
		uint64_t h = seed;
		h ^= static_cast<uint64_t>(chunk.column()) * 0x9E3779B97F4A7C15ULL;
		h ^= static_cast<uint64_t>(chunk.row()) * 0xC6A4A7935BD1E995ULL;
		h ^= static_cast<uint64_t>(localX) * 0x85EBCA6B;
		h ^= static_cast<uint64_t>(localY) * 0xC2B2AE35;
		h ^= h >> 33;
		h *= 0xFF51AFD7ED558CCDULL;
		h ^= h >> 33;
		return static_cast<uint32_t>(h);
	}

} // namespace world
