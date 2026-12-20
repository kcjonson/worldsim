#pragma once

// The main sheet a synthetic test world is laid on, as WorldGrid::planet lays a planet's (docs/technical/
// world-coordinates.md 2.1): 256-chunk column groups, life size at 45 degrees. Latitude 0, longitude 0 is the sheet's
// zero, so a test that lands there reads places in metres from it.

#include "worldgen/data/GeneratedWorld.h"
#include "worldgen/sampling/ChunkSize.h"
#include "worldgen/sampling/SheetMapping.h"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace worldgen::test_support {

inline double mainSheetWidthMeters(double planetRadiusMeters) {
    constexpr double kColumnMultiple = 256.0;
    const double chunkMeters = kChunkMeters;
    const double groups = std::max(
        1.0, std::round(2.0 * std::numbers::pi * planetRadiusMeters * std::numbers::sqrt2 / 2.0 / (chunkMeters * kColumnMultiple)));
    return groups * kColumnMultiple * chunkMeters;
}

inline SheetMapping mainSheetOf(double planetRadiusMeters) {
    return SheetMapping::mainSheet(planetRadiusMeters, mainSheetWidthMeters(planetRadiusMeters));
}

inline SheetMapping mainSheetOf(const GeneratedWorld& world) {
    return mainSheetOf(world.derived.planetRadiusMeters);
}

// A place's sheet metres with x taken the short way round from the seam, so places just west of longitude 0 read
// negative.
inline WorldPos2d sheetPos(const SheetMapping& sheet, LatLon place) {
    WorldPos2d at = sheet.toSheet(place);
    if (at.x > sheet.widthMeters() / 2.0) {
        at.x -= sheet.widthMeters();
    }
    return at;
}

} // namespace worldgen::test_support
