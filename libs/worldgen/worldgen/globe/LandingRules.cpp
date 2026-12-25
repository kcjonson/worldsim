#include "LandingRules.h"

#include "worldgen/data/GeneratedWorld.h"

namespace worldgen {

	namespace {

		// The habitability score's terms (assessLandingTile) and the least score of each bucket.
		constexpr int kFreshWaterScore = 3;
		constexpr int kCoastalScore = 1;
		constexpr int kAmpleRainfallScore = 2;
		constexpr int kModerateRainfallScore = 1;
		constexpr int kDesertRainfallScore = -1;
		constexpr int kUnlivableTemperatureScore = -1;
		constexpr int kBrutalTemperatureScore = -2;
		constexpr int kNoFoodScore = -1;
		constexpr int kNoWoodScore = -1;
		constexpr int kAmpleProvisionsScore = 1;
		constexpr int kEasyScoreMinimum = 4;
		constexpr int kModerateScoreMinimum = 2;
		constexpr int kHardScoreMinimum = 0;

		bool hasField(const GeneratedWorld& world, WorldField field) {
			return (world.validFields & static_cast<uint32_t>(field)) != 0;
		}

		// A tile below sea level is water whatever its flags say.
		bool belowSeaLevel(const GeneratedWorld& world, TileId tile) {
			return hasField(world, WorldField::Elevation) && world.data.elevation[tile] < world.seaLevelMeters;
		}

	} // namespace

	bool isWaterTile(const GeneratedWorld& world, TileId tile) {
		if (hasField(world, WorldField::Flags) && (world.data.flags[tile] & (kFlagOcean | kFlagLake)) != 0)
			return true;
		return belowSeaLevel(world, tile);
	}

	const char* waterClassToString(WaterClass w) {
		switch (w) {
			case WaterClass::River:
				return "River";
			case WaterClass::Lake:
				return "Lake";
			case WaterClass::Coastal:
				return "Coastal";
			case WaterClass::RainFed:
				return "Rain-fed";
		}
		return "Unknown";
	}

	const char* habitabilityToString(Habitability h) {
		switch (h) {
			case Habitability::Easy:
				return "Easy";
			case Habitability::Moderate:
				return "Moderate";
			case Habitability::Hard:
				return "Hard";
			case Habitability::Harsh:
				return "Harsh";
		}
		return "Unknown";
	}

	TileAssessment
	assessLandingTile(const GeneratedWorld& world, const BiomeProvisionTable& provisions, TileId tile, WaterClass verifiedWater) {
		TileAssessment assessment;
		assessment.water = verifiedWater;

		bool ampleProvisions = false;
		if (hasField(world, WorldField::Biome) && tile < world.data.biome.size()) {
			const std::size_t biome = world.data.biome[tile];
			if (biome < provisions.size()) {
				const BiomeProvisions& offered = provisions[biome];
				assessment.hasFood = offered.foodSourcesPerSquareKilometer >= kMinimumFoodSourcesPerSquareKilometer;
				assessment.hasWood = offered.woodSourcesPerSquareKilometer >= kMinimumWoodSourcesPerSquareKilometer;
				ampleProvisions = offered.foodSourcesPerSquareKilometer >= kAmpleFoodSourcesPerSquareKilometer &&
								  offered.woodSourcesPerSquareKilometer >= kAmpleWoodSourcesPerSquareKilometer;
			}
		}

		const bool haveMean = hasField(world, WorldField::TemperatureMean) && tile < world.data.temperatureMean.size();
		const bool haveRange = hasField(world, WorldField::TemperatureRange) && tile < world.data.temperatureRange.size();
		bool	   brutal = false;
		if (haveMean) {
			const double mean = world.data.temperatureMean[tile] / 10.0;
			const double halfAmplitude = haveRange ? world.data.temperatureRange[tile] / 10.0 : 0.0;
			assessment.livableTemperature = haveRange && mean >= kLivableMeanMinimumCelsius && mean <= kLivableMeanMaximumCelsius &&
											mean - halfAmplitude >= kLivableColdestSeasonCelsius &&
											mean + halfAmplitude <= kLivableHottestSeasonCelsius;
			brutal = mean < kBrutalMeanMinimumCelsius || mean > kBrutalMeanMaximumCelsius ||
					 mean - halfAmplitude < kBrutalColdestSeasonCelsius || mean + halfAmplitude > kBrutalHottestSeasonCelsius;
		}

		int score = 0;
		switch (verifiedWater) {
			case WaterClass::River:
			case WaterClass::Lake:
				score += kFreshWaterScore;
				break;
			case WaterClass::Coastal:
				score += kCoastalScore;
				break;
			case WaterClass::RainFed:
				break;
		}

		uint16_t rainMillimeters = 0;
		if (hasField(world, WorldField::Precipitation) && tile < world.data.precipitation.size()) {
			rainMillimeters = world.data.precipitation[tile];
		}
		if (rainMillimeters >= kAmpleRainfallMillimeters) {
			score += kAmpleRainfallScore;
		} else if (rainMillimeters >= kModerateRainfallMillimeters) {
			score += kModerateRainfallScore;
		} else if (rainMillimeters < kDesertRainfallMillimeters && verifiedWater == WaterClass::RainFed) {
			score += kDesertRainfallScore;
		}

		if (!assessment.livableTemperature)
			score += brutal ? kBrutalTemperatureScore : kUnlivableTemperatureScore;
		if (!assessment.hasFood)
			score += kNoFoodScore;
		if (!assessment.hasWood)
			score += kNoWoodScore;
		if (ampleProvisions)
			score += kAmpleProvisionsScore;

		assessment.habitabilityScore = score;
		assessment.habitability = score >= kEasyScoreMinimum	   ? Habitability::Easy
								  : score >= kModerateScoreMinimum ? Habitability::Moderate
								  : score >= kHardScoreMinimum	   ? Habitability::Hard
																   : Habitability::Harsh;
		return assessment;
	}

	SuggestedSiteQuery quickStartSiteQuery() {
		SuggestedSiteQuery query;
		query.preferredBiome = Biome::TemperateDeciduousForest;
		query.maximumSites = 1;
		return query;
	}

} // namespace worldgen
