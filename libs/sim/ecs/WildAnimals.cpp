#include "WildAnimals.h"

#include "ColonyMembership.h"
#include "EntityPosition.h"
#include "RandomDraw.h"
#include "World.h"
#include "components/Action.h"
#include "components/AgentRadius.h"
#include "components/AnimationState.h"
#include "components/Appearance.h"
#include "components/DecisionTrace.h"
#include "components/FacingDirection.h"
#include "components/Inventory.h"
#include "components/Memory.h"
#include "components/Movement.h"
#include "components/Needs.h"
#include "components/SourceReachMemo.h"
#include "components/Task.h"
#include "components/Transform.h"
#include "components/WildAnimal.h"

#include <random/SplitMix64.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>
#include <random>

namespace ecs {

	namespace {
		/// The stream herd placement draws from, apart from every other use of the world seed.
		constexpr uint64_t kHerdStream = 0x48455244; // "HERD"
		constexpr uint64_t kLandingHerdStream = 0x4C414E44; // "LAND"

		uint64_t chunkKey(world::ChunkCoordinate chunk) {
			const uint64_t column = static_cast<uint32_t>(chunk.column());
			const uint64_t row = static_cast<uint32_t>(chunk.row());
			return ((column << 32) | row) ^ (static_cast<uint64_t>(chunk.sheet()) * 0x9E3779B97F4A7C15ULL);
		}

		uint64_t nameKey(std::string_view name) {
			uint64_t key = 0xCBF29CE484222325ULL; // FNV-1a
			for (const char letter : name) {
				key = (key ^ static_cast<unsigned char>(letter)) * 0x100000001B3ULL;
			}
			return key;
		}
	} // namespace

	std::vector<HerdAnimal>
	herdsInChunk(const assets::EntryLibrary& library, world::ChunkCoordinate chunk, uint64_t worldSeed, const HerdGround& ground) {
		std::vector<HerdAnimal> animals;
		const auto				squares = static_cast<int>(std::floor(static_cast<double>(world::kChunkWorldSize) / kHerdSquareMeters));
		for (const assets::CreatureEntry& creature : library.creatures) {
			if (creature.herds.empty()) {
				continue;
			}
			// One generator a creature and a chunk, so adding a creature moves no other's herds.
			std::mt19937 rng(static_cast<uint32_t>(
				foundation::deriveSeed(foundation::deriveSeed(worldSeed, kHerdStream) ^ chunkKey(chunk), nameKey(creature.name))
			));
			for (int squareRow = 0; squareRow < squares; ++squareRow) {
				for (int squareColumn = 0; squareColumn < squares; ++squareColumn) {
					// Every square draws the same count whatever it holds, so one square's ground never moves another's herd.
					const double roll = drawUnit(rng);
					const double alongX = drawUnit(rng);
					const double alongY = drawUnit(rng);
					const double sizeDraw = drawUnit(rng);
					const glm::dvec2 corner(squareColumn * kHerdSquareMeters, squareRow * kHerdSquareMeters);
					const world::WorldPoint middle(chunk, corner + glm::dvec2(kHerdSquareMeters * 0.5));
					const world::Biome		biome = ground.biomeAt(middle);
					const auto row = std::ranges::find(creature.herds, biome, &assets::HerdRow::biome);
					std::array<std::array<double, 2>, assets::kMostInHerd> spreads{};
					for (auto& spread : spreads) {
						spread[0] = drawUnit(rng);
						spread[1] = drawUnit(rng);
					}
					if (row == creature.herds.end() || roll >= static_cast<double>(row->chance)) {
						continue;
					}
					const uint32_t count = row->fewest + static_cast<uint32_t>(sizeDraw * static_cast<double>(row->most - row->fewest + 1));
					const glm::dvec2 centre = corner + glm::dvec2(alongX, alongY) * kHerdSquareMeters;
					for (uint32_t member = 0; member < count; ++member) {
						const double	 angle = spreads[member][0] * 2.0 * std::numbers::pi;
						const double	 distance = std::sqrt(spreads[member][1]) * kHerdSpreadMeters;
						const glm::dvec2 inChunk = glm::clamp(
							centre + glm::dvec2(std::cos(angle), std::sin(angle)) * distance, glm::dvec2(0.0),
							glm::dvec2(static_cast<double>(world::kChunkWorldSize) - 0.001)
						);
						const world::WorldPoint point(chunk, inChunk);
						if (ground.standable(point)) {
							animals.push_back({.creature = creature.name, .point = point});
						}
					}
				}
			}
		}
		return animals;
	}

	std::vector<HerdAnimal>
	landingHerd(const assets::EntryLibrary& library, world::WorldPoint origin, uint64_t worldSeed, const HerdGround& ground) {
		const world::Biome biome = ground.biomeAt(origin);
		for (const assets::CreatureEntry& creature : library.creatures) {
			const auto row = std::ranges::find(creature.herds, biome, &assets::HerdRow::biome);
			if (row == creature.herds.end()) {
				continue;
			}
			std::mt19937	 rng(static_cast<uint32_t>(foundation::deriveSeed(worldSeed, kLandingHerdStream)));
			const double	 bearing = drawUnit(rng) * 2.0 * std::numbers::pi;
			const glm::dvec2 centre = glm::dvec2(std::cos(bearing), std::sin(bearing)) * kLandingHerdMeters;
			std::vector<HerdAnimal> animals;
			for (uint32_t member = 0; member < row->most; ++member) {
				const double angle = drawUnit(rng) * 2.0 * std::numbers::pi;
				const double distance = std::sqrt(drawUnit(rng)) * kHerdSpreadMeters;
				const world::WorldPoint point = origin + (centre + glm::dvec2(std::cos(angle), std::sin(angle)) * distance);
				if (ground.standable(point)) {
					animals.push_back({.creature = creature.name, .point = point});
				}
			}
			return animals;
		}
		return {};
	}

	std::vector<std::string> WildAnimals::load(const assets::EntryLibrary& library) {
		std::vector<Species>	 loaded;
		std::vector<std::string> errors;
		for (const assets::CreatureEntry& creature : library.creatures) {
			if (creature.name == kHumanDefinition) {
				continue;
			}
			Species					 kind{.name = creature.name, .needs = {}};
			std::vector<std::string> needErrors = kind.needs.load(library, creature.name);
			errors.insert(errors.end(), needErrors.begin(), needErrors.end());
			loaded.push_back(std::move(kind));
		}
		if (errors.empty()) {
			species = std::move(loaded);
		}
		return errors;
	}

	bool WildAnimals::isWild(std::string_view creature) const {
		return std::ranges::any_of(species, [creature](const Species& kind) { return kind.name == creature; });
	}

	EntityID WildAnimals::spawn(World& world, std::string_view creature, world::WorldPoint point) const {
		const auto kind = std::ranges::find(species, creature, &Species::name);
		if (kind == species.end()) {
			return kInvalidEntity;
		}
		const EntityID entity = world.createEntity();
		setPosition(world, entity, point);
		world.addComponent<Rotation>(entity, Rotation{0.0F});
		world.addComponent<Velocity>(entity, Velocity{{0.0F, 0.0F}});
		world.addComponent<MovementTarget>(entity, MovementTarget{.speed = kWildWalkSpeed, .active = false});
		world.addComponent<FacingDirection>(entity, FacingDirection{});
		world.addComponent<AnimationState>(entity, AnimationState{});
		world.addComponent<Appearance>(entity, Appearance{kind->name, 1.0F, {1.0F, 1.0F, 1.0F, 1.0F}});
		world.addComponent<NeedsComponent>(entity, NeedsComponent(kind->needs));
		// A route is planned over what its mover has seen, so an animal keeps the sight a route needs and no more.
		Memory memory{.owner = entity};
		memory.sightRadius = kWildSightMeters;
		world.addComponent<Memory>(entity, std::move(memory));
		world.addComponent<Inventory>(entity, Inventory{});
		world.addComponent<Task>(entity, Task{});
		world.addComponent<DecisionTrace>(entity, DecisionTrace{});
		world.addComponent<SourceReachMemo>(entity, SourceReachMemo{});
		world.addComponent<Action>(entity, Action{});
		world.addComponent<AgentRadius>(entity, AgentRadius{});
		world.addComponent<WildAnimal>(entity, WildAnimal{});
		return entity;
	}

} // namespace ecs
