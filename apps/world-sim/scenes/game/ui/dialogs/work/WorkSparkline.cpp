#include "WorkSparkline.h"

#include "scenes/game/ui/dialogs/WorkPrioritiesModel.h"
#include "scenes/shared/SalalUi.h"

#include <sitka/Context.h>

#include <cedar/primitives/Primitives.h>

#include <algorithm>

namespace world_sim {

	namespace {

		constexpr float		  kInset = 2.0F; // the dot's own reach
		constexpr float		  kLineWidth = 1.25F;
		constexpr float		  kDotRadius = 1.75F;
		constexpr std::size_t kLeastSteps = 24 / WorkPrioritiesModel::kTrendHours; // a day's

	} // namespace

	void WorkSparkline::setTrend(const std::vector<uint32_t>& trend) {
		points.clear();
		if (trend.size() < 2) {
			return;
		}
		const auto [least, most] = std::ranges::minmax(trend);
		const float width = getSizeSpec().width.value;
		const float height = getSizeSpec().height.value - (2.0F * kInset);
		const float step = (width - (2.0F * kInset)) / static_cast<float>(std::max(trend.size() - 1, kLeastSteps));
		for (std::size_t index = 0; index < trend.size(); ++index) {
			const float share = least == most ? 0.5F : static_cast<float>(trend[index]) / static_cast<float>(most);
			points.push_back({width - kInset - (step * static_cast<float>(trend.size() - 1 - index)), kInset + (height * (1.0F - share))});
		}
	}

	void WorkSparkline::render() {
		if (points.empty()) {
			return;
		}
		const auto drawn = [&](sitka::ColorToken token) {
			cedar::Color color = getContext()->getTheme().get(token);
			color.a *= opacity();
			return color;
		};
		cedar::Primitives::drawPolyline(
			{.points = points, .width = kLineWidth, .color = drawn(tokens::color::textDim), .key = drawKey()}
		);
		cedar::Primitives::drawCircle(
			{.center = points.back(), .radius = kDotRadius, .style = {.fill = drawn(tokens::color::textBright)}, .key = drawKey()}
		);
	}

} // namespace world_sim
