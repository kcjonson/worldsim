#include "world/generation/GroveShape.h"

#include <algorithm>

namespace world::grove {

	float smooth01(float a, float b, float v) {
		const float t = std::clamp((v - a) / (b - a), 0.0F, 1.0F);
		return t * t * (3.0F - 2.0F * t);
	}

	float thicketWeight(float grove) {
		return smooth01(kThicketBandLo, kThicketBandHi, grove);
	}

	float gladeWeight(float grove) {
		return smooth01(kGladeBandLo, kGladeBandHi, grove);
	}

} // namespace world::grove
