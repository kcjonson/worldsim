#include "FarAnimalSystem.h"

#include "../EntityPosition.h"
#include "../World.h"
#include "../components/Colonist.h"
#include "../components/Location.h"
#include "../components/Memory.h"
#include "../components/Movement.h"
#include "../components/Task.h"
#include "../components/WildAnimal.h"

#include <world/coordinates/WorldGrid.h>

#include <glm/geometric.hpp>

#include <algorithm>
#include <functional>
#include <optional>

namespace ecs {

	namespace {
		// Past sight, for the bodies and for what sight is built ahead of a walk.
		constexpr double kMarginMeters = 4.0;
		// Above any ground's speed scale.
		constexpr double kFastestGround = 1.25;

		glm::dvec3 directionOf(const world::WorldPoint& point) {
			return glm::normalize(glm::dvec3(geometry::globe::directionOf(point.place())));
		}

		double walkedIn(const World& world, EntityID mover, double seconds) {
			const auto* movement = world.getComponent<MovementTarget>(mover);
			return movement != nullptr ? static_cast<double>(movement->speed) * kFastestGround * seconds : 0.0;
		}
	} // namespace

	bool isBetweenTurns(const World& world, EntityID entity) {
		const auto* animal = world.getComponent<WildAnimal>(entity);
		return animal != nullptr && animal->step == 0.0F;
	}

	float stepOf(const World& world, EntityID entity, float deltaTime) {
		const auto* animal = world.getComponent<WildAnimal>(entity);
		return animal != nullptr ? animal->step.value_or(deltaTime) : deltaTime;
	}

	bool isFarAnimal(const World& world, EntityID entity) {
		const auto* animal = world.getComponent<WildAnimal>(entity);
		return animal != nullptr && animal->isFar;
	}

	bool isUpdatedInTurns(const World& world, EntityID entity) {
		const auto* animal = world.getComponent<WildAnimal>(entity);
		return animal != nullptr && (animal->isFar || animal->step.has_value());
	}

	void FarAnimalSystem::update(float deltaTime) {
		const double		turnSeconds = static_cast<double>(deltaTime) * kTurnUpdates;
		const std::uint64_t now = world->updateNumber();
		gatherPeople(turnSeconds);
		gatherWanted();
		for (auto [entity, animal] : world->view<WildAnimal>()) {
			const bool isWanted = std::ranges::binary_search(wanted, entity);
			// By his key, which a saved game keeps: never by his entity.
			const bool isHisTurn = (now + std::hash<AnimalKey>{}(animal.key)) % kTurnUpdates == 0;
			if (!isHisTurn && !(isWanted && animal.isFar)) {
				animal.step = animal.isFar ? std::optional(0.0F) : std::nullopt;
				continue;
			}
			// One who comes near is brought up to now in the same update, while nobody can see him yet.
			animal.step = animal.isFar ? std::optional(static_cast<float>(now - animal.steppedAt) * deltaTime) : std::nullopt;
			animal.steppedAt = now;
			animal.isFar = !isWanted && !isNearAnybody(entity, turnSeconds);
		}
	}

	void FarAnimalSystem::gatherPeople(double turnSeconds) {
		people.clear();
		for (auto [entity, colonist, location] : world->view<Colonist, Location>()) {
			const auto*	 memory = world->getComponent<Memory>(entity);
			const double sight = static_cast<double>(memory != nullptr ? memory->sightRadius : kDefaultSightRadius);
			people.push_back({.direction = directionOf(location.point), .reachMeters = sight + walkedIn(*world, entity, turnSeconds) + kMarginMeters});
		}
	}

	void FarAnimalSystem::gatherWanted() {
		wanted.clear();
		for (auto [entity, colonist, task] : world->view<Colonist, Task>()) {
			for (const ChainTarget* target : {&task.chain.target, &task.chain.source, &task.chain.destination, &task.chain.stepTarget}) {
				if (target->kind() == ChainTarget::Kind::Mover) {
					wanted.push_back(target->entity());
				}
			}
		}
		std::ranges::sort(wanted);
	}

	bool FarAnimalSystem::isNearAnybody(EntityID animal, double turnSeconds) const {
		const world::WorldPoint standing = placeOf(*world, animal);
		if (!standing.isSomewhere()) {
			return true;
		}
		const double	 radiusMeters = static_cast<double>(world::WorldGrid::active().planet().radiusMillimeters()) / 1000.0;
		const double	 walked = walkedIn(*world, animal, turnSeconds);
		const glm::dvec3 direction = directionOf(standing);
		// Straight through the ground: never longer than along it.
		return std::ranges::any_of(people, [&](const Person& person) {
			return glm::distance(person.direction, direction) * radiusMeters <= person.reachMeters + walked;
		});
	}

} // namespace ecs
