#include "WorkRowLabel.h"

#include "scenes/shared/SalalUi.h"

#include <sitka/Context.h>
#include <sitka/shapes/Text.h>

namespace world_sim {

	namespace {

		constexpr float kIndent = 16.0F;
		constexpr float kPad = 4.0F;
		constexpr float kLeftPad = 1.0F; // the table leaves its focus ring the rest
		constexpr float kChevron = 12.0F;
		constexpr float kGap = 6.0F;

		const char* chevronFor(bool folded) {
			return folded ? "chevronRight" : "chevronDown";
		}

	} // namespace

	WorkRowLabel::WorkRowLabel(const Args& args)
		: row(args.row),
		  onFold(args.onFold) {}

	void WorkRowLabel::onMount() {
		const sitka::Theme& theme = getContext()->getTheme();
		setStyle({.backgroundColor = cedar::Color{0.0F, 0.0F, 0.0F, 0.0F}, .borderRadius = theme.get(tokens::radius::rXs)});
		sitka::Layout line = getLayout();
		line.display = sitka::Display::Flex;
		line.gap = kGap;
		line.padding = {0.0F, kPad, 0.0F, kLeftPad + (kIndent * static_cast<float>(row.depth))};
		line.alignItems = sitka::AlignItems::Center;
		setLayout(line);
		if (!row.hasRowsUnder) {
			setPointerEvents(sitka::PointerEvents::None);
		}
		Control::onMount();
		if (row.hasRowsUnder) {
			chevron = addChild<sitka::Icon>({
				.size = {kChevron, kChevron},
				.style = {.color = theme.get(tokens::color::textDim)},
				.name = chevronFor(row.folded),
			});
		} else {
			setFocusable(false); // a control makes itself focusable as it mounts
			addChild<sitka::Component>({.size = {kChevron, kChevron}, .pointerEvents = sitka::PointerEvents::None});
		}
		addChild<sitka::Text>({
			.style = world_sim::text(
				theme, {.size = tokens::fontSize::fsSm, .color = row.depth == 0 ? tokens::color::textBright : tokens::color::text}
			),
			.text = row.label,
		});
	}

	void WorkRowLabel::setFolded(bool folded) {
		if (row.folded != folded) {
			row.folded = folded;
			chevron.get()->setName(chevronFor(folded));
		}
	}

	void WorkRowLabel::activate() {
		if (row.hasRowsUnder) {
			onFold();
		}
	}

} // namespace world_sim
