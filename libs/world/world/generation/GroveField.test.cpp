// The canopy weight against the trees: the forest floor lies only where placement keeps a stand's
// density, never in a glade, and fades into a glade over a few meters, not the grove band's tens.

#include "world/generation/GroveField.h"

#include "world/coordinates/Nanometers.h"
#include "world/coordinates/WorldGrid.h"
#include "world/coordinates/WorldPointTestSupport.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <cstdint>
#include <vector>

namespace world::grove {

	namespace {
		constexpr uint64_t kSeed = 0x0DDBA11C0FFEEULL;

		std::int64_t nanometersOf(int32_t meters) {
			return std::int64_t{meters} * nanometers::kPerMeter;
		}
	}

	TEST(GroveFieldTest, CanopyWeightFollowsTheTrees) {
		const SheetGroveField field(test::earthSheet(), kSeed);
		size_t				  floor = 0;
		size_t samples = 0;
		for (int32_t y = -1000; y < 1000; y += 3) {
			for (int32_t x = -1000; x < 1000; x += 3) {
				const std::int64_t fx = nanometersOf(x);
				const std::int64_t fy = nanometersOf(y);
				const float		   w = field.canopyWeight(fx, fy, 1.0F);
				ASSERT_EQ(field.canopyWeight(fx, fy, 0.0F), 0.0F);
				ASSERT_GE(w, 0.0F);
				ASSERT_LE(w, 1.0F);
				const float grove = field.groveValue(fx, fy);
				const float spawn = field.spawnScale(grove, fx, fy);
				if (grove <= kFloorEdgeLo) {
					ASSERT_EQ(w, 0.0F) << x << ", " << y;
				}
				if (w >= 0.5F) {
					EXPECT_GE(spawn, 0.3F) << x << ", " << y;
				}
				floor += w > 0.0F ? 1 : 0;
				++samples;
			}
		}
		// Most of a forest has a floor; its glades and gaps don't.
		const double share = static_cast<double>(floor) / static_cast<double>(samples);
		EXPECT_GT(share, 0.5);
		EXPECT_LT(share, 0.95);
	}

	// The fade from glade to floor: along rows, the distance from the last zero to the first sample
	// at half the stand's floor, the edge the eye reads. Its median is a few meters.
	TEST(GroveFieldTest, CanopyEdgeFadesOverAFewMeters) {
		const SheetGroveField field(test::earthSheet(), kSeed);
		std::vector<float>	  widths;
		for (int32_t y = -2000; y < 2000; y += 37) {
			float lastZero = 0.0F;
			bool  seenZero = false;
			for (int32_t x = -2000; x < 2000; x += 1) {
				const float w = field.canopyWeight(nanometersOf(x), nanometersOf(y), 1.0F);
				if (w == 0.0F) {
					lastZero = static_cast<float>(x);
					seenZero = true;
				} else if (seenZero && w >= 0.5F * kFloorLoose) {
					widths.push_back(static_cast<float>(x) - lastZero);
					seenZero = false;
				}
			}
		}
		ASSERT_GT(widths.size(), 50U);
		std::sort(widths.begin(), widths.end());
		// At this seed the quartiles are 5, 7, and 11 m: the spread is bounded too, so a fade that keeps
		// its median but smears its long tail (or snaps its short one) still fails.
		const float median = widths[widths.size() / 2];
		EXPECT_GE(median, 2.0F);
		EXPECT_LE(median, 8.0F);
		EXPECT_GE(widths[widths.size() / 4], 2.0F);
		EXPECT_LE(widths[widths.size() * 3 / 4], 16.0F);
	}

} // namespace world::grove
