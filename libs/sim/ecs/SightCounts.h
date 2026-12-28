#pragma once

// Where VisionSystem's time goes, part by part, and how many looks could have found nothing new, both counted only
// while World::timesMovers (docs/technical/simulation-threading.md, Getting the numbers).

#include "SystemCosts.h"

#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>

namespace ecs {

	enum class SightPart : uint8_t {
		Walls,		///< taking in the walls, doors, and placed bodies that came or went
		Index,		///< indexing everything with an Appearance
		Shapes,		///< finding whose sight shape is due and building it
		Remembered, ///< what he remembers near him: taking in what left the placement and his memory, and whether it is still there
		Plants,		///< placed entities near him that he doesn't know: gathering them, and which he sees
		Things,		///< piles, items, furniture, and movers in reach
		Shore		///< the same of shore points
	};
	inline constexpr std::array kSightPartNames{"walls", "index", "shapes", "remembered", "plants", "things", "shore"};
	static_assert(kSightPartNames.size() == static_cast<std::size_t>(SightPart::Shore) + 1, "a name for every part");

	struct SightCounts {
		uint64_t passes = 0;
		uint64_t looks = 0;		 ///< everybody's, animals too
		uint64_t stoodStill = 0; ///< by somebody exactly where he was at his last look
		uint64_t unchanged = 0;	 ///< of those, with nothing but movers changed that the look reads
		double	 milliseconds = 0.0; ///< all of the system's updates, those between passes too, but for the counting
		double	 countingMilliseconds = 0.0; ///< telling the unchanged looks apart, which nobody pays while not counting
		std::array<double, kSightPartNames.size()> partMilliseconds{};

		[[nodiscard]] double&		of(SightPart part) { return partMilliseconds[static_cast<std::size_t>(part)]; }
		[[nodiscard]] const double& of(SightPart part) const { return partMilliseconds[static_cast<std::size_t>(part)]; }
	};

	/// Splits the time it lives among the parts: each charge takes all since the one before. Reads no clock when there are
	/// no counts to add to.
	class SightClock {
	  public:
		explicit SightClock(SightCounts* counts)
			: counts(counts) {
			if (counts != nullptr) {
				start = std::chrono::steady_clock::now();
				charged = start;
			}
		}
		~SightClock() {
			if (counts != nullptr) {
				counts->milliseconds += millisecondsSince(start) - countingMilliseconds;
			}
		}
		SightClock(const SightClock&) = delete;
		SightClock& operator=(const SightClock&) = delete;

		void charge(SightPart part) {
			if (counts != nullptr) {
				counts->of(part) += lap();
			}
		}
		void chargeCounting() {
			if (counts != nullptr) {
				const double milliseconds = lap();
				counts->countingMilliseconds += milliseconds;
				countingMilliseconds += milliseconds;
			}
		}

	  private:
		double lap() {
			const auto	 now = std::chrono::steady_clock::now();
			const double milliseconds = std::chrono::duration<double, std::milli>(now - charged).count();
			charged = now;
			return milliseconds;
		}

		SightCounts*						  counts;
		std::chrono::steady_clock::time_point start;
		std::chrono::steady_clock::time_point charged;
		double								  countingMilliseconds = 0.0;
	};

} // namespace ecs
