#pragma once

// ChunkSampleResult - Biome data sampled from the 3D world for a chunk.
// Used temporarily during Chunk::generate(); tile data is stored in a flat array.
// A tile's biome is picked from the corner samples (TileBiomes.h).

#include "world/Biome.h"
#include "world/BiomeWeights.h"
#include "world/chunk/ChunkCoordinate.h"
#include "world/coordinates/WorldGrid.h"

#include <worldgen/sampling/PondNetwork2D.h>
#include <worldgen/sampling/RiverNetwork2D.h>

#include <glm/vec2.hpp>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace world {

// Corner lattice of the chunk's 3x3 neighborhood: the 4x4 grid of corner points
// shared by this chunk and its 8 neighbors (each unit cell is one chunk width).
// Lattice index (li, lj), li/lj in [0, kNeighborhoodLatticeSize), sits at
// chunk-corner-grid position (coord.column() - 1 + li, coord.row() - 1 + lj). A neighbor
// chunk at offset (dx, dy) in [-1, 1] reads its own 4 corners at lattice
// (dx+1, dy+1) .. (dx+2, dy+2). See neighborCornerBiomes/neighborCornerElevations.
inline constexpr int32_t kNeighborhoodLatticeSize = 4;

// A place the world samplers read: a chunk and metres from its south-west corner, which may reach
// past the chunk (a corner it shares with a neighbour is on the far side of its square).
struct ChunkPlace {
    ChunkCoordinate chunk;
    double          eastMeters = 0.0;
    double          northMeters = 0.0;
};

// Metres east and north of the sheet's zero, where the samplers read the planet: the landing on the landing-laid sheet, longitude 0 on the equator on the main sheet. A double holds them
// to a few nanometres anywhere on a planet.
[[nodiscard]] inline glm::dvec2 sheetMeters(const ChunkPlace& place) {
    const auto size = static_cast<double>(kChunkSize);
    return {static_cast<double>(place.chunk.column()) * size + place.eastMeters, static_cast<double>(place.chunk.row()) * size + place.northMeters};
}

// A chunk's four corners: its corner, then one chunk east, one chunk north, and both.
[[nodiscard]] inline std::array<ChunkPlace, 4> chunkCornerPlaces(ChunkCoordinate coord) {
    const auto size = static_cast<double>(kChunkSize);
    return {ChunkPlace{coord, 0.0, 0.0}, ChunkPlace{coord, size, 0.0}, ChunkPlace{coord, 0.0, size}, ChunkPlace{coord, size, size}};
}

// How far beyond the chunk square a world sampler gathers riverSegments and
// pondBlobs, meters. It covers the kApronTiles apron the terrain-polygon builder
// and ApronField read (D4) and much more: the ribbon builder (D7) keeps every
// centerline sample that can shape a border ring edge or a bake-region thalweg
// point, plus the river around it that the mouth decisions read, out to
// TerrainPolygonBuilder::kChannelKeepReachM (sized for the widest river,
// RiverNetwork2D::kMaxHalfWidthMeters), and each kept sample's Catmull-Rom span
// needs the gathered nodes a 20 m trunk step beyond it. TerrainChannelBuilder
// static_asserts the budget. Ponds get the same margin so a channel's mouth
// finds a receiving pond anywhere along that reach; gatherPonds widens further by
// each pond's own footprint.
inline constexpr double kRiverGatherMarginM = 490.0;

struct ChunkSampleResult {
    std::array<BiomeWeights, 4> cornerBiomes{};
    std::array<float, 4>        cornerElevations{};

    // Corner biome/elevation samples for the chunk's full 3x3 neighborhood, stored
    // once as the 4x4 lattice of corners the neighborhood shares (see
    // kNeighborhoodLatticeSize above). Filled by the world sampler through the same
    // per-position formula each neighbor chunk uses for its own corners, so a
    // neighbor's tiles picked from this lattice are bit-identical to the ones that
    // neighbor computes for itself (terrain-polygons-architecture.md D4/D14).
    // Used by ChunkNeighborhood to build apron tiles without waiting on neighbor
    // chunks.
    std::array<BiomeWeights, kNeighborhoodLatticeSize * kNeighborhoodLatticeSize> neighborhoodCornerBiomes{};
    std::array<float, kNeighborhoodLatticeSize * kNeighborhoodLatticeSize>        neighborhoodCornerElevations{};

    // The 4 corners (in chunkCornerPlaces' order) of the neighbor chunk at offset
    // (dx, dy) from this one, dx/dy in [-1, 1], as that neighbor's own corner samples
    // would read.
    [[nodiscard]] std::array<BiomeWeights, 4> neighborCornerBiomes(int32_t dx, int32_t dy) const {
        const int32_t li = dx + 1;
        const int32_t lj = dy + 1;
        return {
            neighborhoodCornerBiomes[static_cast<size_t>(lj * kNeighborhoodLatticeSize + li)],
            neighborhoodCornerBiomes[static_cast<size_t>(lj * kNeighborhoodLatticeSize + li + 1)],
            neighborhoodCornerBiomes[static_cast<size_t>((lj + 1) * kNeighborhoodLatticeSize + li)],
            neighborhoodCornerBiomes[static_cast<size_t>((lj + 1) * kNeighborhoodLatticeSize + li + 1)],
        };
    }

    [[nodiscard]] std::array<float, 4> neighborCornerElevations(int32_t dx, int32_t dy) const {
        const int32_t li = dx + 1;
        const int32_t lj = dy + 1;
        return {
            neighborhoodCornerElevations[static_cast<size_t>(lj * kNeighborhoodLatticeSize + li)],
            neighborhoodCornerElevations[static_cast<size_t>(lj * kNeighborhoodLatticeSize + li + 1)],
            neighborhoodCornerElevations[static_cast<size_t>((lj + 1) * kNeighborhoodLatticeSize + li)],
            neighborhoodCornerElevations[static_cast<size_t>((lj + 1) * kNeighborhoodLatticeSize + li + 1)],
        };
    }

    // The frame riverSegments and pondBlobs are in: meters from this chunk's
    // south-west corner on hydrologyGrid. A world sampler on a sheet that wraps
    // gathers them in the asking chunk's frame, where two chunks that gather one
    // river hold it to the bit (worldgen/sampling/GatherFrame.h). On the
    // landing-laid sheet, and in a result built by hand, it is chunk (0, 0)'s:
    // the sheet's own meters.
    ChunkCoordinate hydrologyChunk{Sheet::Main, 0, 0};
    WorldGrid       hydrologyGrid = WorldGrid::landingLaid();

    // A place in meters from hydrologyChunk's corner, its chunk counted the short
    // way round on a sheet that wraps: whole chunks, then the meters inside.
    [[nodiscard]] glm::dvec2 hydrologyMeters(const ChunkPlace& place) const {
        const int64_t columnsAround = hydrologyGrid.columnsAround();
        int64_t       columnSteps = static_cast<int64_t>(place.chunk.column()) - hydrologyChunk.column();
        if (columnsAround != 0) {
            columnSteps = ((columnSteps % columnsAround) + columnsAround) % columnsAround;
            if (2 * columnSteps > columnsAround) {
                columnSteps -= columnsAround;
            }
        }
        const int64_t rowSteps = static_cast<int64_t>(place.chunk.row()) - hydrologyChunk.row();
        return {
            static_cast<double>(columnSteps * kChunkSize) + place.eastMeters,
            static_cast<double>(rowSteps * kChunkSize) + place.northMeters
        };
    }

    // River channel segments whose footprint touches this chunk grown by
    // kRiverGatherMarginM, synthesized from the coarse 3D drainage graph by
    // RiverNetwork2D, in hydrologyChunk's frame. Empty for the vast majority of
    // chunks. The terrain-polygon builder reads them all, moved into its chunk's
    // frame (riverSegmentsIn); the tile raster reads the few near the chunk
    // (rasterHydrology) through riverHalfWidthAt().
    std::vector<worldgen::RiverNetwork2D::Segment> riverSegments;

    // The segments moved by whole chunks into `chunk`'s frame.
    [[nodiscard]] std::vector<worldgen::RiverNetwork2D::Segment> riverSegmentsIn(ChunkCoordinate chunk) const {
        const glm::dvec2 shift = hydrologyMeters({chunk});
        std::vector<worldgen::RiverNetwork2D::Segment> out = riverSegments;
        for (worldgen::RiverNetwork2D::Segment& segment : out) {
            segment.x0 -= shift.x;
            segment.y0 -= shift.y;
            segment.x1 -= shift.x;
            segment.y1 -= shift.y;
        }
        return out;
    }

    // Channel half-width (meters) covering (worldXMeters, worldYMeters), meters in
    // hydrologyChunk's frame (hydrologyMeters), or 0 if
    // the point is outside every gathered channel, at the channel's true width:
    // the tile raster is data (prefilter, tile-granular queries, D1), not what
    // draws the river, so a sub-tile stream may cover few or no tile centers.
    // The widest covering channel wins (so confluences read as the larger river).
    // Linear scan with a cheap AABB reject before the distance/sqrt, so the many
    // short feeder segments stay affordable per tile.
    [[nodiscard]] float riverHalfWidthAt(double worldXMeters, double worldYMeters) const {
        float best = 0.0f;
        for (const auto& s : riverSegments) {
            const float hw0 = s.halfWidth0;
            const float hw1 = s.halfWidth1;
            const float hwMax = std::max(hw0, hw1);
            if (worldXMeters < std::min(s.x0, s.x1) - hwMax ||
                worldXMeters > std::max(s.x0, s.x1) + hwMax ||
                worldYMeters < std::min(s.y0, s.y1) - hwMax ||
                worldYMeters > std::max(s.y0, s.y1) + hwMax) {
                continue;
            }
            const double dx = s.x1 - s.x0;
            const double dy = s.y1 - s.y0;
            const double len2 = dx * dx + dy * dy;
            double t = 0.0;
            if (len2 > 0.0) {
                t = ((worldXMeters - s.x0) * dx + (worldYMeters - s.y0) * dy) / len2;
                t = t < 0.0 ? 0.0 : (t > 1.0 ? 1.0 : t);
            }
            const double cx = s.x0 + dx * t;
            const double cy = s.y0 + dy * t;
            const double ex = worldXMeters - cx;
            const double ey = worldYMeters - cy;
            const float halfWidth =
                static_cast<float>(static_cast<double>(hw0) +
                                   (static_cast<double>(hw1) - static_cast<double>(hw0)) * t);
            if (ex * ex + ey * ey <= static_cast<double>(halfWidth) * static_cast<double>(halfWidth) &&
                halfWidth > best) {
                best = halfWidth;
            }
        }
        return best;
    }

    // Sparse standing-water ponds whose footprint touches this chunk, from
    // PondNetwork2D, in hydrologyChunk's frame. Empty for most chunks. Consumed
    // per tile by pondDepthAt().
    std::vector<worldgen::PondNetwork2D::Pond> pondBlobs;

    // The ponds moved by whole chunks into `chunk`'s frame.
    [[nodiscard]] std::vector<worldgen::PondNetwork2D::Pond> pondBlobsIn(ChunkCoordinate chunk) const {
        const glm::dvec2 shift = hydrologyMeters({chunk});
        std::vector<worldgen::PondNetwork2D::Pond> out = pondBlobs;
        for (worldgen::PondNetwork2D::Pond& pond : out) {
            pond.cx -= shift.x;
            pond.cy -= shift.y;
        }
        return out;
    }

    // Cosmetic water-depth byte at (worldXMeters, worldYMeters), meters in
    // hydrologyChunk's frame, if inside a pond, else 0 (deepest covering pond wins). Each Pond::sampleDepth AABB-rejects
    // before any trig, so the handful of ponds stays affordable per tile.
    [[nodiscard]] uint8_t pondDepthAt(double worldXMeters, double worldYMeters) const {
        uint8_t best = 0;
        for (const auto& p : pondBlobs) {
            best = std::max(best, worldgen::PondNetwork2D::sampleDepth(p, worldXMeters, worldYMeters));
        }
        return best;
    }

    // A hydrology-only result (corner fields left default) carrying just the river
    // segments whose rasterized footprint can touch a tile of `coord`'s square
    // grown by kApronTiles, for the tile raster (Chunk::generate, ApronField) to
    // read via riverHalfWidthAt/pondDepthAt. riverHalfWidthAt scans every segment
    // per tile, and the gather runs hundreds of meters past what the raster reads.
    // Ponds are few and kept whole.
    [[nodiscard]] ChunkSampleResult rasterHydrology(ChunkCoordinate coord) const {
        ChunkSampleResult out;
        out.hydrologyChunk = hydrologyChunk;
        out.hydrologyGrid = hydrologyGrid;
        out.pondBlobs = pondBlobs;
        const double     reach = static_cast<double>(kApronTiles) + 1.0;
        const glm::dvec2 corner = hydrologyMeters({coord});
        const double     minX  = corner.x - reach;
        const double     minY  = corner.y - reach;
        const double maxX  = minX + static_cast<double>(kChunkSize) + 2.0 * reach;
        const double maxY  = minY + static_cast<double>(kChunkSize) + 2.0 * reach;
        for (const auto& s : riverSegments) {
            const double pad = static_cast<double>(std::max(s.halfWidth0, s.halfWidth1));
            if (std::max(s.x0, s.x1) + pad >= minX && std::min(s.x0, s.x1) - pad <= maxX &&
                std::max(s.y0, s.y1) + pad >= minY && std::min(s.y0, s.y1) - pad <= maxY) {
                out.riverSegments.push_back(s);
            }
        }
        return out;
    }
};

// Fill `result`'s neighborhood corner lattice (kNeighborhoodLatticeSize^2 shared
// corners of the chunk's 3x3 neighborhood) by calling the given per-place
// biome/elevation functions at each lattice point. Both MockWorldSampler and
// GeneratedWorldSampler have their own private per-position sampling methods, so
// this stays a template over callables rather than an IWorldSampler method; it is
// the one place the lattice-index-to-place math is spelled out (D14: one path
// for every sampler).
template <typename BiomeAtFn, typename ElevAtFn>
void fillNeighborhoodCorners(ChunkSampleResult& result, ChunkCoordinate coord, BiomeAtFn&& biomeAt, ElevAtFn&& elevAt) {
    for (int32_t lj = 0; lj < kNeighborhoodLatticeSize; ++lj) {
        for (int32_t li = 0; li < kNeighborhoodLatticeSize; ++li) {
            const auto       size = static_cast<double>(kChunkSize);
            const ChunkPlace pos{coord, static_cast<double>(li - 1) * size, static_cast<double>(lj - 1) * size};
            const size_t idx = static_cast<size_t>(lj * kNeighborhoodLatticeSize + li);
            result.neighborhoodCornerBiomes[idx] = biomeAt(pos);
            result.neighborhoodCornerElevations[idx] = elevAt(pos);
        }
    }
}

// Build a ChunkSampleResult whose own corners and full 3x3 neighborhood are all
// the same biome/elevation. For callers that hand-build sample data without a
// real IWorldSampler (tests): without this, the neighborhood corner lattice would
// stay default-constructed (empty BiomeWeights), which is a safe-but-meaningless
// fallback for anything built from it, such as an ApronField's apron tiles.
[[nodiscard]] inline ChunkSampleResult makeUniformChunkSampleResult(const BiomeWeights& biome, float elevationMeters) {
    ChunkSampleResult result;
    result.cornerBiomes.fill(biome);
    result.cornerElevations.fill(elevationMeters);
    result.neighborhoodCornerBiomes.fill(biome);
    result.neighborhoodCornerElevations.fill(elevationMeters);
    return result;
}

} // namespace world
