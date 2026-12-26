#include "worldgen/io/PlanetIO.h"

#include <utils/WorldHash.h>

#include <gtest/gtest.h>
#include <test-support/TempFolder.h>

#include <algorithm>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <limits>
#include <memory>
#include <numeric>
#include <stop_token>
#include <vector>

namespace worldgen {
namespace {

constexpr uint32_t kTestSubdivision = 8;
// Goldberg grid: 10*n*n owned vertices + 2 poles.
constexpr uint32_t kTestTileCount = 10u * kTestSubdivision * kTestSubdivision + 2u; // 642

GeneratedWorld makeTestWorld() {
	GeneratedWorld world;

	world.params.starMass = 1.25;
	world.params.starRadius = 1.1;
	world.params.starTemperature = 6100.0;
	world.params.starAge = 3.2e9;
	world.params.planetRadius = 0.9;
	world.params.planetMass = 0.8;
	world.params.rotationRate = 1.5;
	world.params.axialTilt = 97.8;
	world.params.tectonicPlateCount = 7;
	world.params.waterAmount = 0.55;
	world.params.atmosphereStrength = 1.2;
	world.params.planetAge = 2.7e9;
	world.params.semiMajorAxis = 1.3;
	world.params.eccentricity = 0.04;
	world.params.seed = 0xDEADBEEFCAFEF00DULL;
	world.params.gridSubdivision = kTestSubdivision;

	setPlanet(world, world.params);
	world.grid = std::make_shared<const SphereGrid>(kTestSubdivision);
	world.seaLevelMeters = -123.5f;

	world.data.allocate(kTestTileCount);
	for (uint32_t i = 0; i < kTestTileCount; ++i) {
		world.data.elevation[i] = static_cast<float>(i) * 0.5f - 100.0f;
		world.data.temperatureMean[i] = static_cast<int16_t>(static_cast<int>(i % 600) - 300);
		world.data.precipitation[i] = static_cast<uint16_t>((i * 7) % 3000);
		world.data.biome[i] = static_cast<uint8_t>(i % static_cast<uint32_t>(Biome::Count));
		world.data.flags[i] = static_cast<uint8_t>(i % 256);
		world.data.crustAge[i] = static_cast<uint16_t>((i * 13) % 220);
		world.data.orogenyAge[i] = (i % 10 == 0) ? uint16_t{65535} : static_cast<uint16_t>((i * 17) % 500);
	}
	world.validFields = static_cast<uint32_t>(WorldField::Elevation) |
		static_cast<uint32_t>(WorldField::TemperatureMean) |
		static_cast<uint32_t>(WorldField::Precipitation) |
		static_cast<uint32_t>(WorldField::Biome) |
		static_cast<uint32_t>(WorldField::Flags) |
		static_cast<uint32_t>(WorldField::CrustAge) |
		static_cast<uint32_t>(WorldField::OrogenyAge);

	world.plates.push_back({{0.0, 0.0, 1.0}, 0.015f, true});
	world.plates.push_back({{0.6, -0.8, 0.0}, -0.007f, false});
	world.plates.push_back({{-0.577, 0.577, 0.577}, 0.021f, true});

	world.summary.landFraction = 0.31f;
	world.summary.meanTemperatureC = 14.2f;
	world.summary.riverTileCount = 42;
	world.summary.habitability = 0.66f;
	for (size_t i = 0; i < world.summary.biomeHistogram.size(); ++i) {
		world.summary.biomeHistogram[i] = static_cast<uint32_t>(i * 3 + 1);
	}

	world.worldHash = computeWorldDataHash(world.validFields, world.data);

	return world;
}

void flipByteAt(const std::filesystem::path& path, std::streamoff offset) {
	std::fstream f(path, std::ios::binary | std::ios::in | std::ios::out);
	ASSERT_TRUE(f.is_open());
	f.seekg(offset);
	char c = 0;
	f.read(&c, 1);
	ASSERT_TRUE(f.good());
	c = static_cast<char>(c ^ 0xFF);
	f.seekp(offset);
	f.write(&c, 1);
	ASSERT_TRUE(f.good());
}

class PlanetIOTest : public ::testing::Test {
  protected:
	test_support::TempFolder temporary{"planet-io"};
	std::filesystem::path	 filePath = temporary.path() / "planet.wspl";
};

TEST_F(PlanetIOTest, RoundtripPreservesAllFields) {
	GeneratedWorld world = makeTestWorld();

	ASSERT_TRUE(savePlanet(world, filePath));
	ASSERT_TRUE(std::filesystem::exists(filePath));
	std::filesystem::path tempPath = filePath;
	tempPath += ".tmp";
	EXPECT_FALSE(std::filesystem::exists(tempPath)) << "temp file left behind";

	auto loaded = loadPlanet(filePath);
	ASSERT_NE(loaded, nullptr);

	const PlanetParams& a = world.params;
	const PlanetParams& b = loaded->params;
	EXPECT_EQ(a.starMass, b.starMass);
	EXPECT_EQ(a.starRadius, b.starRadius);
	EXPECT_EQ(a.starTemperature, b.starTemperature);
	EXPECT_EQ(a.starAge, b.starAge);
	EXPECT_EQ(a.planetRadius, b.planetRadius);
	EXPECT_EQ(a.planetMass, b.planetMass);
	EXPECT_EQ(a.rotationRate, b.rotationRate);
	EXPECT_EQ(a.axialTilt, b.axialTilt);
	EXPECT_EQ(a.tectonicPlateCount, b.tectonicPlateCount);
	EXPECT_EQ(a.waterAmount, b.waterAmount);
	EXPECT_EQ(a.atmosphereStrength, b.atmosphereStrength);
	EXPECT_EQ(a.planetAge, b.planetAge);
	EXPECT_EQ(a.semiMajorAxis, b.semiMajorAxis);
	EXPECT_EQ(a.eccentricity, b.eccentricity);
	EXPECT_EQ(a.seed, b.seed);
	EXPECT_EQ(a.gridSubdivision, b.gridSubdivision);

	EXPECT_EQ(world.seaLevelMeters, loaded->seaLevelMeters);
	EXPECT_EQ(world.orbitalAlignment.seasonAngleAtPerihelionDegrees,
		loaded->orbitalAlignment.seasonAngleAtPerihelionDegrees);
	EXPECT_EQ(world.orbitalAlignment.noonLongitudeAtPerihelionDegrees,
		loaded->orbitalAlignment.noonLongitudeAtPerihelionDegrees);
	EXPECT_EQ(world.validFields, loaded->validFields);
	// The orbit is not stored: the load derives it from the loaded data.
	const PlanetOrbit expectedOrbit = derivePlanetOrbit(loaded->params, derive(loaded->params), loaded->orbitalAlignment);
	EXPECT_EQ(expectedOrbit.orbitalPeriodSeconds, loaded->orbit.orbitalPeriodSeconds);
	EXPECT_EQ(expectedOrbit.siderealDaySeconds, loaded->orbit.siderealDaySeconds);
	EXPECT_GT(loaded->orbit.orbitalPeriodSeconds, 0.0);
	EXPECT_EQ(world.worldHash, loaded->worldHash);

	EXPECT_EQ(world.summary.landFraction, loaded->summary.landFraction);
	EXPECT_EQ(world.summary.meanTemperatureC, loaded->summary.meanTemperatureC);
	EXPECT_EQ(world.summary.riverTileCount, loaded->summary.riverTileCount);
	EXPECT_EQ(world.summary.habitability, loaded->summary.habitability);
	EXPECT_EQ(world.summary.biomeHistogram, loaded->summary.biomeHistogram);

	ASSERT_EQ(world.plates.size(), loaded->plates.size());
	for (size_t i = 0; i < world.plates.size(); ++i) {
		EXPECT_EQ(world.plates[i].eulerPole.x, loaded->plates[i].eulerPole.x);
		EXPECT_EQ(world.plates[i].eulerPole.y, loaded->plates[i].eulerPole.y);
		EXPECT_EQ(world.plates[i].eulerPole.z, loaded->plates[i].eulerPole.z);
		EXPECT_EQ(world.plates[i].angularSpeed, loaded->plates[i].angularSpeed);
		EXPECT_EQ(world.plates[i].isContinental, loaded->plates[i].isContinental);
	}

	// Valid arrays roundtrip exactly; invalid ones come back as fresh
	// allocate() defaults.
	EXPECT_EQ(world.data.elevation, loaded->data.elevation);
	EXPECT_EQ(world.data.temperatureMean, loaded->data.temperatureMean);
	EXPECT_EQ(world.data.precipitation, loaded->data.precipitation);
	EXPECT_EQ(world.data.biome, loaded->data.biome);
	EXPECT_EQ(world.data.flags, loaded->data.flags);
	EXPECT_EQ(world.data.crustAge, loaded->data.crustAge);
	EXPECT_EQ(world.data.orogenyAge, loaded->data.orogenyAge);

	WorldData defaults;
	defaults.allocate(kTestTileCount);
	EXPECT_EQ(defaults.temperatureRange, loaded->data.temperatureRange);
	EXPECT_EQ(defaults.windDir, loaded->data.windDir);
	EXPECT_EQ(defaults.windSpeed, loaded->data.windSpeed);
	EXPECT_EQ(defaults.plateId, loaded->data.plateId);
	EXPECT_EQ(defaults.boundaryType, loaded->data.boundaryType);
	EXPECT_EQ(defaults.boundaryDistance, loaded->data.boundaryDistance);
	EXPECT_EQ(defaults.waterDepth, loaded->data.waterDepth);
	EXPECT_EQ(defaults.flowAccum, loaded->data.flowAccum);
	EXPECT_EQ(defaults.downhill, loaded->data.downhill);
	EXPECT_EQ(defaults.snowCover, loaded->data.snowCover);

	// Derived values recomputed from params, grid rebuilt from subdivision.
	const DerivedPlanetValues expectedDerived = derive(world.params);
	EXPECT_EQ(expectedDerived.planetRadiusMeters, loaded->derived.planetRadiusMeters);
	EXPECT_EQ(expectedDerived.gravity, loaded->derived.gravity);
	EXPECT_EQ(expectedDerived.solarConstant, loaded->derived.solarConstant);
	EXPECT_EQ(expectedDerived.equilibriumTemperatureK, loaded->derived.equilibriumTemperatureK);
	EXPECT_EQ(expectedDerived.lapseRateCPerKm, loaded->derived.lapseRateCPerKm);

	ASSERT_NE(loaded->grid, nullptr);
	EXPECT_EQ(kTestSubdivision, loaded->grid->subdivision());
	EXPECT_EQ(kTestTileCount, loaded->grid->tileCount());
}

// std::filesystem::rename must replace an existing destination on every
// platform (overwriting a cached planet, e.g. regenerating quickstart)
TEST_F(PlanetIOTest, SaveOverwritesExistingFile) {
	GeneratedWorld first = makeTestWorld();
	ASSERT_TRUE(savePlanet(first, filePath));

	GeneratedWorld second = makeTestWorld();
	second.params.seed = first.params.seed + 1;
	for (auto& e : second.data.elevation) {
		e += 100.0f;
	}
	second.worldHash = computeWorldDataHash(second.validFields, second.data);
	ASSERT_TRUE(savePlanet(second, filePath));

	auto loaded = loadPlanet(filePath);
	ASSERT_NE(loaded, nullptr);
	EXPECT_EQ(loaded->params.seed, second.params.seed);
	EXPECT_EQ(loaded->data.elevation, second.data.elevation);
}

TEST_F(PlanetIOTest, LoadNonexistentFileReturnsNull) {
	EXPECT_EQ(loadPlanet(filePath), nullptr);
}

TEST_F(PlanetIOTest, LoadTruncatedFileReturnsNull) {
	GeneratedWorld world = makeTestWorld();
	ASSERT_TRUE(savePlanet(world, filePath));

	const auto fullSize = std::filesystem::file_size(filePath);
	std::filesystem::resize_file(filePath, fullSize / 2);
	EXPECT_EQ(loadPlanet(filePath), nullptr);

	// Truncated mid-magic as well.
	ASSERT_TRUE(savePlanet(world, filePath));
	std::filesystem::resize_file(filePath, 3);
	EXPECT_EQ(loadPlanet(filePath), nullptr);
}

TEST_F(PlanetIOTest, CorruptedArrayByteFailsHashCheck) {
	GeneratedWorld world = makeTestWorld();
	ASSERT_TRUE(savePlanet(world, filePath));

	// The last array written is orogenyAge (642 * 2 = 1284 bytes), so a byte 10
	// from the end lands inside an array region covered by the hash.
	const auto fileSize = std::filesystem::file_size(filePath);
	flipByteAt(filePath, static_cast<std::streamoff>(fileSize) - 10);

	EXPECT_EQ(loadPlanet(filePath), nullptr);
}

TEST_F(PlanetIOTest, ReadReportsProgressToTheWholeFile) {
	ASSERT_TRUE(savePlanet(makeTestWorld(), filePath));
	std::vector<float> shares;
	const PlanetRead read = readPlanet(filePath, {}, [&](float share) { shares.push_back(share); });
	ASSERT_NE(read.world, nullptr) << read.problem;
	EXPECT_EQ(shares.size(), 7u) << "one a field, each smaller than a piece";
	EXPECT_TRUE(std::ranges::is_sorted(shares));
	EXPECT_EQ(shares.back(), 1.0f);
}

TEST_F(PlanetIOTest, AStoppedReadEndsAtOnceWithNoWorldAndNoProblem) {
	ASSERT_TRUE(savePlanet(makeTestWorld(), filePath));
	std::stop_source stopping;
	int				 pieces = 0;
	const PlanetRead read = readPlanet(filePath, stopping.get_token(), [&](float) {
		++pieces;
		stopping.request_stop();
	});
	EXPECT_EQ(read.world, nullptr);
	EXPECT_EQ(read.problem, "");
	EXPECT_EQ(pieces, 1);
}

// One field, elevation, of 8.46 MB: a full 8 MB piece and the rest.
GeneratedWorld makeWorldWithAFieldOfTwoPieces() {
	GeneratedWorld world = makeTestWorld();
	world.params.gridSubdivision = 460;
	world.validFields = static_cast<uint32_t>(WorldField::Elevation);
	world.data.elevation.resize(10u * 460u * 460u + 2u);
	std::iota(world.data.elevation.begin(), world.data.elevation.end(), 0.0f);
	world.worldHash = computeWorldDataHash(world.validFields, world.data);
	return world;
}

TEST_F(PlanetIOTest, AFieldOfTwoPiecesComesBackWhole) {
	const GeneratedWorld world = makeWorldWithAFieldOfTwoPieces();
	ASSERT_TRUE(savePlanet(world, filePath));
	int				 pieces = 0;
	const PlanetRead read = readPlanet(filePath, {}, [&](float) { ++pieces; });
	ASSERT_NE(read.world, nullptr) << read.problem;
	EXPECT_EQ(pieces, 2);
	EXPECT_TRUE(read.world->data.elevation == world.data.elevation);
}

TEST_F(PlanetIOTest, AStopInTheMiddleOfAFieldEndsTheRead) {
	ASSERT_TRUE(savePlanet(makeWorldWithAFieldOfTwoPieces(), filePath));
	std::stop_source   stopping;
	std::vector<float> shares;
	const PlanetRead   read = readPlanet(filePath, stopping.get_token(), [&](float share) {
		shares.push_back(share);
		stopping.request_stop();
	});
	EXPECT_EQ(read.world, nullptr);
	EXPECT_EQ(read.problem, "");
	ASSERT_EQ(shares.size(), 1u);
	EXPECT_LT(shares[0], 1.0f);
}

TEST_F(PlanetIOTest, ProblemNamesTheFileAndTheReason) {
	ASSERT_TRUE(savePlanet(makeTestWorld(), filePath));
	flipByteAt(filePath, static_cast<std::streamoff>(std::filesystem::file_size(filePath)) - 10);
	const PlanetRead read = readPlanet(filePath);
	EXPECT_EQ(read.world, nullptr);
	EXPECT_NE(read.problem.find("planet.wspl"), std::string::npos) << read.problem;
	EXPECT_NE(read.problem.find("is damaged"), std::string::npos) << read.problem;
}

TEST_F(PlanetIOTest, BadMagicReturnsNull) {
	GeneratedWorld world = makeTestWorld();
	ASSERT_TRUE(savePlanet(world, filePath));
	flipByteAt(filePath, 0);
	EXPECT_EQ(loadPlanet(filePath), nullptr);
}

TEST_F(PlanetIOTest, UnsupportedVersionReturnsNull) {
	GeneratedWorld world = makeTestWorld();
	ASSERT_TRUE(savePlanet(world, filePath));
	flipByteAt(filePath, 4); // corrupts the low byte of the uint32 format version
	EXPECT_EQ(loadPlanet(filePath), nullptr);
}

// A current-version file whose params fail validate() is rejected: here the
// axialTilt (the float64 at offset 64, after magic, version, six doubles and
// rotationRate) is overwritten with 200 and with NaN.
TEST_F(PlanetIOTest, InvalidParamsReturnNull) {
	GeneratedWorld world = makeTestWorld();
	constexpr std::streamoff kAxialTiltOffset = 4 + 4 + 6 * 8 + 8;
	for (double tilt : {200.0, std::numeric_limits<double>::quiet_NaN()}) {
		ASSERT_TRUE(savePlanet(world, filePath));
		std::fstream file(filePath, std::ios::binary | std::ios::in | std::ios::out);
		ASSERT_TRUE(file.is_open());
		file.seekg(kAxialTiltOffset);
		double stored = 0.0;
		file.read(reinterpret_cast<char*>(&stored), sizeof(stored));
		ASSERT_EQ(stored, world.params.axialTilt) << "axialTilt is not at the expected offset";
		file.seekp(kAxialTiltOffset);
		file.write(reinterpret_cast<const char*>(&tilt), sizeof(tilt));
		ASSERT_TRUE(file.good());
		file.close();

		EXPECT_EQ(loadPlanet(filePath), nullptr) << "tilt " << tilt;
	}
}

// Every older version is rejected, with no migration: callers rely on the
// auto-regenerate path that fires when loadPlanet returns nullptr. 1 is the
// quad grid, 2 predates crustAge/orogenyAge, 3 iceThickness/iceFlow, 4 axialTilt
// and the orbital alignment.
TEST_F(PlanetIOTest, OlderVersionFilesReturnNull) {
	GeneratedWorld world = makeTestWorld();
	for (uint8_t olderVersion = 1; olderVersion <= 4; ++olderVersion) {
		ASSERT_TRUE(savePlanet(world, filePath));

		// Overwrite the format version field (offset 4, uint32 LE).
		std::fstream file(filePath, std::ios::binary | std::ios::in | std::ios::out);
		ASSERT_TRUE(file.is_open());
		file.seekp(4);
		const uint8_t version[4] = {olderVersion, 0, 0, 0};
		file.write(reinterpret_cast<const char*>(version), 4);
		ASSERT_TRUE(file.good());
		file.close();

		EXPECT_EQ(loadPlanet(filePath), nullptr) << "version " << int{olderVersion};
	}
}

} // namespace
} // namespace worldgen
