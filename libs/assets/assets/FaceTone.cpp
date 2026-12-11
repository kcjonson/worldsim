#include "assets/FaceTone.h"

#include <cmath>
#include <numbers>

namespace assets {

	float faceTone(glm::vec2 outwardNormal, const ViewConfig& config) {
		const double bearing =
			std::fmod(std::atan2(static_cast<double>(outwardNormal.x), -static_cast<double>(outwardNormal.y)) * 180.0 / std::numbers::pi + 360.0, 360.0);
		const double lightTurn = static_cast<double>(config.lightAzimuthDegrees) - static_cast<double>(config.toneReferenceAzimuthDegrees);
		const double turned = std::fmod(bearing - lightTurn + 720.0, 360.0);
		const std::vector<ToneAnchor>& anchors = config.toneAnchors;
		if (anchors.empty()) {
			return 1.0F; // no config loaded yet
		}
		if (turned <= anchors.front().bearingDegrees) {
			return anchors.front().tone;
		}
		for (std::size_t index = 1; index < anchors.size(); ++index) {
			if (turned <= anchors[index].bearingDegrees) {
				const ToneAnchor& before = anchors[index - 1];
				const ToneAnchor& after = anchors[index];
				const double	  along = (turned - before.bearingDegrees) / (after.bearingDegrees - before.bearingDegrees);
				return static_cast<float>(before.tone + (after.tone - before.tone) * along);
			}
		}
		return anchors.back().tone;
	}

} // namespace assets
