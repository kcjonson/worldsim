#include "ColonistListView.h"

#include "scenes/shared/SalalUi.h"

#include <sitka/Context.h>

#include <algorithm>
#include <iterator>
#include <string>

namespace world_sim {

	namespace {
		// The kit's bar takes the last 8 px of a scroller's width; 2 more keep it off the cards.
		constexpr float kScrollbarRoom = 10.0F;
		// Past the double click: the ui's clock, which the timer runs on, is up to a frame behind the press.
		constexpr double kHoldMs = (ColonistListView::kDoubleClickSeconds + 0.1) * 1000.0;
	} // namespace

	ColonistListView::ColonistListView(const Args& args)
		: onColonistSelected(args.onColonistSelected),
		  onColonistFollowed(args.onColonistFollowed) {}

	void ColonistListView::onMount() {
		setSize({kWidth + kScrollbarRoom, sitka::kAuto});
		sitka::Layout column = getLayout();
		column.display = sitka::Display::Flex;
		column.flexDirection = sitka::FlexDirection::Column;
		column.alignItems = sitka::AlignItems::Start;
		setLayout(column);
		setOverflow(sitka::Overflow::Scroll);
		cards = addChild<sitka::Component>({
			.id = "colonist_cards",
			.size = {kWidth, sitka::kAuto},
			.layout =
				{.display = sitka::Display::Flex,
				 .flexDirection = sitka::FlexDirection::Column,
				 .gap = getContext()->getTheme().get(tokens::spacing::space2)},
			.pointerEvents = sitka::PointerEvents::Auto,
		});
	}

	void ColonistListView::update(ColonistListModel& model, ecs::World& world) {
		model.refresh(world);
		const std::vector<adapters::ColonistData>& colonists = model.colonists();
		const ecs::EntityID						   selectedId = model.selectedId();

		std::optional<Held> held;
		if (!std::ranges::equal(shownIds, colonists, {}, {}, &adapters::ColonistData::id)) {
			held = firstInView(colonists);
			shownIds.clear();
			std::ranges::transform(colonists, std::back_inserter(shownIds), &adapters::ColonistData::id);
		}
		// Every frame, whatever the model's change flag says: activity progress ticks each frame, and a
		// card's texts skip a value they already show.
		cards.get()->reconcileChildren(
			colonists,
			[](const adapters::ColonistData& colonist) { return std::to_string(colonist.id); },
			[&](const adapters::ColonistData& colonist) -> sitka::Ref<sitka::Component> {
				const ecs::EntityID id = colonist.id;
				return cards.addChild<ColonistListItem>({
					.id = "colonist_" + std::to_string(id),
					.size = {sitka::percent(100.0F), sitka::kAuto},
					.onClick = [this, id](sitka::PointerEvent& event) { clicked(id, event.time); },
					.colonist = colonist,
					.isSelected = colonist.id == selectedId,
					.onSelect = onColonistSelected,
				});
			},
			[selectedId](sitka::Component& card, const adapters::ColonistData& colonist) {
				auto& item = static_cast<ColonistListItem&>(card);
				item.setColonistData(colonist);
				item.setSelected(colonist.id == selectedId);
			}
		);
		cards.get()->setVisible(!colonists.empty());
		if (held.has_value()) {
			getContext()->layout();
			scrollTo({0.0F, cardOf(held->id)->getBounds().y - held->top});
		}

		// While the cards scroll, the strip their bar is in is the list's whole; otherwise nothing is there.
		const sitka::PointerEvents beside = getScrollMax().y > 0.0F ? sitka::PointerEvents::Auto : sitka::PointerEvents::Passthrough;
		if (getPointerEvents() != beside) {
			setPointerEvents(beside);
		}
	}

	void ColonistListView::showSelected(ecs::EntityID selected) {
		if (selected == shownSelection) {
			return;
		}
		shownSelection = selected;
		if (cardOf(selected) == nullptr) {
			return;
		}
		getContext()->layout();
		const cedar::Rect card = cardOf(selected)->getBounds();
		scrollTo({0.0F, std::min(std::max(getScroll().y, card.bottom() - getSize().y), card.y)});
	}

	// Runs before the card's own press selects it, so a double click follows, then selects.
	void ColonistListView::clicked(ecs::EntityID id, double time) {
		shownSelection = id;
		holdSize();
		if (id == lastClickedId && time - lastClickTime < kDoubleClickSeconds) {
			if (onColonistFollowed) {
				onColonistFollowed(id);
			}
			// A third click starts over rather than following again.
			lastClickedId = ecs::EntityID{0};
			lastClickTime = 0.0;
			return;
		}
		lastClickedId = id;
		lastClickTime = time;
	}

	void ColonistListView::holdSize() {
		getContext()->getAnimator().cancel(release);
		setMaxSize({sitka::kAuto, getSize().y});
		release = after(kHoldMs, [this] { setMaxSize({}); });
	}

	const ColonistListItem* ColonistListView::cardOf(ecs::EntityID id) const {
		for (const sitka::ComponentId childId : cards.get()->getChildren()) {
			const auto* card = static_cast<const ColonistListItem*>(getContext()->find(childId));
			if (card != nullptr && card->getEntityId() == id) {
				return card;
			}
		}
		return nullptr;
	}

	std::optional<ColonistListView::Held> ColonistListView::firstInView(const std::vector<adapters::ColonistData>& colonists) const {
		for (const ecs::EntityID id : shownIds) {
			const cedar::Rect card = cardOf(id)->getBounds();
			if (card.bottom() > getScroll().y && std::ranges::find(colonists, id, &adapters::ColonistData::id) != colonists.end()) {
				return Held{.id = id, .top = card.y - getScroll().y};
			}
		}
		return std::nullopt;
	}

} // namespace world_sim
