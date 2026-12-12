#include "SocialTabView.h"
#include "TabStyles.h"

#include <sitka/Context.h>
#include <sitka/shapes/Text.h>

namespace world_sim {

	void SocialTabView::onMount() {
		const sitka::Theme& theme = getContext()->getTheme();
		sitka::Layout		 column = getLayout();
		column.display = sitka::Display::Flex;
		column.flexDirection = sitka::FlexDirection::Column;
		column.gap = theme.get(tokens::spacing::space2);
		setLayout(column);
		addChild<sitka::Text>({.style = tabs::labelText(theme), .text = "Relationships"});
		addChild<sitka::Text>({.style = tabs::mutedText(theme), .text = "Not yet tracked"});
		addChild<sitka::Text>({.style = tabs::smallText(theme), .text = "Future: Opinion modifiers, social interactions"});
	}

	void SocialTabView::update(const SocialData& /*data*/) {}

} // namespace world_sim
