#pragma once

// A round planet made by hand, with plants on it: for the tests and benchmarks of what grows there.

#include "PlantPlacement.h"

#include "assets/AssetRegistry.h"
#include "assets/AssetValidator.h"
#include "assets/ViewConfig.h"
#include "assets/placement/PlacementExecutor.h"

#include <test-support/RepoRoot.h>
#include <world/Biome.h>
#include <world/chunk/SurfaceFieldParams.h>
#include <world/globe/ChunkGround.h>
#include <world/globe/GroundAnswers.h>
#include <world/globe/GroundChunks.h>
#include <world/globe/GroundTestWorld.h>

#include <glm/geometric.hpp>

#include <algorithm>
#include <array>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <iterator>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace assets::globe::test_support {

	// The game's own plants, in place of whatever the registry has.
	inline bool loadShippedPlants() {
		const std::filesystem::path root = ::test_support::repoRoot() / "assets";
		AssetRegistry&				registry = AssetRegistry::Get();
		registry.clear();
		registry.setSharedScriptsPath(root / "shared" / "scripts");
		return GameViewConfig::Get().loadFromFile(root / "config", kViewConfigFile) &&
			   registry.loadDefinitionsFromFolder((root / "world").string(), AssetChecks::Game) > 0;
	}

	// One of the made-up plants, that grows the same in every biome on land, or in one.
	struct PlantArgs {
		std::string						   name;
		Distribution					   distribution = Distribution::Uniform;
		float							   chance = 1.0F;
		float							   minDistance = 0.0F;
		ClumpingParams					   clumping{};
		std::uint16_t					   spotMeters = 4;
		std::optional<world::Biome>		   only{};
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
			if (world::isWater(biome) || (args.only && biome != *args.only)) {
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
		def.placement.samplePitch = args.spotMeters;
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
			  field(world::defaultSurfaceFieldParams()) {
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
			: PlantWorld(planet, world::globe::test_support::makeUniform(planet, biome)) {
			onlyBiome = biome;
		}

		// The ground of one chunk, kept with what is asked of it.
		struct Ground {
			Ground(const PlantWorld& of, world::globe::ChunkName name)
				: ground(
					  world::globe::makeChunkGround(
						  {.chunks = of.allChunks, .planet = of.biomes, .water = of.water, .name = name, .wadedWater = of.wadedWater}
					  )
				  ),
				  answers(of.allChunks, ground, of.field) {}
			Ground(const PlantWorld& of, world::globe::ChunkGround made)
				: ground(std::move(made)),
				  answers(of.allChunks, ground, of.field) {}
			world::globe::ChunkGround	ground;
			world::globe::GroundAnswers answers;
		};

		PlantPlacement::ChunkArgs argsOf(const Ground& on) const {
			return {.planet = biomes, .waterIn = waterIn(), .ground = on.ground, .answers = on.answers, .field = field};
		}
		// No more than what comes into the area, so that a plant that reads water it didn't ask for shows.
		std::function<worldgen::globe::WaterNear(const worldgen::globe::GroundArea&)> waterIn() const {
			return [this](const worldgen::globe::GroundArea& area) {
				const geometry::globe::Frame frame(round, geometry::globe::placeToward(round, area.middle));
				const auto					 isIn = [&](const geometry::globe::GroundPatch& patch) {
					  bool isRoundMiddle = false;
					  for (const std::vector<geometry::globe::Place>& loop : patch.loops) {
						  glm::dvec2 from = frame.toMeters(loop.back());
						  for (const geometry::globe::Place& place : loop) {
							  const glm::dvec2 to = frame.toMeters(place);
							  const glm::dvec2 way = to - from;
							  const double	   along = std::clamp(-glm::dot(from, way) / std::max(glm::dot(way, way), 1.0e-12), 0.0, 1.0);
							  if (glm::length(from + way * along) <= area.reachMeters) {
								  return true;
							  }
							  if ((from.y > 0.0) != (to.y > 0.0) && from.x - from.y * way.x / way.y > 0.0) {
								  isRoundMiddle = !isRoundMiddle;
							  }
							  from = to;
						  }
					  }
					  return isRoundMiddle;
				};
				worldgen::globe::WaterNear out;
				std::ranges::copy_if(water, std::back_inserter(out.deep), isIn);
				std::ranges::copy_if(wadedWater, std::back_inserter(out.waded), isIn);
				return out;
			};
		}
		Ground groundOf(world::globe::ChunkName name) const {
			// Dry ground of one biome is asked for no more than that, and the whole of it takes most of the time.
			if (onlyBiome && !world::isBiomeWater(*onlyBiome) && water.empty() && wadedWater.empty() && !readsSurfaces()) {
				const world::globe::MeshWindow known = allChunks.window(name, world::globe::kBiomesBeyondMeters);
				return Ground(
					*this,
					world::globe::ChunkGround{
						.name = name, .points = allChunks.window(name), .amounts = {}, .biomes = {known, known, {*onlyBiome}}
					}
				);
			}
			return Ground(*this, name);
		}
		std::vector<PlacedPlant> place(world::globe::ChunkName name) const {
			const Ground on = groundOf(name);
			return placement->place(argsOf(on));
		}
		std::vector<PlacedPlant> placeOnWhole(world::globe::ChunkName name) const {
			const Ground on(*this, name);
			return placement->place(argsOf(on));
		}
		// Whether any plant goes by the kind of ground near it.
		bool readsSurfaces() const {
			return std::ranges::any_of(spawnOrder, [](const std::string& defName) {
				const AssetDefinition* def = AssetRegistry::Get().getDefinition(defName);
				return def != nullptr && !std::ranges::all_of(def->placement.biomes, &std::string::empty, &BiomePlacement::nearTileType);
			});
		}

		// All spots of a kind in a chunk, whether anything grows there or not.
		std::vector<world::globe::PlantCells::Spot> spots(const std::string& defName, world::globe::ChunkName name) const {
			const world::globe::PlantCells cells(
				{.chunks = allChunks,
				 .spacingMeters = static_cast<double>(AssetRegistry::Get().getDefinition(defName)->placement.samplePitch),
				 .seed = draws::combine(biomes.world().params.seed, draws::nameKey(defName))}
			);
			return cells.in(name);
		}

		std::uint32_t kindOf(const std::string& defName) const {
			return static_cast<std::uint32_t>(std::ranges::find(spawnOrder, defName) - spawnOrder.begin());
		}

		geometry::globe::Planet					  round;
		worldgen::globe::PlanetBiomes			  biomes;
		std::optional<worldgen::Biome>			  onlyBiome;
		world::globe::GroundChunks				  allChunks;
		world::SurfaceFieldParams				  field;
		std::vector<geometry::globe::GroundPatch> water;
		std::vector<geometry::globe::GroundPatch> wadedWater;
		std::vector<std::string>				  spawnOrder;
		std::optional<PlantPlacement>			  placement;
	};

} // namespace assets::globe::test_support
