#include "StorageTableParts.h"

#include "scenes/shared/SalalUi.h"

#include <sitka/Context.h>

namespace world_sim::storage_table {

	namespace {
		constexpr float kCellGap = 12.0F;
	} // namespace

	sitka::Style cellText(const sitka::Theme& theme, sitka::ColorToken color) {
		return world_sim::text(theme, {.size = tokens::fontSize::fsSm, .color = color});
	}

	sitka::Style headingText(const sitka::Theme& theme) {
		return world_sim::text(theme, {.size = tokens::fontSize::fsXs, .color = tokens::color::textDim});
	}

	sitka::Style categoryText(const sitka::Theme& theme, sitka::ColorToken color) {
		return world_sim::text(theme, {.family = sitka::tokens::font::family::display, .size = tokens::fontSize::fsSm, .color = color});
	}

	sitka::Edges categoryMargin(const sitka::Theme& theme, bool isFirst) {
		return {isFirst ? 0.0F : theme.get(tokens::spacing::space15), 0.0F, 0.0F, 0.0F};
	}

	void setCell(sitka::Text& cell, const sitka::Theme& theme, const std::string& text) {
		cell.setText(text.empty() ? "-" : text);
		cell.setStyle(
			text.empty() ? world_sim::text(theme, {.size = tokens::fontSize::fs2xs, .color = tokens::color::textFaint})
						 : cellText(theme, tokens::color::text)
		);
	}

	sitka::Ref<sitka::Text> addCell(sitka::Component& row, const sitka::Theme& theme, float width) {
		const sitka::Ref<sitka::Text> cell =
			row.addChild<sitka::Text>({.size = {width, sitka::kAuto}, .wrap = true, .overflowWrap = sitka::OverflowWrap::BreakWord});
		setCell(*cell.get(), theme, {});
		return cell;
	}

	sitka::Layout rowLayout(sitka::Edges padding) {
		return {.display = sitka::Display::Flex, .gap = kCellGap, .padding = padding, .alignItems = sitka::AlignItems::Center};
	}

	void layOut(sitka::Component& table) {
		sitka::Layout column = table.getLayout();
		column.display = sitka::Display::Flex;
		column.flexDirection = sitka::FlexDirection::Column;
		table.setLayout(column);
	}

	sitka::Ref<sitka::Rectangle> addRule(sitka::Component& table) {
		const sitka::Theme& theme = table.getContext()->getTheme();
		return table.addChild<sitka::Rectangle>({
			.size = {sitka::kAuto, theme.get(tokens::border::bw)},
			.margin = {theme.get(tokens::spacing::space1), 0.0F, 0.0F, 0.0F},
			.layout = {.flexShrink = 0.0F},
			.style = {.backgroundColor = theme.get(tokens::color::lineHairline)},
		});
	}

	sitka::Ref<sitka::Component> addRows(sitka::Component& table, const std::string& id, float padding) {
		return table.addChild<sitka::Component>({
			.id = id,
			.size = {sitka::kAuto, 0.0F},
			.layout =
				{.display = sitka::Display::Flex,
				 .flexDirection = sitka::FlexDirection::Column,
				 .padding = {padding, kScrollbarReserve, padding, padding},
				 .flexGrow = 1.0F},
			.overflow = sitka::Overflow::Scroll,
			.pointerEvents = sitka::PointerEvents::Auto, // for the wheel between what is in it
		});
	}

} // namespace world_sim::storage_table
