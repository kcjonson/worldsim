#include "PlanetWater.h"
#include "WaterNoise.h"

#include "worldgen/data/Biome.h"
#include "worldgen/data/WorldData.h"

#include <math/DeterministicMath.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>
#include <unordered_set>
#include <utility>

namespace worldgen::globe {

	using geometry::globe::GroundPatch;
	namespace det_math = foundation::det_math;

	namespace {

		// The ground is cut into rows and each row into cells of this much ground, a pond at most in each. A row has as many as
		// its ground holds, so there are as many ponds to the hectare everywhere, and where it begins is rolled.
		constexpr double kCellMeters = 380.0;
		constexpr double kJitter = 0.34; // of a cell, each way from its middle

		constexpr double kSmallestRadius = 6.0;
		constexpr double kLargestRadius = 22.0;
		constexpr double kRimWave = 0.34; // of the radius
		constexpr double kBankMeters = 0.125;
		constexpr double kBankWavelength = 6.0;
		constexpr double kRimStep = 0.7;
		constexpr double kFarthestRim = kLargestRadius * (1.0 + kRimWave) + kBankMeters;
		static_assert((0.5 - kJitter) * kCellMeters - kFarthestRim > 2.0 * kDryRoundPoleMeters, "a pond could come up at a pole");

		constexpr double kLikeliest = 0.42;
		constexpr double kWettestRain = 1800.0; // mm a year
		constexpr double kDriestShare = 0.35;

		constexpr double kSpringChance = 0.10;
		constexpr double kSpringRampMeters = 4000.0;
		constexpr int	 kSearchedRings = 8;

		constexpr std::uint64_t kPondSalt = 0x9E3779B97F4A7C15ULL;

		double likelihoodIn(Biome biome) {
			switch (biome) {
				case Biome::TemperateWetland:
				case Biome::TropicalWetland:
					return 1.00;
				case Biome::TropicalRainforest:
				case Biome::TemperateRainforest:
					return 0.70;
				case Biome::TemperateDeciduousForest:
				case Biome::BorealForest:
				case Biome::MontaneForest:
					return 0.50;
				case Biome::TropicalSeasonalForest:
					return 0.45;
				case Biome::TemperateGrassland:
				case Biome::AlpineGrassland:
					return 0.40;
				case Biome::TropicalSavanna:
					return 0.30;
				case Biome::ArcticTundra:
				case Biome::AlpineTundra:
					return 0.15;
				case Biome::SemiDesert:
				case Biome::XericShrubland:
					return 0.08;
				case Biome::PolarDesert:
					return 0.05;
				case Biome::HotDesert:
				case Biome::ColdDesert:
					return 0.02;
				case Biome::Ocean:
				case Biome::Lake:
				case Biome::Beach:
					return 0.00;
				default:
					return 0.20;
			}
		}

		// How far from all water a spring may come up in this biome. None does where it is negative.
		double springDistanceIn(Biome biome) {
			switch (biome) {
				case Biome::HotDesert:
				case Biome::ColdDesert:
					return 5000.0;
				case Biome::SemiDesert:
				case Biome::XericShrubland:
					return 3500.0;
				case Biome::TropicalSavanna:
				case Biome::ArcticTundra:
				case Biome::AlpineTundra:
					return 3000.0;
				case Biome::TemperateGrassland:
				case Biome::AlpineGrassland:
				case Biome::TemperateDeciduousForest:
				case Biome::BorealForest:
				case Biome::MontaneForest:
				case Biome::TropicalSeasonalForest:
					return 2500.0;
				default:
					return -1.0;
			}
		}

		bool hasWater(const GeneratedWorld& world, TileId tile) {
			return (world.data.flags[tile] & (kFlagOcean | kFlagLake | kFlagRiver)) != 0 ||
				   world.data.elevation[tile] < world.seaLevelMeters;
		}

		// To the first water tile found, ring by ring. The planet's radius where there is none for some way.
		double metersToWater(const GeneratedWorld& world, TileId from) {
			const SphereGrid&		   grid = *world.grid;
			const double			   radius = world.derived.planetRadiusMeters;
			const Vec3d				   middle = grid.tileCenter(from);
			const glm::dvec3		   start(middle.x, middle.y, middle.z);
			std::unordered_set<TileId> seen{from};
			std::vector<TileId>		   ring{from};
			for (int number = 0; number <= kSearchedRings && !ring.empty(); ++number) {
				std::vector<TileId> next;
				for (const TileId tile : ring) {
					if (hasWater(world, tile)) {
						const Vec3d		 center = grid.tileCenter(tile);
						const glm::dvec3 there(center.x, center.y, center.z);
						return radius * det_math::atan2(glm::length(glm::cross(start, there)), glm::dot(start, there));
					}
				}
				for (const TileId tile : ring) {
					std::array<TileId, 6> around{};
					const std::uint32_t	  count = grid.neighbors(tile, around);
					for (std::uint32_t i = 0; i < count; ++i) {
						if (seen.insert(around[i]).second) {
							next.push_back(around[i]);
						}
					}
				}
				ring = std::move(next);
			}
			return radius;
		}

		struct PondSpot {
			glm::dvec3	  middle{0.0};
			double		  radius = 0.0;
			std::uint64_t key = 0;
		};

		// Any way along the ground will do: the waves of its rim are rolled.
		glm::dvec3 sideways(const glm::dvec3& up) {
			const glm::dvec3 axis = std::abs(up.z) < 0.7 ? glm::dvec3(0.0, 0.0, 1.0) : glm::dvec3(1.0, 0.0, 0.0);
			return glm::normalize(glm::cross(axis, up));
		}

		GroundPatch rimOf(const geometry::globe::Planet& planet, double planetRadius, const PondSpot& pond) {
			constexpr double kTurn = 2.0 * std::numbers::pi;
			const glm::dvec3 across = sideways(pond.middle);
			const glm::dvec3 along = glm::cross(pond.middle, across);
			const double	 threes = kTurn * rollOf(pond.key, 0x41);
			const double	 fives = kTurn * rollOf(pond.key, 0x42);
			const double	 length = kTurn * pond.radius;
			const int		 corners = std::max(12, static_cast<int>(std::ceil(length / kRimStep)));
			const auto		 bank = [&](double turn, int octave) {
				  const auto waves = std::max<std::int64_t>(3, std::llround(length * (1 << octave) / kBankWavelength));
				  return waveAlong(turn * static_cast<double>(waves), [&](std::int64_t corner) {
					  return 2.0 * rollOf(
									   foundation::hashCombine(pond.key, 0x51U + static_cast<unsigned>(octave)),
									   static_cast<std::uint64_t>(corner % waves)
								   ) -
							 1.0;
				  });
			};
			GroundPatch out{.loops = {{}}};
			out.loops.front().reserve(static_cast<std::size_t>(corners));
			for (int corner = 0; corner < corners; ++corner) {
				const double turn = static_cast<double>(corner) / corners;
				const double angle = kTurn * turn;
				const double wave = 0.6 * det_math::sin(3.0 * angle + threes) + 0.4 * det_math::sin(5.0 * angle + fives);
				const double wander = kBankMeters * (bank(turn, 0) + 0.5 * bank(turn, 1)) / 1.5;
				const double reach = (pond.radius * (1.0 + kRimWave * wave) + wander) / planetRadius;
				out.loops.front().push_back(
					placeToward(planet, pond.middle + across * (reach * det_math::cos(angle)) + along * (reach * det_math::sin(angle)))
				);
			}
			return out;
		}

	} // namespace

	double Pond::farthestRimMeters() const {
		return static_cast<double>(radiusMeters) * (1.0 + kRimWave) + kBankMeters;
	}

	void PlanetWater::addPonds(const GroundArea& area, WaterNear& out) const {
		const GeneratedWorld& world = this->world();
		const double		  radius = world.derived.planetRadiusMeters;
		const auto			  rows = std::max<std::int64_t>(2, std::llround(std::numbers::pi * radius / kCellMeters));
		const double		  rowTurn = std::numbers::pi / static_cast<double>(rows); // radians from the south pole

		const double reach = (area.reachMeters + kFarthestRim) / radius;
		const double ring = det_math::sqrt(area.middle.x * area.middle.x + area.middle.y * area.middle.y);
		const double fromSouth = std::numbers::pi / 2.0 + det_math::atan2(area.middle.z, ring);
		const double east = det_math::atan2(area.middle.y, area.middle.x) / (2.0 * std::numbers::pi);
		// How far east or west an area goes, as a share of the lap, unless it holds a pole.
		const bool	 isLap = ring <= det_math::sin(std::min(reach, std::numbers::pi / 2.0)) * 1.01;
		const double sine = isLap ? 1.0 : det_math::sin(reach) / ring;
		const double lapReach = det_math::atan2(sine, det_math::sqrt(std::max(0.0, 1.0 - sine * sine))) / (2.0 * std::numbers::pi);

		TileId asked = kInvalidTile; // most cells of an area are in one tile
		double askedMeters = 0.0;

		const auto southRow = std::max<std::int64_t>(0, static_cast<std::int64_t>(std::floor((fromSouth - reach) / rowTurn)));
		const auto northRow = std::min(rows - 1, static_cast<std::int64_t>(std::floor((fromSouth + reach) / rowTurn)));
		for (std::int64_t row = southRow; row <= northRow; ++row) {
			const double south = static_cast<double>(row) * rowTurn;
			const double share = det_math::cos(south) - det_math::cos(south + rowTurn);
			const double cellsRound = 2.0 * std::numbers::pi * radius * radius * share / (kCellMeters * kCellMeters);
			const auto	 cells = std::max<std::int64_t>(1, std::llround(cellsRound));

			const std::uint64_t rowKey = foundation::hashCombine(world.params.seed ^ kPondSalt, static_cast<std::uint64_t>(row));
			const double		start = rollOf(rowKey, 0x01);
			auto				first = std::int64_t{0};
			auto				count = cells;
			if (!isLap) {
				first = static_cast<std::int64_t>(std::floor((east - lapReach - start) * static_cast<double>(cells)));
				const auto last = static_cast<std::int64_t>(std::floor((east + lapReach - start) * static_cast<double>(cells)));
				count = std::min(cells, last - first + 1);
			}
			for (std::int64_t step = 0; step < count; ++step) {
				const std::int64_t cell = ((first + step) % cells + cells) % cells;
				PondSpot		   pond{.key = foundation::hashCombine(rowKey, 0x100U + static_cast<std::uint64_t>(cell))};
				const double	   aside = (rollOf(pond.key, 0x11) - 0.5) * 2.0 * kJitter;
				const double	   north = (rollOf(pond.key, 0x12) - 0.5) * 2.0 * kJitter;
				const double	   latitude = (static_cast<double>(row) + 0.5 + north) * rowTurn - std::numbers::pi / 2.0;
				const double	   longitude =
					2.0 * std::numbers::pi * (start + (static_cast<double>(cell) + 0.5 + aside) / static_cast<double>(cells));
				const double circle = det_math::cos(latitude);
				pond.middle = glm::normalize(
					glm::dvec3(circle * det_math::cos(longitude), circle * det_math::sin(longitude), det_math::sin(latitude))
				);
				if (glm::length(pond.middle - area.middle) * radius > area.reachMeters + kFarthestRim) {
					continue;
				}

				const TileId tile = world.grid->fromUnitVector({pond.middle.x, pond.middle.y, pond.middle.z});
				if (hasWater(world, tile)) {
					continue;
				}
				const auto	 biome = static_cast<Biome>(world.data.biome[tile]);
				const double wet = std::clamp(static_cast<double>(world.data.precipitation[tile]) / kWettestRain, 0.0, 1.0);
				if (rollOf(pond.key, 0x21) >= likelihoodIn(biome) * kLikeliest * (kDriestShare + (1.0 - kDriestShare) * wet)) {
					const double needed = springDistanceIn(biome);
					const double chance = rollOf(pond.key, 0x22);
					if (needed < 0.0 || chance >= kSpringChance) {
						continue;
					}
					if (tile != asked) {
						asked = tile;
						askedMeters = metersToWater(world, tile);
					}
					if (chance >= kSpringChance * std::clamp((askedMeters - needed) / kSpringRampMeters, 0.0, 1.0)) {
						continue;
					}
				}
				pond.radius = (kSmallestRadius + (kLargestRadius - kSmallestRadius) * rollOf(pond.key, 0x31)) * (0.55 + 0.45 * wet);
				out.deep.push_back(rimOf(ground, radius, pond));
				out.ponds.push_back({.middle = placeToward(ground, pond.middle), .radiusMeters = static_cast<float>(pond.radius)});
				out.samples += static_cast<std::int64_t>(out.deep.back().loops.front().size());
			}
		}
	}

} // namespace worldgen::globe
