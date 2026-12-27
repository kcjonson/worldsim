#include "CraftingDialog.h"

#include "DialogSize.h"

#include "scenes/shared/SalalUi.h"

#include <ecs/systems/PlacedItemSystem.h>
#include <sitka/Context.h>
#include <sitka/components/ListRow.h>
#include <sitka/components/ProgressBar.h>

#include <algorithm>
#include <cstdint>
#include <format>
#include <string>
#include <utility>
#include <vector>

namespace world_sim {

	namespace {

		constexpr float kColumnGap = 12.0F;
		constexpr float kLeftColumnWidth = 160.0F;
		constexpr float kCentreColumnWidth = 224.0F; // the quantity picker's five controls
		constexpr float kRightColumnWidth = 180.0F;
		constexpr float kQuantityWidth = 40.0F;
		constexpr float kSectionGap = 6.0F;
		constexpr float kPickerGap = 8.0F;

		sitka::Style heading(const sitka::Theme& theme) {
			return world_sim::text(theme, {.size = tokens::fontSize::fsXs, .color = tokens::color::textDim});
		}

		sitka::Style body(const sitka::Theme& theme, sitka::ColorToken color = tokens::color::text) {
			return world_sim::text(theme, {.size = tokens::fontSize::fsSm, .color = color});
		}

		sitka::Ref<sitka::Component> column(const sitka::Ref<sitka::Component>& parent, float gap, sitka::Edges margin = {}) {
			return parent.addChild<sitka::Component>(
				{.margin = margin, .layout = {.display = sitka::Display::Flex, .flexDirection = sitka::FlexDirection::Column, .gap = gap}}
			);
		}

		// A job in the queue: its label and remaining count, over its progress while it runs or a Cancel
		// while it waits its turn. The current job blocked on a material shows neither: no work is under way.
		class QueueEntry : public sitka::Component {
		  public:
			struct Args {
				UI_COMMON_ARGS
				QueuedJobItem	  job;
				CancelJobCallback onCancel;
			};

			explicit QueueEntry(const Args& args)
				: job(args.job),
				  onCancel(args.onCancel) {}

			[[nodiscard]] const char* typeName() const override { return "QueueEntry"; }

			void setJob(const QueuedJobItem& value) {
				job = value;
				show();
			}

		  protected:
			void onMount() override {
				const sitka::Theme& theme = getContext()->getTheme();
				sitka::Layout		 layout = getLayout();
				layout.display = sitka::Display::Flex;
				layout.flexDirection = sitka::FlexDirection::Column;
				layout.gap = 2.0F;
				setLayout(layout);
				label = addChild<sitka::Text>({.style = body(theme), .wrap = true});
				if (job.isInProgress) {
					// Blocked, its heading says why it waits and there is no work to show.
					if (job.blockedReason.empty()) {
						progress = addChild<sitka::ProgressBar>({.tone = sitka::Tone::Info, .controlSize = sitka::ControlSize::Sm});
					}
				} else {
					addChild<sitka::Button>({
						.layout = {.alignSelf = sitka::AlignItems::Start},
						.label = "Cancel",
						.controlSize = sitka::ControlSize::Sm,
						.onPress = [this] {
							if (onCancel) {
								onCancel(job.recipeDefName, job.onlyMaterial);
							}
						},
					});
				}
				show();
			}

		  private:
			void show() {
				if (label.get() == nullptr) {
					return;
				}
				const uint32_t remaining = job.quantity - job.completed;
				label.get()->setText(remaining > 1 ? job.label + " x" + std::to_string(remaining) : job.label);
				if (sitka::ProgressBar* bar = progress.get()) {
					bar->setValue(job.progress);
				}
			}

			QueuedJobItem				   job;
			CancelJobCallback			   onCancel;
			sitka::Ref<sitka::Text>		   label;
			sitka::Ref<sitka::ProgressBar> progress;
		};

		// A line of the queue column: a section heading, or a job.
		struct QueueLine {
			std::string			 key;
			std::string			 heading;
			const QueuedJobItem* job = nullptr;
		};

	} // namespace

	CraftingDialog::CraftingDialog(const Args& args)
		: onClose(args.onClose),
		  onQueueRecipe(args.onQueueRecipe),
		  onCancelJob(args.onCancelJob) {}

	void CraftingDialog::open(sitka::Component& opener, ecs::EntityID stationId, const std::string& stationDefName, int player) {
		model.setStation(stationId, stationDefName);
		fresh = true;
		const std::string title = "Crafting - " + model.stationName();
		if (sitka::Dialog* shown = dialog.get()) {
			shown->setTitle(title);
			return;
		}
		sized = false;
		dialog = sitka::Dialog::open(
			opener,
			{
				.id = "crafting_dialog",
				.title = title,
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

	void CraftingDialog::close() {
		if (sitka::Dialog* shown = dialog.get()) {
			sitka::Context&			  context = *shown->getContext();
			const sitka::Ref<sitka::Dialog> entry = dialog;
			closed();
			context.closeOverlay(entry);
		}
	}

	void CraftingDialog::closed() {
		dialog = {};
		model.clear();
	}

	void CraftingDialog::build(sitka::Dialog& shown) {
		const sitka::Theme&			 theme = shown.getContext()->getTheme();
		const sitka::Ref<sitka::Component> columns = shown.content().addChild<sitka::Component>({
			.size = {sitka::kAuto, 0.0F},
			.layout = {.display = sitka::Display::Flex, .gap = kColumnGap, .flexGrow = 1.0F},
		});
		const sitka::Layout			 scrolling{.display = sitka::Display::Flex, .flexDirection = sitka::FlexDirection::Column, .gap = 4.0F};

		// The recipes.
		recipeColumn = columns.addChild<sitka::Component>(
			{.id = "crafting_recipes",
			 .size = {kLeftColumnWidth, sitka::kAuto},
			 .layout = scrolling,
			 .overflow = sitka::Overflow::Scroll,
			 .pointerEvents = sitka::PointerEvents::Auto} // for the wheel between what is in it
		);
		recipeColumn.addChild<sitka::Text>({.style = heading(theme), .text = "RECIPES"});
		recipeList = column(recipeColumn, 0.0F);

		// The selected recipe.
		sitka::Layout centreLayout = scrolling;
		centreLayout.flexGrow = 1.0F;
		detailsColumn = columns.addChild<sitka::Component>(
			{.id = "crafting_details",
			 .size = {kCentreColumnWidth, sitka::kAuto},
			 .layout = centreLayout,
			 .overflow = sitka::Overflow::Scroll,
			 .pointerEvents = sitka::PointerEvents::Auto} // for the wheel between what is in it
		);
		noSelection = detailsColumn.addChild<sitka::Text>(
			{.style = world_sim::text(theme, {.size = tokens::fontSize::fsBase, .color = tokens::color::textDim}),
			 .text = "Select a recipe"}
		);
		details = column(detailsColumn, 2.0F);
		recipeName = details.addChild<sitka::Text>(
			{.style = world_sim::text(theme, {.size = tokens::fontSize::fsMd, .color = tokens::color::textBright}), .wrap = true}
		);
		description = details.addChild<sitka::Text>({.style = body(theme), .wrap = true});
		requiresSection = column(details, 1.0F, {kSectionGap, 0.0F, 0.0F, 0.0F});
		requiresSection.addChild<sitka::Text>({.style = heading(theme), .text = "REQUIRES"});
		materials = column(requiresSection, 1.0F);
		madeOf = requiresSection.addChild<sitka::Select>({
			.id = "crafting_material",
			.size = {kCentreColumnWidth, sitka::kAuto},
			.margin = {kSectionGap, 0.0F, 0.0F, 0.0F},
			.controlSize = sitka::ControlSize::Sm,
			.onChange = [this](const std::string& chosen) { chooseMaterial(chosen); },
		});
		producesSection = column(details, 1.0F, {kSectionGap, 0.0F, 0.0F, 0.0F});
		producesSection.addChild<sitka::Text>({.style = heading(theme), .text = "PRODUCES"});
		outputs = column(producesSection, 1.0F);
		details.addChild<sitka::Text>({.margin = {kSectionGap, 0.0F, 0.0F, 0.0F}, .style = heading(theme), .text = "WORK TIME"});
		workTime = details.addChild<sitka::Text>({.style = body(theme)});

		const sitka::Ref<sitka::Component> picker = details.addChild<sitka::Component>({
			.margin = {kPickerGap, 0.0F, 0.0F, 0.0F},
			.layout = {.display = sitka::Display::Flex, .gap = 4.0F, .alignItems = sitka::AlignItems::Center},
		});
		const auto					 step = [&](const char* label, int delta) {
			  return picker.addChild<sitka::Button>({.label = label, .controlSize = sitka::ControlSize::Sm, .onPress = [this, delta] {
													  changeQuantity(delta);
												  }});
		};
		minusTen = step("-10", -10);
		minusOne = step("-1", -1);
		quantity = picker.addChild<sitka::Text>({
			.size = {kQuantityWidth, sitka::kAuto},
			.style = world_sim::text(theme, {.size = tokens::fontSize::fsMd, .color = tokens::color::text})
						 .extend({.textAlign = cedar::HorizontalAlign::Center}),
		});
		step("+1", 1);
		step("+10", 10);
		const sitka::Ref<sitka::Component> adding = details.addChild<sitka::Component>({
			.margin = {kPickerGap, 0.0F, 0.0F, 0.0F},
			.layout = {.display = sitka::Display::Flex, .flexWrap = sitka::FlexWrap::Wrap, .gap = 8.0F, .alignItems = sitka::AlignItems::Center},
		});
		addButton = adding.addChild<sitka::Button>({
			.layout = {.flexShrink = 0.0F},
			.label = "Add to Queue",
			.variant = sitka::ButtonVariant::Primary,
			.onPress = [this] { addToQueue(); },
		});
		// A station with nowhere to stand takes no new order (rotatable-placed-items 12): said where the order is given.
		blockedNote = adding.addChild<sitka::Text>(
			{.id = "crafting_blocked", .style = body(theme, tokens::color::statusWarn), .text = "Blocked: nowhere to stand"}
		);
		blockedNote.get()->setVisible(false);

		// The queue.
		queueColumn = columns.addChild<sitka::Component>(
			{.id = "crafting_queue",
			 .size = {kRightColumnWidth, sitka::kAuto},
			 .layout = scrolling,
			 .overflow = sitka::Overflow::Scroll,
			 .pointerEvents = sitka::PointerEvents::Auto} // for the wheel between what is in it
		);
		queueColumn.addChild<sitka::Text>({.style = heading(theme), .text = "QUEUE"});
		emptyQueue = queueColumn.addChild<sitka::Text>({.style = body(theme, tokens::color::textDim), .text = "No items queued"});
		queueList = column(queueColumn, 2.0F);

		details.get()->setVisible(false);
		showQuantity();
	}

	void CraftingDialog::update(ecs::World& world, const assets::RecipeRegistry& registry) {
		if (!isOpen()) {
			return;
		}
		// The model auto-selects the first recipe on its first refresh after setStation.
		const CraftingDialogModel::UpdateType change = model.refresh(world, registry);
		const bool							  full = fresh || change == CraftingDialogModel::UpdateType::Full;
		// The model answers Full whenever a recipe's availability or the selected recipe's materials change, so the
		// open dialog follows the colony: an axe picked up undims the row and turns the line green.
		if (full || detailsChanged) {
			showRecipes();
			showDetails(model.selectedDetails());
		}
		if (full) {
			showQuantity();
		}
		if (full || change == CraftingDialogModel::UpdateType::Queue) {
			showQueue();
		}
		if (const bool nowhere = ecs::nowhereToStand(world, model.stationId()); fresh || nowhere != stationBlocked) {
			stationBlocked = nowhere;
			addButton.get()->setEnabled(!nowhere);
			blockedNote.get()->setVisible(nowhere);
		}
		fresh = false;
		detailsChanged = false;
		if (!sized) {
			sizeToContent(world, registry);
		}
	}

	// Every recipe's details in turn, the selected one's last, beside the list and the queue as they are now. The blocked
	// note is measured whether or not it shows, since the station can become blocked while the dialog is open.
	void CraftingDialog::sizeToContent(ecs::World& world, const assets::RecipeRegistry& registry) {
		DialogSize size(*dialog.get());
		blockedNote.get()->setVisible(true);
		const auto measure = [&](const SelectedRecipeDetails& recipe) {
			showDetails(recipe);
			size.measure({recipeColumn.get(), detailsColumn.get(), queueColumn.get()});
		};
		for (const SelectedRecipeDetails& recipe : model.everyRecipesDetails(world, registry)) {
			measure(recipe);
		}
		measure(model.selectedDetails());
		blockedNote.get()->setVisible(stationBlocked);
		size.hold();
		sized = true;
	}

	void CraftingDialog::showRecipes() {
		sitka::Component* list = recipeList.get();
		if (list == nullptr) {
			return;
		}
		const std::string& selected = model.selectedRecipeDefName();
		list->reconcileChildren(
			model.recipes(),
			[](const RecipeListItem& recipe) { return recipe.defName; },
			[&](const RecipeListItem& recipe) -> sitka::Ref<sitka::Component> {
				return list->addChild<sitka::ListRow>({
					.id = "crafting_recipe_" + recipe.defName,
					.label = recipe.label,
					.selected = recipe.defName == selected,
					.dim = !recipe.canCraft,
					.onPress = [this, defName = recipe.defName] { selectRecipe(defName); },
				});
			},
			[&](sitka::Component& child, const RecipeListItem& recipe) {
				auto& row = static_cast<sitka::ListRow&>(child);
				row.setLabel(recipe.label);
				row.setSelected(recipe.defName == selected);
				row.setDim(!recipe.canCraft);
			}
		);
	}

	void CraftingDialog::showDetails(const SelectedRecipeDetails& recipe) {
		if (details.get() == nullptr) {
			return;
		}
		const bool chosen = !recipe.name.empty();
		noSelection.get()->setVisible(!chosen);
		details.get()->setVisible(chosen);
		if (!chosen) {
			return;
		}
		const sitka::Theme& theme = details.get()->getContext()->getTheme();
		recipeName.get()->setText(recipe.name);
		description.get()->setText(recipe.description);
		description.get()->setVisible(!recipe.description.empty());

		requiresSection.get()->setVisible(!recipe.materials.empty());
		sitka::Component& materialList = *materials.get();
		const auto	   material = [&](const MaterialRequirement& need) {
			return std::pair{materialLineText(need), body(theme, need.obtainable ? tokens::color::statusOk : tokens::color::statusCrit)};
		};
		materialList.reconcileChildren(
			recipe.materials,
			[](const MaterialRequirement& need) { return need.name; },
			[&](const MaterialRequirement& need) -> sitka::Ref<sitka::Component> {
				const auto [line, style] = material(need);
				return materialList.addChild<sitka::Text>({.style = style, .text = line});
			},
			[&](sitka::Component& child, const MaterialRequirement& need) {
				const auto [line, style] = material(need);
				auto& text = static_cast<sitka::Text&>(child);
				text.setText(line);
				text.setStyle(style);
			}
		);

		sitka::Select&					 field = *madeOf.get();
		std::vector<sitka::SelectOption> options;
		options.reserve(recipe.choices.size());
		for (const MaterialChoice& choice : recipe.choices) {
			options.push_back({.label = choice.label, .value = choice.defName});
		}
		// Offering them again would close the menu the player has open.
		if (!std::ranges::equal(options, field.getOptions(), [](const auto& left, const auto& right) {
				return left.label == right.label && left.value == right.value;
			})) {
			field.setOptions(std::move(options));
		}
		field.setValue(model.chosenMaterial());
		field.setVisible(!recipe.choices.empty());

		producesSection.get()->setVisible(!recipe.outputs.empty());
		sitka::Component& outputList = *outputs.get();
		const auto	   produced = [](const RecipeOutputItem& output) {
			return std::to_string(output.count) + "x " + output.label;
		};
		outputList.reconcileChildren(
			recipe.outputs,
			[](const RecipeOutputItem& output) { return output.label; },
			[&](const RecipeOutputItem& output) -> sitka::Ref<sitka::Component> {
				return outputList.addChild<sitka::Text>({.style = body(theme), .text = produced(output)});
			},
			[&](sitka::Component& child, const RecipeOutputItem& output) { static_cast<sitka::Text&>(child).setText(produced(output)); }
		);

		workTime.get()->setText(workTimeText(recipe.workSeconds));
	}

	void CraftingDialog::showQuantity() {
		if (quantity.get() == nullptr) {
			return;
		}
		quantity.get()->setText(std::to_string(model.quantity()));
		minusTen.get()->setEnabled(model.quantity() > 10);
		minusOne.get()->setEnabled(model.quantity() > 1);
	}

	void CraftingDialog::showQueue() {
		sitka::Component* list = queueList.get();
		if (list == nullptr) {
			return;
		}
		const std::vector<QueuedJobItem>& queue = model.queue();
		emptyQueue.get()->setVisible(queue.empty());
		list->setVisible(!queue.empty());

		std::vector<QueueLine> lines;
		for (std::size_t i = 0; i < queue.size(); ++i) {
			const QueuedJobItem& job = queue[i];
			const bool			 blocked = !job.blockedReason.empty();
			if (i == 0) {
				// The station panel's words for a job that waits on a material, in place of "In Progress:".
				lines.push_back(
					blocked ? QueueLine{.key = "heading:blocked:" + job.blockedReason, .heading = "Blocked: " + job.blockedReason}
					: job.isInProgress ? QueueLine{.key = "heading:running", .heading = "In Progress:"}
									   : QueueLine{.key = "heading:queued", .heading = "Queued:"}
				);
			}
			lines.push_back({
				.key = std::format(
					"{}:{}:{}", blocked ? "blocked" : job.isInProgress ? "running" : "queued", job.recipeDefName, job.onlyMaterial
				),
				.job = &job,
			});
			if (i == 0 && job.isInProgress && queue.size() > 1) {
				lines.push_back({.key = "heading:queued", .heading = "Queued:"});
			}
		}

		const sitka::Theme& theme = list->getContext()->getTheme();
		list->reconcileChildren(
			lines,
			[](const QueueLine& line) { return line.key; },
			[&](const QueueLine& line) -> sitka::Ref<sitka::Component> {
				if (line.job == nullptr) {
					return list->addChild<sitka::Text>(
						{.style = world_sim::text(theme, {.size = tokens::fontSize::fs2xs, .color = tokens::color::textDim}),
						 .text = line.heading}
					);
				}
				return list->addChild<QueueEntry>({
					.job = *line.job,
					.onCancel = onCancelJob,
				});
			},
			// A key names a heading or a job, never one then the other.
			[](sitka::Component& child, const QueueLine& line) {
				if (line.job != nullptr) {
					static_cast<QueueEntry&>(child).setJob(*line.job);
				}
			}
		);
	}

	void CraftingDialog::selectRecipe(const std::string& defName) {
		model.selectRecipe(defName);
		showRecipes();
		// The details follow the model's next refresh, which reads them from the registry.
		detailsChanged = true;
	}

	void CraftingDialog::chooseMaterial(const std::string& defName) {
		model.chooseMaterial(defName);
		detailsChanged = true;
	}

	void CraftingDialog::changeQuantity(int delta) {
		model.adjustQuantity(delta);
		showQuantity();
	}

	void CraftingDialog::addToQueue() {
		if (model.selectedRecipeDefName().empty()) {
			return;
		}
		// WorkQueue::addJob merges it with a job already there; the queue shows after the next refresh.
		if (onQueueRecipe) {
			onQueueRecipe(model.selectedRecipeDefName(), model.quantity(), model.onlyMaterial());
		}
		model.setQuantity(1);
		showQuantity();
	}

} // namespace world_sim
