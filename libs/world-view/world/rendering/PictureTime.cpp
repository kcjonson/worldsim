#include "PictureTime.h"

#include <algorithm>

namespace worldview {

	namespace {
		constexpr double kBehindSeconds = 0.05; // of real time
		constexpr double kChangeSeconds = 0.2;	// of real time
	} // namespace

	double PictureTime::advance(const Frame& frame) {
		if (frame.timesNormal <= 0.0) {
			return shown;
		}
		if (const double wanted = kBehindSeconds * frame.timesNormal; wanted != behindAfter) {
			behindBefore = behind;
			behindAfter = wanted;
			secondsSinceChange = 0.0;
		}
		secondsSinceChange += frame.realSeconds;
		const double share = std::min(1.0, secondsSinceChange / kChangeSeconds);
		behind = behindBefore + (behindAfter - behindBefore) * share;
		shown = std::max(shown, std::min(frame.played - behind, frame.latest));
		return shown;
	}

} // namespace worldview
