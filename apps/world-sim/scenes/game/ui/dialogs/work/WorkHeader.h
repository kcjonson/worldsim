#pragma once

// WorkHeader - a column of the work table's head: a colonist's portrait and first name, a press on which opens his
// dossier, and a chevron beside it (or a right click anywhere on it) for his menu. Everyone's is a mark and the word,
// with nothing to press.

#include "scenes/game/ui/dialogs/WorkPrioritiesModel.h"

#include <sitka/Component.h>
#include <sitka/shapes/Text.h>

#include <functional>

namespace world_sim {

	class WorkHeader : public sitka::Component {
	  public:
		static constexpr float kHeight = 56.0F;

		struct Args {
			UI_COMMON_ARGS
			WorkPrioritiesModel::Column column;
			bool						everyone = false;
			std::function<void()>		onOpen;
			// The menu, opened from `opener` at `at` in its space.
			std::function<void(sitka::Component& opener, cedar::Vec2 at)> onMenu;
		};

		explicit WorkHeader(const Args& args);

		void setHeading(const std::string& heading);

		[[nodiscard]] const char* typeName() const override { return "WorkHeader"; }

	  protected:
		void onMount() override;

	  private:
		WorkPrioritiesModel::Column									  column;
		bool														  everyone;
		std::function<void()>										  onOpen;
		std::function<void(sitka::Component& opener, cedar::Vec2 at)> onMenu;
		sitka::Ref<sitka::Text>										  name;
	};

} // namespace world_sim
