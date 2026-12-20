#pragma once

// The generic mark badge (colony-orders.md, How a mark looks): over each marked thing, a round badge with its kind's
// icon in its kind's colour, a constant size on the screen at any zoom, standing clear above the thing's top. A mark
// that waits draws dimmed, and the pointer over its badge reads why. It reads MarkRegistry and decides nothing; it
// draws with the blocked markers, in the same batched pass.

#include <assets/Entries.h>
#include <ecs/MarkRegistry.h>
#include <ecs/PlaceKey.h>
#include <world/camera/WorldCamera.h>

#include <cedar/graphics/Color.h>
#include <glm/vec2.hpp>
#include <map>
#include <optional>
#include <string>
#include <string_view>

namespace assets {
	class PlacementExecutor;
}

namespace sitka {
	class IconService;
	class Theme;
} // namespace sitka

namespace world_sim {

	struct MarkBadgeState {
		bool		dimmed = false;
		/// What the pointer over the badge reads; empty while the mark is being worked or can be.
		std::string reason;
	};

	/// How a mark that `wait`s draws. `toolType` is the tool the thing's cut needs (Axe), for a mark waiting on one.
	[[nodiscard]] MarkBadgeState markBadgeState(ecs::MarkWait wait, std::string_view toolType);

	class MarkMarkers {
	  public:
		struct RenderArgs {
			const ecs::MarkRegistry&		 marks;
			const assets::EntryLibrary&		 entries;
			const assets::PlacementExecutor& placement;
			const world::WorldCamera&		 camera;
			int								 viewportW = 0;
			int								 viewportH = 0;
			float							 pixelsPerMeter = 0.0F;
			/// Logical px per ui px.
			float				   uiScale = 1.0F;
			const sitka::Theme&	   theme;
			sitka::IconService&	   icons;
			/// The pointer in logical px while it is over the world, for the hovered badge's reason.
			std::optional<glm::vec2> pointer;
		};

		/// Draws a badge over every marked thing within the view.
		void render(const RenderArgs& args);

	  private:
		/// Where a marked thing's top is, from its place: the highest point of its silhouette as drawn.
		[[nodiscard]] std::optional<glm::vec2> topOffset(const ecs::Mark& mark, const assets::PlacementExecutor& placement);

		std::map<ecs::PlaceKey, glm::vec2> tops;
		uint64_t						   topsVersion = 0;
	};

} // namespace world_sim
