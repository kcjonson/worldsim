#pragma once

// PondNetwork2D - synthesizes sparse standing-water ponds at gameplay scale,
// influenced by the 3D climate/hydrology and biome. This replaces the old per-tile
// noise ponds (which flooded ~15-18% of grassland/forest). Ponds sit on a
// deterministic fine lattice so density is ~0-2 per chunk rather than a noise
// flood; each cell's spawn chance is weighted by the biome and precipitation
// sampled from the 3D world at that position (wetter biomes/areas get more, deserts
// and tundra almost none). A cell that falls far from any 3D water (river/lake/
// ocean) can instead spawn a spring-fed pond -- an oasis -- so no region is left
// waterless. All geometry is a pure function of world position + seed, so ponds are
// identical across chunk seams with nothing stored.
//
// Unit contract matches RiverNetwork2D/PlanetSampler: 2D positions are meters (+x
// east, +y north) from a gather's frame (GatherFrame.h), the sheet's zero unless the
// caller names one. On a sheet that wraps the lattice closes round it, and a pond is
// worked out relative to the whole metre at its cell's south-west corner and moved
// into the frame by whole metres, so every frame that gathers it holds it to the bit.

#include "worldgen/data/GeneratedWorld.h"
#include "worldgen/sampling/GatherFrame.h"
#include "worldgen/sampling/SheetMapping.h"

#include <cstdint>
#include <memory>
#include <vector>

namespace worldgen {

// Reusable scratch for the distance-to-water ring BFS, owned by a gather so the
// per-cell searches don't each allocate. Defined in the .cpp.
struct PondWaterSearch;

class PondNetwork2D {
  public:
    // A pond as a wobble-edged blob in 2D world meters. The rim is a closed loop:
    // radius modulated by two angle sinusoids (phaseA/phaseB), so it tiles seamlessly
    // and never notches.
    struct Pond {
        double  cx{}, cy{};   // center, meters from the gather's frame
        float   radius{};     // base radius (meters)
        float   phaseA{};     // rim sinusoid phases
        float   phaseB{};
        uint8_t depth{};      // cosmetic water-depth byte (0..255); fresh water
    };

    // Requires Elevation, Flags, FlowAccum, Downhill, Precipitation, and Biome valid.
    PondNetwork2D(std::shared_ptr<const GeneratedWorld> world, SheetMapping sheetMapping);

    // The landing-laid sheet, until the main sheet replaces it.
    PondNetwork2D(std::shared_ptr<const GeneratedWorld> world,
                  double landingLatDeg, double landingLonDeg);

    // The pond lattice's nominal cell (meters).
    static constexpr double kCellMeters = 380.0;

    // Append every pond whose footprint may intersect the box [minX,maxX] x
    // [minY,maxY], meters from `frame`, with its center in the same frame.
    // Deterministic and self-contained: no global index, no mutable state.
    void gatherPonds(double minX, double minY, double maxX, double maxY,
                     std::vector<Pond>& out, GatherFrame frame = {}) const;

    // Cosmetic water-depth byte at (x,y): >0 inside a pond, 0 elsewhere (widest
    // covering pond wins). Standalone query that gathers a small box; the chunk
    // path uses the gathered list directly via sampleDepth.
    [[nodiscard]] uint8_t depthAt(double xMeters, double yMeters) const;

    // Depth byte of `pond` at (x,y), or 0 outside its wobbling rim. Shared by the
    // chunk rasterizer (ChunkSampleResult) and depthAt so they always agree.
    [[nodiscard]] static uint8_t sampleDepth(const Pond& pond, double xMeters, double yMeters);

    // Rim radius (meters) of `pond` at angle `thetaRad` (standard atan2 convention,
    // measured from the pond center): the base radius wobbled by the same rim
    // sinusoids sampleDepth uses, so any consumer that walks the rim (the ribbon
    // builder's future pond ring, sampleDepth itself) agrees on its shape.
    [[nodiscard]] static double rimRadiusAt(const Pond& pond, double thetaRad);

  private:
    [[nodiscard]] TileId tileAt(double xMeters, double yMeters) const;
    [[nodiscard]] bool   isWaterTile(TileId t) const;
    // Great-circle distance (meters) from `from`'s center to the nearest 3D water
    // tile, via a bounded ring BFS over the grid (returns a definitively-far value
    // if none is within the ring cap). `scratch` is cleared and reused per call.
    [[nodiscard]] double nearestWaterMeters(TileId from, PondWaterSearch& scratch) const;
    void gatherWrapped(double minX, double minY, double maxX, double maxY, long j0, long j1, GatherFrame frame,
                       std::vector<Pond>& out, PondWaterSearch& scratch) const;
    // Decide and build the pond for lattice cell (i,j); false if no pond there. On a sheet that
    // wraps, i is reduced, the cell starts cellWestMeters east of the sheet's zero and is
    // cellEastMeters wide, and the pond's center is measured from the cell's south-west corner.
    [[nodiscard]] bool   cellPond(long i, long j, double cellWestMeters, double cellEastMeters, Pond& out,
                                  PondWaterSearch& scratch) const;

    std::shared_ptr<const GeneratedWorld> world;
    SheetMapping mapping;
    int64_t      cellsAround{}; // 0 where the sheet does not wrap
    float seaLevelMeters{};
};

} // namespace worldgen
