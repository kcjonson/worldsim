#pragma once

// WorkHeader - a column of the work table's head: a colonist's portrait and first name, a press on which opens his
// dossier, and a chevron beside it (or a right click anywhere on it) for his menu. The colonist the table was opened for
// is marked. Everyone's is an icon and the word, with nothing to press.

#include "scenes/game/ui/dialogs/WorkPrioritiesModel.h"

#include <sitka/Component.h>
#include <sitka/components/Control.h>
#include <sitka/shapes/Text.h>
#include <theme/Avatar.h>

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

		// The colonist's column again, his heading maybe longer or shorter than it was.
		void show(const WorkPrioritiesModel::Column& value, bool marked);

		[[nodiscard]] const char* typeName() const override { return "WorkHeader"; }

	  protected:
		void onMount() override;

	  private:
		void showHeading();

		WorkPrioritiesModel::Column									  column;
		bool														  everyone;
		std::function<void()>										  onOpen;
		std::function<void(sitka::Component& opener, cedar::Vec2 at)> onMenu;
		sitka::Ref<sitka::Text>										  name;
		sitka::Ref<theme::Avatar>									  avatar;
	};

} // namespace world_sim
