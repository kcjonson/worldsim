#include "RelativePlaceText.h"

#include <gtest/gtest.h>

namespace world_sim {

	TEST(RelativePlaceText, WholeMetresAndACompassPoint) {
		EXPECT_EQ(relativePlaceText({12.0F, -4.0F}), "13 m E");
		EXPECT_EQ(relativePlaceText({10.0F, -8.0F}), "13 m NE");
		EXPECT_EQ(relativePlaceText({0.0F, -7.5F}), "8 m N");
		EXPECT_EQ(relativePlaceText({-6.0F, -6.0F}), "8 m NW");
		EXPECT_EQ(relativePlaceText({-3.6F, -0.4F}), "4 m W");
		EXPECT_EQ(relativePlaceText({-3.6F, 0.4F}), "4 m W");
		EXPECT_EQ(relativePlaceText({-30.0F, 40.0F}), "50 m SW");
		EXPECT_EQ(relativePlaceText({0.1F, 3.0F}), "3 m S");
		EXPECT_EQ(relativePlaceText({1000.0F, 1000.0F}), "1414 m SE");
		EXPECT_EQ(relativePlaceText({0.3F, -0.3F}), "0 m") << "where he stands: no way to go";
	}

} // namespace world_sim
