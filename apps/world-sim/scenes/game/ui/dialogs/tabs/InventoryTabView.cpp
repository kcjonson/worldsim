#include "InventoryTabView.h"
#include "ItemNameLine.h"
#include "TabStyles.h"

#include <sitka/Context.h>
#include <sitka/components/Control.h>
#include <sitka/shapes/Chevron.h>
#include <sitka/shapes/Rectangle.h>
#include <sitka/theme/Variants.h>

#include <algorithm>
#include <cmath>
#include <format>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace world_sim {

	namespace {

		constexpr float kSlotBoxHeight = 44.0F;
		constexpr float kCarriedRowHeight = 24.0F;
		constexpr float kCarriedMinHeight = 180.0F; // the hands, the two headings, and a few rows under them
		constexpr float kOwnedWidth = 250.0F;
		constexpr float kOwnedRowHeight = 22.0F;
		constexpr float kOwnedIndent = 16.0F; // of a thing under its place
		constexpr float kCaret = 10.0F;
		constexpr float kScrollbarReserve = 12.0F; // so nothing at the right sits under a scrollbar
		constexpr float kFocusRing = 4.0F;		   // room for a focused heading's ring inside the list's clip
		constexpr float kEmptyWash = 0.4F;		   // an empty hand's inset fill
		constexpr float kLoadWarn = 0.85F;		   // past this share of what they can carry, the meter turns to warning

		sitka::Style amountText(const sitka::Theme& theme, sitka::ColorToken color) {
			return world_sim::text(theme, {.family = sitka::tokens::font::family::mono, .size = tokens::fontSize::fs2xs, .color = color});
		}

		std::string slotsText(std::size_t used, std::size_t slots) {
			return std::to_string(used) + " of " + std::to_string(slots);
		}

	} // namespace

	// A hand, or the heading of what the belt or the pack holds: a small label over the item's name, and the slots used at
	// the right. A hand holding nothing says so, dimmer. A heading with no item is its label alone, as large as a name.
	class CarrySlotBox : public sitka::Rectangle {
	  public:
		struct Args {
			UI_COMMON_ARGS
		};

		[[nodiscard]] const char* typeName() const override { return "CarrySlotBox"; }

		void showHand(const std::string& label, const std::optional<CarriedItem>& item) {
			setTexts(label, item.has_value() ? item->name : ItemName{.kind = "Empty"}, item.has_value() ? item->quantity : 1, "");
			setFilled(item.has_value());
		}

		void showHeading(const std::string& label, const ItemName& name, std::size_t used, std::size_t slots) {
			setTexts(label, name, 1, slotsText(used, slots));
			setFilled(true);
		}

	  protected:
		void onMount() override {
			const sitka::Theme& theme = getContext()->getTheme();
			setMinSize({0.0F, kSlotBoxHeight});
			sitka::Layout row = getLayout();
			row.display = sitka::Display::Flex;
			row.gap = theme.get(tokens::spacing::space2);
			row.padding = {5.0F, theme.get(tokens::spacing::space2)};
			row.alignItems = sitka::AlignItems::Center;
			setLayout(row);
			sitka::Ref<sitka::Component> texts = addChild<sitka::Component>({
				.size = {0.0F, sitka::kAuto},
				.layout =
					{.display = sitka::Display::Flex,
					 .flexDirection = sitka::FlexDirection::Column,
					 .gap = theme.get(tokens::spacing::space1),
					 .flexGrow = 1.0F},
			});
			label = texts.addChild<sitka::Text>({.style = tabs::kickerText(theme, tokens::color::textFaint)});
			name = texts.addChild<tabs::ItemNameLine>(
				{.textStyle = world_sim::text(theme, {.size = tokens::fontSize::fsSm, .color = tokens::color::textBright})}
			);
			trailing = addChild<sitka::Text>({.layout = {.flexShrink = 0.0F}, .style = amountText(theme, tokens::color::dataBright)});
		}

	  private:
		void setTexts(const std::string& labelText, const ItemName& item, std::uint32_t quantity, const std::string& trailingText) {
			label.get()->setText(labelText);
			label.get()->setVisible(!labelText.empty());
			name.get()->setName(item, quantity);
			trailing.get()->setText(trailingText);
			trailing.get()->setVisible(!trailingText.empty());
		}

		void setFilled(bool filled) {
			const sitka::Theme& theme = getContext()->getTheme();
			cedar::Color		fill = theme.get(tokens::color::bgInset);
			fill.a *= filled ? 1.0F : kEmptyWash;
			setStyle({
				.backgroundColor = fill,
				.borderColor = theme.get(filled ? tokens::color::lineEdge : tokens::color::lineHairline),
				.borderWidth = theme.get(tokens::border::bw),
				.borderRadius = theme.get(tokens::radius::rSm),
			});
			name.get()->setStyle({.opacity = filled ? 1.0F : kEmptyWash});
		}

		sitka::Ref<sitka::Text>		   label;
		sitka::Ref<tabs::ItemNameLine> name;
		sitka::Ref<sitka::Text>		   trailing;
	};

	namespace {

		// A tool on the belt or a stack in the pack, over a hairline: its name and amount, and a stack's weight at the right.
		class CarriedRow : public sitka::Component {
		  public:
			struct Args {
				UI_COMMON_ARGS
			};

			[[nodiscard]] const char* typeName() const override { return "CarriedRow"; }

			void show(const CarriedItem& item, bool withMass) {
				name.get()->setName(item.name, item.quantity);
				mass.get()->setText(withMass ? std::format("{:.1f} kg", item.totalKg) : std::string{});
				mass.get()->setVisible(withMass);
			}

		  protected:
			void onMount() override {
				const sitka::Theme& theme = getContext()->getTheme();
				const float			pad = theme.get(tokens::spacing::space1);
				setSize({getSizeSpec().width, kCarriedRowHeight});
				sitka::Layout row = getLayout();
				row.display = sitka::Display::Flex;
				row.gap = theme.get(tokens::spacing::space2);
				row.padding = {0.0F, pad};
				row.alignItems = sitka::AlignItems::Center;
				row.flexShrink = 0.0F;
				setLayout(row);
				name = addChild<tabs::ItemNameLine>({.layout = {.flexGrow = 1.0F}, .textStyle = tabs::labelText(theme)});
				mass = addChild<sitka::Text>({.layout = {.flexShrink = 0.0F}, .style = amountText(theme, tokens::color::dataBright)});
				addChild<sitka::Rectangle>({
					.size = {sitka::kAuto, theme.get(tokens::border::bw)},
					.layout = {.position = sitka::Position::Absolute, .inset = {.right = 0.0F, .bottom = 0.0F, .left = 0.0F}},
					.style = {.backgroundColor = theme.get(tokens::color::lineHairline)},
				});
			}

		  private:
			sitka::Ref<tabs::ItemNameLine> name;
			sitka::Ref<sitka::Text>		   mass;
		};

		void showRows(sitka::Component& column, const std::vector<CarriedItem>& items, const std::string& rowId, bool withMass) {
			column.setVisible(!items.empty());
			std::vector<std::size_t> slots(items.size());
			for (std::size_t slot = 0; slot < slots.size(); ++slot) {
				slots[slot] = slot;
			}
			column.reconcileChildren(
				slots,
				[](std::size_t slot) { return std::to_string(slot); },
				[&](std::size_t slot) -> sitka::Ref<sitka::Component> {
					sitka::Ref<CarriedRow> row = column.addChild<CarriedRow>({.id = rowId});
					row.get()->show(items[slot], withMass);
					return row;
				},
				[&](sitka::Component& row, std::size_t slot) { static_cast<CarriedRow&>(row).show(items[slot], withMass); }
			);
		}

		class OwnedThingRow : public sitka::Component {
		  public:
			struct Args {
				UI_COMMON_ARGS
			};

			[[nodiscard]] const char* typeName() const override { return "OwnedThingRow"; }

			void show(const std::string& thing) { name.get()->setName({.kind = thing}); }

		  protected:
			void onMount() override {
				sitka::Layout row = getLayout();
				row.display = sitka::Display::Flex;
				row.padding = {0.0F, 0.0F, 0.0F, kOwnedIndent};
				row.alignItems = sitka::AlignItems::Center;
				setLayout(row);
				name = addChild<tabs::ItemNameLine>({.layout = {.flexGrow = 1.0F}, .textStyle = tabs::labelText(getContext()->getTheme())});
			}

		  private:
			sitka::Ref<tabs::ItemNameLine> name;
		};

		// A place in the owned list: a caret, its name, and how many things are there. A press opens or closes it.
		class OwnedPlaceHeading : public sitka::Control {
		  public:
			struct Args {
				UI_COMMON_ARGS
				std::function<void()> onPress;
			};

			explicit OwnedPlaceHeading(const Args& args)
				: onPress(args.onPress) {}

			[[nodiscard]] const char*	 typeName() const override { return "OwnedPlaceHeading"; }
			[[nodiscard]] sitka::StyleId themeStyle() const override { return sitka::styles::listRow.theme; }

			void show(const OwnedPlace& place) {
				caret.get()->setPointing(place.open ? sitka::Chevron::Pointing::Down : sitka::Chevron::Pointing::Right);
				name.get()->setName({.kind = place.name});
				count.get()->setText(std::to_string(place.things.size()));
			}

		  protected:
			void onMount() override {
				Control::onMount();
				const sitka::Theme& theme = getContext()->getTheme();
				sitka::Layout		row = getLayout();
				row.display = sitka::Display::Flex;
				row.gap = kOwnedIndent - kCaret;
				row.alignItems = sitka::AlignItems::Center;
				setLayout(row);
				caret = addChild<sitka::Component>({.size = {kCaret, kCaret}, .layout = {.flexShrink = 0.0F}}).addChild<sitka::Chevron>({});
				name = addChild<tabs::ItemNameLine>(
					{.layout = {.flexGrow = 1.0F},
					 .textStyle = world_sim::text(theme, {.size = tokens::fontSize::fsSm, .color = tokens::color::textBright})}
				);
				count = addChild<sitka::Text>({.layout = {.flexShrink = 0.0F}, .style = amountText(theme, tokens::color::textDim)});
			}

			void activate() override { onPress(); }

		  private:
			std::function<void()>		   onPress;
			sitka::Ref<sitka::Chevron>	   caret;
			sitka::Ref<tabs::ItemNameLine> name;
			sitka::Ref<sitka::Text>		   count;
		};

	} // namespace

	// The places and, under each open one, what is there. It can run to hundreds of things, so only the lines in view have a
	// component: a few rows that move to whatever is in view and take its names. Every line is the same height for that.
	class OwnedList : public sitka::Component {
	  public:
		struct Args {
			UI_COMMON_ARGS
			std::function<void(ecs::EntityID)> onToggle;
		};

		explicit OwnedList(const Args& args)
			: onToggle(args.onToggle) {}

		[[nodiscard]] const char* typeName() const override { return "OwnedList"; }

		void show(const OwnedElsewhere& owned) {
			const std::optional<TopLine> top = topLine();
			places = owned.places;
			lines.clear();
			for (const OwnedPlace& place : places) {
				lines.push_back({.place = &place});
				if (place.open) {
					for (const std::string& thing : place.things) {
						lines.push_back({.place = &place, .thing = &thing});
					}
				}
			}
			body.get()->setSize({sitka::kAuto, static_cast<float>(lines.size()) * kOwnedRowHeight});
			body.get()->setVisible(!lines.empty());
			if (top.has_value()) {
				scrollTo({0.0F, getScroll().y + (static_cast<float>(lineOf(*top)) - static_cast<float>(top->line)) * kOwnedRowHeight});
			}
			fillView();
		}

	  protected:
		void onMount() override {
			setOverflow(sitka::Overflow::Scroll);
			setPointerEvents(sitka::PointerEvents::Auto); // so the wheel scrolls it from between its texts too
			sitka::Layout column = getLayout();
			column.display = sitka::Display::Flex;
			column.flexDirection = sitka::FlexDirection::Column;
			column.padding = {kFocusRing, kScrollbarReserve, kFocusRing, kFocusRing};
			setLayout(column);
			body = addChild<sitka::Component>({
				.layout = {.flexShrink = 0.0F},
				.focusGroup = sitka::FocusGroup{.orientation = sitka::FocusGroup::Orientation::Vertical},
			});
			requestUpdate();
		}

		// A scroll has no callback, so the lines in view are looked at each frame.
		void update(float /*dt*/) override {
			if (firstInView() != shownFirst || lastInView() != shownLast) {
				fillView();
			}
			requestUpdate();
		}

	  private:
		// A place's heading, or one of the things there; both are in `places`.
		struct Line {
			const OwnedPlace*  place;
			const std::string* thing = nullptr;
		};

		// The line at the top of a scrolled list, as what it says, to find again in a changed one.
		struct TopLine {
			std::size_t				   line;
			ecs::EntityID			   place;
			std::optional<std::string> thing; // none for the place's heading
			std::size_t				   sameBefore = 0; // things of that name over it in its place
		};

		[[nodiscard]] std::optional<TopLine> topLine() const {
			const std::size_t line = firstInView();
			if (getScroll().y <= 0.0F || line >= lines.size()) {
				return std::nullopt;
			}
			const OwnedPlace& place = *lines[line].place;
			const std::string* thing = lines[line].thing;
			if (thing == nullptr) {
				return TopLine{.line = line, .place = place.holder, .thing = std::nullopt};
			}
			const auto firstOfName = std::ranges::lower_bound(place.things, *thing);
			return TopLine{
				.line = line,
				.place = place.holder,
				.thing = *thing,
				.sameBefore = static_cast<std::size_t>(thing - &*firstOfName),
			};
		}

		// Where `top` is now: what follows it when it's gone, its place's heading when that is closed, and the same line when
		// the place is gone.
		[[nodiscard]] std::size_t lineOf(const TopLine& top) const {
			const auto heading = std::ranges::find_if(lines, [&top](const Line& line) { return line.place->holder == top.place; });
			if (heading == lines.end()) {
				return top.line;
			}
			const auto				 headingLine = static_cast<std::size_t>(heading - lines.begin());
			const std::vector<std::string>& things = heading->place->things;
			if (!top.thing.has_value() || !heading->place->open || things.empty()) {
				return headingLine;
			}
			const auto firstOfName = static_cast<std::size_t>(std::ranges::lower_bound(things, *top.thing) - things.begin());
			return headingLine + 1 + std::min(firstOfName + top.sameBefore, things.size() - 1);
		}

		// Before its first layout it has no height, and may be as tall as the canvas.
		[[nodiscard]] float viewHeight() const { return size.y > 0.0F ? size.y : getContext()->getCanvas().y; }

		// The scroll once the coming layout has held it to the list's end, which a shorter list brings up.
		[[nodiscard]] float heldScroll() const {
			const float height = (static_cast<float>(lines.size()) * kOwnedRowHeight) + (2.0F * kFocusRing);
			return std::min(getScroll().y, std::max(0.0F, height - viewHeight()));
		}

		[[nodiscard]] std::size_t firstInView() const {
			return std::min(static_cast<std::size_t>(std::max(0.0F, heldScroll() - kFocusRing) / kOwnedRowHeight), lines.size());
		}
		[[nodiscard]] std::size_t lastInView() const {
			return std::min(static_cast<std::size_t>(std::ceil((heldScroll() + viewHeight()) / kOwnedRowHeight)), lines.size());
		}

		// Every place's heading is kept, in view or not, so the focus can walk them all.
		void fillView() {
			struct Shown {
				std::string key;
				std::size_t line;
			};
			shownFirst = firstInView();
			shownLast = lastInView();
			std::vector<Shown> inView;
			std::size_t		   thingsInView = 0;
			for (std::size_t line = 0; line < lines.size(); ++line) {
				if (lines[line].thing == nullptr) {
					inView.push_back({.key = "place " + std::to_string(lines[line].place->holder), .line = line});
				} else if (line >= shownFirst && line < shownLast) {
					inView.push_back({.key = "thing " + std::to_string(thingsInView++), .line = line});
				}
			}
			body.get()->reconcileChildren(
				inView,
				[](const Shown& shown) { return shown.key; },
				[this](const Shown& shown) {
					sitka::Ref<sitka::Component> made = addLine(lines[shown.line]);
					showLine(*made.get(), shown.line);
					return made;
				},
				[this](sitka::Component& made, const Shown& shown) { showLine(made, shown.line); }
			);
		}

		sitka::Ref<sitka::Component> addLine(const Line& line) {
			const sitka::Size lineSize{sitka::percent(100.0F), kOwnedRowHeight};
			if (line.thing == nullptr) {
				return body.addChild<OwnedPlaceHeading>({
					.id = "owned_place_" + std::to_string(line.place->holder),
					.size = lineSize,
					.onPress = [this, holder = line.place->holder] { onToggle(holder); },
				});
			}
			return body.addChild<OwnedThingRow>({.id = "owned_thing", .size = lineSize});
		}

		void showLine(sitka::Component& made, std::size_t index) {
			made.setPosition({0.0F, static_cast<float>(index) * kOwnedRowHeight});
			if (const Line& line = lines[index]; line.thing == nullptr) {
				static_cast<OwnedPlaceHeading&>(made).show(*line.place);
			} else {
				static_cast<OwnedThingRow&>(made).show(*line.thing);
			}
		}

		std::function<void(ecs::EntityID)> onToggle;
		std::vector<OwnedPlace>			   places;
		std::vector<Line>				   lines;
		std::size_t						   shownFirst = 0;
		std::size_t						   shownLast = 0;
		sitka::Ref<sitka::Component>	   body;
	};

	void InventoryTabView::onMount() {
		const sitka::Theme& theme = getContext()->getTheme();
		const float			gap = theme.get(tokens::spacing::space4);
		// Fills the tab area, and is no shorter than what doesn't scroll.
		sitka::Layout row = getLayout();
		row.display = sitka::Display::Flex;
		row.gap = gap;
		row.flexGrow = 1.0F;
		row.flexShrink = 0.0F;
		setLayout(row);
		mountCarried();
		addChild<sitka::Rectangle>({
			.id = "inventory_divider",
			.size = {theme.get(tokens::border::bw), sitka::kAuto},
			.layout = {.flexShrink = 0.0F},
			.style = {.backgroundColor = theme.get(tokens::color::lineEdge)},
		});
		mountOwned();
		update({});
		setOwned({});
	}

	void InventoryTabView::mountCarried() {
		const sitka::Theme&			 theme = getContext()->getTheme();
		const float					 gap = theme.get(tokens::spacing::space3);
		sitka::Ref<sitka::Component> side = addChild<sitka::Component>({
			.size = {0.0F, sitka::kAuto},
			.layout = {.display = sitka::Display::Flex, .flexDirection = sitka::FlexDirection::Column, .gap = gap, .flexGrow = 1.0F},
		});
		sitka::Ref<sitka::Component> carried = side.addChild<sitka::Component>({
			.id = "inventory_carried",
			.size = {sitka::kAuto, 0.0F},
			.minSize = {sitka::kAuto, kCarriedMinHeight},
			.layout = {.display = sitka::Display::Flex, .flexDirection = sitka::FlexDirection::Column, .gap = gap, .flexGrow = 1.0F},
			.overflow = sitka::Overflow::Scroll,
			.pointerEvents = sitka::PointerEvents::Auto, // so the wheel scrolls it from between its texts too
		});
		const sitka::Component::Args pairArgs{.layout = {.display = sitka::Display::Flex, .gap = gap, .flexShrink = 0.0F}};
		const sitka::Component::Args columnArgs{
			.size = {0.0F, sitka::kAuto},
			.layout = {.display = sitka::Display::Flex, .flexDirection = sitka::FlexDirection::Column, .flexGrow = 1.0F},
		};
		sitka::Ref<sitka::Component> hands = carried.addChild<sitka::Component>(pairArgs);
		const auto					 handBox = [&hands](const char* id) {
			return hands.addChild<CarrySlotBox>({.id = id, .size = {0.0F, sitka::kAuto}, .layout = {.flexGrow = 1.0F}});
		};
		bothHandsBox = handBox("inventory_both_hands");
		leftHandBox = handBox("inventory_left_hand");
		rightHandBox = handBox("inventory_right_hand");

		sitka::Ref<sitka::Component> held = carried.addChild<sitka::Component>(pairArgs);
		sitka::Ref<sitka::Component> belt = held.addChild<sitka::Component>(columnArgs);
		beltBox = belt.addChild<CarrySlotBox>({.id = "inventory_belt"});
		beltRows = belt.addChild<sitka::Component>(
			{.layout = {.display = sitka::Display::Flex, .flexDirection = sitka::FlexDirection::Column}}
		);
		sitka::Ref<sitka::Component> pack = held.addChild<sitka::Component>(columnArgs);
		packBox = pack.addChild<CarrySlotBox>({.id = "inventory_pack"});
		packRows = pack.addChild<sitka::Component>(
			{.layout = {.display = sitka::Display::Flex, .flexDirection = sitka::FlexDirection::Column}}
		);

		sitka::Ref<sitka::Component> load = side.addChild<sitka::Component>({
			.id = "inventory_load",
			.layout = {.display = sitka::Display::Flex, .gap = gap, .alignItems = sitka::AlignItems::Center, .flexShrink = 0.0F},
		});
		load.addChild<sitka::Text>(
			{.layout = {.flexShrink = 0.0F},
			 .style = world_sim::text(theme, {.size = tokens::fontSize::fsSm, .color = tokens::color::textBright}),
			 .text = "Carrying"}
		);
		carryMeter = load.addChild<sitka::ProgressBar>({
			.size = {0.0F, sitka::kAuto},
			.layout = {.flexGrow = 1.0F},
			.value = 0.0F,
			.tone = sitka::Tone::Info,
			.controlSize = sitka::ControlSize::Sm,
		});
		carryText = load.addChild<sitka::Text>({.layout = {.flexShrink = 0.0F}, .style = amountText(theme, tokens::color::dataBright)});
	}

	void InventoryTabView::mountOwned() {
		const sitka::Theme&			 theme = getContext()->getTheme();
		sitka::Ref<sitka::Component> side = addChild<sitka::Component>({
			.size = {kOwnedWidth, sitka::kAuto},
			.layout =
				{.display = sitka::Display::Flex,
				 .flexDirection = sitka::FlexDirection::Column,
				 .gap = theme.get(tokens::spacing::space2),
				 .flexShrink = 0.0F},
		});
		sitka::Ref<sitka::Component> heading = side.addChild<sitka::Component>({
			.layout =
				{.display = sitka::Display::Flex,
				 .gap = theme.get(tokens::spacing::space2),
				 .padding = {0.0F, kScrollbarReserve, 0.0F, kFocusRing},
				 .alignItems = sitka::AlignItems::Center,
				 .flexShrink = 0.0F},
		});
		heading.addChild<sitka::Text>(
			{.layout = {.flexGrow = 1.0F}, .style = tabs::headingText(theme), .text = "Owned, kept elsewhere"}
		);
		ownedTotal = heading.addChild<sitka::Text>({.id = "owned_total", .style = amountText(theme, tokens::color::data)});
		ownedList = side.addChild<OwnedList>({
			.id = "owned_list",
			.size = {sitka::kAuto, 0.0F},
			.layout = {.flexGrow = 1.0F},
			.onToggle = onTogglePlace,
		});
	}

	void InventoryTabView::update(const InventoryData& inventory) {
		if (carryText.get() == nullptr) {
			return;
		}
		bothHandsBox.get()->setVisible(inventory.bothHands);
		leftHandBox.get()->setVisible(!inventory.bothHands);
		rightHandBox.get()->setVisible(!inventory.bothHands);
		bothHandsBox.get()->showHand("Both hands", inventory.leftHand);
		leftHandBox.get()->showHand("Left hand", inventory.leftHand);
		rightHandBox.get()->showHand("Right hand", inventory.rightHand);

		beltBox.get()->showHeading("", {.kind = "Belt"}, inventory.beltTools.size(), inventory.beltSlots);
		showRows(*beltRows.get(), inventory.beltTools, "inventory_belt_row", false);
		packBox.get()->showHeading(
			inventory.back.has_value() ? "Back" : "", inventory.back.value_or(ItemName{.kind = "Pack"}), inventory.packStacks.size(),
			inventory.packSlots
		);
		showRows(*packRows.get(), inventory.packStacks, "inventory_pack_row", true);

		const float load = inventory.capacityKg > 0.0F ? inventory.carriedKg / inventory.capacityKg : 0.0F;
		carryMeter.get()->setValue(load);
		carryMeter.get()->setTone(load > kLoadWarn ? sitka::Tone::Warning : sitka::Tone::Info);
		carryText.get()->setText(std::format("{:.1f} of {:.0f} kg", inventory.carriedKg, inventory.capacityKg));
	}

	void InventoryTabView::setOwned(const OwnedElsewhere& owned) {
		if (ownedList.get() == nullptr) {
			return;
		}
		ownedTotal.get()->setText(std::to_string(owned.total));
		ownedList.get()->show(owned);
	}

} // namespace world_sim
