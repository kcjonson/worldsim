#include "ConditionsDialog.h"

#include "DialogSize.h"

#include "scenes/game/ui/components/CutSelectLabel.h"
#include "scenes/shared/SalalUi.h"

#include <sitka/Context.h>
#include <sitka/components/Tooltip.h>
#include <sitka/theme/Tokens.h>
#include <sitka/theme/Variants.h>

#include <algorithm>
#include <cstdint>
#include <initializer_list>
#include <string>
#include <utility>

namespace world_sim {

	namespace {

		using ConditionId = outfits::ConditionId;

		constexpr float kWidth = 740.0F;
		constexpr float kLeastRows = 8.0F; // room for as many, however few there are as it opens
		constexpr float kScrollbarRoom = 10.0F;
		constexpr float kWhoseWidth = 190.0F;
		constexpr float kHeaderInset = 16.0F; // sitka::Dialog's title from the panel's edges
		constexpr float kCloseRoom = 36.0F;	  // and its close button, with a gap
		constexpr float kHeaderLine = 24.0F;
		constexpr float kFooterGap = 12.0F;
		constexpr float kPastTheEnds = ConditionRow::kHeight; // a row dropped this near past the first or the last takes its place
		constexpr float kDragEdge = 40.0F;	   // this near the list's top or bottom a dragged row scrolls it
		constexpr float kDragScroll = 480.0F; // px a second

		const char* const kEveryone = "everyone";

		std::string idOf(ConditionId id) {
			return "condition_" + std::to_string(static_cast<std::uint32_t>(id));
		}

		std::string valueOf(std::optional<ecs::EntityID> colonist) {
			return colonist.has_value() ? std::to_string(*colonist) : kEveryone;
		}

	} // namespace

	ConditionsDialog::ConditionsDialog(const Args& args)
		: onClose(args.onClose),
		  model(args.workRows) {}

	void ConditionsDialog::open(sitka::Component& opener, std::optional<ecs::EntityID> colonist, int player) {
		model.show(colonist);
		if (isOpen()) {
			return;
		}
		sized = false;
		added.reset();
		peopleShown.clear();
		whoseShown.reset();
		dialog = sitka::Dialog::open(
			opener,
			{
				.id = "conditions",
				.title = "Conditions",
				.panelSize = {kWidth, sitka::kAuto},
				.onClose =
					[this] {
						closed();
						if (onClose) {
							onClose();
						}
					},
			},
			player
		);
		if (sitka::Dialog* shown = dialog.get()) {
			build(*shown);
		}
	}

	void ConditionsDialog::close() {
		if (sitka::Dialog* shown = dialog.get()) {
			sitka::Context&					context = *shown->getContext();
			const sitka::Ref<sitka::Dialog> entry = dialog;
			closed();
			context.closeOverlay(entry);
		}
	}

	// Everything it built lives under the dialog and reads null from here.
	void ConditionsDialog::closed() {
		dialog = {};
		dragged = {};
	}

	void ConditionsDialog::build(sitka::Dialog& shown) {
		const sitka::Theme& theme = shown.getContext()->getTheme();
		const float			controlHeight = sitka::sizeMetrics(theme, sitka::ControlSize::Sm).controlHeight;
		const auto			content = shown.content();

		// Beside the title: the dialog's header holds only its own.
		whose = shown.panel().addChild<sitka::Select>({
			.id = "conditions_whose",
			.size = {kWhoseWidth, controlHeight},
			.layout =
				{.position = sitka::Position::Absolute,
				 .inset = {.top = kHeaderInset + ((kHeaderLine - controlHeight) * 0.5F), .right = kHeaderInset + kCloseRoom}},
			.zIndex = 1,
			.controlSize = sitka::ControlSize::Sm,
			.onChange =
				[this](const std::string& chosen) {
					const auto found = std::ranges::find(model.colonists(), chosen, [](const ConditionsModel::Colonist& each) {
						return valueOf(each.id);
					});
					model.show(found == model.colonists().end() ? std::nullopt : std::optional(found->id));
					rows.get()->scrollTo({0.0F, 0.0F});
				},
		});
		whoseProbe = shown.panel().addChild<sitka::Text>({.visible = false});

		pane = content.addChild<sitka::Component>({
			.id = "conditions_pane",
			.layout =
				{.display = sitka::Display::Flex, .flexDirection = sitka::FlexDirection::Column, .gap = kFooterGap, .flexGrow = 1.0F},
		});
		rows = pane.addChild<sitka::Component>({
			.id = "conditions_rows",
			.size = {sitka::kAuto, 0.0F}, // for its content to be measured
			.minSize = {sitka::kAuto, kLeastRows * ConditionRow::kHeight},
			.margin = {0.0F, -kScrollbarRoom, 0.0F, 0.0F}, // the scrollbar is in the dialog's padding
			.layout =
				{.display = sitka::Display::Flex,
				 .flexDirection = sitka::FlexDirection::Column,
				 .padding = {0.0F, kScrollbarRoom, 0.0F, 0.0F}},
			.overflow = sitka::Overflow::Scroll,
			.pointerEvents = sitka::PointerEvents::Auto, // for the wheel between the rows
		});
		noRows = pane.addChild<sitka::Text>({
			.id = "conditions_none",
			.visible = false,
			.style = world_sim::text(theme, {.size = tokens::fontSize::fsBase, .color = tokens::color::textDim}),
			.text = "No conditions",
		});
		addButton = pane.addChild<sitka::Button>({
			.id = "condition_add",
			.layout = {.flexShrink = 0.0F, .alignSelf = sitka::AlignItems::Start},
			.label = "Add condition",
			.icon = "plus",
			.controlSize = sitka::ControlSize::Sm,
			.onPress = [this] { openAdd(); },
		});
		addFooter(*content.get());
		// The rows take what is dropped on them, and this what is dropped just past them. The keys have the rows alone.
		shown.panel().get()->setDropTarget({
			.accepts = [this](const sitka::Drag& drag) { return endPlaceFor(drag).has_value(); },
			.onDragLeave = [this](const sitka::Drag& /*drag*/) { showEndMark(nullptr); },
			.onDrop =
				[this](const sitka::Drag& drag) {
					showEndMark(nullptr);
					model.move(*ConditionRow::carriedBy(drag), *endPlaceFor(drag));
				},
		});
	}

	void ConditionsDialog::addFooter(sitka::Component& content) {
		footer = content.addChild<sitka::Component>({
			.id = "conditions_footer",
			.layout =
				{.display = sitka::Display::Flex,
				 .flexDirection = sitka::FlexDirection::Column,
				 .gap = kFooterGap,
				 .padding = {kFooterGap * 0.5F, 0.0F, 0.0F, 0.0F},
				 .flexShrink = 0.0F},
		});
		footer.addChild<sitka::Rectangle>(
			{.size = {sitka::kAuto, 1.0F}, .style = {.backgroundColor = content.getContext()->getTheme().get(tokens::color::lineEdge)}}
		);
		const auto buttons = footer.addChild<sitka::Component>(
			{.layout = {.display = sitka::Display::Flex, .justifyContent = sitka::JustifyContent::SpaceBetween}}
		);
		copyButton = buttons.addChild<sitka::Button>({
			.id = "conditions_copy",
			.label = "Copy to...",
			.controlSize = sitka::ControlSize::Sm,
			.onPress = [this] { openCopy(); },
		});
		sameButton = buttons.addChild<sitka::Button>({
			.id = "conditions_same",
			.label = "Same as everyone",
			.controlSize = sitka::ControlSize::Sm,
			.onPress = [this] { model.sameAsEveryone(); },
		});
	}

	void ConditionsDialog::update(ecs::World& world, float deltaTime) {
		if (!isOpen()) {
			return;
		}
		if (model.refresh(world) || !sized) {
			showWhose();
			showRows();
			showMenus();
		}
		if (!sized) {
			sizeToContent();
		}
		if (added.has_value()) {
			for (const sitka::ComponentId child : rows.get()->getChildren()) {
				if (const sitka::Component* row = rows.get()->getContext()->find(child); row->getId() == idOf(*added)) {
					bringIntoView(*row);
				}
			}
			added.reset();
		}
		followDrag(deltaTime);
	}

	// With the footer in it, so that turning to a colonist finds its room there.
	void ConditionsDialog::sizeToContent() {
		sized = true;
		footer.get()->setVisible(true);
		DialogSize size(*dialog.get());
		size.measure({rows.get()});
		size.hold();
		footer.get()->setVisible(model.shown().has_value());
		// From here the rows are as tall as they need, up to what the panel leaves them, with Add condition right under.
		pane.get()->setSize({sitka::kAuto, 0.0F});
		rows.get()->setSize({});
		rows.get()->setMinSize({});
		rows.get()->setVisible(!model.rows().empty());
	}

	void ConditionsDialog::showWhose() {
		const std::vector<ConditionsModel::Colonist>& people = model.colonists();
		if (people != peopleShown || whose.get()->getOptions().empty()) {
			peopleShown = people;
			std::vector<sitka::SelectOption> options{{.label = "Everyone", .value = kEveryone}};
			for (const ConditionsModel::Colonist& each : people) {
				options.push_back({.label = cutSelectLabel(*whose.get(), *whoseProbe.get(), each.name), .value = valueOf(each.id)});
			}
			whose.get()->setOptions(std::move(options));
			if (CopyClothingMenu* menu = copyMenu.get()) {
				dialog.get()->getContext()->closeOverlay(menu->self());
			}
		}
		if (model.shown() != whoseShown) {
			whoseShown = model.shown();
			closeMenus();
		}
		whose.get()->setValue(valueOf(model.shown()));
		const auto person = std::ranges::find(people, model.shown(), &ConditionsModel::Colonist::id);
		const bool isCut = person != people.end() && whose.get()->getSelectedLabel() != person->name;
		whose.get()->setTooltip(isCut ? sitka::tooltip({.description = person->name}) : sitka::Component::TooltipOpener{});
		footer.get()->setVisible(model.shown().has_value());
		copyButton.get()->setEnabled(people.size() > 1);
		sameButton.get()->setEnabled(model.differs());
	}

	void ConditionsDialog::showRows() {
		rows.get()->reconcileChildren(
			model.rows(),
			// A row is made with a handle or without.
			[](const ConditionsModel::Row& row) { return idOf(row.id) + (row.isOwn ? "own" : ""); },
			[this](const ConditionsModel::Row& row) {
				const ConditionId id = row.id;
				return rows.addChild<ConditionRow>({
					.id = idOf(id),
					.row = row,
					.onDetail = [this, id](sitka::Component& opener, int player) { openDetail(id, opener, player); },
					.onOutfits = [this, id](sitka::Component& opener, int player) { openOutfits(id, opener, player); },
					.onRemove = [this, id] { model.remove(id); },
					.onDrop =
						[this, id](ConditionId dropped) {
							const auto at = std::ranges::find(model.rows(), id, &ConditionsModel::Row::id);
							model.move(dropped, static_cast<std::size_t>(at - model.rows().begin()));
						},
				});
			},
			[](sitka::Component& /*shown*/, const ConditionsModel::Row& /*row*/) {}
		);
		for (std::size_t place = 0; place < model.rows().size(); ++place) {
			rowAt(place).show(model.rows()[place], place);
		}
		noRows.get()->setVisible(model.rows().empty());
		rows.get()->setVisible(!model.rows().empty() || !sized); // it holds the room the size is worked out from
	}

	ConditionRow& ConditionsDialog::rowAt(std::size_t place) const {
		return *static_cast<ConditionRow*>(rows.get()->getContext()->find(rows.get()->getChildren()[place]));
	}

	void ConditionsDialog::openDetail(ConditionId id, sitka::Component& opener, int player) {
		const ConditionsModel::Row* row = model.row(id);
		if (row == nullptr) {
			return;
		}
		if (row->asks == outfits::ConditionAsks::Hours) {
			menuFor = id;
			hoursMenu = ConditionHoursMenu::open(
				opener,
				{.hoursInDay = model.hoursInDay(),
				 .from = row->fromHour,
				 .to = row->toHour,
				 .onChange = [this, id](int from, int to) { model.setHours(id, from, to); }},
				player
			);
			return;
		}
		picker.open(
			opener,
			{.title = "Choose work",
			 .offers = [this, id](std::string_view search) { return model.workOffers(id, search); },
			 .onFold = [this](const std::string& key) { model.toggleFold(key); },
			 .onPick = [this, id](const ConditionsModel::Offer& offer) { model.setWork(id, offer.work); }},
			player
		);
	}

	void ConditionsDialog::openOutfits(ConditionId id, sitka::Component& opener, int player) {
		menuFor = id;
		outfitMenu = ConditionOutfitMenu::open(
			opener,
			{.choices = [this, id] { return model.outfitsFor(id); },
			 .onTick = [this, id](outfits::OutfitId outfit, bool ticked) { model.tick(id, outfit, ticked); },
			 .canName = [this](const std::string& name) { return model.canName(name); },
			 .onNew = [this, id](const std::string& name) { model.addNewOutfit(id, name); }},
			player
		);
	}

	void ConditionsDialog::openAdd() {
		picker.open(
			*addButton.get(),
			{.title = "Add condition",
			 .offers = [this](std::string_view search) { return model.offers(search); },
			 .onFold = [this](const std::string& key) { model.toggleFold(key); },
			 .onPick = [this](const ConditionsModel::Offer& offer) { added = model.add(offer); }}
		);
	}

	void ConditionsDialog::openCopy() {
		std::vector<CopyClothingMenu::Person> others;
		for (const ConditionsModel::Colonist& each : model.colonists()) {
			if (each.id != model.shown()) {
				others.push_back({.id = each.id, .name = each.name});
			}
		}
		copyMenu = CopyClothingMenu::open(
			*copyButton.get(),
			{.colonists = std::move(others), .onCopy = [this](const std::vector<ecs::EntityID>& colonists) { model.copyTo(colonists); }}
		);
	}

	void ConditionsDialog::showMenus() {
		if (ConditionOutfitMenu* menu = outfitMenu.get()) {
			menu->show();
		}
		if (ConditionHoursMenu* menu = hoursMenu.get()) {
			if (const ConditionsModel::Row* row = model.row(*menuFor)) {
				menu->show(row->fromHour, row->toHour);
			}
		}
	}

	// What they do is for the list they were opened on.
	void ConditionsDialog::closeMenus() {
		sitka::Context& context = *dialog.get()->getContext();
		picker.close();
		for (sitka::Component* menu : std::initializer_list<sitka::Component*>{outfitMenu.get(), hoursMenu.get(), copyMenu.get()}) {
			if (menu != nullptr) {
				context.closeOverlay(menu->self());
			}
		}
	}

	std::optional<std::size_t> ConditionsDialog::endPlaceFor(const sitka::Drag& drag) const {
		const std::size_t count = rows.get()->getChildren().size();
		if (drag.via != sitka::DragVia::Pointer || !ConditionRow::carriedBy(drag).has_value() || count == 0) {
			return std::nullopt;
		}
		const cedar::Rect first = rowAt(0).screenBounds();
		const cedar::Rect last = rowAt(count - 1).screenBounds();
		if (drag.at.y < first.y && drag.at.y >= first.y - kPastTheEnds) {
			return 0;
		}
		const float bottom = last.y + last.height;
		return drag.at.y >= bottom && drag.at.y < bottom + kPastTheEnds ? std::optional(count - 1) : std::nullopt;
	}

	void ConditionsDialog::showEndMark(const sitka::Drag* drag) {
		const std::size_t				 count = rows.get()->getChildren().size();
		const std::optional<std::size_t> place = drag != nullptr ? endPlaceFor(*drag) : std::nullopt;
		for (const std::size_t end : {std::size_t{0}, count - 1}) {
			if (end < count) {
				rowAt(end).showMark(place == end ? drag : nullptr);
			}
		}
	}

	void ConditionsDialog::followDrag(float deltaTime) {
		sitka::Component&  list = *rows.get();
		const sitka::Drag* drag = dialog.get()->getContext()->drag();
		if (drag == nullptr) {
			if (sitka::Component* box = dragged.get()) {
				box->setTransform({});
			}
			dragged = {};
			return;
		}
		if (drag->via == sitka::DragVia::Keys) {
			if (const sitka::Component* target = drag->target.get(); target != nullptr && target->parent().get() == &list) {
				bringIntoView(*target);
			}
			return;
		}
		if (dragged.get() == nullptr) {
			dragged = drag->ghost;
			draggedFrom = list.getScroll().y;
		}
		if (drag->target == dialog.get()->panel()) {
			showEndMark(drag);
		}
		const float fromTop = list.screenToLocal(drag->at).y;
		const float fromBottom = list.getSize().y - fromTop;
		const float over = kDragEdge - std::min(fromTop, fromBottom);
		if (over > 0.0F) {
			const float way = fromTop < fromBottom ? -1.0F : 1.0F;
			list.scrollBy({0.0F, way * kDragScroll * deltaTime * std::min(over / kDragEdge, 1.0F)});
		}
		// What is dragged is still the list's, and would go with it from under the pointer.
		dragged.get()->setTransform({.translate = {0.0F, list.getScroll().y - draggedFrom}});
	}

	void ConditionsDialog::bringIntoView(const sitka::Component& row) {
		sitka::Component& list = *rows.get();
		list.getContext()->layout();
		const cedar::Rect box = row.getBounds();
		list.scrollTo({0.0F, std::min(box.y, std::max(list.getScroll().y, box.y + box.height - list.getSize().y))});
	}

} // namespace world_sim
