#include "world/coordinates/ExactFunctions.h"

#include <cassert>
#include <cmath> // std::floor, std::ldexp and std::abs only: exact on every platform

namespace world::exact {

	namespace {

		constexpr double kQuarterPi = 0.78539816339744830962;
		constexpr double kTangentOfEighthPi = 0.41421356237309504880;
		constexpr double kPerLn2 = 1.44269504088896340736;
		// ln 2 in two parts, the first with its last 21 bits zero, so a whole number of them is exact.
		constexpr double kLn2High = 6.93147180369123816490e-01;
		constexpr double kLn2Low = 1.90821492927058770002e-10;

	} // namespace

	// Each series is summed from its smallest term, and its leading term is added last, so the answer takes that one
	// rounding and little else.

	double exponential(double x) {
		assert(x >= -700.0 && x <= 700.0);
		const double doublings = std::floor(x * kPerLn2 + 0.5);
		const double rest = (x - doublings * kLn2High) - doublings * kLn2Low; // within ln 2 / 2 of zero
		double		 tail = 1.0;
		for (int term = 17; term >= 3; --term) {
			tail = 1.0 + tail * rest / static_cast<double>(term);
		}
		return std::ldexp(1.0 + (rest + rest * rest * 0.5 * tail), static_cast<int>(doublings));
	}

	SineCosine sineCosine(double radians) {
		assert(std::abs(radians) <= kQuarterPi * (1.0 + 1e-12));
		const double squared = radians * radians;
		double		 sineTail = 1.0;
		double		 cosineTail = 1.0;
		for (int term = 20; term >= 4; term -= 2) {
			const double divisor = static_cast<double>(term);
			sineTail = 1.0 - sineTail * squared / (divisor * (divisor + 1.0));
			cosineTail = 1.0 - cosineTail * squared / (divisor * (divisor - 1.0));
		}
		return {
			.sine = radians - radians * squared / 6.0 * sineTail,
			.cosine = 1.0 - squared * 0.5 * cosineTail,
		};
	}

	double arctangent(double ratio) {
		assert(std::abs(ratio) <= 1.0);
		// Past an eighth of pi the angle is measured from a quarter of pi, so the series below always runs on a ratio
		// within tan(pi/8), whose 21 odd terms are past a double's precision.
		const double magnitude = std::abs(ratio);
		const bool	 fromQuarterPi = magnitude > kTangentOfEighthPi;
		const double reduced = fromQuarterPi ? (magnitude - 1.0) / (magnitude + 1.0) : magnitude;
		const double squared = reduced * reduced;
		double		 tail = 0.0;
		for (int term = 43; term >= 3; term -= 2) {
			tail = squared * (1.0 / static_cast<double>(term) - tail);
		}
		const double fromReference = reduced - reduced * tail;
		const double angle = fromQuarterPi ? kQuarterPi + fromReference : fromReference;
		return ratio < 0.0 ? -angle : angle;
	}

} // namespace world::exact
