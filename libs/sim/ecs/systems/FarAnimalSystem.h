#pragma once

// Wild animals too far from every colonist to be seen are updated in turns, twice a second of play, each time by all the
// time since his last turn (docs/technical/far-simulation.md 3.1). Everybody else is updated in every update.

#include "../EntityID.h"
#include "../ISystem.h"

#include <ticks/Tick.h>

#include <glm/vec3.hpp>

#include <cstdint>
#include <vector>

namespace ecs {

	class World;

	/// Whether `entity` is a far animal whose turn it isn't, so that this update leaves it alone.
	[[nodiscard]] bool isBetweenTurns(const World& world, EntityID entity);

	/// The seconds `entity` is to be taken on by in this update, of `deltaTime`: for a far animal, all since his last turn.
	[[nodiscard]] float stepOf(const World& world, EntityID entity, float deltaTime);

	/// Whether `entity` is an animal updated in turns: too far off to push anybody or be pushed.
	[[nodiscard]] bool isFarAnimal(const World& world, EntityID entity);

	/// Whether `entity` is a far animal, or one just come near who catches up in this update: what he walks into stops him too
	/// late, so he never walks on along a route being asked again.
	[[nodiscard]] bool isUpdatedInTurns(const World& world, EntityID entity);

	/// Says which animals are far, and whose turn it is. Priority 43, before whatever reads where anybody stands.
	class FarAnimalSystem : public ISystem {
	  public:
		/// The updates from one turn of a far animal to his next.
		static constexpr std::uint32_t kTurnUpdates = ticks::updatesFor(0.5);

		void update(float deltaTime) override;

		[[nodiscard]] int		  priority() const override { return 43; }
		[[nodiscard]] const char* name() const override { return "FarAnimals"; }

	  private:
		struct Person {
			glm::dvec3 direction;	  // from the planet's centre, a unit long
			double	   reachMeters;	  // sight, and all he walks in a turn
		};

		void gatherPeople(double turnSeconds);
		/// The creatures somebody works on or walks to.
		void gatherWanted();
		[[nodiscard]] bool isNearAnybody(EntityID animal, double turnSeconds) const;

		std::vector<Person>	  people;
		std::vector<EntityID> wanted;
	};

} // namespace ecs
