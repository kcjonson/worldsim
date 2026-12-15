#pragma once

// ChunkSampleResult - Biome data sampled from the 3D world for a chunk.
// Used temporarily during Chunk::generate(); tile data is stored in a flat array.
// A tile's biome is picked from the corner samples (TileBiomes.h).

#include "world/Biome.h"
#include "world/BiomeWeights.h"
#include "world/chunk/ChunkCoordinate.h"

#include <worldgen/sampling/PondNetwork2D.h>
#include <worldgen/sampling/RiverNetwork2D.h>

#include <glm/vec2.hpp>

#include <algorithm>
#include <array>
#include <cstdint>
#include <vector>

namespace world {

// Corner lattice of the chunk's 3x3 neighborhood: the 4x4 grid of corner points
// shared by this chunk and its 8 neighbors (each unit cell is one chunk width).
// Lattice index (li, lj), li/lj in [0, kNeighborhoodLatticeSize), sits at
// chunk-corner-grid position (coord.x - 1 + li, coord.y - 1 + lj). A neighbor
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

// Meters east and north of the landing: the landing-laid sheet's chunk (0, 0) is at the landing, and
// the planet's samplers, rivers, and ponds are laid out from it until the game moves to the planet's
// sheet (docs/technical/world-coordinates.md section 13).
[[nodiscard]] inline glm::dvec2 landingMeters(const ChunkPlace& place) {
    const auto size = static_cast<double>(kChunkSize);
    return {static_cast<double>(place.chunk.x) * size + place.eastMeters, static_cast<double>(place.chunk.y) * size + place.northMeters};
}

// A chunk's four corners in ChunkCorner's order: its south-west corner, then one chunk east, one
// chunk north, and both.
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

    // The 4 corners (NW, NE, SW, SE, matching ChunkCorner's order) of the neighbor
    // chunk at offset (dx, dy) from this one, dx/dy in [-1, 1], as that neighbor's
    // own ChunkCoordinate::corner() samples would read.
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

    // River channel segments (2D world meters) whose footprint touches this
    // chunk grown by kRiverGatherMarginM, synthesized from the coarse 3D drainage
    // graph by RiverNetwork2D. Empty for the vast majority of chunks. The
    // terrain-polygon builder reads them all; the tile raster reads the few near
    // the chunk (rasterHydrology) through riverHalfWidthAt().
    std::vector<worldgen::RiverNetwork2D::Segment> riverSegments;

    // Channel half-width (meters) covering (worldXMeters, worldYMeters), or 0 if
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
    // PondNetwork2D. Empty for most chunks. Consumed per tile by pondDepthAt().
    std::vector<worldgen::PondNetwork2D::Pond> pondBlobs;

    // Cosmetic water-depth byte at (worldXMeters, worldYMeters) if inside a pond,
    // else 0 (deepest covering pond wins). Each Pond::sampleDepth AABB-rejects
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
        out.pondBlobs = pondBlobs;
        const double reach = static_cast<double>(kApronTiles) + 1.0;
        const double minX  = static_cast<double>(coord.x) * static_cast<double>(kChunkSize) - reach;
        const double minY  = static_cast<double>(coord.y) * static_cast<double>(kChunkSize) - reach;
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
