#pragma once

// WorkLevelStrip - the choices of a Detailed cell of the work table, a menu under it: X for off, then 1 to 9. A press on
// one picks it, as its key does.

#include <sitka/Focus.h>
#include <sitka/shapes/Rectangle.h>
#include <sitka/theme/Theme.h>

#include <functional>
#include <optional>

namespace world_sim {

	// Green for 1, plain at the middle, dim at the last: what is wanted first stands out. `dimmed` is for a cell without its
	// tool.
	[[nodiscard]] cedar::Color workLevelColor(const sitka::Theme& theme, int level, bool dimmed = false);

	// Calls `onLevel` for a key that names a choice, and consumes it: 1 to 9, or X with none.
	void pickWorkLevel(sitka::KeyEvent& event, const std::function<void(std::optional<int>)>& onLevel);

	class WorkLevelStrip : public sitka::Rectangle {
	  public:
		struct Args {
			UI_COMMON_ARGS
			std::optional<int>						current; // the number the cell shows
			bool									off = false;
			std::function<void(std::optional<int>)> onLevel;
		};

		explicit WorkLevelStrip(const Args& args);

		// Opens one from `host` under `cell`, above it where there's no room, with the player's focus on the cell's own
		// choice. `host` is outside whatever scrolls the cell: a scroller's bar is drawn over a menu opened inside it.
		static sitka::Ref<WorkLevelStrip>
		open(sitka::Component& host, const sitka::Component& cell, const Args& args, std::function<void()> onDismiss, int player);

		[[nodiscard]] const char*	 typeName() const override { return "WorkLevelStrip"; }
		[[nodiscard]] sitka::StyleId themeStyle() const override;

	  protected:
		void							   onMount() override;
		void							   handleKey(sitka::KeyEvent& event) override;
		[[nodiscard]] sitka::PointerEvents defaultPointerEvents() const override { return sitka::PointerEvents::Auto; }

	  private:
		std::optional<int>						current;
		bool									off;
		std::function<void(std::optional<int>)> onLevel;
		sitka::Ref<sitka::Component>			first; // the cell's own choice, or X
	};

} // namespace world_sim
