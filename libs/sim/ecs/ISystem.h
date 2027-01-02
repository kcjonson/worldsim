#pragma once

namespace ecs {

	class World;

	/// Base interface for all ECS systems.
	/// Systems process entities with specific component combinations.
	class ISystem {
	  public:
		virtual ~ISystem() = default;

		/// Called once each update of the world
		/// @param deltaTime Seconds of play the update covers (ticks::kSeconds in a game)
		virtual void update(float deltaTime) = 0;

		/// Called once per World::update after every system's update, for work that must not
		/// start until nothing else in the tick can read what it changes.
		virtual void endTick() {}

		/// Get the priority of this system. Lower values run first.
		/// Recommended ranges:
		/// - 0-99: Input handling
		/// - 100-199: AI and movement decisions
		/// - 200-299: Physics and position updates
		/// - 300-899: Game logic
		/// - 900-999: Rendering preparation
		[[nodiscard]] virtual int priority() const = 0;

		/// Get the name of this system (for debugging/profiling)
		[[nodiscard]] virtual const char* name() const = 0;

		/// Set the world reference (called by World::registerSystem)
		void setWorld(World* newWorld) { world = newWorld; }

	  protected:
		World* world = nullptr;
	};

} // namespace ecs
