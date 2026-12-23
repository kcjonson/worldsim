#include "WorkPrioritiesDialog.h"

#include "scenes/game/ui/dialogs/work/WorkCell.h"
#include "scenes/game/ui/dialogs/work/WorkEdgeFade.h"
#include "scenes/game/ui/dialogs/work/WorkHeader.h"
#include "scenes/game/ui/dialogs/work/WorkLevelStrip.h"
#include "scenes/game/ui/dialogs/work/WorkRowLabel.h"
#include "scenes/shared/SalalUi.h"

#include <ecs/WorkPriorities.h>

#include <sitka/Context.h>
#include <sitka/components/SegmentedControl.h>

#include <algorithm>
#include <string>
#include <utility>
#include <vector>

namespace world_sim {

	namespace {

		using Column = WorkPrioritiesModel::Column;
		using Row = WorkPrioritiesModel::Row;
		using Mode = WorkPrioritiesModel::Mode;

		constexpr float kLabelWidth = 230.0F;
		constexpr float kEveryoneWidth = 72.0F;
		constexpr float kColonistWidth = 64.0F;
		constexpr float kRowHeight = 24.0F;
		constexpr float kCellGap = 1.0F; // round each cell, so 2 px between two
		constexpr float kHeadGap = 4.0F;
		constexpr float kScrollbarRoom = 10.0F;
		constexpr float kContentPad = 16.0F; // sitka::Dialog's, round its content
		constexpr std::size_t kLeastRows = 12;
		constexpr float		  kMostWidthPercent = 96.0F;
		constexpr float		  kMostHeightPercent = 86.0F;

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

	} // namespace

	WorkPrioritiesDialog::WorkPrioritiesDialog(const Args& args)
		: onClose(args.onClose),
		  onOpenColonist(args.onOpenColonist),
		  model(args.entries) {}

	WorkPrioritiesDialog::~WorkPrioritiesDialog() = default;

	void WorkPrioritiesDialog::open(sitka::Component& opener, std::optional<ecs::EntityID> colonist, int player) {
		scrollTo = colonist;
		openedFor = colonist;
		model.invalidate();
		if (isOpen()) {
			return;
		}
		sized = false;
		headsAcross = 0.0F;
		dialog = sitka::Dialog::open(
			opener,
			{
				.id = "work_priorities",
				.onKeyDown =
					[this](sitka::KeyEvent& event) {
						// A repeat is the P that opened it, held.
						if (event.type == sitka::KeyEvent::Type::Down && event.key == sitka::Key::P && event.mods == 0 && !event.repeat) {
							event.consume();
							dialog.get()->close();
						}
					},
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
			shown->panel().get()->setMaxSize({sitka::percent(kMostWidthPercent), sitka::percent(kMostHeightPercent)});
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

	void WorkPrioritiesDialog::build(sitka::Dialog& shown) {
		const sitka::Ref<sitka::Component> content = shown.content();

		const sitka::Ref<sitka::Component> top = content.addChild<sitka::Component>({.layout = rowOf(sitka::AlignItems::End)});
		const sitka::Ref<sitka::Component> corner = top.addChild<sitka::Component>({.size = {kLabelWidth, sitka::kAuto}, .layout = rowOf()});
		corner.addChild<sitka::SegmentedControl>({
			.id = "work_mode",
			.options = {"Simple", "Detailed"},
			.selected = static_cast<int>(model.mode()),
			.controlSize = sitka::ControlSize::Sm,
			.onChange = [this](int chosen) { model.setMode(static_cast<Mode>(chosen)); },
		});
		heads = top.addChild<sitka::Component>({
			.id = "work_heads",
			.size = {0.0F, WorkHeader::kHeight},
			.layout = {.flexGrow = 1.0F},
			.overflow = sitka::Overflow::Scroll,
			.pointerEvents = sitka::PointerEvents::Auto,
			// The heads are outside `down`, so the wheel over them is handed to it.
			.onWheel = [this](sitka::PointerEvent& event) { down.get()->scrollBy({0.0F, event.wheel.y}); },
		});
		headRow = heads.addChild<sitka::Component>({.layout = rowOf()});
		top.addChild<sitka::Component>({.size = {kScrollbarRoom, WorkHeader::kHeight}, .layout = {.flexShrink = 0.0F}});

		down = content.addChild<sitka::Component>({
			.id = "work_table",
			.size = {sitka::kAuto, 0.0F},
			.layout = {.display = sitka::Display::Flex, .flexDirection = sitka::FlexDirection::Column, .flexGrow = 1.0F},
			.overflow = sitka::Overflow::Scroll,
		});
		sitka::Layout table = rowOf(sitka::AlignItems::Start);
		table.padding = {0.0F, kScrollbarRoom, 0.0F, 0.0F};
		const sitka::Ref<sitka::Component> body = down.addChild<sitka::Component>({.layout = table});
		labels = body.addChild<sitka::Component>({
			.id = "work_labels",
			.size = {kLabelWidth, sitka::kAuto},
			.layout = columnOf(),
			.pointerEvents = sitka::PointerEvents::Auto,
			// And the labels outside `across`.
			.onWheel = [this](sitka::PointerEvent& event) { across.get()->scrollBy({event.wheel.x, 0.0F}); },
		});
		across = body.addChild<sitka::Component>({
			.id = "work_across",
			.size = {0.0F, sitka::kAuto},
			.layout = {.flexGrow = 1.0F},
			.overflow = sitka::Overflow::Scroll,
			.pointerEvents = sitka::PointerEvents::Auto,
		});
		cells = across.addChild<sitka::Component>({
			.id = "work_cells",
			.layout = columnOf(),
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
			"work_more_left", WorkEdgeFade::Side::Left, {.top = kContentPad, .bottom = kContentPad, .left = kContentPad + kLabelWidth}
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
			showLabels();
			showCells();
			closeColumnMenuIfColumnsChanged();
		}
		if (!sized) {
			sizeToContent();
		}
		if (scrollTo.has_value()) {
			scrollToColonist();
		}
		keepHeadsOverCells();
		showMoreBeyond();
		closeStripIfItsCellMoved();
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
				return made;
			},
			[this](sitka::Component& head, const Column& column) { static_cast<WorkHeader&>(head).show(column, column.id == openedFor); }
		);
	}

	void WorkPrioritiesDialog::showLabels() {
		labels.get()->reconcileChildren(
			model.rows(),
			[](const Row& row) { return row.id; },
			[this](const Row& row) {
				sitka::Ref<sitka::Component> line =
					labels.addChild<sitka::Component>({.size = {kLabelWidth, kRowHeight}, .layout = {.flexShrink = 0.0F}});
				line.addChild<WorkRowLabel>({
					.id = "label_" + row.id,
					.position = {0.0F, kCellGap},
					.size = {kLabelWidth, kRowHeight - (2.0F * kCellGap)},
					.row = row,
					.onFold = [this, handle = row.handle] { model.toggleFold(handle); },
				});
				addRowLine(*line.get(), row);
				return line;
			},
			[](sitka::Component& line, const Row& row) {
				static_cast<WorkRowLabel&>(*line.getContext()->find(line.getChildren().front())).setFolded(row.folded);
			}
		);
	}

	void WorkPrioritiesDialog::showCells() {
		const auto fill = [this](sitka::Component& line, const Row& row) {
			sitka::Component& columns = *line.getContext()->find(line.getChildren().front());
			columns.reconcileChildren(
				model.columns(),
				[](const Column& column) { return std::to_string(column.id); },
				[&](const Column& column) {
					const std::string columnId = column.id == ecs::kEveryone ? "everyone" : std::to_string(column.id);
					sitka::Ref<WorkCell> made = columns.addChild<WorkCell>({
						.id = "cell_" + row.id + "_" + columnId,
						.size = {widthOf(column) - (2.0F * kCellGap), kRowHeight - (2.0F * kCellGap)},
						.margin = kCellGap,
						.layout = {.flexShrink = 0.0F},
						.onPress =
							[this, id = column.id, handle = row.handle](WorkCell& cell, int player) { pressCell(cell, id, handle, player); },
						.onLevel = [this, id = column.id, handle = row.handle](std::optional<int> level) {
							model.setLevel(*world, id, handle, level);
						},
					});
					made.get()->show(model.cell(*world, column.id, row.handle), model.mode());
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
				sitka::Ref<sitka::Component> line =
					cells.addChild<sitka::Component>({.size = {sitka::kAuto, kRowHeight}, .layout = rowOf()});
				line.addChild<sitka::Component>({.id = "row_" + row.id, .layout = rowOf()});
				addRowLine(*line.get(), row);
				fill(*line.get(), row);
				return line;
			},
			fill
		);
	}

	// As wide as its columns need and as tall as the rows it opens on, at least kLeastRows; the panel's own most, a share
	// of the window, cuts it short. Held until it closes.
	void WorkPrioritiesDialog::sizeToContent() {
		sitka::Rectangle& panel = *dialog.get()->panel().get();
		float			  width = (2.0F * kContentPad) + kLabelWidth + kScrollbarRoom;
		for (const Column& column : model.columns()) {
			width += widthOf(column);
		}
		panel.setSize({width, sitka::kAuto});
		panel.getContext()->layout();
		const float around = panel.getSize().y - down.get()->getSize().y;
		panel.setSize({width, around + (kRowHeight * static_cast<float>(std::max(model.rows().size(), kLeastRows)))});
		panel.getContext()->layout();
		sized = true;
	}

	// The least that brings his column wholly into view.
	void WorkPrioritiesDialog::scrollToColonist() {
		const ecs::EntityID colonist = *std::exchange(scrollTo, std::nullopt);
		float				left = 0.0F;
		for (const Column& column : model.columns()) {
			const float right = left + widthOf(column);
			if (column.id == colonist) {
				sitka::Component& scroller = *across.get();
				const float		  at = scroller.getScroll().x;
				scroller.scrollTo({std::clamp(at, right - scroller.getSize().x, left), scroller.getScroll().y});
				return;
			}
			left = right;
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
		if (cell == nullptr || cell->localToScreen({0.0F, 0.0F}) != stripCellAt) {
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
		columnMenuFor = model.columns();
	}

	void WorkPrioritiesDialog::closeColumnMenuIfColumnsChanged() {
		if (sitka::ContextMenu* menu = columnMenu.get(); menu != nullptr && columnMenuFor != model.columns()) {
			menu->getContext()->closeOverlay(columnMenu);
		}
	}

} // namespace world_sim
