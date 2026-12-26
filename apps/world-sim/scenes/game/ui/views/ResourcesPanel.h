#pragma once

// ResourcesPanel - colony storage, collapsible (main-game-ui-design.md, section 4). Collapsed, a
// "Storage" header with a down chevron; expanded, under it, one row per resource summed across every
// storage container (name left, count right), scrolling past a height cap, or "No stockpiles built"
// while there are no containers; containers holding nothing to list leave only the header. kWidth wide unless its size
// says otherwise; its height follows.

#include "scenes/game/ui/adapters/ResourcesAdapter.h"

#include <sitka/Component.h>
#include <sitka/shapes/Icon.h>
#include <sitka/shapes/Rectangle.h>
#include <sitka/shapes/Text.h>

#include <cstddef>
#include <functional>
#include <vector>

namespace world_sim {

	class ResourcesPanel : public sitka::Component {
	  public:
		static constexpr float kWidth = 232.0F;

		struct Args {
			UI_COMMON_ARGS
			std::function<void()> onToggle; // after it expands or collapses
		};

		explicit ResourcesPanel(const Args& args);

		void setResources(const std::vector<adapters::ResourceRowData>& rows, std::size_t containers);

		[[nodiscard]] bool isExpanded() const { return expanded; }
		void			   toggle();

		[[nodiscard]] const char* typeName() const override { return "ResourcesPanel"; }

	  protected:
		void onMount() override;

	  private:
		void show();

		std::function<void()>				   onToggle;
		bool								   expanded = false;
		std::vector<adapters::ResourceRowData> rows;
		std::size_t							   containerCount = 0;
		sitka::Ref<sitka::Icon>					   chevron;
		sitka::Ref<sitka::Rectangle>				   content;
		sitka::Ref<sitka::Text>					   emptyMessage;
		sitka::Ref<sitka::Component>				   list;
	};

} // namespace world_sim
