#include "world/rendering/Floorboards.h"

#include <assets/ConstructionRegistry.h>
#include <boolean/RingBoolean.h>
#include <construction/ConstructionWorld.h>
#include <construction/FloorShape.h>
#include <core/Vec2i64.h>
#include <polygon/Polygon.h>
#include <predicates/Predicates.h>

#include <gtest/gtest.h>

#include <glm/geometric.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <map>
#include <numbers>
#include <set>
#include <vector>

namespace {

	using construction::FloorMember;
	using geometry::Ring;
	using geometry::Vec2i64;
	using worldview::FloorJoint;

	// Wood's boards: 0.25 m rows of 1.8 m boards, each row's end joints 0.4 of a board on from the row before, give or
	// take 0.1.
	assets::FloorboardsLook woodBoards() {
		assets::FloorboardsLook look;
		look.boardWidthMeters = 0.25F;
		look.boardLengthMeters = 1.8F;
		look.jointWidthMeters = 0.01F;
		look.rowStaggerFraction = 0.4F;
		look.rowJitterFraction = 0.1F;
		look.boardWidthMm = 250;
		look.boardLengthMm = 1800;
		return look;
	}

	constexpr std::uint32_t kSeed = 1001;

	// A joint's width at 24 px a metre: one pixel, which is the feather there too.
	constexpr double kJointMeters = 1.0 / 24.0;

	constexpr construction::FloorDirectionRule kRule{.toleranceMm = 250, .minimumRunMm = 1800};

	Ring box(std::int64_t x0, std::int64_t y0, std::int64_t x1, std::int64_t y1) {
		return {{x0, y0}, {x1, y0}, {x1, y1}, {x0, y1}};
	}

	Ring turned(const Ring& ring, double degrees) {
		const double radians = degrees * std::numbers::pi / 180.0;
		Ring		 out;
		for (const Vec2i64& point : ring) {
			const auto x = static_cast<double>(point.x);
			const auto y = static_cast<double>(point.y);
			out.push_back({std::llround(x * std::cos(radians) - y * std::sin(radians)), std::llround(x * std::sin(radians) + y * std::cos(radians))});
		}
		return out;
	}

	FloorMember memberOf(const Ring& ring) {
		return {.id = 1, .ring = ring, .material = "Wood", .floorDirection = construction::floorDirectionOf(ring, kRule)};
	}

	std::vector<FloorJoint> jointsOf(const FloorMember& member) {
		return worldview::floorboardJoints(member, woodBoards(), kSeed, kJointMeters, kJointMeters);
	}

	// Inside the ring, or on its outline to within the millimetre a clipped corner is rounded by.
	bool inside(const Vec2i64& point, const Ring& ring) {
		return geometry::pointInPolygon(point, ring) != geometry::PointInPolygon::Outside || geometry::vertexTouchesRing(point, ring, 2);
	}

	Vec2i64 rounded(glm::dvec2 point) {
		return {std::llround(point.x), std::llround(point.y)};
	}

	// A joint's stretches, each as its two ends to the millimetre in order, so two joints compare whichever end a
	// stretch starts at.
	std::set<std::vector<std::pair<std::int64_t, std::int64_t>>> endsOf(const FloorJoint& joint) {
		std::set<std::vector<std::pair<std::int64_t, std::int64_t>>> stretches;
		for (const std::array<glm::dvec2, 2>& span : joint.spans) {
			std::vector<std::pair<std::int64_t, std::int64_t>> ends;
			for (const glm::dvec2 point : span) {
				ends.emplace_back(rounded(point).x, rounded(point).y);
			}
			std::sort(ends.begin(), ends.end());
			stretches.insert(std::move(ends));
		}
		return stretches;
	}

	TEST(Floorboards, JointsTileTheRows) {
		// 9 by 7 m with a corner at the frame's zero: the row lines at y 0 and y 7 lie on its edges, where the outline
		// draws, so 27 of the 29 are joints. Moved 0.1 m south, the line at y 7 is inside it.
		const Ring					  ring = box(0, 0, 9000, 7000);
		const std::vector<FloorJoint> joints = jointsOf(memberOf(ring));
		const auto					  rowJoints = [](const std::vector<FloorJoint>& all) {
			   return std::count_if(all.begin(), all.end(), [](const FloorJoint& joint) { return !joint.endJoint; });
		};
		EXPECT_EQ(rowJoints(joints), 27);
		EXPECT_EQ(rowJoints(jointsOf(memberOf(box(0, 100, 9000, 7100)))), 28);
		EXPECT_GT(joints.size(), 27U + 28U * 4U) << "each of the 28 rows has an end joint every 1.8 m";

		// Square to the screen every joint is one stretch inside the ring: a row joint the floor's width along its
		// row line, an end joint from one row line to the next, a board's length from the next in its row.
		std::map<std::int64_t, std::vector<double>> endJoints;
		std::int64_t								lastRow = joints.front().row;
		for (const FloorJoint& joint : joints) {
			EXPECT_GE(joint.row, lastRow) << "rows ascend";
			lastRow = joint.row;
			ASSERT_EQ(joint.spans.size(), 1U);
			const glm::dvec2 from = joint.spans[0][0];
			const glm::dvec2 to = joint.spans[0][1];
			EXPECT_TRUE(inside(rounded(from), ring));
			EXPECT_TRUE(inside(rounded(to), ring));
			if (joint.endJoint) {
				EXPECT_DOUBLE_EQ(from.x, to.x);
				EXPECT_DOUBLE_EQ(std::min(from.y, to.y), static_cast<double>(joint.row) * 250.0);
				EXPECT_DOUBLE_EQ(std::abs(to.y - from.y), 250.0);
				endJoints[joint.row].push_back(from.x);
			} else {
				EXPECT_DOUBLE_EQ(from.y, static_cast<double>(joint.row) * 250.0);
				EXPECT_DOUBLE_EQ(to.y, from.y);
				EXPECT_DOUBLE_EQ(std::abs(to.x - from.x), 9000.0);
			}
		}
		EXPECT_EQ(endJoints.size(), 28U);
		for (const auto& [row, along] : endJoints) {
			for (std::size_t index = 1; index < along.size(); ++index) {
				EXPECT_NEAR(along[index] - along[index - 1], 1800.0, 1e-6) << row;
			}
		}
	}

	TEST(Floorboards, JointsStayBesideANeighbourAndAfterAMerge) {
		const Ring					  ring = box(0, 0, 9000, 7000);
		const std::vector<FloorJoint> alone = jointsOf(memberOf(ring));

		// Beside a snapped neighbour its ring holds the neighbour's corners, and nothing moves.
		FloorMember beside = memberOf(ring);
		beside.ring = {{0, 0}, {9000, 0}, {9000, 2000}, {9000, 5000}, {9000, 7000}, {0, 7000}};
		const std::vector<FloorJoint> snapped = jointsOf(beside);
		ASSERT_EQ(snapped.size(), alone.size());
		for (std::size_t index = 0; index < alone.size(); ++index) {
			EXPECT_EQ(endsOf(snapped[index]), endsOf(alone[index])) << index;
		}

		// Merged with an extension to the south it keeps its direction, and every joint it had is where it was.
		FloorMember merged = memberOf(ring);
		merged.ring = {{0, 0}, {9000, 0}, {9000, 7000}, {4000, 7000}, {4000, 13000}, {0, 13000}};
		std::set<std::set<std::vector<std::pair<std::int64_t, std::int64_t>>>> after;
		for (const FloorJoint& joint : jointsOf(merged)) {
			after.insert(endsOf(joint));
		}
		for (std::size_t index = 0; index < alone.size(); ++index) {
			EXPECT_TRUE(after.contains(endsOf(alone[index]))) << index;
		}
	}

	TEST(Floorboards, StaggerKeepsJointsApart) {
		const assets::FloorboardsLook look = woodBoards();
		for (std::int64_t row = -500; row < 500; ++row) {
			const double first = worldview::floorboardRowOffsetMm(look, kSeed, row);
			const double second = worldview::floorboardRowOffsetMm(look, kSeed, row + 1);
			ASSERT_GE(first, 0.0);
			ASSERT_LT(first, 1800.0);
			const double apart = std::abs(second - first);
			ASSERT_GE(std::min(apart, 1800.0 - apart), 540.0) << row;
		}
	}

	// A notch whose edge runs a millimetre off a row's joint: the joint is left out for the notch's 2 m, where the
	// outline draws, and runs on either side of it.
	TEST(Floorboards, JointLeftOutAlongAnEdgeOnly) {
		const Ring					  notched{{0, 0}, {6000, 0}, {6000, 3000}, {4000, 3000}, {4000, 1501}, {2000, 1501}, {2000, 3000}, {0, 3000}};
		const std::vector<FloorJoint> joints = jointsOf(memberOf(notched));
		const auto					  rowAt = [&](std::int64_t y) -> const FloorJoint* {
			   for (const FloorJoint& joint : joints) {
				   if (!joint.endJoint && !joint.spans.empty() && rounded(joint.spans.front()[0]).y == y) {
					   return &joint;
				   }
			   }
			   return nullptr;
		};
		const FloorJoint* beside = rowAt(1500);
		ASSERT_NE(beside, nullptr);
		EXPECT_EQ(endsOf(*beside), (std::set<std::vector<std::pair<std::int64_t, std::int64_t>>>{{{0, 1500}, {2000, 1500}}, {{4000, 1500}, {6000, 1500}}}));
		const FloorJoint* above = rowAt(1250);
		ASSERT_NE(above, nullptr);
		EXPECT_EQ(endsOf(*above), (std::set<std::vector<std::pair<std::int64_t, std::int64_t>>>{{{0, 1250}, {6000, 1250}}}));
	}

	// Boards far too small for the floor: past kMaxFloorJoints the member has no joints, and is its flat colour.
	TEST(Floorboards, TooManyJointsAreNone) {
		assets::FloorboardsLook tiny = woodBoards();
		tiny.boardWidthMeters = 0.02F;
		tiny.boardLengthMeters = 0.05F;
		tiny.boardWidthMm = 20;
		tiny.boardLengthMm = 50;
		const FloorMember small = memberOf(box(0, 0, 3000, 2000));
		const FloorMember large = memberOf(box(0, 0, 9000, 7000));
		const std::size_t fits = worldview::floorboardJoints(small, tiny, kSeed, 0.002, 0.002).size();
		EXPECT_GT(fits, 5000U);
		EXPECT_LE(fits, worldview::kMaxFloorJoints);
		EXPECT_TRUE(worldview::floorboardJoints(large, tiny, kSeed, 0.002, 0.002).empty());
		// The largest foundation the game takes, in Wood's boards, is well inside it.
		const std::size_t widest = jointsOf(memberOf(box(0, 0, 50000, 50000))).size();
		EXPECT_GT(widest, 5000U);
		EXPECT_LT(widest, worldview::kMaxFloorJoints / 2);
	}

	TEST(Floorboards, ConcaveRingClips) {
		const Ring corner{{0, 0}, {6000, 0}, {6000, 2000}, {2000, 2000}, {2000, 6000}, {0, 6000}};
		for (const double degrees : {0.0, 37.0}) {
			const Ring					  ring = turned(corner, degrees);
			const std::vector<FloorJoint> joints = jointsOf(memberOf(ring));
			EXPECT_GT(joints.size(), 30U) << degrees;
			double length = 0.0;
			for (const FloorJoint& joint : joints) {
				for (const std::array<glm::dvec2, 2>& span : joint.spans) {
					for (const glm::dvec2 point : span) {
						EXPECT_TRUE(inside(rounded(point), ring)) << degrees << ": " << point.x << "," << point.y;
					}
					const glm::dvec2 middle = (span[0] + span[1]) * 0.5;
					EXPECT_TRUE(inside(rounded(middle), ring)) << degrees << ": " << middle.x << "," << middle.y;
					length += glm::distance(span[0], span[1]) * 0.001;
				}
			}
			// The rows' joints alone run a metre for each 0.25 m² of the floor's 20 m².
			EXPECT_GT(length, 20.0 / 0.25 * 0.9) << degrees;
		}
	}

	// The boards and their joints stop at a hole's edge, square to the rows and not.
	TEST(Floorboards, StopAtAHole) {
		for (const double degrees : {0.0, 37.0}) {
			FloorMember member = memberOf(turned(box(0, 0, 9000, 7000), degrees));
			member.holes = {turned({{3000, 2000}, {3000, 5000}, {6000, 5000}, {6000, 2000}}, degrees)};
			const geometry::RegionRings floor{member.ring, member.holes};
			double						length = 0.0;
			for (const FloorJoint& joint : jointsOf(member)) {
				for (const std::array<glm::dvec2, 2>& span : joint.spans) {
					for (const double along : {0.0, 0.25, 0.5, 0.75, 1.0}) {
						const Vec2i64 point = rounded(glm::mix(span[0], span[1], along));
						EXPECT_TRUE(
							geometry::pointInRegion(point, floor) != geometry::PointInPolygon::Outside ||
							geometry::vertexTouchesRegion(point, floor, 2)
						) << degrees
						  << ": " << point.x << "," << point.y;
					}
					length += glm::distance(span[0], span[1]) * 0.001;
				}
			}
			EXPECT_GT(length, 54.0 / 0.25 * 0.9) << degrees << ": a metre of row joint for each 0.25 m² of its 54";
		}
	}

	TEST(Floorboards, DirectionsMeetAtTheSeam) {
		// Boards east to west beside boards north to south: each one's joints stop at the seam along x 8 m.
		const FloorMember wide = memberOf(box(0, 0, 8000, 6000));
		const FloorMember tall = memberOf(box(8000, 0, 11000, 6000));
		ASSERT_EQ(wide.floorDirection.y, 0);
		ASSERT_EQ(tall.floorDirection.x, 0);
		double wideMost = 0.0;
		for (const FloorJoint& joint : jointsOf(wide)) {
			for (const std::array<glm::dvec2, 2>& span : joint.spans) {
				wideMost = std::max({wideMost, span[0].x, span[1].x});
			}
		}
		EXPECT_DOUBLE_EQ(wideMost, 8000.0) << "the rows run to the seam and no further";
		double		 tallLeast = 11000.0;
		std::int64_t rows = 0;
		for (const FloorJoint& joint : jointsOf(tall)) {
			rows += joint.endJoint ? 0 : 1;
			for (const std::array<glm::dvec2, 2>& span : joint.spans) {
				tallLeast = std::min({tallLeast, span[0].x, span[1].x});
			}
		}
		EXPECT_GE(tallLeast, 8000.0);
		EXPECT_EQ(rows, 11) << "the row lines at x 8 and x 11 lie on its edges";
	}

} // namespace
