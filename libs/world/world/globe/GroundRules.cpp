#include "GroundRules.h"

namespace world::globe {

	using generation::PatchField;

	namespace {

		constexpr GroundRules kForest{
			.list = {{
				{.field = PatchField::Outcrop, .threshold = 0.6356F, .surface = Surface::Dirt},
				{.field = PatchField::Moisture, .threshold = 0.3381F, .surface = Surface::GrassTall},
			}},
			.count = 2,
			.otherwise = Surface::Grass,
		};
		constexpr GroundRules kGrassland{
			.list = {{
				{.field = PatchField::Dirt, .threshold = 0.6741F, .surface = Surface::Dirt},
				{.field = PatchField::Moisture, .threshold = 0.3042F, .surface = Surface::GrassTall},
				{.field = PatchField::Moisture, .threshold = -0.2342F, .above = false, .surface = Surface::GrassShort},
				{.field = PatchField::Fertility, .threshold = 0.4462F, .surface = Surface::GrassMeadow},
			}},
			.count = 4,
			.otherwise = Surface::Grass,
		};
		constexpr GroundRules kDesert{
			.list = {{{.field = PatchField::Outcrop, .threshold = 0.5818F, .surface = Surface::Rock}}},
			.count = 1,
			.otherwise = Surface::Sand,
		};
		constexpr GroundRules kTundra{
			.list = {{{.field = PatchField::Outcrop, .threshold = 0.6356F, .surface = Surface::Rock}}},
			.count = 1,
			.otherwise = Surface::Snow,
		};
		constexpr GroundRules kMountain{
			.list = {{{.field = PatchField::Outcrop, .threshold = 0.3114F, .surface = Surface::Snow}}},
			.count = 1,
			.otherwise = Surface::Rock,
		};
		constexpr GroundRules kBeach{
			.list = {{{.field = PatchField::Outcrop, .threshold = 0.6356F, .surface = Surface::Rock}}},
			.count = 1,
			.otherwise = Surface::Sand,
		};
		constexpr GroundRules kWetland{
			.list = {{{.field = PatchField::MarshIslands, .threshold = 0.3132F, .surface = Surface::GrassTall}}},
			.count = 1,
			.otherwise = Surface::Sand,
		};
		constexpr GroundRules kOpenWater{.otherwise = Surface::Sand};

	} // namespace

	const GroundRules& groundRulesOf(Biome biome) {
		switch (biome) {
			case Biome::TropicalRainforest:
			case Biome::TropicalSeasonalForest:
			case Biome::TemperateDeciduousForest:
			case Biome::TemperateRainforest:
			case Biome::BorealForest:
			case Biome::MontaneForest:
				return kForest;
			case Biome::TropicalSavanna:
			case Biome::TemperateGrassland:
			case Biome::AlpineGrassland:
			case Biome::Count:
				return kGrassland;
			case Biome::HotDesert:
			case Biome::ColdDesert:
			case Biome::SemiDesert:
			case Biome::XericShrubland:
				return kDesert;
			case Biome::ArcticTundra:
			case Biome::PolarDesert:
				return kTundra;
			case Biome::AlpineTundra:
				return kMountain;
			case Biome::TemperateWetland:
			case Biome::TropicalWetland:
				return kWetland;
			case Biome::Beach:
				return kBeach;
			case Biome::Ocean:
			case Biome::Lake:
				return kOpenWater;
		}
		return kGrassland;
	}

} // namespace world::globe
