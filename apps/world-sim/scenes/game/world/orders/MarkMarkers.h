#pragma once

// The generic mark badge (colony-orders.md, How a mark looks): over each marked thing, a round badge with its kind's
// icon in its kind's colour, a constant size on the screen at any zoom, standing clear above the thing's top. A mark
// that waits draws dimmed, and the pointer over its badge reads why. While an order tool drags, it draws what the release
// will do: a dashed badge over each thing it will mark, each badge it will take off dashed and faint, the rectangle, and
// the count beside the pointer. It reads MarkRegistry and the tool's plan and decides nothing; it draws with the blocked
// markers, in the same batched pass.

#include "OrderTool.h"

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

	/// An order tool on, and the drag it has under way.
	struct OrderPreview {
		OrderToolPick tool;
		/// What the release would do, and the rectangle (press and pointer, logical px), while a drag is under way.
		const OrderPlan*								plan = nullptr;
		std::optional<std::pair<glm::vec2, glm::vec2>> rectangle;
		/// orderCountLabel's, drawn beside the pointer.
		std::string label;
	};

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
			/// The order tool on, if any: marks of other kinds draw fainter, and its drag draws.
			const OrderPreview* preview = nullptr;
		};

		/// Draws a badge over every marked thing within the view.
		void render(const RenderArgs& args);

	  private:
		/// Where the thing of `defNameId` at `position` (its place `target`) has its top, from its place: the highest
		/// point of its silhouette as drawn.
		[[nodiscard]] std::optional<glm::vec2> topOffset(
			const ecs::PlaceKey& target, world::WorldPoint position, uint32_t defNameId, const assets::PlacementExecutor& placement
		);

		/// Where the badge over the thing of `defNameId` at `position` is drawn on the screen; none off the screen.
		[[nodiscard]] std::optional<cedar::Vec2>
		badgeCentre(const RenderArgs& args, const ecs::PlaceKey& target, world::WorldPoint position, uint32_t defNameId, float radius);

		/// The drag's rectangle, its dashed badges, and its count.
		void renderDrag(const RenderArgs& args, const std::vector<cedar::Color>& colours);

		std::map<ecs::PlaceKey, glm::vec2> tops;
		uint64_t						   topsVersion = 0;
	};

} // namespace world_sim
