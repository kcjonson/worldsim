#include "RelativePlaceText.h"

#include <world/coordinates/WorldPointTestSupport.h>

#include <gtest/gtest.h>

namespace world_sim {

	namespace {
		std::string textOf(glm::vec2 metersEastSouth) {
			return relativePlaceText(world::test::origin(), world::test::origin() + metersEastSouth);
		}
	} // namespace

	TEST(RelativePlaceText, WholeMetresAndACompassPoint) {
		EXPECT_EQ(textOf({12.0F, -4.0F}), "13 m E");
		EXPECT_EQ(textOf({10.0F, -8.0F}), "13 m NE");
		EXPECT_EQ(textOf({0.0F, -7.6F}), "8 m N");
		EXPECT_EQ(textOf({-6.0F, -6.0F}), "8 m NW");
		EXPECT_EQ(textOf({-3.6F, -0.4F}), "4 m W");
		EXPECT_EQ(textOf({-3.6F, 0.4F}), "4 m W");
		EXPECT_EQ(textOf({-30.0F, 40.0F}), "50 m SW");
		EXPECT_EQ(textOf({0.1F, 3.0F}), "3 m S");
		EXPECT_EQ(textOf({1000.0F, 1000.0F}), "1414 m SE");
		EXPECT_EQ(textOf({0.3F, -0.3F}), "0 m") << "where he stands: no way to go";
	}

} // namespace world_sim
