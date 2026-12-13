// ClimateField tests — the shared distance-to-ocean BFS used by AtmosphereStage
// (continentality) and PrecipitationStage (sweep order).

#include "worldgen/stages/ClimateField.h"

#include "worldgen/data/GeneratedWorld.h"
#include "worldgen/grid/SphereGrid.h"

#include <gtest/gtest.h>

#include <array>
#include <cmath>
#include <limits>
#include <vector>

namespace worldgen {

namespace {

constexpr uint32_t kN = 24;

} // namespace

TEST(ClimateField, OceanTilesAreZeroDistance) {
    SphereGrid grid(kN);
    const uint32_t N = grid.tileCount();
    // Western hemisphere ocean, eastern hemisphere land.
    std::vector<float> elev(N, 0.0f);
    for (TileId t = 0; t < N; ++t) {
        double lat{}, lon{};
        grid.latLonOf(t, lat, lon);
        elev[t] = lon < 0.0 ? -1000.0f : 500.0f;
    }
    const std::vector<float> dist = computeDistanceToOcean(grid, elev, 0.0f);

    ASSERT_EQ(dist.size(), N);
    for (TileId t = 0; t < N; ++t) {
        if (elev[t] < 0.0f) {
            EXPECT_EQ(dist[t], 0.0f) << "ocean tile " << t << " must be distance 0";
        } else {
            EXPECT_GT(dist[t], 0.0f) << "land tile " << t << " must be > 0";
        }
    }
}

TEST(ClimateField, MonotonicNeighborStep) {
    // BFS property: every land tile is at most one hop more than its nearest
    // neighbor, and at least one neighbor is exactly one hop closer (it lies on a
    // shortest path back to the sea).
    SphereGrid grid(kN);
    const uint32_t N = grid.tileCount();
    std::vector<float> elev(N, 500.0f);
    for (TileId t = 0; t < N; ++t) {
        double lat{}, lon{};
        grid.latLonOf(t, lat, lon);
        if (lon < -90.0) elev[t] = -1000.0f; // a single ocean basin
    }
    const std::vector<float> dist = computeDistanceToOcean(grid, elev, 0.0f);

    std::array<TileId, 6> nbs{};
    for (TileId t = 0; t < N; ++t) {
        if (dist[t] <= 0.0f) continue;
        const uint32_t cnt = grid.neighbors(t, nbs);
        float minNb = 1e30f;
        for (uint32_t k = 0; k < cnt; ++k) minNb = std::min(minNb, dist[nbs[k]]);
        EXPECT_NEAR(dist[t], minNb + 1.0f, 1e-4f)
            << "tile " << t << " dist " << dist[t] << " minNb " << minNb;
    }
}

TEST(ClimateField, AllLandDegenerateIsZero) {
    // No ocean -> every distance is 0 (a no-op for the continentality terms).
    SphereGrid grid(kN);
    const uint32_t N = grid.tileCount();
    std::vector<float> elev(N, 800.0f);
    const std::vector<float> dist = computeDistanceToOcean(grid, elev, 0.0f);
    for (TileId t = 0; t < N; ++t) EXPECT_EQ(dist[t], 0.0f);
}

TEST(ClimateField, DeterministicRegardlessOfThreads) {
    // The BFS is serial and seed-ordered, so it is trivially thread-independent;
    // this guards against an accidental reordering by re-running and comparing.
    SphereGrid grid(kN);
    const uint32_t N = grid.tileCount();
    std::vector<float> elev(N, 300.0f);
    for (TileId t = 0; t < N; ++t) {
        double lat{}, lon{};
        grid.latLonOf(t, lat, lon);
        if (lat < -20.0) elev[t] = -500.0f;
    }
    const std::vector<float> a = computeDistanceToOcean(grid, elev, 0.0f);
    const std::vector<float> b = computeDistanceToOcean(grid, elev, 0.0f);
    EXPECT_EQ(a, b);
}

// The circulation turns with the spin the tides left, not the starting spin: the
// default planet starts at 0.946165 days and is braked to about 0.997.
TEST(ClimateField, CirculationReadsTheActualSiderealDay) {
    GeneratedWorld world;
    setPlanet(world, PlanetParams{});
    const double days = circulationRotationDays(world.orbit);
    // The default spin is braked to Earth's sidereal day, 23.934 h.
    EXPECT_NEAR(days, 23.934 / 24.0, 1e-4);
    EXPECT_NE(days, world.params.rotationRate);
}

TEST(ClimateField, CirculationRotationClampBoundaries) {
    PlanetOrbit orbit;
    orbit.siderealDaySeconds = 100.0 * kSecondsPerEarthDay;
    EXPECT_EQ(circulationRotationDays(orbit), 100.0);
    orbit.siderealDaySeconds = 100.0 * 86400.0 - 1.0;
    EXPECT_LT(circulationRotationDays(orbit), 100.0);
    EXPECT_GT(circulationRotationDays(orbit), 99.9999);
    orbit.siderealDaySeconds = 3600.0;
    EXPECT_DOUBLE_EQ(circulationRotationDays(orbit), 1.0 / 24.0);
}

TEST(ClimateField, NoSpinClampsToTheSlowestModelledRotation) {
    PlanetOrbit orbit;
    orbit.siderealDaySeconds = std::numeric_limits<double>::infinity();
    EXPECT_EQ(circulationRotationDays(orbit), kSlowestModelledRotationDays);
    orbit.siderealDaySeconds = 250.0 * kSecondsPerEarthDay;
    EXPECT_EQ(circulationRotationDays(orbit), kSlowestModelledRotationDays);
}

TEST(ClimateField, ANonPositiveSiderealDayFailsGeneration) {
    for (const double siderealDaySeconds : {0.0, -1.0, std::numeric_limits<double>::quiet_NaN(),
                                            -std::numeric_limits<double>::infinity()}) {
        PlanetOrbit orbit;
        orbit.siderealDaySeconds = siderealDaySeconds;
        EXPECT_THROW(circulationRotationDays(orbit), GenerationError) << siderealDaySeconds;
    }
}

} // namespace worldgen
