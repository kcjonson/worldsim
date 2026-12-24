#pragma once

// ConditionPicker - a list of conditions to pick one from, a modal dialog over the Conditions screen: every one there is, or
// the kinds of work for one that has a kind. Groups and rows of work fold, and a search finds a line wherever it is. It
// shows the lines it is given and says which was pressed.

#include "scenes/game/ui/dialogs/ConditionsModel.h"

#include <sitka/components/Dialog.h>
#include <sitka/components/TextInput.h>
#include <sitka/shapes/Text.h>

#include <functional>
#include <string>
#include <string_view>
#include <vector>

namespace world_sim {

	class ConditionPicker {
	  public:
		using Offer = ConditionsModel::Offer;

		struct Args {
			std::string											 title;
			std::function<std::vector<Offer>(std::string_view search)> offers;
			std::function<void(const std::string& key)>			 onFold;
			std::function<void(const Offer& offer)>				 onPick;
		};

		ConditionPicker() = default;

		// Its controls' callbacks hold it.
		ConditionPicker(const ConditionPicker&) = delete;
		ConditionPicker& operator=(const ConditionPicker&) = delete;
		ConditionPicker(ConditionPicker&&) = delete;
		ConditionPicker& operator=(ConditionPicker&&) = delete;
		~ConditionPicker() = default;

		// It takes the room of the lines there are as it opens, with some to spare, and keeps it. It lives under `opener`.
		void open(sitka::Component& opener, Args newArgs, int player = 0);
		void close();

		[[nodiscard]] bool isOpen() const { return dialog.get() != nullptr; }

	  private:
		void show();

		Args						 args;
		std::string					 search;
		sitka::Ref<sitka::Dialog>	 dialog;
		sitka::Ref<sitka::TextInput> searchField;
		sitka::Ref<sitka::Component> scroller;
		sitka::Ref<sitka::Component> lines;
		sitka::Ref<sitka::Text>		 nothingFound;
	};

} // namespace world_sim
