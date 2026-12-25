#pragma once

// Mark badges thinned where they crowd (colony-orders.md, How a mark looks), the way map markers cluster. Badges are
// binned by where they sit into cells tied to the ground, rows of near squares counted from the equator with one round cell
// at each pole. There is one size of cell per zoom step: a cell's side is the next power of two metres at least the badge
// spacing on the ground, so the cells change only when the zoom crosses a step, never with a pan. Within one cell and one group (a kind and a look), badges draw alone only
// while each stands the spacing clear of the others; otherwise they merge into one badge counting them all, held inside
// its cell a badge's radius from each edge so no two neighbouring cells' merged badges overlap. A badge's cluster hangs
// only on the badges in its own cell: a mark coming, going, or changing its look changes no other cell.

#include <world/coordinates/WorldPoint.h>
#include <world/globe/RowLattice.h>

#include <glm/vec2.hpp>

#include <compare>
#include <cstdint>
#include <optional>
#include <span>
#include <vector>

namespace world_sim {

	/// A mark badge on the screen, in ui px: its plate, icon, and rim, the gap between the thing's top and its lower edge,
	/// and the spacing it needs from the others of its kind and look to draw alone (about three diameters).
	inline constexpr float kBadgeRadiusUiPx = 8.0F;
	inline constexpr float kBadgeIconUiPx = 12.0F;
	inline constexpr float kBadgeRimUiPx = 1.5F;
	inline constexpr float kBadgeGapUiPx = 2.0F;
	inline constexpr float kBadgeSpacingUiPx = 48.0F;

	/// A badge's plate radius, and how far its centre stands above the thing's top, in logical px at `uiScale` (logical
	/// px per ui px). The badges draw with these and a click on one is hit-tested with them.
	[[nodiscard]] constexpr float badgeRadiusPx(float uiScale) { return kBadgeRadiusUiPx * uiScale; }
	[[nodiscard]] constexpr float badgeLiftPx(float uiScale) { return (kBadgeRadiusUiPx + kBadgeGapUiPx) * uiScale; }

	/// The cell side in metres for badges needing `spacingPixels` between them where the ground is `screenPixelsPerMeter` on
	/// the screen: the next power of two at least that spacing there, from 1 up to 512.
	[[nodiscard]] double badgeCellMeters(float spacingPixels, float screenPixelsPerMeter);

	class BadgeClusters {
	  public:
		/// A cell's row, counted north from the equator, and its place in the row, counted east from longitude 0.
		struct Cell {
			int64_t row = 0;
			int64_t number = 0;

			auto operator<=>(const Cell&) const = default;
		};
		struct Cluster {
			Cell	 cell;
			uint32_t group = 0;
			/// Where its badge sits: a lone badge's own place, or a merged one's members' centroid held inside its cell.
			world::WorldPoint centre;
			/// Its members' places, the lowest and highest each way, in metres from `centre`.
			glm::vec2 low{0.0F};
			glm::vec2 high{0.0F};
			uint32_t  count = 0;
			/// Where its members start in members().
			uint32_t firstMember = 0;
		};

		/// Starts a frame's binning, for badges `diameterMeters` across that draw alone `spacingMeters` apart on the
		/// ground, in cells `cellMeters` wide, which must be at least the spacing.
		void begin(double cellMeters, float spacingMeters, float diameterMeters);
		/// A badge to merge: where it sits, its group, and the caller's index for it.
		void add(world::WorldPoint place, uint32_t group, uint32_t badge);
		/// Bins and merges the badges added since begin().
		void build();

		[[nodiscard]] std::span<const Cluster> clusters() const { return merged; }
		/// The caller's indices of the badges in `cluster`, in the order they were added.
		[[nodiscard]] std::span<const uint32_t> members(const Cluster& cluster) const {
			return std::span<const uint32_t>(memberBadges).subspan(cluster.firstMember, cluster.count);
		}

	  private:
		struct Entry {
			Cell			  cell;
			uint32_t		  group = 0;
			uint32_t		  badge = 0;
			world::WorldPoint place;
		};

		/// The middle of a cell, and how far east or west and north or south of it a merged badge may sit.
		struct Room {
			world::WorldPoint middle;
			glm::vec2		  reach{0.0F};
		};
		[[nodiscard]] Cell cellAt(world::WorldPoint place) const;
		[[nodiscard]] Room roomIn(Cell cell) const;

		/// Each cell's badges as one cluster, or each alone when they all stand the spacing apart.
		void mergeCell(std::span<const Entry> cell);

		std::optional<world::globe::RowLattice> rows;
		float				 spacing = 0.0F;
		float				 diameter = 0.0F;
		std::vector<Entry>	 entries;
		std::vector<Cluster> merged;
		std::vector<uint32_t> memberBadges;
	};

} // namespace world_sim
