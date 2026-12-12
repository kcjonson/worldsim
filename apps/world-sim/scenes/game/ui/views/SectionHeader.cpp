#include "SectionHeader.h"

#include <sitka/Context.h>

namespace world_sim {

	SectionHeader::SectionHeader(const Args& args)
		: sitka::Text({.text = args.text}),
		  fontSize(args.fontSize),
		  color(args.color) {}

	void SectionHeader::onMount() {
		setStyle(world_sim::text(getContext()->getTheme(), {.size = fontSize, .color = color}).extend(getDeclaredStyle()));
	}

} // namespace world_sim
