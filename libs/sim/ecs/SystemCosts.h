#pragma once

// What each system costs, added up over the updates since the last reset, and what one mover costs in it.
// World::update fills it; docs/technical/simulation-threading.md (Cost) says how it is read.

#include <chrono>
#include <cstdint>

// Enable ECS system timing (set to 0 for release builds if profiling not needed)
#ifndef ECS_ENABLE_SYSTEM_TIMING
#define ECS_ENABLE_SYSTEM_TIMING 1
#endif

namespace ecs {

	enum class MoverKind : uint8_t { Colonist, Animal };

	/// The time spent on movers of one kind, one visit for each mover a system's loop came to.
	struct MoverCost {
		uint64_t visits = 0;
		double	 milliseconds = 0.0;
	};

	struct SystemCost {
		const char* name = "";
		uint64_t	updates = 0;
		double		updateMilliseconds = 0.0;
		double		longestUpdateMilliseconds = 0.0;
		double		endTickMilliseconds = 0.0;
		/// Filled only while World::timeMovers is on, and only by the systems whose loops time their movers.
		MoverCost colonists;
		MoverCost animals;

		[[nodiscard]] MoverCost& of(MoverKind kind) { return kind == MoverKind::Animal ? animals : colonists; }
	};

	[[nodiscard]] inline double millisecondsSince(std::chrono::steady_clock::time_point start) {
		return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
	}

	/// Adds the time it lives to a mover's cost. Reads no clock when there is none to add to.
	class MoverTimer {
	  public:
#if ECS_ENABLE_SYSTEM_TIMING
		explicit MoverTimer(MoverCost* cost)
			: cost(cost) {
			if (cost != nullptr) {
				start = std::chrono::steady_clock::now();
			}
		}
		~MoverTimer() {
			if (cost != nullptr) {
				++cost->visits;
				cost->milliseconds += millisecondsSince(start);
			}
		}
#else
		explicit MoverTimer(MoverCost* /*cost*/) {}
#endif
		MoverTimer(const MoverTimer&) = delete;
		MoverTimer& operator=(const MoverTimer&) = delete;

	  private:
#if ECS_ENABLE_SYSTEM_TIMING
		MoverCost*							  cost;
		std::chrono::steady_clock::time_point start;
#endif
	};

} // namespace ecs
