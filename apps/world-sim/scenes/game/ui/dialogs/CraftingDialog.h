#pragma once

// CraftingDialog - a crafting station's recipes and queue, a modal sitka::Dialog in three columns: the
// recipe list (dimmed where the colony lacks an input), the selected recipe's details with a Select for the
// material where it takes any of several, a quantity picker and Add to Queue, and the running job's progress over the queue with a Cancel for each job. It
// stays open after adding, for batches. It is as wide as its columns and as tall as the tallest of them
// needs, whichever recipe is chosen and with its station blocked or not, measured when it opens and
// held until it closes; a queue that outgrows that scrolls. The game runs on while it is open, and
// update() feeds the queue from the world every frame.

#include "CraftingDialogModel.h"
#include "scenes/game/ui/adapters/CraftingAdapter.h"

#include <ecs/EntityID.h>
#include <ecs/World.h>
#include <sitka/components/Button.h>
#include <sitka/components/Dialog.h>
#include <sitka/components/Select.h>
#include <sitka/shapes/Text.h>

#include <functional>
#include <string>

namespace world_sim {

	class CraftingDialog {
	  public:
		struct Args {
			// The player closed it: its close button, cancel or a press on the scrim. Not called by close().
			std::function<void()> onClose;
			QueueRecipeCallback	  onQueueRecipe;
			CancelJobCallback	  onCancelJob;
		};

		explicit CraftingDialog(const Args& args);

		// Its controls' callbacks hold it.
		CraftingDialog(const CraftingDialog&) = delete;
		CraftingDialog& operator=(const CraftingDialog&) = delete;
		CraftingDialog(CraftingDialog&&) = delete;
		CraftingDialog& operator=(CraftingDialog&&) = delete;
		~CraftingDialog() = default;

		// Opens it from `opener` on a station; already open, it moves to that station at the size it has.
		void open(sitka::Component& opener, ecs::EntityID stationId, const std::string& stationDefName, int player = 0);
		void close();

		[[nodiscard]] bool			isOpen() const { return dialog.get() != nullptr; }
		[[nodiscard]] ecs::EntityID getStationId() const { return model.stationId(); }

		// Each frame while open.
		void update(ecs::World& world, const assets::RecipeRegistry& registry);

	  private:
		void build(sitka::Dialog& shown);
		void showRecipes();
		void showDetails(const SelectedRecipeDetails& recipe);
		void showQuantity();
		void showQueue();
		void sizeToContent(ecs::World& world, const assets::RecipeRegistry& registry);
		void closed();

		void selectRecipe(const std::string& defName);
		void chooseMaterial(const std::string& defName);
		void changeQuantity(int delta);
		void addToQueue();

		std::function<void()> onClose;
		QueueRecipeCallback	  onQueueRecipe;
		CancelJobCallback	  onCancelJob;

		CraftingDialogModel model;
		bool				fresh = false;			// opened or moved, so everything shows after the next refresh
		bool				sized = false;			// this opening's size is worked out
		bool				detailsChanged = false; // a recipe or material chosen, shown after the next refresh
		bool				stationBlocked = false; // its station has nowhere to stand: no new order

		sitka::Ref<sitka::Dialog>	   dialog;
		sitka::Ref<sitka::Component> recipeColumn;
		sitka::Ref<sitka::Component> detailsColumn;
		sitka::Ref<sitka::Component> queueColumn;
		sitka::Ref<sitka::Component> recipeList;
		sitka::Ref<sitka::Text>	   noSelection;
		sitka::Ref<sitka::Component> details;
		sitka::Ref<sitka::Text>	   recipeName;
		sitka::Ref<sitka::Text>	   description;
		sitka::Ref<sitka::Component> requiresSection;
		sitka::Ref<sitka::Component> materials;
		sitka::Ref<sitka::Select>	   madeOf;
		sitka::Ref<sitka::Component> producesSection;
		sitka::Ref<sitka::Component> outputs;
		sitka::Ref<sitka::Text>	   workTime;
		sitka::Ref<sitka::Text>	   quantity;
		sitka::Ref<sitka::Button>	   minusTen;
		sitka::Ref<sitka::Button>	   minusOne;
		sitka::Ref<sitka::Button>	   addButton;
		sitka::Ref<sitka::Text>	   blockedNote;
		sitka::Ref<sitka::Text>	   emptyQueue;
		sitka::Ref<sitka::Component> queueList;
	};

} // namespace world_sim
