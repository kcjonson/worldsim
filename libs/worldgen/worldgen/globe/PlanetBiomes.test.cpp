#include "PlanetBiomes.h"

#include "worldgen/data/LatLon.h"
#include "worldgen/data/PlanetParams.h"
#include "worldgen/data/WorldData.h"

#include <glm/geometric.hpp>
#include <gtest/gtest.h>

#include <array>
#include <cmath>
#include <memory>
#include <random>

using namespace worldgen;

namespace {

	constexpr std::uint32_t kSubdivision = 32;

	// A biome for each tile by its number, some of them water by flag and some by height.
	std::shared_ptr<GeneratedWorld> makePatchwork() {
		auto world = std::make_shared<GeneratedWorld>();
		world->params.gridSubdivision = kSubdivision;
		setPlanet(*world, world->params);
		world->grid = std::make_shared<SphereGrid>(kSubdivision);
		world->data.allocate(world->grid->tileCount());
		world->seaLevelMeters = 40.0F;
		world->validFields = static_cast<std::uint32_t>(WorldField::Elevation) | static_cast<std::uint32_t>(WorldField::Biome) |
							 static_cast<std::uint32_t>(WorldField::Flags);
		for (TileId tile = 0; tile < world->grid->tileCount(); ++tile) {
			const std::uint32_t roll = tile * 2'654'435'761U >> 12U;
			world->data.biome[tile] = static_cast<std::uint8_t>(2U + roll % 19U);
			world->data.flags[tile] = roll % 7U == 0 ? kFlagLake : (roll % 7U == 1 ? kFlagOcean : 0);
			world->data.elevation[tile] = roll % 11U == 0 ? 0.0F : 100.0F;
		}
		return world;
	}

	double difference(const globe::BiomeShares& one, const globe::BiomeShares& other) {
		double most = 0.0;
		for (int biome = 0; biome < static_cast<int>(Biome::Count); ++biome) {
			most = std::max(most, static_cast<double>(std::abs(one.of(static_cast<Biome>(biome)) - other.of(static_cast<Biome>(biome)))));
		}
		return most;
	}

} // namespace

// Away from the lines between tiles it is the biome of the tile a place is in, whatever made it water.
TEST(PlanetBiomes, HasTheBiomeOfTheTileAwayFromItsEdges) {
	const auto				  world = makePatchwork();
	const globe::PlanetBiomes biomes(world);
	const auto				  biomeOf = [&world](TileId tile) {
		const std::uint8_t flags = world->data.flags[tile];
		if ((flags & kFlagLake) != 0) {
			return Biome::Lake;
		}
		return (flags & kFlagOcean) != 0 || world->data.elevation[tile] < world->seaLevelMeters ? Biome::Ocean
																								  : static_cast<Biome>(world->data.biome[tile]);
	};
	std::mt19937_64			  random(1655);
	int						  compared = 0;
	for (int i = 0; i < 4000; ++i) {
		const LatLon at{
			.latDeg = -80.0 + 160.0 * (static_cast<double>(random() >> 11U) / 9007199254740992.0),
			.lonDeg = -180.0 + 360.0 * (static_cast<double>(random() >> 11U) / 9007199254740992.0)
		};
		const Vec3d		 direction = SphereGrid::unitVectorFromLatLon(at.latDeg, at.lonDeg);
		const auto		 shares = biomes.at({direction.x, direction.y, direction.z});
		if (shares.all().size() == 1) {
			ASSERT_EQ(shares.all().front().biome, biomeOf(world->grid->fromUnitVector(direction))) << at.latDeg << ", " << at.lonDeg;
			++compared;
		}
	}
	EXPECT_GT(compared, 3000);
}

// Walking all round corners where three tiles meet, and across every kind of line, a metre never changes a share by more
// than a few thousandths.
TEST(PlanetBiomes, SharesNeverJump) {
	const auto				  world = makePatchwork();
	const globe::PlanetBiomes biomes(world);
	const SphereGrid&		  grid = *world->grid;
	const double			  radius = world->derived.planetRadiusMeters;
	std::mt19937_64			  random(1655);
	for (int i = 0; i < 300; ++i) {
		// As far from three tiles, on the edges and at the corners of the grid's faces too.
		const auto rhombus = static_cast<std::uint32_t>(random() % 10U);
		const auto place = [&](int kind) {
			return kind == 0 ? 0U : (kind == 1 ? kSubdivision - 1U : static_cast<std::uint32_t>(random() % kSubdivision));
		};
		const double third = i % 2 == 0 ? 1.0 / 3.0 : 2.0 / 3.0;
		const Vec3d	 point =
			grid.rhombusPointOnSphere(rhombus, (place(i % 3) + third) / kSubdivision, (place(i / 3 % 3) + third) / kSubdivision);
		const glm::dvec3   corner(point.x, point.y, point.z);
		const glm::dvec3   east = glm::normalize(glm::cross(std::abs(corner.z) < 0.9 ? glm::dvec3(0, 0, 1) : glm::dvec3(1, 0, 0), corner));
		const glm::dvec3   north = glm::cross(corner, east);
		globe::BiomeShares last;
		for (int step = 0; step <= 800; ++step) {
			const double	 angle = step * 0.025;
			const double	 out = 10.0 + step * 0.05;
			const glm::dvec3 at = glm::normalize(corner + (east * std::cos(angle) + north * std::sin(angle)) * (out / radius));
			const auto		 shares = biomes.at(at);
			float			 total = 0.0F;
			for (const globe::BiomeShare& entry : shares.all()) {
				total += entry.share;
			}
			ASSERT_NEAR(total, 1.0F, 1.0e-5F);
			if (step > 0) {
				ASSERT_LT(difference(shares, last), 0.006) << "corner " << i << " step " << step;
			}
			last = shares;
		}
	}
}
