#include "WorkPrioritiesDialog.h"

#include "DialogSize.h"

#include "scenes/game/ui/dialogs/work/HeldPlace.h"
#include "scenes/game/ui/dialogs/work/WorkCell.h"
#include "scenes/game/ui/dialogs/work/WorkEdgeFade.h"
#include "scenes/game/ui/dialogs/work/WorkFilterMenu.h"
#include "scenes/game/ui/dialogs/work/WorkHeader.h"
#include "scenes/game/ui/dialogs/work/WorkLevelStrip.h"
#include "scenes/game/ui/dialogs/work/WorkRowLabel.h"
#include "scenes/game/ui/dialogs/work/WorkRowNumbers.h"
#include "scenes/shared/SalalUi.h"

#include <ecs/WorkPriorities.h>

#include <sitka/Context.h>
#include <sitka/components/Checkbox.h>
#include <sitka/components/SegmentedControl.h>
#include <sitka/theme/Variants.h>

#include <algorithm>
#include <cmath>
#include <string>
#include <utility>
#include <vector>

namespace world_sim {

	namespace {

		using Column = WorkPrioritiesModel::Column;
		using Row = WorkPrioritiesModel::Row;
		using Mode = WorkPrioritiesModel::Mode;

		constexpr float kLabelWidth = 190.0F;
		constexpr float kPinnedWidth = kLabelWidth + WorkRowNumbers::kWidth; // what stays as the cells scroll sideways
		constexpr float kEveryoneWidth = 72.0F;
		constexpr float kColonistWidth = 64.0F;
		constexpr float kRowHeight = 24.0F;
		constexpr float kCellGap = 1.0F; // round each cell, so 2 px between two
		constexpr float kHeadGap = 4.0F;
		constexpr float kScrollbarRoom = 10.0F;
		constexpr float kContentPad = 16.0F; // sitka::Dialog's, round its content
		constexpr float kLeastRows = 12.0F;		  // room for as many, however few are listed as it opens
		constexpr float kNumberHeadHeight = 16.0F; // the names' own
		constexpr float kToolGap = 16.0F;
		constexpr float kSearchWidth = 132.0F;
		constexpr float kFilterWidth = 152.0F;
		constexpr float kHoverColumnGap = 16.0F;
		constexpr float kHeaderInset = 16.0F; // sitka::Dialog's title from the panel's edges
		constexpr float kCloseRoom = 32.0F;	  // and its close button, with a gap
		constexpr float kHeaderLine = 24.0F;
		constexpr float kStatusHoverWidth = 360.0F;
		constexpr float kHoverNameWidth = 140.0F; // the most of it a name takes
		constexpr float kHoverLineGap = 4.0F;	   // sitka::Tooltip's own
		constexpr float kMoved = 0.5F;			   // less is rounding, as a cell scrolled back to its place is out by

		float widthOf(const Column& column) {
			return column.id == ecs::kEveryone ? kEveryoneWidth : kColonistWidth;
		}

		// The line over each top-level row, drawn in the labels and again in the cells so it crosses both. It fills the gap
		// between two rows: a 1 px line falls between the screen's pixels at some interface sizes.
		void addRowLine(sitka::Component& line, const Row& row) {
			if (row.depth > 0) {
				return;
			}
			const sitka::Theme& theme = line.getContext()->getTheme();
			line.addChild<sitka::Rectangle>({
				.size = {sitka::kAuto, 2.0F * kCellGap},
				.layout = {.position = sitka::Position::Absolute, .inset = {.top = -kCellGap, .right = 0.0F, .left = 0.0F}},
				.style = {.backgroundColor = theme.get(tokens::color::lineEdge)},
				.pointerEvents = sitka::PointerEvents::None,
			});
		}

		sitka::Layout rowOf(sitka::AlignItems align = sitka::AlignItems::Stretch) {
			return {.display = sitka::Display::Flex, .alignItems = align, .flexShrink = 0.0F};
		}

		sitka::Layout columnOf() {
			return {.display = sitka::Display::Flex, .flexDirection = sitka::FlexDirection::Column, .flexShrink = 0.0F};
		}

		// The least scroll along one axis that shows a box from `first` to `last` with `beside` more at each end, or as much of
		// that as `room` has.
		float scrollToShow(float at, float room, float first, float last, float beside) {
			const float spare = std::clamp((room - (last - first)) * 0.5F, 0.0F, beside);
			return std::min(first - spare, std::max(at, last + spare - room));
		}

		const sitka::Style kUnmarked{.backgroundColor = cedar::Color::transparent()}; // a row the pointer is not on

		// A key whose character the search field types; a command (Ctrl+V) isn't one.
		bool isTyped(const sitka::KeyEvent& event) {
			return event.type == sitka::KeyEvent::Type::Down &&
				   (event.mods & (sitka::ModControl | sitka::ModAlt | sitka::ModSuper)) == 0 &&
				   ((event.key >= sitka::Key::A && event.key <= sitka::Key::Z) ||
					(event.key >= sitka::Key::Num0 && event.key <= sitka::Key::Num9));
		}

		bool isUnder(const sitka::Component& component, const sitka::Component& above) {
			const sitka::Component* node = &component;
			while (node != nullptr && node != &above) {
				node = node->parent().get();
			}
			return node != nullptr;
		}

	} // namespace

	WorkPrioritiesDialog::WorkPrioritiesDialog(const Args& args)
		: onClose(args.onClose),
		  onOpenColonist(args.onOpenColonist),
		  model(args.entries) {}

	WorkPrioritiesDialog::~WorkPrioritiesDialog() = default;

	void WorkPrioritiesDialog::open(sitka::Component& opener, std::optional<ecs::EntityID> colonist, int player) {
		scrollTo = colonist;
		openedFor = colonist;
		if (isOpen()) {
			WorkPrioritiesModel::Filter filter = model.filter();
			if (colonist.has_value() && !filter.colonists.empty() && std::ranges::find(filter.colonists, *colonist) == filter.colonists.end()) {
				filter.colonists.push_back(*colonist);
				model.setFilter(*world, std::move(filter));
			}
			showColumns();
			return;
		}
		model.invalidate();
		sized = false;
		headsAcross = 0.0F;
		focusShown = {};
		pointerAt.reset();
		const auto follow = [this](sitka::PointerEvent& event) { pointerAt = event.screen; };
		dialog = sitka::Dialog::open(
			opener,
			{
				.id = "work_priorities",
				.onPointerMove = follow,
				.onPointerEnter = follow,
				.onPointerLeave = [this](sitka::PointerEvent&) { pointerAt.reset(); },
				.onKeyDown = [this](sitka::KeyEvent& event) { handleKey(event); },
				.title = "Work",
				.panelSize = {sitka::kAuto, sitka::kAuto},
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

	void WorkPrioritiesDialog::close() {
		if (sitka::Dialog* shown = dialog.get()) {
			sitka::Context&					context = *shown->getContext();
			const sitka::Ref<sitka::Dialog> entry = dialog;
			closed();
			context.closeOverlay(entry);
		}
	}

	// Everything it built lives under the dialog and reads null from here.
	void WorkPrioritiesDialog::closed() {
		dialog = {};
		world = nullptr;
	}

	void WorkPrioritiesDialog::handleKey(sitka::KeyEvent& event) {
		// A repeat is the P that opened it, held.
		if (event.type == sitka::KeyEvent::Type::Down && event.key == sitka::Key::P && event.mods == 0 && !event.repeat) {
			event.consume();
			dialog.get()->close();
			return;
		}
		// Escape is a menu's while one is open.
		if (event.type == sitka::KeyEvent::Type::Cancel && !isMenuOpen() && !search.get()->getText().empty()) {
			event.consume();
			search.get()->setText("");
			model.setSearch("");
		}
	}

	bool WorkPrioritiesDialog::isMenuOpen() const {
		return strip.get() != nullptr || columnMenu.get() != nullptr || filterMenu.get() != nullptr;
	}

	// All of it within the pinned columns' width, which is the same at every window and interface size.
	void WorkPrioritiesDialog::addTools(sitka::Component& corner) {
		sitka::Layout toolRow = rowOf(sitka::AlignItems::Center);
		toolRow.justifyContent = sitka::JustifyContent::SpaceBetween;
		toolRow.padding = {0.0F, kToolGap, 0.0F, 0.0F};
		const sitka::Ref<sitka::Component> tools = corner.addChild<sitka::Component>({.id = "work_tools", .layout = toolRow});
		tools.addChild<sitka::SegmentedControl>({
			.id = "work_mode",
			.options = {"Simple", "Detailed"},
			.selected = static_cast<int>(model.mode()),
			.controlSize = sitka::ControlSize::Sm,
			.onChange = [this](int chosen) { model.setMode(static_cast<Mode>(chosen)); },
		});
		tools.addChild<sitka::Checkbox>({
			.id = "work_show_all",
			.label = "Show all work",
			.checked = model.showsAll(),
			.onChange = [this](bool checked) { model.setShowsAll(checked); },
		});
		const float height = sitka::sizeMetrics(corner.getContext()->getTheme(), sitka::ControlSize::Sm).controlHeight;
		search = tools.addChild<sitka::TextInput>({
			.id = "work_search",
			.size = {kSearchWidth, height},
			.onKeyDown =
				[](sitka::KeyEvent& event) {
					if (isTyped(event)) {
						event.consume();
					}
				},
			.placeholder = "Search",
			.onChange = [this](const std::string& text) { model.setSearch(text); },
		});
		filterButton = tools.addChild<WorkFilterButton>({
			.id = "work_filter",
			.size = {kFilterWidth, sitka::kAuto},
			.onOpen = [this](int player) { openFilter(player); },
		});
	}

	void WorkPrioritiesDialog::build(sitka::Dialog& shown) {
		const sitka::Ref<sitka::Component> content = shown.content();
		// Clear of what clips them, for a focus ring round the last of them.
		const float ring = focusRingReach(shown.getContext()->getTheme());

		const sitka::Ref<sitka::Component> top = content.addChild<sitka::Component>({.layout = rowOf(sitka::AlignItems::End)});
		const sitka::Ref<sitka::Component> corner = top.addChild<sitka::Component>({
			.size = {kPinnedWidth, WorkHeader::kHeight},
			.layout =
				{.display = sitka::Display::Flex,
				 .flexDirection = sitka::FlexDirection::Column,
				 .padding = {0.0F, 0.0F, ring, 0.0F}, // the names' too
				 .justifyContent = sitka::JustifyContent::SpaceBetween,
				 .flexShrink = 0.0F},
		});
		addTools(*corner.get());
		sitka::Layout numberHeads = rowOf();
		numberHeads.padding = {0.0F, 0.0F, 0.0F, kLabelWidth};
		WorkRowNumbers::addHeads(
			*corner.addChild<sitka::Component>({.size = {sitka::kAuto, kNumberHeadHeight}, .layout = numberHeads}).get()
		);
		// Beside the title: the dialog's header holds only its own.
		idleBox = shown.panel().addChild<sitka::Component>({
			.id = "work_idle",
			.size = {sitka::kAuto, kHeaderLine},
			.layout =
				{.display = sitka::Display::Flex,
				 .alignItems = sitka::AlignItems::Center,
				 .position = sitka::Position::Absolute,
				 .inset = {.top = kHeaderInset, .right = kHeaderInset + kCloseRoom}},
			.zIndex = 1,
			.pointerEvents = sitka::PointerEvents::Auto,
		});
		idleCount = idleBox.addChild<sitka::Text>(
			{.style = world_sim::text(shown.getContext()->getTheme(), {.size = tokens::fontSize::fsSm, .color = tokens::color::textDim})}
		);
		heads = top.addChild<sitka::Component>({
			.id = "work_heads",
			.size = {0.0F, WorkHeader::kHeight},
			.layout = {.flexGrow = 1.0F},
			.overflow = sitka::Overflow::Scroll,
			.pointerEvents = sitka::PointerEvents::Auto,
			// The heads are outside `down`, so the wheel over them is handed to it.
			.onWheel = [this](sitka::PointerEvent& event) { down.get()->scrollBy({0.0F, event.wheel.y}); },
		});
		sitka::Layout headLine = rowOf();
		headLine.padding = {0.0F, ring, 0.0F, 0.0F};
		headRow = heads.addChild<sitka::Component>({.layout = headLine});
		top.addChild<sitka::Component>({.size = {kScrollbarRoom, WorkHeader::kHeight}, .layout = {.flexShrink = 0.0F}});

		down = content.addChild<sitka::Component>({
			.id = "work_table",
			.size = {sitka::kAuto, 0.0F},
			.layout = {.display = sitka::Display::Flex, .flexDirection = sitka::FlexDirection::Column, .flexGrow = 1.0F},
			.overflow = sitka::Overflow::Scroll,
			.pointerEvents = sitka::PointerEvents::Auto, // for the wheel under the rows
		});
		sitka::Layout table = rowOf(sitka::AlignItems::Start);
		table.padding = {0.0F, kScrollbarRoom, 0.0F, 0.0F};
		const float						   ends = ring - kCellGap;
		rowsBody = down.addChild<sitka::Component>({.minSize = {sitka::kAuto, (kLeastRows * kRowHeight) + (2.0F * ends)}, .layout = table});
		sitka::Layout labelColumn = columnOf();
		labelColumn.padding = {ends, 0.0F};
		sitka::Layout cellColumn = columnOf();
		cellColumn.padding = {ends, ring, ends, 0.0F}; // as wide as the heads
		labels = rowsBody.addChild<sitka::Component>({
			.id = "work_labels",
			.size = {kPinnedWidth, sitka::kAuto},
			.layout = labelColumn,
			.pointerEvents = sitka::PointerEvents::Auto,
			// And the labels outside `across`.
			.onWheel = [this](sitka::PointerEvent& event) { across.get()->scrollBy({event.wheel.x, 0.0F}); },
		});
		across = rowsBody.addChild<sitka::Component>({
			.id = "work_across",
			.layout = {.flexGrow = 1.0F},
			.overflow = sitka::Overflow::Scroll,
			.pointerEvents = sitka::PointerEvents::Auto,
		});
		nothingFound = rowsBody.addChild<sitka::Text>({
			.id = "work_nothing_found",
			.visible = false,
			.layout = {.position = sitka::Position::Absolute, .inset = {.top = ends + kCellGap, .left = ring}},
			.style = world_sim::text(shown.getContext()->getTheme(), {.size = tokens::fontSize::fsSm, .color = tokens::color::textDim}),
			.pointerEvents = sitka::PointerEvents::None,
			.text = "Nothing found",
		});
		cells = across.addChild<sitka::Component>({
			.id = "work_cells",
			.layout = cellColumn,
			.focusGroup = sitka::FocusGroup{.orientation = sitka::FocusGroup::Orientation::Both},
		});

		const auto fade = [&content](const char* id, WorkEdgeFade::Side side, sitka::Inset inset) {
			return content.addChild<WorkEdgeFade>({
				.id = id,
				.visible = false,
				.size = {WorkEdgeFade::kWidth, sitka::kAuto},
				.layout = {.position = sitka::Position::Absolute, .inset = inset},
				.zIndex = 1,
				.pointerEvents = sitka::PointerEvents::None,
				.side = side,
			});
		};
		moreLeft = fade(
			"work_more_left", WorkEdgeFade::Side::Left, {.top = kContentPad, .bottom = kContentPad, .left = kContentPad + kPinnedWidth}
		);
		moreRight = fade(
			"work_more_right",
			WorkEdgeFade::Side::Right,
			{.top = kContentPad, .right = kContentPad + kScrollbarRoom, .bottom = kContentPad}
		);
	}

	void WorkPrioritiesDialog::update(ecs::World& newWorld) {
		if (!isOpen()) {
			return;
		}
		world = &newWorld;
		if (model.refresh(newWorld)) {
			showColumns();
			// Rows that join by the colony's work push down none that is looked at.
			std::optional<HeldPlace> held;
			if (sized && model.rowsBy() == WorkPrioritiesModel::RowsBy::Work && model.rows().size() != cells.get()->getChildren().size()) {
				const sitka::Component* line = lineHeIsAt();
				if (line == nullptr) {
					line = firstInView(*down.get(), *cells.get());
				}
				if (line != nullptr) {
					held.emplace(*down.get(), *line);
				}
			}
			showLabels();
			showCells();
			if (model.rowsBy() == WorkPrioritiesModel::RowsBy::Search) {
				setRoomBelow(0.0F);
			}
			if (held.has_value()) {
				if (const float more = held->restore(); more > 0.0F) {
					setRoomBelow(rowsBody.get()->getMargin().bottom + more);
					(void)held->restore();
				}
			}
			showWhatIsInForce();
			keepMenusToTheColony();
			refillHover(); // the mode may be another, with no new reading
		}
		if (readingShown != model.readings()) {
			showNumbers();
		}
		if (!sized) {
			sizeToContent();
		}
		if (scrollTo.has_value()) {
			scrollToColonist();
		}
		showWhatIsFocused();
		keepHeadsOverCells();
		giveUpRoomBelow();
		showMoreBeyond();
		closeStripIfItsCellMoved();
		showRowUnderPointer();
	}

	void WorkPrioritiesDialog::showWhatIsInForce() {
		filterButton.get()->showInForce(model.filterText());
		filterButton.get()->setTooltip(
			filterButton.get()->isCut() ? hoverOf({.kind = HoverOf::Kind::Filter}) : sitka::Component::TooltipOpener{}
		);
		nothingFound.get()->setVisible(model.rows().empty());
	}

	sitka::Component* WorkPrioritiesDialog::lineHeIsAt() const {
		const sitka::Context& context = *dialog.get()->getContext();
		const bool			  picking = strip.get() != nullptr && stripCell.get() != nullptr;
		for (std::size_t index = 0; index < cells.get()->getChildren().size(); ++index) {
			sitka::Component& line = *context.find(cells.get()->getChildren()[index]);
			if (picking ? isUnder(*stripCell.get(), line)
						: line.isHovered() || context.find(labels.get()->getChildren()[index])->isHovered()) {
				return &line;
			}
		}
		return nullptr;
	}

	void WorkPrioritiesDialog::setRoomBelow(float height) {
		rowsBody.get()->setMargin({0.0F, 0.0F, height, 0.0F});
	}

	// As much of it as he has scrolled up out of view, and all of it once the pointer is out of the table and no strip is open:
	// the table then scrolls back to where its rows fill it. It goes by the pointer's place: nothing is hovered as a
	// strip closes under it until the next layout, and a menu may lie over the table.
	void WorkPrioritiesDialog::giveUpRoomBelow() {
		const float room = rowsBody.get()->getMargin().bottom;
		if (room > 0.0F) {
			const float unseen = down.get()->getScrollMax().y - down.get()->getScroll().y;
			setRoomBelow(strip.get() != nullptr || isPointerInTable() ? std::max(0.0F, room - unseen) : 0.0F);
		}
	}

	bool WorkPrioritiesDialog::isPointerInTable() const {
		return pointerAt.has_value() && down.get()->screenBounds().contains(*pointerAt);
	}

	void WorkPrioritiesDialog::openFilter(int player) {
		filterMenu = WorkFilterMenu::open(
			*filterButton.get(),
			{.id = "work_filter_menu",
			 .filter = model.filter(),
			 .colonists = model.allColumns(),
			 .onChange = [this](const WorkPrioritiesModel::Filter& wanted) { model.setFilter(*world, wanted); }},
			player
		);
	}

	// The labels' lines and the cells' each stand in the rows' order. A label's mark is behind it, and the cells' over them:
	// a forbidden one is black.
	void WorkPrioritiesDialog::showRowUnderPointer() {
		const sitka::Context& context = *dialog.get()->getContext();
		const sitka::Style	  marked{.backgroundColor = context.getTheme().get(tokens::color::bgHover)};
		for (std::size_t index = 0; index < model.rows().size(); ++index) {
			sitka::Component& label = *context.find(labels.get()->getChildren()[index]);
			sitka::Component& line = *context.find(cells.get()->getChildren()[index]);
			const bool		  under = label.isHovered() || line.isHovered();
			if (under != (label.getDeclaredStyle().backgroundColor->a > 0.0F)) {
				label.setStyle(under ? marked : kUnmarked);
				context.find(line.getChildren()[1])->setStyle(under ? marked : kUnmarked);
			}
		}
	}

	void WorkPrioritiesDialog::showColumns() {
		headRow.get()->reconcileChildren(
			model.columns(),
			[](const Column& column) { return std::to_string(column.id); },
			[this](const Column& column) {
				const bool			   everyone = column.id == ecs::kEveryone;
				sitka::Ref<WorkHeader> made = headRow.addChild<WorkHeader>({
					.id = everyone ? std::string("head_everyone") : "head_" + std::to_string(column.id),
					.size = {widthOf(column), WorkHeader::kHeight},
					.layout = {.flexShrink = 0.0F},
					.column = column,
					.everyone = everyone,
					.onOpen = [this, id = column.id] { onOpenColonist(id); },
					.onMenu = [this, id = column.id](sitka::Component& opener, cedar::Vec2 at) { openColumnMenu(opener, at, id); },
				});
				made.get()->show(column, column.id == openedFor);
				if (!everyone) {
					made.get()->setTooltip(hoverOf({.kind = HoverOf::Kind::Head, .colonist = column.id}));
				}
				return made;
			},
			[this](sitka::Component& head, const Column& column) { static_cast<WorkHeader&>(head).show(column, column.id == openedFor); }
		);
	}

	void WorkPrioritiesDialog::showLabels() {
		const float ring = focusRingReach(dialog.get()->getContext()->getTheme());
		labels.get()->reconcileChildren(
			model.rows(),
			// A label is made with its chevron or without.
			[](const Row& row) { return row.id + (row.hasRowsUnder ? "+" : ""); },
			[this, ring](const Row& row) {
				sitka::Ref<sitka::Component> line =
					labels.addChild<sitka::Rectangle>({.size = {kPinnedWidth, kRowHeight}, .layout = {.flexShrink = 0.0F}, .style = kUnmarked});
				line.addChild<WorkRowLabel>({
					.id = "label_" + row.id,
					.position = {ring, kCellGap},
					.size = {kLabelWidth - ring, kRowHeight - (2.0F * kCellGap)},
					.row = row,
					.onFold = [this, handle = row.handle] { model.toggleFold(handle); },
				});
				line.addChild<WorkRowNumbers>({
						.id = "numbers_" + row.id,
						.position = {kLabelWidth, 0.0F},
						.size = {WorkRowNumbers::kWidth, kRowHeight},
						.statusHover = hoverOf({.kind = HoverOf::Kind::Status, .row = row.handle}),
						.idleHover = hoverOf({.kind = HoverOf::Kind::Idle, .row = row.handle}),
					})
					.get()
					->show(model.numbers(row.handle));
				addRowLine(*line.get(), row);
				return line;
			},
			[](sitka::Component& line, const Row& row) {
				static_cast<WorkRowLabel&>(*line.getContext()->find(line.getChildren().front())).setFolded(row.folded);
			}
		);
	}

	void WorkPrioritiesDialog::showNumbers() {
		readingShown = model.readings();
		const sitka::Component& lines = *labels.get();
		for (std::size_t index = 0; index < model.rows().size(); ++index) {
			const sitka::Component& line = *lines.getContext()->find(lines.getChildren()[index]);
			static_cast<WorkRowNumbers&>(*line.getContext()->find(line.getChildren()[1])).show(model.numbers(model.rows()[index].handle));
		}
		showIdle();
		refillHover();
	}

	void WorkPrioritiesDialog::showIdle() {
		const uint32_t idle = model.idle();
		idleCount.get()->setText(std::to_string(idle) + " idle");
		idleBox.get()->setTooltip(idle > 0 ? hoverOf({.kind = HoverOf::Kind::Idle}) : sitka::Component::TooltipOpener{});
	}

	sitka::Component::TooltipOpener WorkPrioritiesDialog::hoverOf(HoverOf what) {
		return [this, what](sitka::Component& owner, cedar::Vec2 at) -> sitka::Ref<sitka::Component> {
			if (isMenuOpen()) {
				return {}; // it would lie over the menu
			}
			// Everyone's cell says nothing of the colony's work, and sitka asks again for as long as it gets no hover.
			const bool ofColonistCell = what.kind == HoverOf::Kind::Cell && what.colonist != ecs::kEveryone;
			if (what.kind == HoverOf::Kind::Status || what.kind == HoverOf::Kind::Head || ofColonistCell) {
				// What keeps a colonist from a row is asked of the world now, so what is said beside it is too.
				model.readNumbers(*world);
			}
			WorkPrioritiesModel::Hover text = hoverText(what);
			if (text == WorkPrioritiesModel::Hover{}) {
				return {}; // nothing to say: a newcomer's is what Everyone shows, or the row moves again, as it will from the next update
			}
			hover = sitka::Tooltip::open(owner, at, {.maxWidth = kStatusHoverWidth}, [&](sitka::Tooltip& tip) { fillHover(tip, text); });
			hoverIsOf = what;
			hoverSays = std::move(text);
			hoverReading = model.readings();
			hoverMode = model.mode();
			return hover;
		};
	}

	WorkPrioritiesModel::Hover WorkPrioritiesDialog::hoverText(HoverOf what) const {
		WorkPrioritiesModel::Hover text;
		switch (what.kind) {
			case HoverOf::Kind::Idle:
				for (std::string& name : model.idleNames(what.row)) {
					text.lines.push_back({.of = std::move(name)});
				}
				break;
			case HoverOf::Kind::Status:
				if (const WorkPrioritiesModel::Numbers& numbers = model.numbers(*what.row); numbers.held) {
					text = {.title = numbers.status, .lines = model.heldUp(*world, *what.row)};
				}
				break;
			case HoverOf::Kind::Cell: return model.cellHover(*world, what.colonist, *what.row);
			case HoverOf::Kind::Head: return model.headHover(*world, what.colonist);
			case HoverOf::Kind::Filter: text.lines.push_back({.of = model.filterText()}); break;
		}
		return text;
	}

	void WorkPrioritiesDialog::fillHover(sitka::Tooltip& tip, const WorkPrioritiesModel::Hover& text) {
		const sitka::Theme& theme = tip.getContext()->getTheme();
		const auto			styled = [&theme](sitka::ColorToken color) {
			 return world_sim::text(theme, {.size = tokens::fontSize::fsSm, .color = color});
		};
		if (!text.title.empty()) {
			tip.addChild<sitka::Text>({.style = styled(tokens::color::textBright), .text = text.title, .wrap = true});
		}
		sitka::Ref<sitka::Component> list;
		for (const WorkPrioritiesModel::HoverLine& each : text.lines) {
			if (each.says.empty()) {
				tip.addChild<sitka::Text>({.style = styled(tokens::color::text), .text = each.of, .wrap = true});
				continue;
			}
			if (list.get() == nullptr) {
				list = tip.addChild<sitka::Component>({
					.layout =
						{.display = sitka::Display::Grid, .gap = kHoverLineGap, .gridTemplateColumns = {sitka::kAuto, sitka::fr(1.0F)}},
				});
			}
			list.addChild<sitka::Text>({
				.maxSize = {kHoverNameWidth, sitka::kAuto},
				.margin = {0.0F, kHoverColumnGap - kHoverLineGap, 0.0F, 0.0F},
				.style = styled(tokens::color::textDim),
				.text = each.of,
				.wrap = true,
				.overflowWrap = sitka::OverflowWrap::Anywhere,
			});
			list.addChild<sitka::Text>({.style = styled(tokens::color::text), .text = each.says, .wrap = true});
		}
	}

	void WorkPrioritiesDialog::refillHover() {
		sitka::Tooltip* tip = hover.get();
		if (tip == nullptr || (hoverReading == model.readings() && hoverMode == model.mode())) {
			return;
		}
		hoverReading = model.readings();
		hoverMode = model.mode();
		WorkPrioritiesModel::Hover now = hoverText(hoverIsOf);
		if (now == hoverSays) {
			return;
		}
		sitka::Context& context = *tip->getContext();
		if (now == WorkPrioritiesModel::Hover{}) {
			context.closeOverlay(hover);
			return;
		}
		for (const std::vector<sitka::ComponentId> before = tip->getChildren(); const sitka::ComponentId id : before) {
			tip->removeChild(context.find(id)->self());
		}
		fillHover(*tip, now);
		hoverSays = std::move(now);
	}

	void WorkPrioritiesDialog::showCells() {
		// Everyone's cells are the first across, where they are clipped.
		const float		   ring = focusRingReach(dialog.get()->getContext()->getTheme());
		const sitka::Edges everyonesMargin{kCellGap, kCellGap, kCellGap, ring};
		const auto		   fill = [this, ring, everyonesMargin](sitka::Component& line, const Row& row) {
			sitka::Component& columns = *line.getContext()->find(line.getChildren().front());
			columns.reconcileChildren(
				model.columns(),
				[](const Column& column) { return std::to_string(column.id); },
				[&](const Column& column) {
					const std::string columnId = column.id == ecs::kEveryone ? "everyone" : std::to_string(column.id);
					sitka::Ref<WorkCell> made = columns.addChild<WorkCell>({
						.id = "cell_" + row.id + "_" + columnId,
						.size = {widthOf(column) - (column.id == ecs::kEveryone ? kCellGap + ring : 2.0F * kCellGap), kRowHeight - (2.0F * kCellGap)},
						.margin = column.id == ecs::kEveryone ? everyonesMargin : sitka::Edges(kCellGap),
						.layout = {.flexShrink = 0.0F},
						.onPress =
							[this, id = column.id, handle = row.handle](WorkCell& cell, int player) { pressCell(cell, id, handle, player); },
						.onLevel = [this, id = column.id, handle = row.handle](std::optional<int> level) {
							model.setLevel(*world, id, handle, level);
						},
					});
					made.get()->show(model.cell(*world, column.id, row.handle), model.mode());
					made.get()->setTooltip(hoverOf({.kind = HoverOf::Kind::Cell, .row = row.handle, .colonist = column.id}));
					return made;
				},
				[&](sitka::Component& each, const Column& column) {
					static_cast<WorkCell&>(each).show(model.cell(*world, column.id, row.handle), model.mode());
				}
			);
		};
		cells.get()->reconcileChildren(
			model.rows(),
			[](const Row& row) { return row.id; },
			[&](const Row& row) {
				// It takes the pointer between two cells too.
				sitka::Ref<sitka::Component> line = cells.addChild<sitka::Component>(
					{.size = {sitka::kAuto, kRowHeight}, .layout = rowOf(), .pointerEvents = sitka::PointerEvents::Auto}
				);
				line.addChild<sitka::Component>({.id = "row_" + row.id, .layout = rowOf()});
				line.addChild<sitka::Rectangle>({
					.layout = {.position = sitka::Position::Absolute, .inset = {.top = 0.0F, .right = 0.0F, .bottom = 0.0F, .left = 0.0F}},
					.style = kUnmarked,
					.pointerEvents = sitka::PointerEvents::None,
				});
				addRowLine(*line.get(), row);
				fill(*line.get(), row);
				return line;
			},
			fill
		);
	}

	// Measured in the mode it opens in: a cell is the same size in both.
	void WorkPrioritiesDialog::sizeToContent() {
		DialogSize size(*dialog.get());
		size.measure({down.get()});
		size.hold();
		dialog.get()->getContext()->layout(); // scrollToColonist reads the size `across` has now
		sized = true;
	}

	// The least that brings his column into view, with the one beside it.
	void WorkPrioritiesDialog::scrollToColonist() {
		const ecs::EntityID colonist = *std::exchange(scrollTo, std::nullopt);
		float				left = 0.0F;
		for (const Column& column : model.columns()) {
			const float right = left + widthOf(column);
			if (column.id == colonist) {
				sitka::Component& scroller = *across.get();
				scroller.scrollTo({scrollToShow(scroller.getScroll().x, scroller.getSize().x, left, right, kEveryoneWidth), 0.0F});
				return;
			}
			left = right;
		}
	}

	// The focus moving to a head, a label or a cell brings its box just into view, its ring cut off and a fade over it. What
	// is beside it comes too, so it is clear of both, and the first across or down has nothing hidden before it.
	void WorkPrioritiesDialog::showWhatIsFocused() {
		const sitka::Ref<sitka::Component> now = dialog.get()->getContext()->focused();
		if (std::exchange(focusShown, now) == now || now.get() == nullptr || !now.get()->isFocusVisible()) {
			return;
		}
		const sitka::Component* shown = now.get();
		if (isUnder(*shown, *headRow.get())) {
			while (shown->parent() != headRow) { // his whole head, for his portrait and his arrow alike
				shown = shown->parent().get();
			}
		}
		const cedar::Rect box = shown->screenBounds();
		const float		  ring = focusRingReach(shown->getContext()->getTheme()); // no less than the gap from it to what is beside it
		for (const sitka::Ref<sitka::Component>& each : {heads, across, down}) {
			sitka::Component& scroller = *each.get();
			if (!isUnder(*shown, scroller)) {
				continue;
			}
			const cedar::Vec2 at = scroller.getScroll();
			const cedar::Vec2 first = scroller.screenToLocal({box.x, box.y}) + at;
			const cedar::Vec2 last = scroller.screenToLocal({box.right(), box.bottom()}) + at;
			const cedar::Vec2 room = scroller.getSize();
			scroller.scrollTo({
				scrollToShow(at.x, room.x, first.x, last.x, kEveryoneWidth + ring),
				scrollToShow(at.y, room.y, first.y, last.y, kRowHeight + ring),
			});
		}
	}

	// The heads and the cells scroll sideways as one, whichever of them the wheel or the focus moved.
	void WorkPrioritiesDialog::keepHeadsOverCells() {
		sitka::Component& head = *heads.get();
		sitka::Component& body = *across.get();
		if (head.getScroll().x != headsAcross) {
			body.scrollTo({head.getScroll().x, body.getScroll().y});
		}
		headsAcross = body.getScroll().x;
		head.scrollTo({headsAcross, 0.0F});
	}

	void WorkPrioritiesDialog::showMoreBeyond() {
		constexpr float kSome = 0.5F;
		const float		at = across.get()->getScroll().x;
		moreLeft.get()->setVisible(at > kSome);
		moreRight.get()->setVisible(at < across.get()->getScrollMax().x - kSome);
	}

	void WorkPrioritiesDialog::pressCell(WorkCell& cell, ecs::EntityID column, WorkPrioritiesModel::RowHandle row, int player) {
		if (model.mode() == Mode::Simple) {
			model.toggle(*world, column, row);
			return;
		}
		using Mark = WorkPrioritiesModel::Mark;
		const WorkPrioritiesModel::Cell& shown = cell.getShown();
		stripCell = cell.self();
		stripCellAt = cell.localToScreen({0.0F, 0.0F});
		strip = WorkLevelStrip::open(
			*dialog.get(),
			cell,
			{.id = "work_levels",
			 .current = shown.mark == Mark::Level ? std::optional(shown.level) : std::nullopt,
			 .off = shown.mark == Mark::Off,
			 .onLevel =
				 [this, column, row](std::optional<int> level) {
					 closeStrip();
					 model.setLevel(*world, column, row, level);
				 }},
			[this] { closeStrip(); },
			player
		);
		cell.setPicking(true);
	}

	void WorkPrioritiesDialog::closeStrip() {
		if (sitka::Component* cell = stripCell.get()) {
			static_cast<WorkCell*>(cell)->setPicking(false);
		}
		stripCell = {};
		if (sitka::Dialog* shown = dialog.get(); shown != nullptr && strip.get() != nullptr) {
			shown->getContext()->closeOverlay(std::exchange(strip, {}));
		}
	}

	void WorkPrioritiesDialog::closeStripIfItsCellMoved() {
		if (strip.get() == nullptr) {
			return;
		}
		const sitka::Component* cell = stripCell.get();
		const cedar::Vec2		moved = cell != nullptr ? cell->localToScreen({0.0F, 0.0F}) - stripCellAt : cedar::Vec2{0.0F, 0.0F};
		if (cell == nullptr || std::abs(moved.x) > kMoved || std::abs(moved.y) > kMoved) {
			closeStrip();
		}
	}

	void WorkPrioritiesDialog::openColumnMenu(sitka::Component& opener, cedar::Vec2 at, ecs::EntityID from) {
		std::vector<sitka::MenuItem> items;
		for (const Column& target : model.copyTargets(from)) {
			items.push_back({
				.label = "Copy to " + target.name,
				.onSelect = [this, from, to = target.id] { model.copy(*world, from, to); },
			});
		}
		columnMenu = sitka::ContextMenu::open(opener, at, {.id = "work_column_menu", .items = std::move(items)});
		columnMenuFor = model.allColumns();
	}

	void WorkPrioritiesDialog::keepMenusToTheColony() {
		if (columnMenuFor != model.allColumns()) {
			dialog.get()->getContext()->closeOverlay(columnMenu);
		}
		if (WorkFilterMenu* shown = filterMenu.get()) {
			shown->show(model.filter(), model.allColumns());
		}
	}

} // namespace world_sim
