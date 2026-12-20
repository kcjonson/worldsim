#pragma once

// Mark badges merged where they crowd (colony-orders.md, How a mark looks), the way map markers cluster. Badges are
// binned by where they sit into cells of a grid laid on the ground from the sheet's origin, one grid per zoom step: a
// cell's side is the next power of two metres at least a badge's diameter on the ground, so the grid changes only when
// the zoom crosses a step, never with a pan. Within one cell and one group (a kind and a look), badges that would
// overlap merge into one badge counting them all, held inside its cell a badge's radius from each edge so no two
// neighbouring cells' merged badges overlap; a cell whose badges stand clear of each other draws them alone. A badge's
// cluster hangs only on the badges in its own cell: a mark coming, going, or changing its look changes no other cell.

#include <world/coordinates/WorldGrid.h>
#include <world/coordinates/WorldPoint.h>

#include <glm/vec2.hpp>

#include <cstdint>
#include <span>
#include <vector>

namespace world_sim {

	/// The cell side for badges `diameterPixels` across where the ground is `screenPixelsPerMeter` on the screen: the
	/// next power of two metres at least a badge's diameter there, from 1 m up to a chunk's 512 m.
	[[nodiscard]] world::CellSize badgeCellSize(float diameterPixels, float screenPixelsPerMeter);

	class BadgeClusters {
	  public:
		struct Cluster {
			world::WorldCell cell;
			uint32_t		 group = 0;
			/// Where its badge sits: a lone badge's own place, or a merged one's members' centroid held inside its cell.
			world::WorldPoint centre;
			/// Its members' places, the lowest and highest each way, in metres from `centre`.
			glm::vec2 low{0.0F};
			glm::vec2 high{0.0F};
			uint32_t  count = 0;
			/// Where its members start in members().
			uint32_t firstMember = 0;
		};

		/// Starts a frame's binning, for badges `diameterMeters` across on the ground in cells `cellSize` wide, which
		/// must be at least that.
		void begin(world::CellSize cellSize, float diameterMeters);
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
			world::WorldCell  cell;
			uint32_t		  group = 0;
			uint32_t		  badge = 0;
			world::WorldPoint place;
		};

		/// Each cell's badges as one cluster, or each alone when none of them overlap.
		void mergeCell(std::span<const Entry> cell);

		world::CellSize		 cellSize = *world::CellSize::fromMillimeters(1000);
		float				 diameter = 0.0F;
		std::vector<Entry>	 entries;
		std::vector<Cluster> merged;
		std::vector<uint32_t> memberBadges;
	};

} // namespace world_sim
