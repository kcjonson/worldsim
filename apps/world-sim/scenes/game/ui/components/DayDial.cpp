#include "DayDial.h"

#include "scenes/shared/SalalUi.h"

#include <cedar/primitives/Primitives.h>
#include <sitka/Context.h>

#include <algorithm>
#include <cmath>
#include <numbers>

namespace world_sim {

	namespace {
		constexpr float kArcRadius = 10.0F;
		constexpr float kHorizonY = 13.0F;
		constexpr float kSunRadius = 2.5F;
		constexpr float kArcWidth = 1.0F;
		// How far under the horizon the sun is drawn at its lowest, as a share of the arc's radius: the dial keeps
		// its height, and a sun set deep reads the same as one set just now.
		constexpr float kLowestDrawnElevation = 0.45F;

		cedar::Color faded(cedar::Color color, float alpha) {
			color.a *= alpha;
			return color;
		}
	} // namespace

	DayDial::DayDial(const Args& /*args*/) {}

	void DayDial::onMount() { setSize({kWidth, kHeight}); }

	void DayDial::setSun(ecs::DayPhase newPhase, float newElevationRadians, float newHourAngleRadians) {
		phase = newPhase;
		elevationRadians = newElevationRadians;
		hourAngleRadians = newHourAngleRadians;
	}

	void DayDial::render() {
		const sitka::Theme& theme = getContext()->getTheme();
		const float			alpha = opacity();
		const int32_t		key = drawKey();
		const cedar::Vec2	centre{size.x * 0.5F, kHorizonY};

		cedar::Primitives::drawArc({
			.center = centre,
			.innerRadius = kArcRadius - (kArcWidth * 0.5F),
			.outerRadius = kArcRadius + (kArcWidth * 0.5F),
			.startAngle = std::numbers::pi_v<float>,
			.sweep = std::numbers::pi_v<float>,
			.color = faded(theme.get(tokens::color::lineEdge), alpha),
			.key = key,
		});
		cedar::Primitives::drawLine({
			.start = {0.0F, kHorizonY},
			.end = {size.x, kHorizonY},
			.style = {.color = faded(theme.get(tokens::color::textFaint), alpha), .width = kArcWidth},
			.key = key,
		});

		const float height = std::clamp(elevationRadians / (std::numbers::pi_v<float> * 0.5F), -kLowestDrawnElevation, 1.0F);
		const cedar::Vec2 sun{centre.x + (kArcRadius * std::sin(hourAngleRadians)), centre.y - (kArcRadius * height)};
		const bool		  up = phase == ecs::DayPhase::Day || phase == ecs::DayPhase::PolarDay;
		const bool		  twilight = phase == ecs::DayPhase::Dawn || phase == ecs::DayPhase::Dusk;
		const sitka::ColorToken color = up ? tokens::color::statusWarn : (twilight ? tokens::color::data : tokens::color::textFaint);
		cedar::Primitives::drawCircle({.center = sun, .radius = kSunRadius, .style = {.fill = faded(theme.get(color), alpha)}, .key = key});
	}

} // namespace world_sim
