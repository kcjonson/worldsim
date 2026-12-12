#include "worldgen/data/PlanetParams.h"

#include "worldgen/data/GeneratedWorld.h"

#include <gtest/gtest.h>

#include <bit>
#include <cmath>
#include <cstdint>
#include <limits>
#include <optional>

namespace worldgen {

TEST(PlanetParams, PresetEarthLike) {
    PlanetParams p = PlanetParams::preset(Preset::EarthLike);
    EXPECT_NEAR(p.starMass, 1.0, 0.01);
    EXPECT_NEAR(p.waterAmount, 0.70, 0.01);
    EXPECT_NEAR(p.planetRadius, 1.0, 0.01);
    EXPECT_EQ(p.tectonicPlateCount, 12);
}

TEST(PlanetParams, PresetDesertWorld) {
    PlanetParams p = PlanetParams::preset(Preset::DesertWorld);
    EXPECT_LT(p.waterAmount, 0.20);
    EXPECT_GT(p.semiMajorAxis, 1.0);
}

TEST(PlanetParams, PresetOceanWorld) {
    PlanetParams p = PlanetParams::preset(Preset::OceanWorld);
    EXPECT_GT(p.waterAmount, 0.85);
    EXPECT_EQ(p.tectonicPlateCount, 30);
}

TEST(PlanetParams, PresetFrozenWorld) {
    PlanetParams p = PlanetParams::preset(Preset::FrozenWorld);
    EXPECT_LT(p.starMass, 0.5);
    EXPECT_GT(p.semiMajorAxis, 1.0);
}

TEST(PlanetParams, PresetVolcanicWorld) {
    PlanetParams p = PlanetParams::preset(Preset::VolcanicWorld);
    EXPECT_LT(p.planetAge, 1e9);
    EXPECT_EQ(p.tectonicPlateCount, 20);
}

TEST(PlanetParams, PresetAncientGarden) {
    PlanetParams p = PlanetParams::preset(Preset::AncientGarden);
    EXPECT_GT(p.planetAge, 7e9);
    EXPECT_NEAR(p.eccentricity, 0.0, 1e-9);
    EXPECT_EQ(p.tectonicPlateCount, 6);
}

TEST(PlanetParams, EveryPresetValidates) {
    for (Preset preset : {Preset::EarthLike, Preset::DesertWorld, Preset::OceanWorld,
                          Preset::FrozenWorld, Preset::VolcanicWorld, Preset::AncientGarden}) {
        const PlanetParams params = PlanetParams::preset(preset);
        EXPECT_EQ(params.validate(), std::nullopt) << params.validate().value_or("");
        EXPECT_EQ(params.axialTilt, 23.4);
    }
}

TEST(PlanetParams, ValidateAxialTiltRange) {
    PlanetParams params;
    for (double tilt : {0.0, 90.0, 180.0}) {
        params.axialTilt = tilt;
        EXPECT_EQ(params.validate(), std::nullopt) << "tilt " << tilt;
    }
    for (double tilt : {-1.0, 180.1, std::numeric_limits<double>::quiet_NaN()}) {
        params.axialTilt = tilt;
        EXPECT_NE(params.validate(), std::nullopt) << "tilt " << tilt;
    }
}

TEST(PlanetParams, ValidateClosestApproachClearsTheStar) {
    // The Sun's radius is 0.00465 AU: a 0.01 AU orbit clears it on a circle and
    // dips inside it at eccentricity 0.6.
    PlanetParams params;
    params.semiMajorAxis = 0.01;
    params.eccentricity  = 0.0;
    EXPECT_EQ(params.validate(), std::nullopt);
    params.eccentricity = 0.6;
    EXPECT_NE(params.validate(), std::nullopt);

    params.eccentricity  = 0.0;
    params.semiMajorAxis = 0.004;
    EXPECT_NE(params.validate(), std::nullopt);
}

// A fixed seed gives fixed bits; a change to the draw would move every
// existing planet's seasons, so these are pinned.
TEST(OrbitalAlignment, DrawIsBitIdentical) {
    const OrbitalAlignment alignment = drawOrbitalAlignment(424242);
    EXPECT_EQ(std::bit_cast<uint64_t>(alignment.seasonAngleAtPerihelionDegrees), 0x40710d32a43de5ebULL) // 272.82486366442635
        << std::hexfloat << alignment.seasonAngleAtPerihelionDegrees;
    EXPECT_EQ(std::bit_cast<uint64_t>(alignment.noonLongitudeAtPerihelionDegrees), 0x403b3c197371a22eULL) // 27.234763350718076
        << std::hexfloat << alignment.noonLongitudeAtPerihelionDegrees;
    EXPECT_GE(alignment.seasonAngleAtPerihelionDegrees, 0.0);
    EXPECT_LT(alignment.seasonAngleAtPerihelionDegrees, 360.0);
    EXPECT_GE(alignment.noonLongitudeAtPerihelionDegrees, 0.0);
    EXPECT_LT(alignment.noonLongitudeAtPerihelionDegrees, 360.0);
}

TEST(DerivedPlanetValues, EarthLikeSolarConstant) {
    PlanetParams p = PlanetParams::preset(Preset::EarthLike);
    DerivedPlanetValues d = derive(p);
    // Earth's solar constant ~1361 W/m^2; allow 10% tolerance
    EXPECT_NEAR(d.solarConstant, 1361.0, 136.0)
        << "Earth-like solar constant should be ~1361 W/m^2";
}

TEST(DerivedPlanetValues, EarthLikeEquilibriumTemp) {
    PlanetParams p = PlanetParams::preset(Preset::EarthLike);
    DerivedPlanetValues d = derive(p);
    // Earth's equilibrium temperature ~255 K; allow 10%
    EXPECT_NEAR(d.equilibriumTemperatureK, 255.0, 25.0)
        << "Earth-like eq temp should be ~255 K";
}

TEST(DerivedPlanetValues, GravitySanity) {
    PlanetParams p = PlanetParams::preset(Preset::EarthLike);
    DerivedPlanetValues d = derive(p);
    EXPECT_NEAR(d.gravity, 9.81, 0.1);
}

TEST(DerivedPlanetValues, PlanetRadiusMeters) {
    PlanetParams p = PlanetParams::preset(Preset::EarthLike);
    DerivedPlanetValues d = derive(p);
    EXPECT_NEAR(d.planetRadiusMeters, 6.371e6, 1000.0);
}

} // namespace worldgen
