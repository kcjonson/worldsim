#pragma once

// The generic mark badge (colony-orders.md, How a mark looks): over each marked thing, a round plate in its kind's
// colour with its kind's icon on it, a constant size on the screen at any zoom, standing clear above the thing's top.
// A mark that waits keeps its icon and kind-coloured rim on a dark plate, and the pointer over its badge reads why. A
// thing whose asset draws the mark itself (the oak's sign) has no badge while that drawing reads at the zoom, and the
// pointer over the thing reads why instead. While an order tool drags, it draws what the release will do, each pending
// change with a dashed rim: a badge it will place as the kind's plate at preview strength, a badge it will take off as a
// hollow dark plate, and the rectangle and the count beside the pointer. Badges of one kind and one look that would
// overlap on the screen merge into one at their centroid, showing how many it holds (BadgeClusters). It reads
// MarkRegistry and the tool's plan and decides nothing; it draws with the blocked markers, in the same batched pass.

#include "OrderTool.h"

#include <assets/Entries.h>
#include <ecs/MarkRegistry.h>
#include <ecs/PlaceKey.h>
#include <ecs/SpawnedThings.h>
#include <world/camera/WorldCamera.h>

#include <cedar/graphics/Color.h>
#include <glm/vec2.hpp>
#include <sitka/theme/Theme.h>

#include <cstdint>
#include <map>
#include <optional>
#include <span>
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

	/// A badge before merging: its centre on the screen (logical px), and its group, the kind and look it merges within.
	struct BadgePoint {
		glm::vec2 centre{0.0F};
		uint32_t  group = 0;
	};

	/// Badges merged as map markers cluster: each badge in turn, in the order given, takes in the rest of its group whose
	/// discs, `diameter` across, would overlap its own, and the merged badge sits at its members' centroid; the merged
	/// badges are merged the same way again until none overlap. The result hangs on the badges' order and the distances
	/// between them alone, never on where the screen's origin falls, so a pan moves the clusters without changing them.
	/// Kept between frames to reuse its storage.
	class BadgeClusters {
	  public:
		struct Cluster {
			glm::vec2 centre{0.0F};
			uint32_t  group = 0;
			uint32_t  count = 0;
			/// The first badge in it; the badge itself while it holds only one.
			uint32_t first = 0;
		};

		void build(std::span<const BadgePoint> points, float diameter);

		[[nodiscard]] std::span<const Cluster> clusters() const { return current; }
		/// The index in clusters() of the cluster the badge at `point` went into.
		[[nodiscard]] uint32_t clusterOf(std::size_t point) const { return pointCluster[point]; }

	  private:
		struct Cell {
			int64_t	 column = 0;
			int64_t	 row = 0;
			uint32_t group = 0;
			uint32_t cluster = 0;
		};

		std::vector<Cluster>  current;
		std::vector<Cluster>  next;
		std::vector<uint32_t> pointCluster;
		/// Each current cluster's place in `next` while a pass merges them.
		std::vector<uint32_t> mergedInto;
		std::vector<Cell>	  cells;
	};

	class MarkMarkers {
	  public:
		struct RenderArgs {
			const ecs::MarkRegistry&		 marks;
			const assets::EntryLibrary&		 entries;
			const assets::PlacementExecutor& placement;
			/// The spawned harvestables (ecs/SpawnedThings.h); a mark on one has its badge too.
			const ecs::SpawnedHarvestables&	 spawned;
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
		/// A marked thing's top as last read: the template, scale, and turn it was read from, and where it is from the
		/// mark's place (none while the thing is not placed). Read again once the placed chunks or the spawned harvestables
		/// change.
		struct Top {
			uint32_t templateId = 0;
			float	 scale = 0.0F;
			float	 rotation = 0.0F;
			/// The silhouette's highest and lowest points as drawn, from the thing's point.
			float					 highest = 0.0F;
			float					 lowest = 0.0F;
			std::optional<glm::vec2> offset;
			uint64_t				 placementRevision = 0;
			uint64_t				 spawnedVersion = 0;
			/// A spawned harvestable: the placement executor draws marks only on what it placed, so its own mark is never
			/// drawn and its badge always shows.
			bool spawned = false;
			/// The badge's primitive id, made once rather than every frame.
			std::string badgeId;
		};

		/// The top of the thing of `defNameId` at `position` (its place `target`), placed or spawned, marked or in a drag's
		/// preview: the highest point of its silhouette as drawn. Null while it is not placed.
		[[nodiscard]] const Top*
		thingTop(const ecs::PlaceKey& target, world::WorldPoint position, uint32_t defNameId, const RenderArgs& args);

		/// The drag's rectangle, its preview badges, and its count.
		void renderDrag(const RenderArgs& args);

		/// How a badge draws: the kind's plate (worked), the dark plate (waiting), hollow (the drag takes it off), or the
		/// kind's plate at preview strength (the drag places it). A badge merges only with others of its kind and look.
		enum class Look : uint8_t { Worked, Waiting, Losing, Placing };
		static constexpr uint32_t kLooks = 4;

		/// A badge as gathered this frame, before merging. `mark` is null for one the drag places.
		struct Badge {
			cedar::Vec2		 centre{};
			const ecs::Mark* mark = nullptr;
			const Top*		 top = nullptr;
			uint32_t		 kindIndex = 0;
			Look			 look = Look::Worked;
			cedar::Color	 colour;
		};

		/// Merges this frame's `badges` and draws each cluster within the view, at most `cap` of them. Answers the index
		/// of the waiting cluster under the pointer whose centre is nearest it, if nearer than `hoveredDistance`, which it
		/// then lowers.
		std::optional<uint32_t> drawBadges(const RenderArgs& args, std::size_t cap, float& hoveredDistance);

		/// What the pointer over the waiting cluster at `cluster` reads: its marks' reason when they share one, else how
		/// many wait.
		[[nodiscard]] std::string clusterReason(uint32_t cluster) const;

		std::map<ecs::PlaceKey, Top> tops;
		/// This frame's badges and their centres, kept to reuse their storage.
		std::vector<Badge>		badges;
		std::vector<BadgePoint> badgePoints;
		BadgeClusters			clusters;
		/// The places whose badges the drag's release would take off, sorted; kept to reuse its storage.
		std::vector<ecs::PlaceKey> losing;
		/// The preview plan's revision `losing` was gathered from.
		std::optional<uint64_t> losingPlan;
		uint64_t					 topsVersion = 0;
		/// Each kind's colour, by its index in the entries; the config load checked every name.
		std::vector<sitka::ColorToken> kindColours;
	};

} // namespace world_sim
