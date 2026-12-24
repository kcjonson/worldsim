#include "ConditionRow.h"

#include "scenes/game/ui/components/CutText.h"
#include "scenes/shared/SalalUi.h"

#include <sitka/Context.h>
#include <sitka/shapes/Icon.h>
#include <sitka/theme/Tokens.h>

#include <nlohmann/json.hpp>

#include <any>
#include <utility>

namespace world_sim {

	namespace {

		using ConditionId = outfits::ConditionId;
		using Difference = ConditionsModel::Difference;

		const char* const kDragKind = "condition";

		// What a row's drag carries.
		struct DraggedCondition {
			ConditionId id{};
			std::size_t place = 0;
		};

		constexpr float kGap = 4.0F; // above it and below, so 8 px between two
		constexpr float kPad = 8.0F;
		constexpr float kColumnGap = 8.0F;
		constexpr float kHandle = 28.0F;
		constexpr float kNumberWidth = 22.0F;
		constexpr float kStatementWidth = 264.0F;
		constexpr float kCellPad = 6.0F;
		constexpr float kLeastCellHeight = 34.0F;
		constexpr float kIcon = 14.0F;
		constexpr float kCaret = 12.0F;
		constexpr float kEndWidth = 68.0F;
		constexpr float kRemove = 28.0F;
		constexpr float kChipHeight = 22.0F;
		constexpr float kChipPad = 9.0F;
		constexpr float kChipGap = 6.0F;
		constexpr float kMostChipWidth = 210.0F;
		constexpr float kMark = 2.0F;

		constexpr sitka::Layout centredRow(float gap) {
			return {.display = sitka::Display::Flex, .gap = gap, .alignItems = sitka::AlignItems::Center};
		}

		// A key picks the row up by it: a control would take the key as a press of its own.
		class DragHandle : public sitka::Control {
		  public:
			struct Args {
				UI_COMMON_ARGS
			};

			[[nodiscard]] const char* typeName() const override { return "DragHandle"; }

		  protected:
			void onMount() override {
				const sitka::Theme& theme = getContext()->getTheme();
				setStyle({.backgroundColor = cedar::Color::transparent(), .borderRadius = theme.get(tokens::radius::rXs)});
				setCursor(sitka::Cursor::ResizeVertical);
				Control::onMount();
				addChild<sitka::Icon>({
					.position = {(kHandle - kIcon) * 0.5F, (kHandle - kIcon) * 0.5F},
					.size = {kIcon, kIcon},
					.style = {.color = theme.get(tokens::color::textDim)},
					.pointerEvents = sitka::PointerEvents::None,
					.name = "menu",
				});
			}
			void handleKey(sitka::KeyEvent& /*event*/) override {}
		};

		// A part of the row that opens something.
		class OpeningCell : public sitka::Control {
		  public:
			struct Args {
				UI_COMMON_ARGS
				std::function<void(sitka::Component& opener, int player)> onOpen;
			};

			explicit OpeningCell(const Args& args)
				: onOpen(args.onOpen) {}

			[[nodiscard]] const char* typeName() const override { return "OpeningCell"; }

		  protected:
			void onMount() override {
				setStyle(
					{.backgroundColor = cedar::Color::transparent(), .borderRadius = getContext()->getTheme().get(tokens::radius::rSm)}
				);
				setOverlayTrigger(true);
				Control::onMount();
			}
			void activate() override { onOpen(*this, activatingPlayer()); }

		  private:
			std::function<void(sitka::Component& opener, int player)> onOpen;
		};

	} // namespace

	ConditionRow::ConditionRow(const Args& args)
		: row(args.row),
		  onDetail(args.onDetail),
		  onOutfits(args.onOutfits),
		  onRemove(args.onRemove),
		  onDrop(args.onDrop) {}

	void ConditionRow::describe(nlohmann::json& node) const {
		node["place"] = place + 1;
		node["statement"] = row.statement;
		node["outfits"] = row.outfitNames;
		node["difference"] = row.difference == Difference::None ? "none" : row.difference == Difference::Changed ? "changed" : "theirs";
	}

	void ConditionRow::onMount() {
		const sitka::Theme& theme = getContext()->getTheme();
		const sitka::Style	words = world_sim::text(theme, {.size = tokens::fontSize::fsBase});
		setMinSize({sitka::kAuto, kHeight});
		sitka::Layout whole = getLayout();
		whole.display = sitka::Display::Flex;
		whole.flexDirection = sitka::FlexDirection::Column;
		whole.padding = {kGap, 0.0F};
		whole.flexShrink = 0.0F;
		setLayout(whole);

		sitka::Layout line = centredRow(kColumnGap);
		line.padding = {kPad * 0.5F, kPad};
		line.flexGrow = 1.0F;
		box = addChild<sitka::Rectangle>({.layout = line});

		if (row.isOwn) {
			box.addChild<DragHandle>({.id = getId() + "_handle", .size = {kHandle, kHandle}, .layout = {.flexShrink = 0.0F}});
		} else {
			box.addChild<sitka::Component>({.size = {kHandle, kHandle}, .layout = {.flexShrink = 0.0F}});
		}
		number = box.addChild<sitka::Text>({
			.size = {kNumberWidth, sitka::kAuto},
			.layout = {.flexShrink = 0.0F},
			.style = world_sim::text(theme, {.size = tokens::fontSize::fsBase, .color = tokens::color::textDim}),
		});

		const bool	  hasDetail = row.isOwn && row.asks != outfits::ConditionAsks::Nothing;
		sitka::Layout cell = centredRow(kCellPad);
		cell.padding = {kCellPad * 0.5F, kCellPad};
		cell.flexShrink = 0.0F;
		const sitka::Ref<OpeningCell> says = box.addChild<OpeningCell>({
			.id = getId() + "_statement",
			.size = {kStatementWidth, sitka::kAuto},
			.minSize = {sitka::kAuto, kLeastCellHeight},
			.layout = cell,
			.pointerEvents = hasDetail ? sitka::PointerEvents::Unit : sitka::PointerEvents::None,
			.onOpen = onDetail,
		});
		says.get()->setFocusable(hasDetail); // a control makes itself focusable as it mounts
		statement = says.addChild<sitka::Text>({
			.maxSize = {kStatementWidth - (2.0F * kCellPad) - (hasDetail ? kCellPad + kCaret : 0.0F), sitka::kAuto},
			.style = words,
			.pointerEvents = sitka::PointerEvents::None,
			.wrap = true,
			.overflowWrap = sitka::OverflowWrap::BreakWord,
		});
		if (hasDetail) {
			says.addChild<sitka::Icon>({
				.size = {kCaret, kCaret},
				.layout = {.flexShrink = 0.0F},
				.style = {.color = theme.get(tokens::color::textDim)},
				.pointerEvents = sitka::PointerEvents::None,
				.name = "chevronDown",
			});
		}

		box.addChild<sitka::Icon>({
			.size = {kIcon, kIcon},
			.layout = {.flexShrink = 0.0F},
			.style = {.color = theme.get(tokens::color::textDim)},
			.name = "arrowRight",
		});

		cell.flexGrow = 1.0F;
		cell.flexShrink = 1.0F;
		sitka::Layout chips = centredRow(kChipGap);
		chips.flexWrap = sitka::FlexWrap::Wrap;
		chips.flexGrow = 1.0F;
		// The chips are in a box of their own: their menu is under the cell.
		outfits = box.addChild<OpeningCell>({
						 .id = getId() + "_outfits",
						 .size = {0.0F, sitka::kAuto},
						 .minSize = {sitka::kAuto, kLeastCellHeight},
						 .layout = cell,
						 .onOpen = onOutfits,
					 })
					  .addChild<sitka::Component>({.size = {0.0F, sitka::kAuto}, .layout = chips, .pointerEvents = sitka::PointerEvents::None});

		sitka::Layout end = centredRow(0.0F);
		end.justifyContent = sitka::JustifyContent::End;
		end.flexShrink = 0.0F;
		const sitka::Ref<sitka::Component> away = box.addChild<sitka::Component>({.size = {kEndWidth, kRemove}, .layout = end});
		if (row.isOwn) {
			away.addChild<sitka::Button>({
				.id = getId() + "_remove",
				.size = {kRemove, kRemove},
				.icon = "close",
				.variant = sitka::ButtonVariant::Ghost,
				.controlSize = sitka::ControlSize::Sm,
				.onPress = onRemove,
			});
		} else {
			undo = away.addChild<sitka::Button>({
				.id = getId() + "_undo",
				.visible = false,
				.label = "Undo",
				.controlSize = sitka::ControlSize::Sm,
				.onPress = onRemove,
			});
		}

		mark = addChild<sitka::Rectangle>({
			.visible = false,
			.size = {sitka::kAuto, kMark},
			.layout = {.position = sitka::Position::Absolute},
			.style = {.backgroundColor = theme.get(tokens::color::accent)},
			.zIndex = 1,
			.pointerEvents = sitka::PointerEvents::None,
		});
		setDropTarget({
			.accepts = [](const sitka::Drag& drag) { return carriedBy(drag).has_value(); },
			.onDragEnter = [this](const sitka::Drag& drag) { showMark(&drag); },
			.onDragLeave = [this](const sitka::Drag& /*drag*/) { showMark(nullptr); },
			.onDrop =
				[this](const sitka::Drag& drag) {
					showMark(nullptr);
					onDrop(*carriedBy(drag));
				},
		});
	}

	void ConditionRow::show(const ConditionsModel::Row& newRow, std::size_t newPlace) {
		const sitka::Theme& theme = getContext()->getTheme();
		row = newRow;
		place = newPlace;
		if (row.isOwn) {
			box.get()->setDragSource({.kind = kDragKind, .value = DraggedCondition{.id = row.id, .place = place}});
		}
		number.get()->setText(std::to_string(place + 1));
		statement.get()->setText(row.statement);
		if (sitka::Button* shown = undo.get()) {
			shown->setVisible(row.difference == Difference::Changed);
		}
		const bool differs = row.difference != Difference::None;
		box.get()->setStyle({
			.backgroundColor = theme.get(tokens::color::bgInset),
			.borderColor = theme.get(differs ? tokens::color::textBright : tokens::color::lineEdge),
			.borderWidth = theme.get(differs ? tokens::border::bwThick : tokens::border::bw),
			.borderRadius = theme.get(tokens::radius::rSm),
		});
		showOutfits();
	}

	std::optional<ConditionId> ConditionRow::carriedBy(const sitka::Drag& drag) {
		return drag.kind == kDragKind ? std::optional(std::any_cast<DraggedCondition>(drag.value).id) : std::nullopt;
	}

	void ConditionRow::showOutfits() {
		const sitka::Theme& theme = getContext()->getTheme();
		const bool			none = row.outfitNames.empty();
		const auto			keyOf = [](const std::string& name) { return name; };
		outfits.get()->reconcileChildren(
			none ? std::vector<std::string>{""} : row.outfitNames,
			keyOf,
			[&](const std::string& name) {
				sitka::Layout inside = centredRow(0.0F);
				inside.padding = {0.0F, kChipPad};
				inside.flexShrink = 0.0F;
				sitka::Style look{
					.backgroundColor = theme.get(tokens::color::bgPanelRaised),
					.borderColor = theme.get(tokens::color::lineStrong),
					.borderWidth = theme.get(tokens::border::bw),
					.borderRadius = kChipHeight * 0.5F,
				};
				if (none) {
					look.backgroundColor = cedar::Color::transparent();
					look.borderStyle = sitka::StrokeStyle{.kind = sitka::StrokeStyle::Kind::Dashed};
				}
				sitka::Ref<sitka::Component> chip = outfits.addChild<sitka::Rectangle>(
					{.size = {sitka::kAuto, kChipHeight}, .layout = inside, .style = look}
				);
				const sitka::Ref<sitka::Text> written = chip.addChild<sitka::Text>({
					.style = world_sim::text(
						theme, {.size = tokens::fontSize::fsBase, .color = none ? tokens::color::textDim : tokens::color::textBright}
					),
				});
				cutToFit(*written.get(), none ? "No outfit" : name, kMostChipWidth);
				return chip;
			},
			[](sitka::Component& /*chip*/, const std::string& /*name*/) {}
		);
	}

	// Over it for one that moves up, under it for one that moves down, and none on its own place.
	void ConditionRow::showMark(const sitka::Drag* drag) {
		const std::size_t from = drag != nullptr ? std::any_cast<DraggedCondition>(drag->value).place : place;
		mark.get()->setVisible(from != place);
		if (from != place) {
			sitka::Layout layout = mark.get()->getLayout();
			layout.inset = {.right = 0.0F, .left = 0.0F};
			(from > place ? layout.inset.top : layout.inset.bottom) = 0.0F;
			mark.get()->setLayout(layout);
		}
	}

} // namespace world_sim
