#pragma once

// RiverNetwork2D - synthesizes 2D river geometry at gameplay scale from the
// coarse 3D drainage graph. Worldgen stores only water *amount* (flowAccum) and
// drainage *direction* (downhill) per spherical tile, several km across; the
// actual channel is a deterministic function of that coarse data plus world
// position, computed here at chunk load (no fine geometry stored). See the
// chunk-time model in the 2026-06-15 water-availability dev-log entry.
//
// Each river tile drains one step to neighbors()[downhill]; projecting that
// tile-center chain through the sheet mapping gives a coarse
// polyline (~km between vertices). We meander it deterministically at sub-tile
// scale and size each point by accumulated flow (hydraulic geometry, w ~ sqrt Q).
// The result is a set of 2D channel segments the chunk layer rasterizes to water.
//
// Unit contract matches PlanetSampler: 2D positions are meters (+x east, +y
// north) from a gather's frame (GatherFrame.h), the sheet's zero unless the
// caller names one; widths are meters. On a sheet that wraps, each segment is
// worked out relative to its upstream tile and moved into the frame by whole
// metres, so every frame that gathers it holds the same points to the bit.

#include "worldgen/data/GeneratedWorld.h"
#include "worldgen/sampling/GatherFrame.h"
#include "worldgen/sampling/SheetMapping.h"

#include <cstdint>
#include <memory>
#include <vector>

namespace worldgen {

class RiverNetwork2D {
  public:
    // A flattened channel segment in 2D world meters. Half-width varies linearly
    // from end 0 to end 1. Orientation is a contract every emitter honors: (x0,y0)
    // is always the upstream end, (x1,y1) the downstream end, so a chain of
    // segments joined end-to-end has one consistent flow direction. Trunk segments
    // run source tile -> its downstream tile; feeders run spring -> the confluence
    // with their parent channel. s0/s1 are arc coordinates (meters) at each end,
    // increasing downstream: the along-axis parameter within the coarse tile-pair
    // segment for trunk pieces, distance along the feeder for feeders. They reset
    // at every coarse tile joint and feeder junction; consumers that texture along
    // the river take those steps (km apart) as given.
    struct Segment {
        double x0{}, y0{}, x1{}, y1{};
        float  halfWidth0{}, halfWidth1{};
        double s0{}, s1{};
    };

    // Upper bound on any emitted half-width, meters: the clamped hydraulic width
    // at the widest riffle-plus-pool multiplier. Consumers that size a reach by
    // channel width (the terrain-polygon gather) budget against it.
    static constexpr double kMaxHalfWidthMeters = 103.5;

    struct PointSample {
        bool  isRiver{false};
        float widthMeters{0.0f};
    };

    // Requires Elevation, Flags, FlowAccum, and Downhill valid in world.validFields.
    RiverNetwork2D(std::shared_ptr<const GeneratedWorld> world, SheetMapping sheetMapping);

    // The landing-laid sheet, until the main sheet replaces it.
    RiverNetwork2D(std::shared_ptr<const GeneratedWorld> world,
                   double landingLatDeg, double landingLonDeg);

    // Append every channel sub-segment whose footprint may intersect the
    // axis-aligned box [minX,maxX] x [minY,maxY], meters from `frame`, with its
    // points in the same frame. Deterministic and self-contained: no global
    // index, no mutable state.
    void gatherSegments(double minX, double minY, double maxX, double maxY,
                        std::vector<Segment>& out, GatherFrame frame = {}) const;

    // Point query: is (x,y) inside a river channel, and how wide is it there.
    [[nodiscard]] PointSample sampleAt(double xMeters, double yMeters) const;

    // Channel width (meters) for a tile's accumulated flow. Hydraulic geometry:
    // width scales with sqrt of discharge, clamped to a realistic band. Public
    // so tests and tuning can assert the curve.
    [[nodiscard]] static float channelWidthMeters(float flowAccum);

  private:
    [[nodiscard]] WorldPos2d projectTile(TileId t) const;
    [[nodiscard]] TileId     downstreamTile(TileId t) const;
    [[nodiscard]] bool       isOceanTile(TileId t) const;
    [[nodiscard]] bool       isRiverTile(TileId t) const;
    // A river tile with no upstream river neighbor: the source, where the river
    // should read as a convergence of trickle springs rather than an abrupt start.
    [[nodiscard]] bool       isHeadwaterRiverTile(TileId t) const;

    // Collect river tiles whose downstream segment may reach the box (sheet
    // meters), by a small bounded flood fill over the grid from the box-center tile.
    void collectRiverTiles(double minX, double minY, double maxX, double maxY,
                           std::vector<TileId>& out) const;

    // Emit the meandered, flow-sized sub-segments for the segment tile->downstream,
    // culled to those whose footprint intersects the (grown) query box, box and
    // points in meters from `frame`.
    void emitSegment(TileId tile, double minX, double minY, double maxX, double maxY,
                     GatherFrame frame, std::vector<Segment>& out) const;

    std::shared_ptr<const GeneratedWorld> world;
    SheetMapping mapping;
    float seaLevelMeters{};
};

} // namespace worldgen
