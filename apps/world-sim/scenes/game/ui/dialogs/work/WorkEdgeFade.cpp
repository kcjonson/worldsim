#include "WorkEdgeFade.h"

#include <sitka/Context.h>
#include <sitka/theme/Tokens.h>

#include <cedar/primitives/Primitives.h>

namespace world_sim {

	void WorkEdgeFade::render() {
		cedar::Color panel = getContext()->getTheme().get(sitka::tokens::color::surface::overlay);
		panel.a *= opacity();
		cedar::Color clear = panel;
		clear.a = 0.0F;
		const bool left = side == Side::Left;
		cedar::Primitives::drawRect({
			.bounds = {0.0F, 0.0F, getSize().x, getSize().y},
			.style =
				{.fill = panel,
				 .gradient = cedar::LinearGradient{.from = left ? panel : clear, .to = left ? clear : panel, .horizontal = true}},
			.key = drawKey(),
		});
	}

} // namespace world_sim
