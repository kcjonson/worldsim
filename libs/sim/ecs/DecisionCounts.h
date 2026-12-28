#pragma once

// How often AIDecisionSystem decides, what for, and how many of those decisions changed anything: what letting
// movers sleep until something wakes them would save (docs/technical/simulation-threading.md).

#include "SystemCosts.h"
#include "components/Action.h"
#include "components/Movement.h"
#include "components/Task.h"

#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <limits>

namespace ecs {

	struct DecisionCount {
		uint64_t made = 0;
		uint64_t changed = 0;
		double	 milliseconds = 0.0; ///< of those made while World::timesMovers

		DecisionCount& operator+=(const DecisionCount& other) {
			made += other.made;
			changed += other.changed;
			milliseconds += other.milliseconds;
			return *this;
		}
	};

	class DecisionCounts {
	  public:
		[[nodiscard]] DecisionCount&	   of(MoverKind kind, DecisionCause cause) { return counts[slot(kind, cause)]; }
		[[nodiscard]] const DecisionCount& of(MoverKind kind, DecisionCause cause) const { return counts[slot(kind, cause)]; }

		[[nodiscard]] DecisionCount total(MoverKind kind) const {
			DecisionCount sum;
			for (std::size_t cause = 0; cause < kDecisionCauses; ++cause) {
				sum += of(kind, static_cast<DecisionCause>(cause));
			}
			return sum;
		}

		/// Times AIDecisionSystem built its claim index from every task: at most once an update, and none in one where nobody read it.
		void				   countClaimIndexBuild() { ++claimIndexBuildCount; }
		[[nodiscard]] uint64_t claimIndexBuilds() const { return claimIndexBuildCount; }

	  private:
		[[nodiscard]] static std::size_t slot(MoverKind kind, DecisionCause cause) {
			return static_cast<std::size_t>(kind) * kDecisionCauses + static_cast<std::size_t>(cause);
		}

		std::array<DecisionCount, 2 * kDecisionCauses> counts{};
		uint64_t									   claimIndexBuildCount = 0;
	};

	/// Counts the decision it lives through: changed when the mover ends it at another job, bound elsewhere, or with
	/// its action started or stopped, or put something down and asked to decide again.
	class DecisionTally {
	  public:
		struct Mover {
			const Task&			  task;
			const MovementTarget& movement;
			const Action*		  action;
		};

		DecisionTally(DecisionCount& count, const Mover& mover, bool timed)
			: count(count),
			  mover(mover),
			  before(doing()),
			  timed(timed) {
			if (timed) {
				start = std::chrono::steady_clock::now();
			}
		}
		~DecisionTally() {
			++count.made;
			if (mover.task.timeSinceEvaluation == std::numeric_limits<float>::max() || doing() != before) {
				++count.changed;
			}
			if (timed) {
				count.milliseconds += millisecondsSince(start);
			}
		}
		DecisionTally(const DecisionTally&) = delete;
		DecisionTally& operator=(const DecisionTally&) = delete;

	  private:
		struct Doing {
			// 0 with no chain: holding with nothing to do takes a new instance id every time.
			uint64_t		  instanceId = 0;
			world::WorldPoint target;
			bool			  walks = false;
			bool			  acts = false;

			bool operator==(const Doing&) const = default;
		};

		[[nodiscard]] Doing doing() const {
			const bool atWork = mover.task.isActive();
			return {
				.instanceId = atWork ? mover.task.instanceId : 0,
				.target = atWork ? mover.task.targetPosition : world::WorldPoint{},
				.walks = mover.movement.active,
				.acts = mover.action != nullptr && mover.action->isActive()
			};
		}

		DecisionCount&						  count;
		Mover								  mover;
		Doing								  before;
		bool								  timed;
		std::chrono::steady_clock::time_point start;
	};

} // namespace ecs
