#pragma once

// What makes a good place to start a colony, which world/planet/LandingSearch.h finds. docs/technical/landing-sites.md is the contract.

#include "worldgen/data/Biome.h"
#include "worldgen/grid/SphereGrid.h" // TileId

#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <stop_token>

namespace worldgen {

	struct GeneratedWorld;

	// What a biome's flora offers a colony, read off the flora definitions by the caller (worldgen
	// can't see them): food and wood sources a square kilometer.
	struct BiomeProvisions {
		float foodSourcesPerSquareKilometer{};
		float woodSourcesPerSquareKilometer{};
	};
	using BiomeProvisionTable = std::array<BiomeProvisions, static_cast<std::size_t>(Biome::Count)>;

	inline constexpr double		 kLivableMeanMinimumCelsius = 0.0;
	inline constexpr double		 kLivableMeanMaximumCelsius = 28.0;
	inline constexpr double		 kLivableColdestSeasonCelsius = -15.0;
	inline constexpr double		 kLivableHottestSeasonCelsius = 38.0;
	inline constexpr double		 kBrutalMeanMinimumCelsius = -10.0;
	inline constexpr double		 kBrutalMeanMaximumCelsius = 35.0;
	inline constexpr double		 kBrutalColdestSeasonCelsius = -30.0;
	inline constexpr double		 kBrutalHottestSeasonCelsius = 45.0;
	inline constexpr uint16_t	 kAmpleRainfallMillimeters = 600;
	inline constexpr uint16_t	 kModerateRainfallMillimeters = 250;
	inline constexpr uint16_t	 kDesertRainfallMillimeters = 100;
	inline constexpr float		 kMinimumFoodSourcesPerSquareKilometer = 100.0f;
	inline constexpr float		 kMinimumWoodSourcesPerSquareKilometer = 100.0f;
	inline constexpr float		 kAmpleFoodSourcesPerSquareKilometer = 700.0f;
	inline constexpr float		 kAmpleWoodSourcesPerSquareKilometer = 1000.0f;
	inline constexpr double		 kLakeShoreInsetMeters = 20.0;
	inline constexpr double		 kLakeEdgeToleranceMeters = 0.5;
	inline constexpr std::size_t kSuggestedSiteCount = 10;
	inline constexpr double		 kMinimumSiteSeparationDegrees = 15.0;
	inline constexpr std::size_t kMaximumSitesOfOneKind = 7;
	inline constexpr uint32_t	 kSiteBinSubdivision = 8;
	inline constexpr std::size_t kCandidatesPerSlot = 2;
	inline constexpr double		 kMaximumSuggestedLatitudeDegrees = 45.0;

	inline constexpr double kLandingWaterDistanceMeters = 30.0;
	inline constexpr double kLandingWaterDistanceToleranceMeters = 3.0;
	inline constexpr double kSpawnSearchRadiusMeters = 200.0;

	// Nobody lands, or builds, nearer to a pole.
	inline constexpr double kUnbuildablePoleMeters = 50'000.0;

	enum class SpawnWater : uint8_t { None, River, Lake, Ocean };

	// A tile's water situation. River and Lake are fresh, Coastal is salt, RainFed has no surface water.
	enum class WaterClass : uint8_t {
		River,
		Lake,
		Coastal,
		RainFed,
	};

	inline constexpr bool isFreshwater(WaterClass w) {
		return w == WaterClass::River || w == WaterClass::Lake;
	}

	// A lake or ocean tile by its flags, or a tile below sea level: no landing comes down on one.
	[[nodiscard]] bool isWaterTile(const GeneratedWorld& world, TileId tile);

	// Habitability rating, coarsest-to-harshest. A guide for the player, not a sim.
	enum class Habitability : uint8_t {
		Easy,
		Moderate,
		Hard,
		Harsh,
	};

	const char* habitabilityToString(Habitability h);
	const char* waterClassToString(WaterClass w);

	struct TileAssessment {
		WaterClass	 water{WaterClass::RainFed}; // verified: River or Lake only when the resolution found it
		bool		 hasFood{};
		bool		 hasWood{};
		bool		 livableTemperature{};
		int			 habitabilityScore{}; // the sum habitability is bucketed from
		Habitability habitability{Habitability::Harsh};

		[[nodiscard]] bool meetsBar() const { return isFreshwater(water) && hasFood && hasWood && livableTemperature; }
	};

	// The one bar for a good start: fresh water, food, wood, and a livable temperature (mean, coldest
	// season, and hottest season). verifiedWater is what the resolution found, never the tile flags.
	[[nodiscard]] TileAssessment
	assessLandingTile(const GeneratedWorld& world, const BiomeProvisionTable& provisions, TileId tile, WaterClass verifiedWater);

	enum class FreshWaterFeature : uint8_t { None, River, Lake };

	struct SuggestedSiteQuery {
		std::optional<Biome> preferredBiome;
		std::size_t			 maximumSites{kSuggestedSiteCount};
		std::stop_token		 stopToken;
		// Called on the finder's thread wherever it checks stopToken, so the caller can serve other work
		// (a player's pick) there between the finder's steps.
		std::function<void()> checkpoint;
	};

	// Quick Start's landing: the first site, Temperate Deciduous Forest preferred.
	[[nodiscard]] SuggestedSiteQuery quickStartSiteQuery();

} // namespace worldgen
