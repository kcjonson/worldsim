#include "assets/MotionEval.h"

#include <algorithm>
#include <cmath>

namespace assets {
	namespace {
		constexpr float kTwoPi = 6.28318530717958647692F;

		float waveValue(MotionWave wave, float x) {
			// x is in cycles; one period = 1.0.
			const float t = x - std::floor(x); // wrap to [0,1)
			if (wave == MotionWave::Triangle) {
				// Triangle in [-1,1]: 0->0, 0.25->1, 0.5->0, 0.75->-1, 1->0.
				if (t < 0.25F) {
					return 4.0F * t;
				}
				if (t < 0.75F) {
					return 2.0F - 4.0F * t;
				}
				return 4.0F * t - 4.0F;
			}
			const float sine = std::sin(kTwoPi * t);
			return wave == MotionWave::HalfSine ? std::max(sine, 0.0F) : sine;
		}

		PartTransform driverTransform(const MotionDriver& driver, float value) {
			switch (driver.channel) {
				case MotionChannel::Rotation: {
					const float cosine = std::cos(value);
					const float sine = std::sin(value);
					return PartTransform::linearAbout(glm::mat2(cosine, sine, -sine, cosine), driver.pivot);
				}
				case MotionChannel::PosX:
					return {.translate = {value, 0.0F}};
				case MotionChannel::PosY:
					return {.translate = {0.0F, value}};
				case MotionChannel::ScaleX:
					return PartTransform::linearAbout(glm::mat2(1.0F + value, 0.0F, 0.0F, 1.0F), driver.pivot);
				case MotionChannel::ScaleY:
					return PartTransform::linearAbout(glm::mat2(1.0F, 0.0F, 0.0F, 1.0F + value), driver.pivot);
			}
			return {};
		}
	} // namespace

	void evaluateClip(const MotionClip& clip, float phase, std::unordered_map<std::string, PartTransform>& out) {
		for (const MotionDriver& driver : clip.drivers) {
			const float value = driver.offset + driver.amp * waveValue(driver.wave, driver.freq * phase + driver.phaseOffset);
			PartTransform& part = out[driver.part];
			part = part.then(driverTransform(driver, value));
		}
	}

	PartTransform evaluateBody(const MotionClip& clip, float phase) {
		PartTransform	   body;
		const std::string* part = nullptr;
		for (const MotionDriver& driver : clip.drivers) {
			if (!driver.wholeBody) {
				continue;
			}
			// Every part carries the same whole-body drives; one part's are the body's.
			if (part == nullptr) {
				part = &driver.part;
			} else if (driver.part != *part) {
				continue;
			}
			const float value = driver.offset + driver.amp * waveValue(driver.wave, driver.freq * phase + driver.phaseOffset);
			body = body.then(driverTransform(driver, value));
		}
		return body;
	}

} // namespace assets
