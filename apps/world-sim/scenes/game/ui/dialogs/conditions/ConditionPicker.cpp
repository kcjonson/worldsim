#include "ConditionPicker.h"

#include "scenes/game/ui/dialogs/DialogSize.h"
#include "scenes/shared/SalalUi.h"

#include <sitka/Context.h>
#include <sitka/components/Control.h>
#include <sitka/shapes/Icon.h>
#include <sitka/theme/Tokens.h>

#include <utility>

namespace world_sim {

	namespace {

		using Offer = ConditionPicker::Offer;

		constexpr float kWidth = 428.0F;
		constexpr float kLineHeight = 26.0F;
		constexpr float kLeastLines = 18.0F; // room for as many, for what unfolds
		constexpr float kIndent = 16.0F;
		constexpr float kFold = 20.0F; // the fold control's box, its chevron in the middle
		constexpr float kIcon = 12.0F;
		constexpr float kPad = 6.0F;
		constexpr float kScrollbarRoom = 10.0F;

		class PickerControl : public sitka::Control {
		  public:
			struct Args {
				UI_COMMON_ARGS
				std::function<void()> onPress;
			};

			explicit PickerControl(const Args& args)
				: onPress(args.onPress) {}

			[[nodiscard]] const char* typeName() const override { return "PickerControl"; }

		  protected:
			void onMount() override {
				setStyle(
					{.backgroundColor = cedar::Color::transparent(),
					 .borderRadius = getContext()->getTheme().get(tokens::radius::rXs)}
				);
				Control::onMount();
			}
			void activate() override { onPress(); }

		  private:
			std::function<void()> onPress;
		};

		class PickerLine : public sitka::Component {
		  public:
			struct Args {
				UI_COMMON_ARGS
				Offer									offer;
				std::function<void(const std::string&)> onFold;
				std::function<void(const Offer&)>		onPick;
			};

			explicit PickerLine(const Args& args)
				: offer(args.offer),
				  onFold(args.onFold),
				  onPick(args.onPick) {}

			[[nodiscard]] const char* typeName() const override { return "PickerLine"; }

			void show(const Offer& now) {
				offer = now;
				if (sitka::Icon* shown = chevron.get()) {
					shown->setName(offer.folded ? "chevronRight" : "chevronDown");
				}
				label.get()->setEnabled(!offer.isListed);
				if (PickerControl* shown = fold.get()) {
					shown->setFocusable(offer.isListed); // else the label has the arrows for it
				}
				listed.get()->setVisible(offer.isListed);
			}

		  protected:
			void onMount() override {
				const sitka::Theme& theme = getContext()->getTheme();
				const bool			isGroup = offer.depth == 0;
				setSize({sitka::kAuto, kLineHeight});
				sitka::Layout row = getLayout();
				row.display = sitka::Display::Flex;
				row.padding = {0.0F, 0.0F, 0.0F, kIndent * static_cast<float>(offer.depth)};
				row.alignItems = sitka::AlignItems::Center;
				row.flexShrink = 0.0F;
				setLayout(row);
				const sitka::Layout centred{
					.display = sitka::Display::Flex,
					.alignItems = sitka::AlignItems::Center,
					.justifyContent = sitka::JustifyContent::Center,
					.flexShrink = 0.0F
				};
				if (offer.canFold) {
					fold = addChild<PickerControl>(
						{.id = getId() + "_fold", .size = {kFold, kFold}, .layout = centred, .onPress = [this] { onFold(offer.key); }}
					);
					chevron = fold.addChild<sitka::Icon>(
						{.size = {kIcon, kIcon}, .style = {.color = theme.get(tokens::color::textDim)}, .pointerEvents = sitka::PointerEvents::None}
					);
				} else {
					addChild<sitka::Component>({.size = {kFold, kFold}, .layout = {.flexShrink = 0.0F}});
				}
				label = addChild<PickerControl>({
					.id = getId() + "_label",
					.size = {0.0F, kLineHeight - 2.0F},
					.layout =
						{.display = sitka::Display::Flex,
						 .padding = {0.0F, kPad},
						 .alignItems = sitka::AlignItems::Center,
						 .justifyContent = sitka::JustifyContent::SpaceBetween,
						 .flexGrow = 1.0F},
					.onPress =
						[this] {
							if (offer.canPick) {
								onPick(offer);
							} else {
								onFold(offer.key);
							}
						},
				});
				label.addChild<sitka::Text>({
					.style = world_sim::text(
						theme, {.size = tokens::fontSize::fsBase, .color = isGroup ? tokens::color::textBright : tokens::color::text}
					),
					.pointerEvents = sitka::PointerEvents::None,
					.text = offer.text,
				});
				listed = label.addChild<sitka::Icon>({
					.size = {kIcon, kIcon},
					.style = {.color = theme.get(tokens::color::text)},
					.pointerEvents = sitka::PointerEvents::None,
					.name = "check",
				});
				show(offer);
			}

			void handleKey(sitka::KeyEvent& event) override {
				const sitka::Direction folds = offer.folded ? sitka::Direction::Right : sitka::Direction::Left;
				if (offer.canFold && event.type == sitka::KeyEvent::Type::Navigate && event.direction == folds) {
					event.consume();
					onFold(offer.key);
				}
			}

		  private:
			Offer									offer;
			std::function<void(const std::string&)> onFold;
			std::function<void(const Offer&)>		onPick;
			sitka::Ref<PickerControl>				fold; // none for a line with nothing under it
			sitka::Ref<sitka::Icon>					chevron;
			sitka::Ref<PickerControl>				label;
			sitka::Ref<sitka::Icon>					listed;
		};

	} // namespace

	void ConditionPicker::open(sitka::Component& opener, Args newArgs, int player) {
		close();
		args = std::move(newArgs);
		search.clear();
		dialog = sitka::Dialog::open(
			opener,
			{
				.id = "condition_picker",
				// Escape empties the search before it closes.
				.onKeyDown =
					[this](sitka::KeyEvent& event) {
						if (event.type == sitka::KeyEvent::Type::Cancel && !search.empty()) {
							event.consume();
							searchField.get()->setText("");
							search.clear();
							show();
						}
					},
				.title = args.title,
				.panelSize = {kWidth, sitka::kAuto},
			},
			player
		);
		const sitka::Theme& theme = opener.getContext()->getTheme();
		const float			ring = focusRingReach(theme);
		const auto			content = dialog.get()->content();
		searchField = content.addChild<sitka::TextInput>({
			.id = "condition_search",
			.size = {sitka::percent(100.0F), sitka::kAuto},
			.placeholder = "Search",
			.onChange =
				[this](const std::string& typed) {
					search = typed;
					show();
					scroller.get()->scrollTo({0.0F, 0.0F});
				},
		});
		scroller = content.addChild<sitka::Component>({
			.id = "condition_offers",
			.size = {sitka::kAuto, 0.0F},
			.margin = {0.0F, -ring},
			.layout =
				{.display = sitka::Display::Flex,
				 .flexDirection = sitka::FlexDirection::Column,
				 .padding = {ring, kScrollbarRoom, ring, ring},
				 .flexGrow = 1.0F},
			.overflow = sitka::Overflow::Scroll,
			.pointerEvents = sitka::PointerEvents::Auto, // for the wheel under the lines
		});
		lines = scroller.addChild<sitka::Component>({
			.minSize = {sitka::kAuto, kLeastLines * kLineHeight},
			.layout = {.display = sitka::Display::Flex, .flexDirection = sitka::FlexDirection::Column, .flexShrink = 0.0F},
			.focusGroup = sitka::FocusGroup{.orientation = sitka::FocusGroup::Orientation::Vertical},
		});
		nothingFound = scroller.addChild<sitka::Text>({
			.id = "condition_nothing_found",
			.visible = false,
			.layout = {.position = sitka::Position::Absolute, .inset = {.top = ring + kPad, .left = ring + kPad}},
			.style = world_sim::text(theme, {.size = tokens::fontSize::fsBase, .color = tokens::color::textDim}),
			.pointerEvents = sitka::PointerEvents::None,
			.text = "Nothing found",
		});
		show();
		DialogSize size(*dialog.get());
		size.measure({scroller.get()});
		size.hold();
		lines.get()->setMinSize({}); // fewer lines, in a window too small for them all, scroll no further than they go
		searchField.get()->focus(player);
	}

	void ConditionPicker::close() {
		if (sitka::Dialog* shown = dialog.get()) {
			sitka::Context&					context = *shown->getContext();
			const sitka::Ref<sitka::Dialog> entry = std::exchange(dialog, {});
			context.closeOverlay(entry);
		}
	}

	void ConditionPicker::show() {
		const std::vector<Offer> offers = args.offers(search);
		nothingFound.get()->setVisible(offers.empty());
		lines.get()->reconcileChildren(
			offers,
			// A line is made with its fold control or without.
			[](const Offer& offer) { return offer.key + (offer.canFold ? "+" : ""); },
			[this](const Offer& offer) {
				return lines.addChild<PickerLine>({
					.id = "offer_" + offer.key,
					.offer = offer,
					.onFold =
						[this](const std::string& key) {
							args.onFold(key);
							show();
						},
					.onPick =
						[this](const Offer& picked) {
							const Offer chosen = picked; // the line it is in goes with the dialog
							close();
							args.onPick(chosen);
						},
				});
			},
			[](sitka::Component& line, const Offer& offer) { static_cast<PickerLine&>(line).show(offer); }
		);
	}

} // namespace world_sim
