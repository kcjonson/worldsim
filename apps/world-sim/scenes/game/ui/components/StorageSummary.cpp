#include "StorageSummary.h"

#include "scenes/shared/SalalUi.h"

#include <sitka/Context.h>
#include <sitka/shapes/Text.h>

#include <format>
#include <string>
#include <utility>
#include <vector>

namespace world_sim {

	namespace {
		constexpr float kCurrentMaxHeight = 240.0F;
		// Room for the rest of the panel, its buttons included, in the smallest window with Current at its tallest.
		constexpr float kCallingForMaxHeight = 96.0F;
		constexpr float kScrollbarReserve = 10.0F;

		// A name and the number right after it, the name wrapping where the two don't fit; then what is on its way at the end
		// of the row, when anything is.
		class CountRow : public sitka::Component {
		  public:
			struct Args {
				UI_COMMON_ARGS
				std::string label;
				std::string count;
				std::string onTheWay;
			};

			explicit CountRow(const Args& args)
				: label(args.label),
				  count(args.count),
				  onTheWay(args.onTheWay) {}

			void show(const std::string& countShown, const std::string& onTheWayShown) {
				countText.get()->setText(countShown);
				onTheWayText.get()->setText(onTheWayShown);
				onTheWayText.get()->setVisible(!onTheWayShown.empty());
			}

			[[nodiscard]] const char* typeName() const override { return "CountRow"; }

		  protected:
			void onMount() override {
				sitka::Component::onMount();
				const sitka::Theme& theme = getContext()->getTheme();
				sitka::Layout		row = getLayout();
				row.display = sitka::Display::Flex;
				row.gap = theme.get(tokens::spacing::space15);
				row.alignItems = sitka::AlignItems::Start;
				setLayout(row);
				addChild<sitka::Text>(
					{.style = world_sim::text(theme, {.size = tokens::fontSize::fsSm, .color = tokens::color::text}), .text = label, .wrap = true}
				);
				countText = addChild<sitka::Text>({
					.layout = {.flexShrink = 0.0F},
					.style = world_sim::text(
						theme, {.family = sitka::tokens::font::family::mono, .size = tokens::fontSize::fsSm, .color = tokens::color::textBright}
					),
				});
				onTheWayText = addChild<sitka::Text>({
					.layout = {.flexGrow = 1.0F, .flexShrink = 0.0F},
					.style = world_sim::text(
						theme, {.size = tokens::fontSize::fsSm, .color = tokens::color::textDim, .align = cedar::HorizontalAlign::Right}
					),
				});
				show(count, onTheWay);
			}

		  private:
			std::string				label;
			std::string				count;
			std::string				onTheWay;
			sitka::Ref<sitka::Text> countText;
			sitka::Ref<sitka::Text> onTheWayText;
		};

		std::string countOf(const StorageSlot::Held& item) {
			return std::to_string(item.count);
		}
		std::string onTheWayOf(const StorageSlot::Held& /*item*/) {
			return {};
		}
		std::string countOf(const StorageSlot::Wanted& item) {
			return std::format("{} / {}", item.held, item.minimum);
		}
		std::string onTheWayOf(const StorageSlot::Wanted& item) {
			return item.onTheWay > 0 ? std::format("{} on the way", item.onTheWay) : std::string{};
		}

		template <typename Item>
		void fillRows(sitka::Component& list, const std::vector<Item>& items) {
			list.reconcileChildren(
				items,
				[](const Item& item) { return item.defName; },
				[&list](const Item& item) -> sitka::Ref<sitka::Component> {
					return list.addChild<CountRow>({.label = item.label, .count = countOf(item), .onTheWay = onTheWayOf(item)});
				},
				[](sitka::Component& shown, const Item& item) { static_cast<CountRow&>(shown).show(countOf(item), onTheWayOf(item)); }
			);
		}
	} // namespace

	void StorageSummary::onMount() {
		sitka::Component::onMount();
		const sitka::Theme& theme = getContext()->getTheme();
		const auto			column = [](float gap) {
			 return sitka::Layout{.display = sitka::Display::Flex, .flexDirection = sitka::FlexDirection::Column, .gap = gap};
		};
		setLayout(column(theme.get(tokens::spacing::space2)));
		fullness = addChild<sitka::ProgressBar>({.id = "container_fullness", .controlSize = sitka::ControlSize::Sm, .inlineLabel = true});

		const auto section = [&](const std::string& id, const char* heading, sitka::Layout listLayout, float maxHeight) {
			Section made;
			made.whole = addChild<sitka::Component>({.id = id, .layout = column(theme.get(tokens::spacing::space1))});
			made.whole.addChild<sitka::Text>(
				{.style = world_sim::text(theme, {.size = tokens::fontSize::fsSm, .color = tokens::color::textDim}), .text = heading}
			);
			listLayout.padding = {0.0F, kScrollbarReserve, 0.0F, 0.0F};
			made.list = made.whole.addChild<sitka::Component>({
				.id = id + "_list",
				.maxSize = {sitka::kAuto, maxHeight},
				.layout = std::move(listLayout),
				.overflow = sitka::Overflow::Scroll,
				.pointerEvents = sitka::PointerEvents::Auto, // for the wheel between what is in it
			});
			return made;
		};
		const float	  rowGap = theme.get(tokens::spacing::space1);
		sitka::Layout twoColumns{.display = sitka::Display::Grid, .gap = rowGap};
		twoColumns.gridTemplateColumns = {sitka::minmax(0.0F, sitka::fr(1.0F)), sitka::minmax(0.0F, sitka::fr(1.0F))};
		current = section("container_current", "Current", twoColumns, kCurrentMaxHeight);
		callingFor = section("container_calling_for", "Calling for", column(rowGap), kCallingForMaxHeight);
		fill();
	}

	void StorageSummary::show(const StorageSlot& shown) {
		if (shown == storage) {
			return;
		}
		storage = shown;
		fill();
	}

	void StorageSummary::fill() {
		const bool			full = storage.usedSlots >= storage.slots;
		sitka::ProgressBar& bar = *fullness.get();
		bar.setTone(full ? sitka::Tone::Warning : sitka::Tone::Info);
		bar.setValue(full ? 1.0F : static_cast<float>(storage.usedSlots) / static_cast<float>(storage.slots));
		bar.setLabel(full ? "Full" : storage.usedSlots == 0 ? "Empty" : "");
		bar.setValueText(std::format("{} / {} slots", storage.usedSlots, storage.slots));

		current.whole.get()->setVisible(!storage.current.empty());
		fillRows(*current.list.get(), storage.current);
		callingFor.whole.get()->setVisible(!storage.callingFor.empty());
		fillRows(*callingFor.list.get(), storage.callingFor);
	}

} // namespace world_sim
