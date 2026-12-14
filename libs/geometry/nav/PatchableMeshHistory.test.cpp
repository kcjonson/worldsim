#include "nav/PatchableMeshHistory.test.h"

#include <gtest/gtest.h>

#include <array>
#include <cstdint>
#include <string>

using geometry::nav::testdata::runHistory;
using geometry::nav::testdata::StateHash;

// The whole mesh state after every patch of generated histories (limits, beams, rectangles,
// rings of 17 to 70 corners, sight-sized pieces, obstacles, water, removals and moves),
// hashed and pinned. The hashes were taken from the patch's implementation before its setup
// read rings through edge boxes and kept boundary intervals in the registry, so a change that
// must leave the mesh as it was can show it does: same vertices, triangles, ids, covers,
// sources, labels, widths and epochs. Re-pinned when the hash took in the all-walls width's
// fields (its blocker, door bit, and the wall at each apex); without them it matched the old pins.
TEST(PatchableMeshHistory, PinnedStatesOverGeneratedHistories) {
	constexpr int							kPatches = 12;
	constexpr std::array<std::uint64_t, 16> kPinned	 = {
		 3762957163055273321ULL,  365432637766182107ULL,   11853132865966768549ULL, 12416190285259695013ULL,
		 9396011528290161495ULL,  5068142334162191954ULL,  15438738644683650391ULL, 1557977529748182056ULL,
		 17466964188638419135ULL, 6112426428038836171ULL,  15056355323869802404ULL, 6019079566774640460ULL,
		 2516608286673411777ULL,  11335257246440301160ULL, 13697722922930791733ULL, 14298226325332157092ULL};
	for (std::uint32_t seed = 1; seed <= kPinned.size(); ++seed) {
		StateHash history;
		int		  patch = 0;
		runHistory(seed, kPatches, [&](std::uint64_t state, const std::string& valid, const geometry::nav::PatchableMesh&, const std::vector<geometry::nav::RingId>&) {
			EXPECT_EQ(valid, "") << "seed " << seed << " patch " << patch;
			history.add(static_cast<std::int64_t>(state));
			++patch;
		});
		EXPECT_EQ(history.value, kPinned[seed - 1]) << "seed " << seed;
	}
}
