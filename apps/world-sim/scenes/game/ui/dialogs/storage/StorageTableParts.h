#pragma once

// What the storage container dialog's two tables, StorageConfigurationTable and StorageContentsTable, are built from: their
// cells, their rows' spacing, and the box the rows scroll in under the headings.

#include <sitka/Component.h>
#include <sitka/shapes/Rectangle.h>
#include <sitka/shapes/Text.h>
#include <sitka/theme/Theme.h>
#include <sitka/theme/Tokens.h>

#include <string>

namespace world_sim::storage_table {

	inline constexpr float kScrollbarReserve = 16.0F; // so a cell never sits under the scrollbar

	[[nodiscard]] sitka::Style cellText(const sitka::Theme& theme, sitka::ColorToken color);
	[[nodiscard]] sitka::Style headingText(const sitka::Theme& theme);
	/// A category's name, heavier than its items'.
	[[nodiscard]] sitka::Style categoryText(const sitka::Theme& theme, sitka::ColorToken color);
	/// The space that sets a category off from the one above it.
	[[nodiscard]] sitka::Edges categoryMargin(const sitka::Theme& theme, bool isFirst);

	/// `text` in a cell, or a faint dash for none.
	void setCell(sitka::Text& cell, const sitka::Theme& theme, const std::string& text);
	/// A cell `width` wide with a dash in it.
	sitka::Ref<sitka::Text> addCell(sitka::Component& row, const sitka::Theme& theme, float width);

	/// A row of cells.
	[[nodiscard]] sitka::Layout rowLayout(sitka::Edges padding);

	/// Lays `table` out as its headings, the rule, and its rows, with no gap for a row scrolled past the rule to show in.
	void layOut(sitka::Component& table);
	/// The hairline under the headings.
	sitka::Ref<sitka::Rectangle> addRule(sitka::Component& table);
	/// The rows' box, 0 tall until the dialog has a height (DialogSize). `padding` is added to the scrollbar's.
	sitka::Ref<sitka::Component> addRows(sitka::Component& table, const std::string& id, float padding);

} // namespace world_sim::storage_table
