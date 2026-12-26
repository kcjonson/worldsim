#include "world/coordinates/CornerBox.h"

#include "world/coordinates/Frame.h"
#include "world/coordinates/WorldPointTestSupport.h"

#include <gtest/gtest.h>

#include <array>

using namespace world;

// The box round a rectangle laid in a frame that stands beside it holds its four corners and is hardly wider than it,
// everywhere on the planet: 51 km from a pole the two are turned by a tenth of a degree and more.
TEST(CornerBoxTest, HoldsEveryCornerOfARectangleLaidInAnotherFrame) {
	const WorldGrid::Scope grid{test::earth()};
	for (std::size_t index = 0; index + 1 < test::kTestPlaces.size(); ++index) {
		const test::TestPlace& place = test::kTestPlaces[index];
		for (const double beside : {-200.0, 0.0, 200.0}) {
			SCOPED_TRACE(std::string(place.name) + ", its frame " + std::to_string(beside) + " m aside");
			const Frame		frame = Frame::at(test::pointAt(place));
			const PointRing ring{
				frame.point(glm::dvec2(beside, -40.0)),
				frame.point(glm::dvec2(beside + 150.0, -40.0)),
				frame.point(glm::dvec2(beside + 150.0, 60.0)),
				frame.point(glm::dvec2(beside, 60.0)),
			};
			const CornerBox box = boxRound(ring);
			const Frame		own = Frame::at(box.low);
			for (const WorldPoint& corner : ring) {
				const glm::dvec2 meters = own.metersExact(corner);
				EXPECT_GE(meters.x, 0.0);
				EXPECT_GE(meters.y, 0.0);
				EXPECT_LE(meters.x, box.size.x);
				EXPECT_LE(meters.y, box.size.y);
			}
			EXPECT_LT(box.size.x, 152.0);
			EXPECT_LT(box.size.y, 102.0);
		}
	}
}
