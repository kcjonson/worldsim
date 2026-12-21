#pragma once

// ChunkRenderer - Renders ground tiles and water from per-chunk textures.
// Each visible chunk is a single quad; the fragment shader paints the ground from
// an RG8UI texture of the chunk's render tiles (paint surface and edge byte, the
// square plus its render apron), every surface boundary the isoline of a warped
// field (terrain-polygons-architecture.md D16), each surface's baked ground tiles
// (GroundTileBank) hex-tiled and tinted by the chunk's macro texture, then paints
// water and shore from the chunk's terrain distance field (D10). Tile geometry
// never touches the CPU per frame.

#include "assets/placement/DrawBound.h"
#include "world/chunk/Chunk.h"
#include "world/chunk/ChunkChanges.h"
#include "world/chunk/ChunkManager.h"
#include "world/chunk/SurfaceField.h"
#include "assets/placement/RenderFrame.h"
#include "world/rendering/GroundTileBank.h"
#include "world/rendering/TileNoiseLattices.h"

#include <cedar/backend/gl/GLBuffer.h>
#include <cedar/backend/gl/GLTexture.h>
#include <cedar/backend/gl/GLVertexArray.h>
#include <cedar/backend/gl/Shader.h>

#include <array>
#include <optional>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include <glm/vec2.hpp>
#include <glm/vec4.hpp>

namespace worldview {

/// What the tile pass hands the GPU for one chunk.
struct ChunkDraw {
	glm::vec2			  origin{0.0F, 0.0F};		  // u_chunkOrigin: the chunk's corner in the render frame
	glm::vec2			  cameraPosition{0.0F, 0.0F}; // u_cameraPos: the camera in the render frame
	glm::ivec4			  scissor{0, 0, 0, 0};		  // left, top, right, bottom in framebuffer pixels, from the top
	assets::VisibleBounds shown{};					  // what of the chunk shades, in the render frame
};

/// The chunk's draw, or none when the bound holds none of it in view. The scissor box is the shown box rounded out to
/// whole framebuffer pixels and a pixel more, so a pixel the bound's edge crosses is always shaded.
[[nodiscard]] std::optional<ChunkDraw> chunkDraw(
	const assets::RenderFrame& frame, world::ChunkCoordinate chunk, const assets::DrawBound& drawBound, int framebufferWidth, int framebufferHeight
);

/// The chunks of viewChunks() the tile pass draws, in view order: those whose ground is ready and whose view has arrived
/// or whose textures on the GPU are still current (`texturesCurrent`), so a chunk coming back into view draws at once.
/// A chunk in view with neither is left out, not drawn without its macro or water, and drawn the frame its view lands.
struct ChunksToDraw {
	std::vector<const world::Chunk*>			 ready;
	std::unordered_set<world::ChunkCoordinate> placedReady;	 ///< the placed chunks of `ready`: what the entity pass may draw
	uint32_t									 awaitingView = 0; ///< generated chunks in view left out for want of their view
};
[[nodiscard]] ChunksToDraw chunksToDraw(const world::ChunkManager& chunkManager, const std::function<bool(const world::Chunk&)>& texturesCurrent);

/// Renders chunks as colored ground tiles via tile-data textures, with water on top.
class ChunkRenderer {
  public:
	/// @param pixelsPerMeter Scale factor for world-to-screen conversion
	/// @param groundTiles The baked ground tiles, ready before the first render; outlives the renderer
	/// @param chunkManager The chunks it draws; its changes release a chunk's textures
	ChunkRenderer(const GroundTileBank& groundTiles, world::ChunkManager& chunkManager);

	// Non-copyable, non-movable (owns GPU resources)
	ChunkRenderer(const ChunkRenderer&) = delete;
	ChunkRenderer& operator=(const ChunkRenderer&) = delete;
	ChunkRenderer(ChunkRenderer&&) = delete;
	ChunkRenderer& operator=(ChunkRenderer&&) = delete;
	~ChunkRenderer() = default;

	/// Render visible chunks. A chunk's textures are kept while the camera's View hold has it, in view or in its trail,
	/// and released when the hold gives it back (ChunkChangeKind::ViewLeft), so a chunk coming back from the trail draws
	/// at once.
	/// @param chunkManager The chunk manager the renderer was made with
	/// @param drawBound What the frame can show, in the render frame: each chunk shades only the box of it the bound holds
	/// @param frame The render frame (world-coordinates.md section 7): the camera, the view, and each chunk's origin
	void render(const world::ChunkManager& chunkManager, const assets::DrawBound& drawBound, const assets::RenderFrame& frame);

	/// Get number of tiles shaded in last frame (for profiling)
	[[nodiscard]] uint32_t lastTileCount() const { return lastTiles; }

	/// Get number of chunks rendered in last frame (for profiling)
	[[nodiscard]] uint32_t lastChunkCount() const { return lastChunks; }

	/// Chunks in view the last frame left out because their view hadn't arrived (pop-in, for profiling)
	[[nodiscard]] uint32_t lastAwaitingViewCount() const { return lastAwaitingView; }

	/// The placed chunks the last frame's ground pass could draw. The entity pass draws only these, so no entity stands
	/// over ground not drawn yet.
	[[nodiscard]] const std::unordered_set<world::ChunkCoordinate>& placedChunksDrawn() const { return drawnPlaced; }

	/// GPU bytes held by the cache: render tiles with the macro textures, and distance-field textures.
	[[nodiscard]] size_t cachedTileBytes() const;
	[[nodiscard]] size_t cachedWaterBytes() const;

	/// One chunk's textures on the GPU: render tiles with the macro, and the distance field; and whether the last
	/// render shaded it.
	struct ChunkTextureBytes {
		size_t tiles = 0;
		size_t water = 0;
		bool   drawnLastFrame = false;
	};
	[[nodiscard]] ChunkTextureBytes chunkTextureBytes(world::ChunkCoordinate chunk) const;

  private:
	/// A chunk's GPU textures: the tile data (keyed by the chunk's groundVersion), the macro (keyed by its viewVersion),
	/// and the distance field (keyed by the field's version, its rings'). A chunk with no water in reach holds no
	/// distance-field textures and draws the no-water path.
	struct ChunkTextures {
		cedar::GLTexture tileData;
		uint32_t groundVersion = 0;
		cedar::GLTexture groundMacro; ///< 257x257 RGBA8
		uint32_t viewVersion = 0;

		cedar::GLTexture sdfTileMap; ///< 32x32 R16UI atlas cell per 16 m tile; invalid when no near tiles
		cedar::GLTexture sdfNear;	///< near tiles in an atlas, nearColumns cells per row
		cedar::GLTexture sdfFar;
		cedar::GLTexture shoreProfile;
		cedar::GLTexture channelFrame;
		int nearColumns = 1;
		bool hasWater = false;
		bool waterUploaded = false;
		uint32_t waterVersion = 0;
		size_t waterBytes = 0;

		uint64_t drawnFrame = 0;
	};

	// Per chunk in the trail: 518x518 RG8UI = 524 KB of render tiles and a 264 KB macro texture, plus the distance field
	// (0 for a dry chunk, a few MB on a shore)
	static constexpr size_t kTileDataBytes = static_cast<size_t>(world::kRenderTilesSide) * world::kRenderTilesSide * sizeof(world::TileRenderData);
	static constexpr size_t kChunkTileBytes = kTileDataBytes + world::kGroundMacroBytes;

	// Stale re-uploads (a regenerated chunk, a rebuilt ring set) can dirty several
	// visible chunks in the same update. The first stale re-upload each frame
	// always runs; more run only while the frame stays under this many bytes.
	// A frame of stale data is invisible.
	static constexpr size_t kStaleReuploadBudgetBytes = 4U << 20U;

	/// Lazily create shader, unit quad, and default textures (requires GL context)
	bool initGL();

	/// Get (uploading/refreshing if needed) the textures for a chunk and its view; with no view, the cached ones, which
	/// texturesCurrent found current.
	ChunkTextures& ensureTextures(const world::Chunk& chunk, const world::ChunkView* view);

	/// Whether the chunk's textures on the GPU are those its ground and a view of it would upload.
	[[nodiscard]] bool texturesCurrent(const world::Chunk& chunk) const;

	/// True when a stale re-upload of `bytes` fits this frame; counts it if so.
	bool takeStaleBudget(size_t bytes);

	/// (Re)create a chunk's distance-field textures from its bake. Returns bytes uploaded.
	static size_t uploadDistanceField(ChunkTextures& entry, const world::TerrainDistanceField& field);

	/// Bind a chunk's distance-field textures (or the defaults) and set its per-chunk water uniforms.
	void bindWater(const ChunkTextures& entry) const;

	/// Releases the textures of the chunks the View hold gave back since the last frame.
	void followChanges();

	/// Set every tunable uniform from the Tunables registry (once per frame).
	void applyTunables() const;

	/// Set the land field's uniforms (once per frame): its tunables through
	/// SurfaceFieldParams, so the shader gets the exact values an evaluation on the
	/// CPU uses, seeded from the world, and the fine warp octaves worth drawing at
	/// this pixel size.
	/// Returns the warp's fine and low wavelengths, whole meters, the nominal sizes of
	/// the grid's lattices each chunk's origins are worked out on.
	glm::ivec2 applyLandUniforms(const world::WorldGrid& grid, uint64_t worldSeed, float metersPerPixel) const;

	/// The water noises' cells and drifts from their tunables.
	[[nodiscard]] WaterNoiseLook waterNoiseLook() const;

	/// Bind the ground tile arrays and set the ground's uniforms (once per frame):
	/// each surface's layers and mip level at this many screen pixels a meter, the
	/// zoom's blend gain and hex cutoff, the macro tints, and the pair table with
	/// this zoom's mip window (GroundPairs.h).
	void applyGroundUniforms(uint64_t worldSeed, float screenPixelsPerMeter) const;

	const GroundTileBank* groundTiles = nullptr;
	bool loggedUnreadyGround = false;
	uint32_t lastTiles = 0;
	uint32_t lastChunks = 0;
	uint32_t lastAwaitingView = 0;
	std::unordered_set<world::ChunkCoordinate> drawnPlaced;
	uint64_t frameCounter = 0;
	size_t staleBytesThisFrame = 0;
	std::chrono::steady_clock::time_point startTime = std::chrono::steady_clock::now();

	bool glInitAttempted = false;
	cedar::Shader shader;
	cedar::GLVertexArray quadVAO;
	cedar::GLBuffer quadVBO;

	// 1x1 stand-ins bound for a water chunk's empty textures (clamped, so every lookup reads the default)
	cedar::GLTexture defaultTileMap;	 ///< kNoNearTile
	cedar::GLTexture defaultFar;		 ///< kLandSdfTexel
	cedar::GLTexture defaultProfile;	 ///< zero
	cedar::GLTexture defaultFrame;	 ///< zero

	std::unordered_map<world::ChunkCoordinate, ChunkTextures> textureCache;
	std::shared_ptr<world::ChunkChanges>					  changes;

	struct UniformLocations {
		int projection = -1;
		int chunkOrigin = -1;
		int chunkWorldSize = -1;
		int cameraPos = -1;
		int cameraZoom = -1;
		int pixelsPerMeter = -1;
		int viewportSize = -1;
		int tileData = -1;
		std::array<int, GroundTileBank::kMaxArrays> groundTiles{-1, -1, -1, -1};
		int groundLayers = -1;
		int groundParams = -1;
		int groundTintBase = -1;
		int groundTintLush = -1;
		int groundFloorTint = -1;
		int groundSeed = -1;
		int groundCellOrigin = -1;
		int groundHexAround = -1;
		int waterNoiseCell = -1;
		int waterNoiseFraction = -1;
		int waterNoiseCellsPerMeter = -1;
		int groundMacroValue = -1;
		int groundHex = -1;
		int groundBlendGainK = -1;
		int groundMacro = -1;
		int hasWater = -1;
		int sdfTileMap = -1;
		int sdfNear = -1;
		int sdfNearColumns = -1;
		int sdfFar = -1;
		int shoreProfile = -1;
		int channelFrame = -1;
		int time = -1;
		int metersPerPixel = -1;
		int landWarpFine = -1;
		int landWarpLow = -1;
		int landWarpCellMeters = -1;
		int landWarpCellWhole = -1;
		int landWarpCellExcess = -1;
		int landWarpInverse = -1;
		int landWarpFineGain = -1;
		int landWarpSeeds = -1;
		int landThinFloor = -1;
		int landThinCeil = -1;
		int landWarpFineOctaves = -1;
		int landPair = -1;
		int landWarpCell = -1;
		int landWarpRemainder = -1;
		int landWarpAround = -1;
	};
	UniformLocations loc;

	/// The ground's tunables the CPU turns into per-frame uniforms; the ones the
	/// shader reads as they stand ride tunableUniforms.
	struct GroundTunables {
		const float* lodBias = nullptr;			 ///< added to every surface's mip level
		const float* hexMinPxPerMeter = nullptr; ///< below it, one sample a pixel
		const float* blendGain = nullptr;		 ///< Mikkelsen's r near, mid and far (3 values)
		const float* macroAmp = nullptr;		 ///< scales every def's macro tint amplitude
		const float* macroMidAmp = nullptr;		 ///< value swing of the macro's mid octave
		const float* macroFineAmp = nullptr;	 ///< and of its fine one
	};
	GroundTunables groundLook;

	/// The water noises' tunables, which the CPU turns into each chunk's lattice origins.
	struct WaterNoiseTunables {
		const float* wobbleWavelength = nullptr;
		const float* alongWavelength = nullptr;
		const float* patchWavelength = nullptr;
		const float* shimmerFreq = nullptr; ///< cells a meter
		const float* shimmerDrift = nullptr; ///< cells a second
		const float* foamWavelength = nullptr;
		const float* foamDrift = nullptr; ///< cells a second
	};
	WaterNoiseTunables waterNoise;

	/// A tunable's uniform: its location and the registry storage it reads.
	struct TunableUniform {
		int location = -1;
		const float* values = nullptr;
		size_t count = 1;
	};
	std::vector<TunableUniform> tunableUniforms;
};

}  // namespace worldview
