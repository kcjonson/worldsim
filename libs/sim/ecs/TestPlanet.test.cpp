// Installs the planet for the tests whose files don't name it.
#include "TestPlanet.test.h"

#include <gtest/gtest.h>

TEST(TestPlanetTest, IsInstalled) {
	EXPECT_TRUE(world::WorldGrid::hasActive());
}
