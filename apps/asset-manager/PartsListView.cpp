#include "PartsListView.h"

#include "MetersText.h"

#include <assets/AssetDefinition.h>
#include <assets/AssetRegistry.h>
#include <assets/PartsList.h>
#include <theme/Tokens.h>
#include <ui/Context.h>
#include <ui/shapes/Rectangle.h>
#include <ui/shapes/Text.h>
#include <ui/theme/Tokens.h>
#include <ui/theme/Variants.h>

#include <cmath>
#include <format>

namespace asset_manager {

	namespace {

		// A picked row's accent bar lies in this inset, and every row of the list is set in by it, so the keys line up.
		constexpr float kRowInset = 8.0F;
		constexpr float kSwatch = 12.0F;
		constexpr float kPartGap = 4.0F;
		// Room between one part's rows and the next part's.
		constexpr float kBetweenParts = 10.0F;

		ui::Layout rowLayout() {
			return {
				.display = ui::Display::Flex,
				.flexDirection = ui::FlexDirection::Row,
				.gap = kPaneKeyGap,
				.padding = {0.0F, 0.0F, 0.0F, kRowInset},
				.alignItems = ui::AlignItems::Center,
				.flexShrink = 0.0F,
			};
		}

		ui::Text::Args keyText(const std::string& key) {
			return {.size = {kPaneKeyWidth - kRowInset, ui::kAuto}, .layout = {.flexShrink = 0.0F}, .style = ui::styles::text::secondary, .text = key};
		}

		std::string footprintText(const assets::PartRow& part) {
			const assets::AuthoredFootprint& footprint = part.footprint;
			std::string						 written;
			switch (footprint.shape) {
				case assets::AuthoredFootprint::Shape::Rect:
					written = "rect " + pointText(footprint.minX, footprint.minY) + " to " + pointText(footprint.maxX, footprint.maxY);
					break;
				case assets::AuthoredFootprint::Shape::Round:
					written = std::format(
						"round {} radius {}, {:g} sides", pointText(footprint.x, footprint.y), meters(footprint.radius), static_cast<double>(footprint.sides)
					);
					break;
				case assets::AuthoredFootprint::Shape::None:
					written = "none";
					break;
			}
			return part.leftOut ? written : written + "\n" + sizeText(part.sizeMeters.x, part.sizeMeters.y) + " across";
		}

		std::string heightText(const assets::PartRow& part) {
			return part.flat ? "flat at " + meters(part.bottomMeters) : meters(part.bottomMeters) + " to " + meters(part.topMeters);
		}

		std::string placementText(const assets::PartPlacementRow& placement) {
			const double degrees = std::round(static_cast<double>(placement.turnDegrees) * 100.0) / 100.0;
			const std::string at = pointText(placement.offsetMeters.x, placement.offsetMeters.y);
			return degrees == 0.0 ? at : at + std::format(" turned {:g} degrees", degrees);
		}

	} // namespace

	std::vector<uint32_t> pickedPlacements(const assets::PartsAsset& item, const std::optional<PartsPick>& pick) {
		std::vector<uint32_t> placements;
		if (!pick.has_value()) {
			return placements;
		}
		for (uint32_t placement = 0; placement < item.placements.size(); ++placement) {
			if (item.placements[placement].part == pick->part && (!pick->placement.has_value() || *pick->placement == placement)) {
				placements.push_back(placement);
			}
		}
		return placements;
	}

	PartsListRow::PartsListRow(const Args& args)
		: key(args.key),
		  value(args.value),
		  selectedAtStart(args.selected),
		  onPress(args.onPress) {}

	ui::StyleId PartsListRow::themeStyle() const {
		return ui::styles::listRow.theme;
	}

	void PartsListRow::onMount() {
		Control::onMount();
		const ui::Theme& theme = getContext()->getTheme();
		setLayout(rowLayout());
		if (getSizeSpec().height.isAuto()) {
			setSize({getSizeSpec().width, ui::sizeMetrics(theme, ui::ControlSize::Sm).controlHeight});
		}
		bar = addChild<ui::Rectangle>({
			.size = {theme.get(ui::tokens::lineWidth::thick), ui::kAuto},
			.layout = {.position = ui::Position::Absolute, .inset = {.top = 0.0F, .bottom = 0.0F, .left = 0.0F}},
			.style = {.backgroundColor = theme.get(ui::tokens::tone::accent::color)},
			.pointerEvents = ui::PointerEvents::None,
		});
		addChild<ui::Text>(keyText(key));
		addChild<ui::Text>({.layout = {.flexGrow = 1.0F}, .style = ui::styles::text::body, .text = value});
		setSelected(selectedAtStart);
	}

	void PartsListRow::setSelected(bool selected) {
		setActive(selected);
		if (ui::Rectangle* shown = bar.get()) {
			shown->setVisible(selected);
		}
	}

	void PartsListRow::activate() {
		if (onPress) {
			onPress();
		}
	}

	PartsListView::PartsListView(const Args& args)
		: defName(args.defName),
		  picked(args.picked),
		  onPick(args.onPick) {}

	void PartsListView::onMount() {
		const assets::AssetDefinition* def = assets::AssetRegistry::Get().getDefinition(defName);
		if (def == nullptr || def->parts == nullptr) {
			return;
		}
		const ui::Theme& palette = getContext()->getTheme();
		const ui::Style	 crit = ui::styles::text::body.extend({.color = palette.get(theme::tokens::theme::color::statusCrit)});
		setLayout({.display = ui::Display::Flex, .flexDirection = ui::FlexDirection::Column, .gap = kBetweenParts, .flexShrink = 0.0F});

		for (const assets::PartRow& part : assets::partsList(*def->parts)) {
			ui::Ref<ui::Component> block = addChild<ui::Component>(
				{.layout = {.display = ui::Display::Flex, .flexDirection = ui::FlexDirection::Column, .gap = kPartGap, .flexShrink = 0.0F}}
			);
			const auto selectable = [&](const std::string& id, const std::string& key, const std::string& value, const PartsPick& row) {
				rows.emplace_back(
					row,
					block.addChild<PartsListRow>({.id = id, .key = key, .value = value, .selected = picked == std::optional<PartsPick>(row), .onPress = [this, row] {
													  pick(row);
												  }})
				);
			};
			const auto fact = [&](const std::string& key, const std::string& value, const ui::Style& style = ui::styles::text::body) {
				ui::Ref<ui::Component> line = block.addChild<ui::Component>({.layout = rowLayout()});
				line.addChild<ui::Text>(keyText(key));
				line.addChild<ui::Text>({.layout = {.flexShrink = 1.0F}, .style = style, .text = value, .wrap = true});
			};
			// A top or a face: its drawing, or the colour it is filled with beside a swatch of it, and what a drawing on it covers.
			const auto surface = [&](const assets::PartSurfaceRow& row) {
				const std::string covers = ", " + sizeText(row.sizeMeters.x, row.sizeMeters.y);
				switch (row.art) {
					case assets::PartSurfaceRow::Art::Drawn:
						fact(row.name, row.file + covers);
						return;
					case assets::PartSurfaceRow::Art::Refused:
						fact(row.name, row.file + covers + "\nnot drawn: see the drawings", crit);
						return;
					case assets::PartSurfaceRow::Art::Plain:
						break;
				}
				ui::Ref<ui::Component> line = block.addChild<ui::Component>({.layout = rowLayout()});
				line.addChild<ui::Text>(keyText(row.name));
				line.addChild<ui::Rectangle>({.size = {kSwatch, kSwatch}, .layout = {.flexShrink = 0.0F}, .style = {.backgroundColor = row.color}});
				line.addChild<ui::Text>(
					{.layout = {.flexShrink = 1.0F}, .style = ui::styles::text::body, .text = "plain " + assets::formatRgbHexColor(row.color) + covers, .wrap = true}
				);
			};

			selectable(std::format("am_part_{}", part.part), "part", part.name, {.part = part.part});
			fact("footprint", footprintText(part));
			fact("height", heightText(part));
			if (!part.outlined) {
				fact("outline", "none");
			}
			if (part.placements.empty()) {
				fact("placement", "placed nowhere", crit);
			}
			for (const assets::PartPlacementRow& placement : part.placements) {
				selectable(
					std::format("am_placement_{}", placement.placement), "placement", placementText(placement), {.part = part.part, .placement = placement.placement}
				);
			}
			if (part.leftOut) {
				fact("built", "left out of the item: see the validation issues", crit);
				continue;
			}
			surface(part.top);
			for (const assets::PartSurfaceRow& face : part.faces) {
				surface(face);
			}
		}
	}

	void PartsListView::pick(const PartsPick& row) {
		picked = picked == std::optional<PartsPick>(row) ? std::nullopt : std::optional<PartsPick>(row);
		for (const auto& [target, shown] : rows) {
			if (PartsListRow* control = shown.get()) {
				control->setSelected(picked == std::optional<PartsPick>(target));
			}
		}
		if (onPick) {
			onPick(picked);
		}
	}

} // namespace asset_manager
