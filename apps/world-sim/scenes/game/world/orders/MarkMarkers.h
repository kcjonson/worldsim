#pragma once

// The generic mark badge (colony-orders.md, How a mark looks): over each marked thing, a round plate in its kind's
// colour with its kind's icon on it, a constant size on the screen at any zoom, standing clear above the thing's top.
// A mark that waits keeps its icon and kind-coloured rim on a dark plate, and the pointer over its badge reads why.
// While an order tool drags, it draws what the release will do, each pending change with a dashed rim: a badge it will
// place as the kind's plate at preview strength, a badge it will take off as a hollow dark plate, and the rectangle and
// the count beside the pointer. It reads MarkRegistry and the tool's plan and decides nothing; it draws with the
// blocked markers, in the same batched pass.

#include "OrderTool.h"

#include <assets/Entries.h>
#include <ecs/MarkRegistry.h>
#include <ecs/PlaceKey.h>
#include <world/camera/WorldCamera.h>

#include <cedar/graphics/Color.h>
#include <glm/vec2.hpp>
#include <sitka/theme/Theme.h>

#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <string_view>

namespace assets {
	class PlacementExecutor;
}

namespace sitka {
	class IconService;
} // namespace sitka

namespace world_sim {

	/// An order tool on, and the drag it has under way.
	struct OrderPreview {
		OrderToolPick tool;
		/// What the release would do while a drag is under way, and its rectangle on the screen (logical px).
		const OrderPlan*								plan = nullptr;
		std::optional<std::pair<glm::vec2, glm::vec2>> rectangle;
		/// orderCountLabel's, drawn beside the pointer.
		std::string label;
		/// Moves each time the plan is worked out again.
		uint64_t planRevision = 0;
	};

	/// What the pointer over the badge of a mark that `wait`s reads; empty while the mark is being worked or can be.
	/// `toolType` is the tool the thing's cut needs (Axe), for a mark waiting on one, as the data names it.
	[[nodiscard]] std::string markWaitReason(ecs::MarkWait wait, std::string_view toolType);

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

		/// The most badges a drag previews; the count still reads every thing.
		static constexpr std::size_t kPreviewBadgeCap = 256;

		/// Draws a badge over every marked thing within the view.
		void render(const RenderArgs& args);

	  private:
		/// A marked thing's top as last read: the template, scale, and turn it was read from, and where it is from the
		/// mark's place (none while the thing is not placed). Read again once the placed chunks change.
		struct Top {
			uint32_t				 templateId = 0;
			float					 scale = 0.0F;
			float					 rotation = 0.0F;
			/// The silhouette's highest point as drawn, from the thing's point.
			float					 highest = 0.0F;
			std::optional<glm::vec2> offset;
			uint64_t				 placementRevision = 0;
		};

		/// Where the thing of `defNameId` at `position` (its place `target`) has its top, from its place: the highest
		/// point of its silhouette as drawn.
		[[nodiscard]] std::optional<glm::vec2> topOffset(
			const ecs::PlaceKey& target, world::WorldPoint position, uint32_t defNameId, const assets::PlacementExecutor& placement
		);

		/// Where the badge over the thing of `defNameId` at `position` is centred on the screen; none off the screen.
		[[nodiscard]] std::optional<cedar::Vec2>
		badgeCentre(const RenderArgs& args, const ecs::PlaceKey& target, world::WorldPoint position, uint32_t defNameId);

		/// The drag's rectangle, its preview badges, and its count.
		void renderDrag(const RenderArgs& args);

		std::map<ecs::PlaceKey, Top> tops;
		/// The places whose badges the drag's release would take off, sorted; kept to reuse its storage.
		std::vector<ecs::PlaceKey> losing;
		/// The preview plan's revision `losing` was gathered from.
		std::optional<uint64_t> losingPlan;
		uint64_t					 topsVersion = 0;
		/// Each kind's colour, by its index in the entries; the config load checked every name.
		std::vector<sitka::ColorToken> kindColours;
	};

} // namespace world_sim
