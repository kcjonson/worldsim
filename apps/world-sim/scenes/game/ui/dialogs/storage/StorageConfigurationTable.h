#pragma once

// StorageConfigurationTable - the storage container dialog's Configuration tab: a row for each category and each item under
// it, edited in place. A row's controls stay the same ones as the world changes round them, so the focus, an open menu, and
// a number half typed are left alone.

#include "scenes/game/ui/dialogs/StorageConfigDialogModel.h"

#include <sitka/Component.h>
#include <sitka/components/Checkbox.h>
#include <sitka/shapes/Text.h>

#include <functional>
#include <set>

namespace world_sim {

	class StorageConfigurationTable : public sitka::Component {
	  public:
		using Edit = std::function<void(StorageConfigDialogModel& model, ecs::World& world)>;

		struct Args {
			UI_COMMON_ARGS
			const StorageConfigDialogModel*	 model = nullptr; // outlives it
			std::function<void(const Edit&)> onEdit;
		};

		explicit StorageConfigurationTable(const Args& args)
			: model(args.model),
			  onEdit(args.onEdit) {}

		// Shows the rows as the model has them now.
		void show();
		// Opens every category, for a container the dialog has just opened on.
		void openEveryCategory() { closed.clear(); }
		// Counts the number being typed, as leaving its field does, for a dialog the player closes with one half typed.
		void takeTyped();

		// What the rows scroll in, for DialogSize.
		[[nodiscard]] const sitka::Component* scroller() const { return rows.get(); }

		[[nodiscard]] const char* typeName() const override { return "StorageConfigurationTable"; }

	  protected:
		void onMount() override;

	  private:
		void toggle(assets::ItemCategory category);

		const StorageConfigDialogModel*	 model;
		std::function<void(const Edit&)> onEdit;
		std::set<assets::ItemCategory>	 closed;

		sitka::Ref<sitka::Checkbox>	 everything;
		sitka::Ref<sitka::Text>		 minimumHeading;
		sitka::Ref<sitka::Component> rows;
	};

} // namespace world_sim
