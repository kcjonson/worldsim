#pragma once

// The generic mark badge (colony-orders.md, How a mark looks): over each marked thing, a round plate in its kind's
// colour with its kind's icon on it, a constant size on the screen at any zoom, standing clear above the thing's top. A
// hunted creature's badge follows it while it is in sight and holds where the player last saw it while it is not; one
// never seen has none until a colonist first sees it (HuntSightings.h). A crate has one only while it lies
// where it was marked: its mark stays there while a colonist carries it off, and until its site next looks after that.
// A mark that waits keeps its icon and kind-coloured rim on a dark plate, and the pointer over its badge reads why. A
// thing whose asset draws the mark itself (the oak's sign) has no badge while that drawing reads at the zoom, and the
// pointer over the thing reads why instead. While an order tool drags, it draws what the release will do, each pending
// change with a dashed rim: a badge it will place as the kind's plate at preview strength, a badge it will take off as a
// hollow dark plate, and the rectangle and the count beside the pointer. Badges of one kind and one look standing
// closer than the badge spacing merge, cell by cell of a grid on the ground, into one counting them (BadgeClusters.h);
// a held hunt badge merges by where it is held.
// It reads MarkRegistry and the tool's plan and decides nothing; it draws with the blocked markers, in one batched pass.

#include "BadgeClusters.h"
#include "HuntSightings.h"
#include "OrderTool.h"

#include "scenes/game/world/PlayerSight.h"

#include <assets/Entries.h>
#include <ecs/EntityID.h>
#include <ecs/MarkRegistry.h>
#include <ecs/PlaceKey.h>
#include <ecs/SpawnedThings.h>
#include <ecs/World.h>
#include <world/camera/WorldCamera.h>

#include <cedar/graphics/Color.h>
#include <glm/vec2.hpp>
#include <sitka/theme/Theme.h>

#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace assets {
	struct AssetDefinition;
	class PlacementExecutor;
} // namespace assets

namespace sitka {
	class IconService;
} // namespace sitka

namespace worldview {
	class DrawnMovers;
}

namespace world_sim {

	/// An order tool on, and the drag it has under way.
	struct OrderPreview {
		OrderToolPick tool;
		/// What the release would do while a drag is under way, and its rectangle on the screen (logical px).
		const OrderPlan*							   plan = nullptr;
		std::optional<std::pair<glm::vec2, glm::vec2>> rectangle;
		/// The pointer in logical px, which the count follows.
		glm::vec2 pointer{0.0F};
		/// orderCountLabel's, drawn beside the pointer.
		std::string label;
		/// Moves each time the plan is worked out again.
		uint64_t planRevision = 0;
	};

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
			/// The spawned harvestables (ecs/SpawnedThings.h); a mark on one has its badge too.
			const ecs::SpawnedHarvestables&	 spawned;
			/// The creatures a hunt mark is on and the crates colonists carry, as they are drawn, the badge tops the player
			/// last saw the creatures under, and what he sees now.
			const ecs::World&			  world;
			const worldview::DrawnMovers& movers;
			const HuntSightings&		  sightings;
			const PlayerSight&			  sight;
			/// The boxes a marked thing's top is read from, and a drag's lone creature badge, over the creature where it is
			/// drawn. The creature's top is never kept: a preview is no mark, so it never stands in for the held top of one.
			worldview::TemplateBoundsCache& boxes;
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

		/// The most badges a drag previews, a merged one counted once; the count beside the pointer still reads every thing.
		static constexpr std::size_t kPreviewBadgeCap = 256;

		/// Draws a badge over every marked thing within the view. `pointer` is left unset while a tool has the pointer
		/// (drawing, placement, an order tool), so no reason shows then.
		void render(const RenderArgs& args);

	  private:
		/// A marked thing's top as last read: the template, scale, and turn it was read from, and where the thing stands
		/// (none while it is not placed). Read again once the placed chunks or the spawned harvestables
		/// change.
		struct Top {
			uint32_t templateId = 0;
			float	 scale = 0.0F;
			float	 rotation = 0.0F;
			/// Its highest and lowest points as drawn, a cast shadow left out, down the screen from the thing's point.
			float							 highest = 0.0F;
			float							 lowest = 0.0F;
			std::optional<world::WorldPoint> stands;
			uint64_t						 placementRevision = 0;
			uint64_t						 spawnedVersion = 0;

			/// The place its highest point is drawn over, in a view turned as `ground`.
			[[nodiscard]] world::WorldPoint place(const world::GroundTurn& ground) const;
			/// A spawned harvestable: the placement executor draws marks only on what it placed, so its own mark is never
			/// drawn and its badge always shows.
			bool spawned = false;
			/// The badge's primitive id, made once rather than every frame.
			std::string badgeId;
		};

		/// The top of the thing of `defNameId` at `position` (its place `target`), placed or spawned, marked or in a drag's
		/// preview: its highest point as drawn. Null while it is not placed.
		[[nodiscard]] const Top*
		thingTop(const ecs::PlaceKey& target, world::WorldPoint position, uint32_t defNameId, const RenderArgs& args);

		/// How a badge draws: the kind's plate (worked), the dark plate (waiting), hollow (the drag takes it off), or the
		/// kind's plate at preview strength (the drag places it). A badge merges only with others of its kind and look.
		enum class Look : uint8_t { Worked, Waiting, Losing, Placing };
		static constexpr uint32_t kLooks = static_cast<uint32_t>(Look::Placing) + 1;

		/// The sizes, colours, and cell every badge draws with this frame.
		struct BadgeStyle {
			float			radius = 0.0F;
			float			iconSize = 0.0F;
			float			rimWidth = 0.0F;
			/// From the place a badge stands over up to its centre.
			float			lift = 0.0F;
			cedar::Color	dark;
			cedar::Color	waitingPlate;
			double			cellMeters = 1.0;
			float			spacingMeters = 0.0F;
			float			diameterMeters = 0.0F;
		};

		/// The primitive id of a hunted creature's badge, made once rather than every frame and kept while its mark is.
		const std::string& creatureBadgeId(const ecs::AnimalKey& creature);

		/// A mark's badge as gathered this frame, before merging: the place it stands over (the thing's top).
		struct Badge {
			world::WorldPoint place;
			const ecs::Mark*  mark = nullptr;
			const char* id = nullptr;
			uint32_t		  kindIndex = 0;
			Look			  look = Look::Worked;
			cedar::Color	  colour;
		};

		/// The drag's rectangle, its preview badges, and its count.
		void renderDrag(const RenderArgs& args, const BadgeStyle& style);

		/// One badge centred at `centre` on the screen: its look's plate, and its kind's icon, or `count` when it holds more
		/// than one.
		void drawBadge(
			const RenderArgs& args, const BadgeStyle& style, Look look, cedar::Color colour, uint32_t kindIndex, cedar::Vec2 centre,
			uint32_t count, const char* id
		) const;

		/// Whether a cluster's badge, or any of its members' places, reaches into the view.
		[[nodiscard]] static bool inView(const RenderArgs& args, const BadgeStyle& style, const BadgeClusters::Cluster& cluster);

		/// A merged badge's primitive id, from its cell and group, kept in `ids[slot]` for the frame.
		[[nodiscard]] static const char*
		clusterId(std::vector<std::string>& ids, std::size_t slot, std::string_view prefix, const BadgeClusters::Cluster& cluster);

		/// What the pointer over a waiting cluster reads: its marks' reason when they share one, else how many wait.
		[[nodiscard]] std::string clusterReason(const BadgeClusters::Cluster& cluster) const;

		std::map<ecs::PlaceKey, Top>		 tops;
		std::map<ecs::AnimalKey, std::string> creatureBadgeIds;

		/// This frame's badges, their clusters, and the merged ones' ids, kept to reuse their storage.
		std::vector<Badge>		 badges;
		BadgeClusters			 clusters;
		std::vector<std::string> clusterIds;
		/// The drag's things to be marked, binned again only when the plan or the cell size changes, so a drag frame does
		/// no work per thing; and the plan revision and cell size they were binned for.
		BadgeClusters							 previewClusters;
		std::optional<std::pair<uint64_t, double>> previewBinned;
		std::vector<std::string>				 previewClusterIds;
		/// The things whose badges the drag's release would take off, sorted; kept to reuse its storage.
		std::vector<ecs::MarkTarget> losing;
		/// The preview plan's revision `losing` was gathered from.
		std::optional<uint64_t> losingPlan;
		uint64_t					 topsVersion = 0;
		/// Each kind's colour, by its index in the entries; the config load checked every name.
		std::vector<sitka::ColorToken> kindColours;
	};

} // namespace world_sim
