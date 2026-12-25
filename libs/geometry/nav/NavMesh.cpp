#include "NavMesh.h"

#include <atomic>
#include <cstddef>
#include <cstdint>

namespace geometry::nav {

	bool storesCorridorWidths(const NavTriangle& t, int apex, const CorridorWidths& widths) {
		const auto i	= static_cast<std::size_t>(apex);
		const bool door = (t.wallWidthBlockerIsDoor & (1U << static_cast<unsigned>(apex))) != 0;
		return t.edgePairWidthMm[i] == widths.commonKnowledge && t.edgePairWallWidthMm[i] == widths.allWalls &&
			   t.edgePairWallWidthBlocker[i] == widths.allWallsBlocker && door == widths.allWallsDoor && t.apexWallBlocker[i] == widths.apexWall;
	}

	bool storeCorridorWidths(NavTriangle& t, int apex, const CorridorWidths& widths) {
		if (storesCorridorWidths(t, apex, widths)) {
			return false;
		}
		const auto	  i	  = static_cast<std::size_t>(apex);
		const auto	  bit = static_cast<std::uint8_t>(1U << static_cast<unsigned>(apex));
		t.edgePairWidthMm[i]		  = widths.commonKnowledge;
		t.edgePairWallWidthMm[i]	  = widths.allWalls;
		t.edgePairWallWidthBlocker[i] = widths.allWallsBlocker;
		t.apexWallBlocker[i]		  = widths.apexWall;
		t.wallWidthBlockerIsDoor	  = static_cast<std::uint8_t>(widths.allWallsDoor ? (t.wallWidthBlockerIsDoor | bit) : (t.wallWidthBlockerIsDoor & ~bit));
		return true;
	}

	std::uint64_t nextMeshGeneration() {
		static std::atomic<std::uint64_t> next{1};
		return next.fetch_add(1, std::memory_order_relaxed);
	}

} // namespace geometry::nav
