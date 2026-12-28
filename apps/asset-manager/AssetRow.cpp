#include "AssetRow.h"

#include <assets/AssetDefinition.h>
#include <assets/AssetRegistry.h>
#include <assets/TreeTraits.h>
#include <sitka/Context.h>
#include <sitka/shapes/Text.h>
#include <sitka/theme/Tokens.h>

#include <cctype>
#include <optional>
#include <string>

namespace asset_manager {

	namespace {
		constexpr float kRowHeight = 34.0F;
		constexpr float kThumbSize = 26.0F;
		constexpr float kIndent = 22.0F;
		constexpr float kGap = 8.0F;
		constexpr float kChevron = 12.0F;

		std::string toUpper(std::string s) {
			for (auto& c : s) {
				c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
			}
			return s;
		}

		sitka::Layout row(float indent) {
			return {
				.display = sitka::Display::Flex,
				.flexDirection = sitka::FlexDirection::Row,
				.gap = kGap,
				.padding = {0.0F, kGap, 0.0F, indent},
				.alignItems = sitka::AlignItems::Center,
			};
		}
	} // namespace

	AssetRow::AssetRow(const Args& args)
		: defName(args.defName),
		  selectedAtStart(args.selected),
		  onSelect(args.onSelect),
		  coordinateSystem(args.coordinateSystem) {}

	sitka::StyleId AssetRow::themeStyle() const {
		return sitka::styles::listRow.theme;
	}

	void AssetRow::onMount() {
		Control::onMount();
		const sitka::Theme& theme = getContext()->getTheme();
		setLayout(row(kIndent));
		if (getSizeSpec().height.isAuto()) {
			setSize({getSizeSpec().width, kRowHeight});
		}
		bar = addChild<sitka::Rectangle>({
			.size = {theme.get(sitka::tokens::lineWidth::thick), sitka::kAuto},
			.layout = {.position = sitka::Position::Absolute, .inset = {.top = 0.0F, .bottom = 0.0F, .left = 0.0F}},
			.style = {.backgroundColor = theme.get(sitka::tokens::tone::accent::color)},
		});
		std::optional<assets::TreeTraits> traits; // a crop shows Ripe, not its first stage, a sprout
		if (const assets::AssetDefinition* def = assets::AssetRegistry::Get().getDefinition(defName); def != nullptr && def->cultivation.has_value()) {
			traits = assets::AssetRegistry::matureTraits(*def);
		}
		addChild<AssetThumbnail>({.size = {kThumbSize, kThumbSize}, .defName = defName, .traits = traits, .coordinateSystem = coordinateSystem});
		addChild<sitka::Text>({.layout = {.flexGrow = 1.0F}, .style = sitka::styles::text::body, .text = defName});
		setSelected(selectedAtStart);
	}

	void AssetRow::setSelected(bool value) {
		setActive(value);
		if (sitka::Rectangle* shown = bar.get()) {
			shown->setVisible(value);
		}
	}

	void AssetRow::activate() {
		if (onSelect) {
			onSelect(defName);
		}
	}

	GroupHeaderRow::GroupHeaderRow(const Args& args)
		: label(args.label),
		  expanded(args.expanded),
		  onToggle(args.onToggle) {}

	sitka::StyleId GroupHeaderRow::themeStyle() const {
		return sitka::styles::listRow.theme;
	}

	void GroupHeaderRow::onMount() {
		Control::onMount();
		setLayout(row(kGap));
		if (getSizeSpec().height.isAuto()) {
			setSize({getSizeSpec().width, kRowHeight});
		}
		addChild<sitka::Icon>(
			{.size = {kChevron, kChevron}, .style = sitka::styles::text::secondary, .name = expanded ? "chevronDown" : "chevronRight"}
		);
		addChild<sitka::Text>({.style = sitka::styles::label, .text = toUpper(label)});
	}

	void GroupHeaderRow::activate() {
		if (onToggle) {
			onToggle();
		}
	}

} // namespace asset_manager
