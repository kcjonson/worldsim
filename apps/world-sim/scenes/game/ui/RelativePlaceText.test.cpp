#include "RelativePlaceText.h"

#include <gtest/gtest.h>

namespace world_sim {

	TEST(RelativePlaceText, WholeMetresByCompassSide) {
		EXPECT_EQ(relativePlaceText({12.4F, 4.0F}), "12 m E, 4 m N");
		EXPECT_EQ(relativePlaceText({-3.6F, -0.4F}), "4 m W, 0 m N");
		EXPECT_EQ(relativePlaceText({0.0F, -7.5F}), "0 m E, 8 m S");
	}

} // namespace world_sim
