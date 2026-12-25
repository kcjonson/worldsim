#pragma once

// A round planet made by hand, with plants on it: for the tests and benchmarks of what grows there.

#include "PlantPlacement.h"

#include "assets/AssetRegistry.h"
#include "assets/placement/PlacementExecutor.h"

#include <world/chunk/SurfaceFieldParams.h>
#include <world/globe/ChunkGround.h>
#include <world/globe/GroundAnswers.h>
#include <world/globe/GroundChunks.h>
#include <world/globe/GroundTestWorld.h>

#include <algorithm>
#include <array>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace assets::globe::test_support {

	// One of the made-up plants, that grows the same in every biome on land.
	struct PlantArgs {
		std::string						   name;
		Distribution					   distribution = Distribution::Uniform;
		float							   chance = 1.0F;
		float							   minDistance = 0.0F;
		ClumpingParams					   clumping{};
		std::string						   near{};
		float							   nearMeters = 0.0F;
		std::vector<PlacementRelationship> relationships{};
	};
	inline AssetDefinition plantDef(const PlantArgs& args) {
		AssetDefinition def;
		def.defName = args.name;
		def.generatorName = "GrassBlade";
		def.maxRandomRotation = 1.0F;
		for (std::size_t number = 0; number < static_cast<std::size_t>(world::Biome::Count); ++number) {
			const auto biome = static_cast<world::Biome>(number);
			if (world::isWater(biome)) {
				continue;
			}
			BiomePlacement placement;
			placement.biomeName = world::biomeToString(biome);
			placement.spawnChance = args.chance;
			placement.distribution = args.distribution;
			placement.spacing.minDistance = args.minDistance;
			placement.clumping = args.clumping;
			placement.nearTileType = args.near;
			placement.nearDistance = args.nearMeters;
			def.placement.biomes.push_back(placement);
		}
		def.placement.relationships = args.relationships;
		return def;
	}

	inline PlacementRelationship relationTo(RelationshipKind kind, const std::string& defName, float meters, float factor) {
		PlacementRelationship out;
		out.kind = kind;
		out.target = defName.empty() ? EntityRef{.type = EntityRef::Type::Same, .value = {}}
									 : EntityRef{.type = EntityRef::Type::DefName, .value = defName};
		out.distance = meters;
		out.strength = factor;
		out.penalty = factor;
		return out;
	}

	// Grassland, woods, beaches, and mountains, with lakes and the sea here and there between them.
	inline std::shared_ptr<worldgen::GeneratedWorld> makeMixed(const geometry::globe::Planet& planet) {
		using worldgen::Biome;
		return world::globe::test_support::makeWorld(planet, 64, [](worldgen::TileId tile) {
			constexpr std::array<Biome, 8> kBiomes = {
				Biome::TemperateGrassland,
				Biome::TemperateDeciduousForest,
				Biome::Ocean,
				Biome::Beach,
				Biome::TemperateGrassland,
				Biome::MontaneForest,
				Biome::TemperateRainforest,
				Biome::Lake,
			};
			return kBiomes[(tile * 2'654'435'761U >> 8U) % kBiomes.size()];
		});
	}

	class PlantWorld {
	  public:
		// The registry has to have the definitions already.
		PlantWorld(const geometry::globe::Planet& planet, std::shared_ptr<worldgen::GeneratedWorld> made)
			: round(planet),
			  biomes(std::move(made)),
			  allChunks(planet),
			  field(world::defaultSurfaceFieldParams(biomes.world().params.seed)) {
			PlacementExecutor executor(AssetRegistry::Get());
			executor.initialize();
			spawnOrder = executor.getSpawnOrder();
			placement.emplace(
				PlantPlacement::Args{
					.registry = AssetRegistry::Get(), .spawnOrder = spawnOrder, .chunks = allChunks, .worldSeed = biomes.world().params.seed
				}
			);
		}
		PlantWorld(const geometry::globe::Planet& planet, worldgen::Biome biome)
			: PlantWorld(planet, world::globe::test_support::makeUniform(planet, biome)) {}

		// The ground of one chunk, kept with what is asked of it.
		struct Ground {
			Ground(const PlantWorld& of, world::globe::ChunkName name)
				: ground(
					  world::globe::makeChunkGround(
						  {.chunks = of.allChunks, .planet = of.biomes, .water = of.water, .name = name, .wadedWater = of.wadedWater}
					  )
				  ),
				  answers(of.allChunks, ground, of.field) {}
			world::globe::ChunkGround	ground;
			world::globe::GroundAnswers answers;
		};

		PlantPlacement::ChunkArgs argsOf(const Ground& on) const {
			return {.planet = biomes, .water = water, .wadedWater = wadedWater, .ground = on.ground, .answers = on.answers, .field = field};
		}
		std::vector<PlacedPlant> place(world::globe::ChunkName name) const {
			const Ground on(*this, name);
			return placement->place(argsOf(on));
		}

		// All spots of a kind in a chunk, whether anything grows there or not.
		std::vector<world::globe::PlantCells::Spot> spots(const std::string& defName, world::globe::ChunkName name) const {
			const world::globe::PlantCells cells(
				{.chunks = allChunks, .spacingMeters = 4.0, .seed = draws::combine(biomes.world().params.seed, draws::nameKey(defName))}
			);
			return cells.in(name);
		}

		std::uint32_t kindOf(const std::string& defName) const {
			return static_cast<std::uint32_t>(std::ranges::find(spawnOrder, defName) - spawnOrder.begin());
		}

		geometry::globe::Planet					  round;
		worldgen::globe::PlanetBiomes			  biomes;
		world::globe::GroundChunks				  allChunks;
		world::SurfaceFieldParams				  field;
		std::vector<geometry::globe::GroundPatch> water;
		std::vector<geometry::globe::GroundPatch> wadedWater;
		std::vector<std::string>				  spawnOrder;
		std::optional<PlantPlacement>			  placement;
	};

} // namespace assets::globe::test_support
