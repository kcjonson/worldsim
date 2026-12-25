#pragma once

// How a pick on the globe becomes the point on a sheet the crew lands on. What makes a good place to start a colony is in
// globe/LandingRules.h. docs/technical/landing-sites.md is the contract.

#include "worldgen/data/LatLon.h"
#include "worldgen/globe/LandingRules.h"
#include "worldgen/grid/SphereGrid.h" // TileId
#include "worldgen/sampling/SheetMapping.h"
#include "worldgen/sampling/SpawnSite.h"

#include <memory>
#include <vector>

namespace worldgen {

struct GeneratedWorld;

// No landing anchor lies in the last rows of 512 m before a join line (docs/technical/world-coordinates.md 2.4),
// so nothing the landing loads reaches past it: the drop, at most kSpawnSearchRadiusMeters from the anchor, the
// camera's load round it, and the colonists' holds. world::ChunkManager checks those against this margin.
inline constexpr int kJoinLineMarginRows = 2;

struct LandingSite {
    LatLon            origin;             // the landing point, which the drop is measured from
    TileId            tile{kInvalidTile}; // tile containing origin: what the pane describes
    FreshWaterFeature feature{FreshWaterFeature::None};
    SpawnSite         spawn;              // the drop, sheet metres from origin
    TileAssessment    assessment;
    // The pick lies within kJoinLineMarginRows of a join line, or past it: no crew lands there. The origin is the
    // pick, with no feature and no drop.
    bool refused{};

    [[nodiscard]] bool recommended() const { return feature != FreshWaterFeature::None && assessment.meetsBar(); }
};

// Every pick, a marker or a free click, becomes a landing here, on `sheet`, the sheet the crew lands on. The
// picked tile and its neighbours are the area a pick names; the
// origin moves to the first anchor in it whose spawn search finds a river or a lake and a clear drop, dry
// land kLandingWaterDistanceMeters from the nearest water of any kind (the picked land river tile's centre,
// then a lake anchor toward each lake neighbour, then each land river neighbour's centre), else stays at the
// pick. A pick within kJoinLineMarginRows of a join line is refused, and an anchor there is passed over.
// Idempotent: resolving a landing's origin returns the same landing.
[[nodiscard]] LandingSite resolveLandingSite(const std::shared_ptr<const GeneratedWorld>& world,
                                             const BiomeProvisionTable& provisions, const SheetMapping& sheet,
                                             LatLon pick);

// Up to maximumSites good places to start a colony, best first, each one a resolved landing that is
// recommended() and lies on the tile it was found on: river tiles and tiles beside a lake that meet the
// bar on their own data within kMaximumSuggestedLatitudeDegrees of the equator, ranked (preferred biome,
// river before lake, higher habitabilityScore, lowest TileId), kept per (coarse bin, kind, biome) slot, and
// taken in rounds that keep sites kMinimumSiteSeparationDegrees apart and vary their biomes and kinds.
// The same world always gives the same list. A stop requested during the tile scan returns nothing; one
// requested during selection returns the sites taken so far. Each landing is resolved on `sheet`, as
// resolveLandingSite resolves one.
[[nodiscard]] std::vector<LandingSite> findSuggestedLandingSites(const std::shared_ptr<const GeneratedWorld>& world,
                                                                 const BiomeProvisionTable& provisions,
                                                                 const SheetMapping& sheet,
                                                                 const SuggestedSiteQuery& query);

} // namespace worldgen
