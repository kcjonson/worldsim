// The depth strip cutter on plan shapes alone (walls-with-height 8.1): a wall graph's footprint as loops of one shape.
// A placed item's strips, cut by the same cutter around its parts, are in ItemView.test.cpp.

#include "assets/DepthStrips.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <vector>

using namespace assets;

namespace {

	using Ring = std::vector<glm::vec2>;

	// The shipped strip keys and outline widths.
	ViewConfig stripConfig() {
		ViewConfig config;
		config.depthStripWidthMeters = 0.25F;
		config.depthStripRiseMeters = 0.1F;
		config.depthStripMergeMeters = 0.02F;
		config.outlineWidthMeters = 0.03F;
		config.outlineTopWidthMeters = 0.025F;
		return config;
	}

	Ring box(float minX, float minY, float maxX, float maxY) {
		return {{minX, minY}, {maxX, minY}, {maxX, maxY}, {minX, maxY}};
	}

	Ring reversed(Ring ring) {
		std::reverse(ring.begin(), ring.end());
		return ring;
	}

	// The strips whose interval of the band at the point's x holds the point.
	std::vector<uint32_t> stripsAt(const StripCut& cut, glm::vec2 point) {
		std::vector<uint32_t> found;
		for (const StripBand& band : cut.bands) {
			if (point.x < band.minX || point.x >= band.maxX) {
				continue;
			}
			for (const StripInterval& interval : band.intervals) {
				if (point.y >= interval.north.yAt(point.x) && point.y <= interval.south.yAt(point.x)) {
					found.push_back(interval.strip);
				}
			}
		}
		return found;
	}

	// Points a twentieth of a metre apart over a box, none on a vertex's x or y of the shapes below. Each point the
	// shape holds is in one interval, whose strip's bands hold it; each other point is in none. Returns the points held.
	template <typename Holds>
	size_t expectEachPointInOneStrip(const StripCut& cut, glm::vec2 boxMin, glm::vec2 boxMax, Holds holds) {
		size_t held = 0;
		for (int column = 0; boxMin.x + 0.0137F + 0.05F * static_cast<float>(column) < boxMax.x; ++column) {
			for (int row = 0; boxMin.y + 0.0171F + 0.05F * static_cast<float>(row) < boxMax.y; ++row) {
				const glm::vec2				point{boxMin.x + 0.0137F + 0.05F * static_cast<float>(column), boxMin.y + 0.0171F + 0.05F * static_cast<float>(row)};
				const std::vector<uint32_t> found = stripsAt(cut, point);
				if (!holds(point)) {
					EXPECT_TRUE(found.empty()) << point.x << "," << point.y;
					continue;
				}
				++held;
				EXPECT_EQ(found.size(), 1U) << point.x << "," << point.y;
				if (found.size() == 1) {
					EXPECT_LT(found.front(), cut.strips.size());
					if (found.front() < cut.strips.size()) {
						EXPECT_GE(point.x, cut.strips[found.front()].bandMinX);
						EXPECT_LE(point.x, cut.strips[found.front()].bandMaxX);
					}
				}
			}
		}
		return held;
	}

	std::vector<float> anchorsOf(const StripCut& cut) {
		std::vector<float> anchors;
		for (const DepthStrip& strip : cut.strips) {
			anchors.push_back(strip.anchorLocalY);
		}
		return anchors;
	}

	// A room: a ring of wall around a hole. The north wall is one strip, sorted by its own southern edge; the west
	// wall, the south wall, and the east wall are a strip each at the room's southern edge, left to right.
	TEST(DepthStrips, ARoomIsAStripAWallAndEachPointOfItsWallsIsInOne) {
		const std::vector<Ring> room{box(0.0F, 0.0F, 4.0F, 3.0F), reversed(box(0.2F, 0.2F, 3.8F, 2.8F))};
		for (const std::vector<Ring>& loops : {room, std::vector<Ring>{reversed(room[0]), reversed(room[1])}}) {
			const StripCut cut = cutDepthStrips(loops, stripConfig());
			ASSERT_EQ(cut.strips.size(), 4U);
			EXPECT_EQ(anchorsOf(cut), (std::vector<float>{0.2F, 3.0F, 3.0F, 3.0F}));
			EXPECT_FLOAT_EQ(cut.strips[0].backLocalY, 0.0F) << "the north wall's northern edge";
			EXPECT_FLOAT_EQ(cut.strips[1].backLocalY, 0.0F) << "the west wall runs the room's depth";
			EXPECT_FLOAT_EQ(cut.strips[2].backLocalY, 2.8F) << "the south wall's";
			EXPECT_TRUE(std::isinf(cut.strips[1].bandMinX)) << "the west wall first of the three";
			EXPECT_FLOAT_EQ(cut.strips[2].bandMinX, 0.2F);
			EXPECT_FLOAT_EQ(cut.strips[2].bandMaxX, 3.8F);
			EXPECT_TRUE(std::isinf(cut.strips[3].bandMaxX));
			const size_t held = expectEachPointInOneStrip(cut, {-0.5F, -0.5F}, {4.5F, 3.5F}, [](glm::vec2 point) {
				const bool inRing = point.x > 0.0F && point.x < 4.0F && point.y > 0.0F && point.y < 3.0F;
				const bool inHole = point.x > 0.2F && point.x < 3.8F && point.y > 0.2F && point.y < 2.8F;
				return inRing && !inHole;
			});
			EXPECT_GT(held, 1000U);
		}
	}

	// A concave footprint is a strip an interval: a U open to the south is its bar and its two legs, each leg sorted by
	// its own foot; open to the north its southern edge is one line, and it is one strip.
	TEST(DepthStrips, AConcaveFootprintIsAStripAnInterval) {
		const Ring		openSouth{{0.0F, 0.0F}, {3.0F, 0.0F}, {3.0F, 2.0F}, {2.5F, 2.0F}, {2.5F, 0.5F}, {0.5F, 0.5F}, {0.5F, 2.0F}, {0.0F, 2.0F}};
		const StripCut southward = cutDepthStrips(std::vector<Ring>{openSouth}, stripConfig());
		ASSERT_EQ(southward.strips.size(), 3U);
		EXPECT_EQ(anchorsOf(southward), (std::vector<float>{0.5F, 2.0F, 2.0F}));
		EXPECT_FLOAT_EQ(southward.strips[0].bandMinX, 0.5F);
		EXPECT_FLOAT_EQ(southward.strips[0].bandMaxX, 2.5F);
		EXPECT_TRUE(std::isinf(southward.strips[1].bandMinX)) << "the west leg before the east";
		const size_t held = expectEachPointInOneStrip(southward, {-0.5F, -0.5F}, {3.5F, 2.5F}, [](glm::vec2 point) {
			const bool inBox = point.x > 0.0F && point.x < 3.0F && point.y > 0.0F && point.y < 2.0F;
			const bool inNotch = point.x > 0.5F && point.x < 2.5F && point.y > 0.5F;
			return inBox && !inNotch;
		});
		EXPECT_GT(held, 500U);

		const Ring		openNorth{{0.0F, 0.0F}, {0.5F, 0.0F}, {0.5F, 1.5F}, {2.5F, 1.5F}, {2.5F, 0.0F}, {3.0F, 0.0F}, {3.0F, 2.0F}, {0.0F, 2.0F}};
		const StripCut northward = cutDepthStrips(std::vector<Ring>{openNorth}, stripConfig());
		ASSERT_EQ(northward.strips.size(), 1U);
		EXPECT_FLOAT_EQ(northward.strips.front().anchorLocalY, 2.0F);
		EXPECT_FLOAT_EQ(northward.strips.front().minY, 0.0F);
	}

	// A vertical edge crosses no band: it stands on the boundary between two, the interval a different depth either
	// side of it. A step up the northern edge at x 1 leaves the southern edge one line, so the two sides are one strip.
	TEST(DepthStrips, AVerticalEdgeStandsOnABandBoundary) {
		const Ring		stepped{{0.0F, 0.0F}, {1.0F, 0.0F}, {1.0F, 0.5F}, {2.0F, 0.5F}, {2.0F, 1.0F}, {0.0F, 1.0F}};
		const StripCut cut = cutDepthStrips(std::vector<Ring>{stepped}, stripConfig());
		ASSERT_EQ(cut.strips.size(), 1U);
		ASSERT_EQ(cut.bands.size(), 8U);
		EXPECT_FLOAT_EQ(cut.bands[3].maxX, 1.0F);
		EXPECT_FLOAT_EQ(cut.bands[4].minX, 1.0F);
		for (size_t band = 0; band < cut.bands.size(); ++band) {
			ASSERT_EQ(cut.bands[band].intervals.size(), 1U) << band;
			const StripInterval& interval = cut.bands[band].intervals.front();
			for (const float x : {cut.bands[band].minX, cut.bands[band].maxX}) {
				EXPECT_FLOAT_EQ(interval.north.yAt(x), band < 4 ? 0.0F : 0.5F) << band;
				EXPECT_FLOAT_EQ(interval.south.yAt(x), 1.0F) << band;
			}
		}
		EXPECT_FLOAT_EQ(cut.strips.front().minY, 0.0F);
	}

	// A spike, a loop running out along a line and back along it, has nothing between its two sides: its bands hold no
	// interval and it adds no strip. A slit, the same into the shape, leaves the shape whole either side of it. Either
	// winding, which swaps which side the cutter meets first, and with no outline too: an outline's width joins two
	// intervals that touch, and the slit's two sides are no interval's edge before any joining.
	TEST(DepthStrips, ASpikeOrASlitOfNoThicknessAddsNoStrip) {
		const Ring spiked{{0.0F, 0.0F}, {1.0F, 0.0F}, {1.0F, 0.5F}, {1.5F, 0.6F}, {1.0F, 0.5F}, {1.0F, 1.0F}, {0.0F, 1.0F}};
		const Ring slit{{0.0F, 0.0F}, {2.0F, 0.0F}, {2.0F, 0.5F}, {1.0F, 0.4F}, {2.0F, 0.5F}, {2.0F, 1.0F}, {0.0F, 1.0F}};
		for (const Ring& ring : {spiked, reversed(spiked)}) {
			const StripCut cut = cutDepthStrips(std::vector<Ring>{ring}, stripConfig());
			EXPECT_EQ(cut.strips.size(), 1U);
			for (const StripBand& band : cut.bands) {
				EXPECT_EQ(band.intervals.size(), band.maxX <= 1.0F ? 1U : 0U) << band.minX;
			}
		}
		ViewConfig noOutline = stripConfig();
		noOutline.outlineWidthMeters = 0.0F;
		noOutline.outlineTopWidthMeters = 0.0F;
		for (const ViewConfig& config : {stripConfig(), noOutline}) {
			for (const Ring& ring : {slit, reversed(slit)}) {
				const StripCut cut = cutDepthStrips(std::vector<Ring>{ring}, config);
				EXPECT_EQ(cut.strips.size(), 1U);
				for (const StripBand& band : cut.bands) {
					ASSERT_EQ(band.intervals.size(), 1U) << band.minX;
					EXPECT_FLOAT_EQ(band.intervals.front().north.yAt(band.minX), 0.0F) << band.minX;
					EXPECT_FLOAT_EQ(band.intervals.front().south.yAt(band.minX), 1.0F) << band.minX;
				}
			}
		}
	}

	// Two loops that meet at one vertex, a pinch, share no more than that point of the boundary between their bands, so
	// they are two strips, though their southern edges are within the merge distance. The cut is made in metres from
	// the graph's origin, and a graph can reach a long way from it: the same holds there, where a float steps by more
	// than any fixed small overlap.
	TEST(DepthStrips, APinchKeepsItsTwoSidesApartFarFromThePivot) {
		for (const double away : {0.0, 100.0, 1000.0, 4000.0}) {
			const auto at = [away](double x, double y) {
				return glm::vec2{static_cast<float>(away + 0.337 + x), static_cast<float>(away * 0.7 + 0.113 + y)};
			};
			const Ring		west{at(0.0, 0.0), at(1.0, 0.0), at(1.0, 1.0), at(0.0, 0.99)};
			const Ring		east{at(1.0, 1.0), at(2.0, 1.005), at(2.0, 1.01), at(1.0, 1.01)};
			const StripCut cut = cutDepthStrips(std::vector<Ring>{west, east}, stripConfig());
			ASSERT_EQ(cut.strips.size(), 2U) << away << " m from the pivot";
			EXPECT_LT(cut.strips[0].maxX, cut.strips[1].minX + 0.05F) << away;
			// The same two with a millimetre of shared boundary are one strip, out to where a millimetre is within the
			// rounding the cutter allows for.
			const Ring		lapped{at(1.0, 0.999), at(2.0, 1.005), at(2.0, 1.01), at(1.0, 1.01)};
			const StripCut joined = cutDepthStrips(std::vector<Ring>{west, lapped}, stripConfig());
			if (away <= 100.0) {
				EXPECT_EQ(joined.strips.size(), 1U) << away << " m from the pivot";
			}
		}
	}

	// WOR-1727: a wall 9 m long and 5 mm off north to south is cut in two where its side leans, not in ninety, one for each
	// 0.1 m the side rises there. A placed item's cut follows the rise alone.
	TEST(DepthStrips, AWallsLeaningSideIsCutNoFinerThanTwoMillimetres) {
		const Ring	   leaning{{0.0F, 0.0F}, {0.2F, 0.0F}, {0.205F, 9.0F}, {0.005F, 9.0F}};
		const StripCut wall = cutDepthStrips(std::vector<Ring>{leaning}, stripConfig());
		ASSERT_EQ(wall.bands.size(), 4U);
		EXPECT_NEAR(wall.bands[0].maxX, 0.0025F, 1e-6F);
		EXPECT_EQ(wall.strips.size(), 3U);
		const std::vector<StripOccupant> standing{{.ring = leaning, .liftMeters = 0.5F, .id = 0}};
		EXPECT_EQ(cutDepthStrips(std::vector<Ring>{leaning}, standing, stripConfig().outlineHalfWidthMeters(), stripConfig()).bands.size(), 92U);
	}

	// A coordinate that is not a finite number is nowhere on the plan: a collider with one, or an occupant with one,
	// has no cut, and the cutter ends. The parts loader refuses such a number before it is a footprint (rule 13), and
	// a wall's footprint is whole millimetres; the cutter does not count on either.
	TEST(DepthStrips, ACoordinateThatIsNotFiniteHasNoCut) {
		static constexpr float kNotANumber = std::numeric_limits<float>::quiet_NaN();
		static constexpr float kInfinite = std::numeric_limits<float>::infinity();
		const auto			   expectNoCut = [](const StripCut& cut) {
			EXPECT_TRUE(cut.bands.empty());
			EXPECT_TRUE(cut.strips.empty());
		};
		for (const float bad : {kNotANumber, kInfinite, -kInfinite}) {
			SCOPED_TRACE(bad);
			const Ring badY{{0.0F, bad}, {1.0F, 0.0F}, {1.0F, 1.0F}, {0.0F, 1.0F}};
			const Ring badX{{0.0F, 0.0F}, {bad, 0.0F}, {1.0F, 1.0F}, {0.0F, 1.0F}};
			for (const Ring& ring : {badY, badX}) {
				expectNoCut(cutDepthStrips(std::vector<Ring>{box(2.0F, 0.0F, 3.0F, 1.0F), ring}, stripConfig()));
				const std::vector<StripOccupant> standing{{.ring = box(0.2F, 0.2F, 0.8F, 0.8F), .liftMeters = 0.5F, .id = 0}};
				expectNoCut(cutDepthStrips(std::vector<Ring>{ring}, standing, stripConfig().outlineHalfWidthMeters(), stripConfig()));
				const std::vector<StripOccupant> broken{{.ring = ring, .liftMeters = 0.5F, .id = 0}};
				expectNoCut(cutDepthStrips(std::vector<Ring>{box(0.0F, 0.0F, 1.0F, 1.0F)}, broken, stripConfig().outlineHalfWidthMeters(), stripConfig()));
			}
		}
	}

} // namespace
