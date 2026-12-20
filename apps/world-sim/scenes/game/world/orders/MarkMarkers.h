#pragma once

// The generic mark badge (colony-orders.md, How a mark looks): over each marked thing, a round plate in its kind's
// colour with its kind's icon on it, a constant size on the screen at any zoom, standing clear above the thing's top.
// A mark that waits keeps its icon and kind-coloured rim on a dark plate, and the pointer over its badge reads why. A
// thing whose asset draws the mark itself (the oak's sign) has no badge while that drawing reads at the zoom, and the
// pointer over the thing reads why instead. It reads MarkRegistry and decides nothing; it draws with the blocked
// markers, in the same batched pass.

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
	struct AssetDefinition;
	class PlacementExecutor;
} // namespace assets

namespace sitka {
	class IconService;
} // namespace sitka

namespace world_sim {

	/// What the pointer over the badge of a mark that `wait`s reads; empty while the mark is being worked or can be.
	/// `toolType` is the tool the thing's cut needs (Axe), for a mark waiting on one, as the data names it.
	[[nodiscard]] std::string markWaitReason(ecs::MarkWait wait, std::string_view toolType);

	/// Whether the badge draws over a thing `drawnHeight` meters tall: not while the thing's own drawing of a mark of
	/// `kind` reads at the camera's zoom (assets::ownMarkReads), so up close the oak's sign stands in for it.
	[[nodiscard]] bool markBadgeShows(
		const assets::AssetDefinition* def, std::string_view kind, float drawnHeight, const world::WorldCamera& camera, float pixelsPerMeter
	);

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

		/// Draws a badge over every marked thing within the view. `pointer` is left unset while a tool has the pointer
		/// (drawing, placement), so no reason shows then.
		void render(const RenderArgs& args);

	  private:
		/// A marked thing's top as last read: the template, scale, and turn it was read from, and where it is from the
		/// mark's place (none while the thing is not placed). Read again once the placed chunks change.
		struct Top {
			uint32_t templateId = 0;
			float	 scale = 0.0F;
			float	 rotation = 0.0F;
			/// The silhouette's highest and lowest points as drawn, from the thing's point.
			float					 highest = 0.0F;
			float					 lowest = 0.0F;
			std::optional<glm::vec2> offset;
			uint64_t				 placementRevision = 0;
			/// The badge's primitive id, made once rather than every frame.
			std::string badgeId;
		};

		/// A marked thing's top, from its place: the highest point of its silhouette as drawn. Null while it is not placed.
		[[nodiscard]] const Top* placedTop(const ecs::Mark& mark, const ecs::PlaceKey& place, const assets::PlacementExecutor& placement);

		std::map<ecs::PlaceKey, Top> tops;
		uint64_t					 topsVersion = 0;
		/// Each kind's colour, by its index in the entries; the config load checked every name.
		std::vector<sitka::ColorToken> kindColours;
	};

} // namespace world_sim
