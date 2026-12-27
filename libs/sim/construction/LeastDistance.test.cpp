// Shapes drawn at exactly each least limit, and 5 mm short of it, at seeded spots and turns: LeastDistance.h's rule. Each
// is drawn in the frame it is stored in and in one begun up to a kilometre away, and judged again from there.

#include "LeastDistance.h"

#include "ConstructionPoints.test.h"
#include "ConstructionValidator.h"
#include "ConstructionWorld.h"
#include "OpeningGeometry.h"
#include "RoomDetection.h"
#include "SnapEngine.h"
#include "SnapTestFixtures.h"
#include "StructureFrame.h"
#include "WallJoin.h"

#include <assets/ConstructionRegistry.h>
#include <core/Vec2d.h>
#include <core/Vec2i64.h>
#include <polygon/Polygon.h>
#include <test-support/RepoRoot.h>
#include <world/coordinates/Frame.h>

#include <gtest/gtest.h>

#include <cmath>
#include <cstdint>
#include <functional>
#include <numbers>
#include <random>
#include <string>
#include <vector>

using namespace construction;
using geometry::Ring;
using geometry::Vec2d;
using geometry::Vec2i64;

namespace {

	constexpr int	 kSpots = 200;
	constexpr double kShortMm = 5.0;
	const std::string kDoor = "Door";

	class LeastDistanceTest : public ::testing::Test {
	  protected:
		// Where one shape is drawn: `own` is the frame its building is stored in, `other` one a gesture begun elsewhere
		// would be drawn in.
		struct Spot {
			world::Frame own;
			world::Frame other;
			Vec2d		 origin;
			double		 degrees = 0.0;

			[[nodiscard]] Vec2d exact(Vec2d point) const {
				const double turn = degrees * std::numbers::pi / 180.0;
				return {origin.x + std::cos(turn) * point.x - std::sin(turn) * point.y, origin.y + std::sin(turn) * point.x + std::cos(turn) * point.y};
			}
			[[nodiscard]] Vec2i64 at(Vec2d point) const { return nearest(exact(point)); }
			// Placed by a tool working in `frame`.
			[[nodiscard]] Vec2i64 drawnIn(const world::Frame& frame, Vec2d point) const {
				const Vec2d	 spot = exact(point);
				const auto meters = frame.metersExact(own.point(glm::dvec2(spot.x, spot.y) / 1000.0));
				return nearest({meters.x * 1000.0, meters.y * 1000.0});
			}
			[[nodiscard]] Ring at(const std::vector<Vec2d>& points) const {
				Ring ring;
				for (const Vec2d point : points) {
					ring.push_back(at(point));
				}
				return ring;
			}
		};

		void SetUp() override {
			auto& registry = assets::ConstructionRegistry::Get();
			registry.clear();
			ASSERT_TRUE(registry.load((test_support::repoRoot() / "assets" / "config" / "construction").string()));
		}
		void TearDown() override { assets::ConstructionRegistry::Get().clear(); }

		static const assets::ConstraintConfig& rules() { return assets::ConstructionRegistry::Get().constraints(); }
		static const assets::ThicknessPreset&  standard() {
			 return *assets::ConstructionRegistry::Get().getThicknessPreset("Wood", "Standard");
		}
		static ConstructionValidator judge(const ConstructionWorld& store, const world::Frame& frame) {
			return ConstructionValidator(rules(), store, frame);
		}

		static Vec2i64 nearest(Vec2d point) { return {std::llround(point.x), std::llround(point.y)}; }

		static std::vector<Spot> spots() {
			std::mt19937 seeded(1665);
			const auto	 between = [&seeded](double low, double high) {
				  return low + (high - low) * static_cast<double>(seeded()) / static_cast<double>(std::mt19937::max());
			};
			const world::Frame& landing = construction::test::drawing::landingFrame();
			std::vector<Spot>	found;
			for (int index = 0; index < kSpots; ++index) {
				const glm::dvec2 place{between(-300.0, 300.0), between(-300.0, 300.0)};
				const glm::dvec2 elsewhere = place + glm::dvec2{between(-700.0, 700.0), between(-700.0, 700.0)};
				found.push_back({
					.own = world::Frame::at(landing.point(place)),
					.other = world::Frame::at(landing.point(elsewhere)),
					.origin = {between(-200000.0, 200000.0), between(-200000.0, 200000.0)},
					.degrees = between(0.0, 360.0),
				});
			}
			return found;
		}

		static Ring readIn(const world::Frame& frame, const ConstructionWorld& store, FoundationId floor) {
			return inFrame(frame, store, *store.get(floor))->outer;
		}

		// The rectangle `depthMm` deep on the outside of the edge `edge` of the counterclockwise `ring`.
		static Ring beside(const Ring& ring, std::size_t edge, double depthMm) {
			const Vec2i64 from = ring[edge];
			const Vec2i64 to = ring[(edge + 1) % ring.size()];
			const Vec2i64 off = outward(from, to, depthMm);
			return {to, from, from + off, to + off};
		}

		static Vec2i64 outward(const Vec2i64& from, const Vec2i64& to, double byMm) {
			const Vec2i64 run = to - from;
			const double  length = std::sqrt(geometry::dot(run, run).toDouble());
			return nearest({static_cast<double>(run.y) / length * byMm, -static_cast<double>(run.x) / length * byMm});
		}

		// A bump 2 m wide and 1.5 m deep out of the middle of the edge `edge` of `ring`.
		static Ring bump(const Ring& ring, std::size_t edge) {
			const Vec2i64 from = ring[edge];
			const Vec2i64 to = ring[(edge + 1) % ring.size()];
			const Vec2i64 run = to - from;
			const double  length = std::sqrt(geometry::dot(run, run).toDouble());
			const auto	  along = [&](double alongMm) {
				   return from + nearest({static_cast<double>(run.x) / length * alongMm, static_cast<double>(run.y) / length * alongMm});
			};
			const Vec2i64 off = outward(from, to, 1500.0);
			const Vec2i64 start = along(length / 2.0 - 1000.0);
			const Vec2i64 end = along(length / 2.0 + 1000.0);
			return {start, start + off, end + off, end};
		}
	};

	struct Refusals {
		int			drawn = 0;
		int			judgedAgain = 0;
		int			joined = 0;
		int			modified = 0;
		int			shortTaken = 0;
		std::string first;

		void count(int& tally, const ValidationResult& result) {
			if (!result.ok()) {
				++tally;
				if (first.empty()) {
					first = validationReason(result.code) + " " + std::to_string(result.measuredValue);
				}
			}
		}
	};

	void expectNone(const Refusals& refused, const std::string& what) {
		EXPECT_EQ(refused.drawn, 0) << what << " refused as drawn: " << refused.first;
		EXPECT_EQ(refused.judgedAgain, 0) << what << " refused read again: " << refused.first;
		EXPECT_EQ(refused.joined, 0) << what << " refused with a neighbour: " << refused.first;
		EXPECT_EQ(refused.modified, 0) << what << " refused to grow elsewhere: " << refused.first;
		EXPECT_EQ(refused.shortTaken, 0) << what << " taken 5 mm short";
	}

} // namespace

TEST_F(LeastDistanceTest, AnOutlineAtALeastDistanceIsTakenAndStaysTaken) {
	struct Outline {
		std::string								 name;
		std::function<std::vector<Vec2d>(double)> drawn; // so many millimetres short
		std::size_t								 openEdge;
	};
	const double				half = 15.0 * std::numbers::pi / 180.0;
	const std::vector<Outline> outlines{
		{"a 1 m step", [](double off) {
			 return std::vector<Vec2d>{{0, 0}, {6000, 0}, {6000, 1000 - off}, {9000, 1000 - off}, {9000, 5000}, {0, 5000}};
		 }, 5},
		{"a floor 1 m wide", [](double off) { return std::vector<Vec2d>{{0, 0}, {5000, 0}, {5000, 1000 - off}, {0, 1000 - off}}; }, 1},
		{"a 30 degree corner", [half](double off) {
			 const Vec2d along{std::cos(half) * 6000, std::sin(half) * 6000};
			 const Vec2d in{std::sin(half) * off, std::cos(half) * off};
			 return std::vector<Vec2d>{{0, 0}, {along.x + in.x, -along.y + in.y}, {along.x + in.x, along.y - in.y}};
		 }, 1},
		{"4 square metres", [](double off) { return std::vector<Vec2d>{{0, 0}, {2000 - off, 0}, {2000 - off, 2000 - off}, {0, 2000 - off}}; }, 1},
	};
	for (const Outline& outline : outlines) {
		Refusals refused;
		for (const Spot& spot : spots()) {
			ConstructionWorld store;
			const Ring		  ring = spot.at(outline.drawn(0.0));
			refused.count(refused.drawn, judge(store, spot.own).validateRing(ring, "Wood"));
			refused.shortTaken += judge(store, spot.own).validateRing(spot.at(outline.drawn(kShortMm)), "Wood").ok() ? 1 : 0;

			const CommitResult floor = store.commitFoundation(spot.own, ring, "Wood");
			ASSERT_TRUE(floor.ok());
			ASSERT_TRUE(store.setState(floor.id, FoundationState::Built));
			for (const world::Frame& frame : {spot.own, spot.other}) {
				const Ring standing = readIn(frame, store, floor.id);
				refused.count(refused.joined, judge(store, frame).validateRing(beside(standing, outline.openEdge, 4000.0), "Wood"));
				if (outline.name == "a 1 m step") {
					refused.count(
						refused.modified, judge(store, frame).validateModify(floor.id, bump(standing, outline.openEdge), false, nullptr).validation
					);
				}
			}
			ConstructionWorld joined = store;
			const Ring		  standing = readIn(spot.other, store, floor.id);
			const CommitResult neighbour = joined.commitFoundation(spot.other, beside(standing, outline.openEdge, 4000.0), "Wood");
			ASSERT_TRUE(neighbour.ok());
			ASSERT_TRUE(joined.setState(neighbour.id, FoundationState::Built));
			joined.mergeTouching(SiteStates{});
			ASSERT_EQ(joined.foundations().size(), 1U);
			const FoundationId whole = joined.foundations().front().id;
			// Read where the tools read it, in the floor's own frame.
			const Ring		   outlineNow = readIn(spot.own, joined, whole);
			const Ring		   standingThere = readIn(spot.own, store, floor.id);
			// The far side of the neighbour, wherever the merge put it.
			const Vec2i64 far =
				outward(standingThere[outline.openEdge], standingThere[(outline.openEdge + 1) % standingThere.size()], 4000.0);
			for (std::size_t edge = 0; edge < outlineNow.size(); ++edge) {
				const Vec2i64 off = outlineNow[edge] - (standingThere[outline.openEdge] + far);
				if (geometry::dot(off, off).toDouble() < 400.0) {
					refused.count(refused.modified, judge(joined, spot.own).validateRing(beside(outlineNow, edge, 4000.0), "Wood"));
				}
			}
		}
		expectNone(refused, outline.name);
	}
}

TEST_F(LeastDistanceTest, AnOutlineOfTheMostAreaIsTaken) {
	Refusals refused;
	for (const Spot& spot : spots()) {
		const ConstructionWorld store;
		const auto square = [&](double side) { return spot.at(std::vector<Vec2d>{{0, 0}, {side, 0}, {side, side}, {0, side}}); };
		refused.count(refused.drawn, judge(store, spot.own).validateRing(square(50000.0), "Wood"));
		refused.shortTaken += judge(store, spot.own).validateRing(square(50010.0), "Wood").ok() ? 1 : 0;
	}
	expectNone(refused, "2500 square metres");
}

// An extension of a 6 m floor that leaves a step of 1 m at both ends (scenario 20, step 84).
TEST_F(LeastDistanceTest, AnExtensionLeavingOneMetreStepsIsTakenAndStaysTaken) {
	Refusals refused;
	for (const Spot& spot : spots()) {
		ConstructionWorld  store;
		const CommitResult floor = store.commitFoundation(spot.own, spot.at(std::vector<Vec2d>{{0, 0}, {6000, 0}, {6000, 6000}, {0, 6000}}), "Wood");
		ASSERT_TRUE(floor.ok());
		ASSERT_TRUE(store.setState(floor.id, FoundationState::Built));
		for (const world::Frame& frame : {spot.own, spot.other}) {
			const Ring	standing = readIn(frame, store, floor.id);
			const auto	chain = [&](double step) {
				 const Vec2i64 run = standing[2] - standing[1];
				 const double  length = std::sqrt(geometry::dot(run, run).toDouble());
				 const auto	   along = [&](double alongMm) {
					   return standing[1] + nearest({static_cast<double>(run.x) / length * alongMm, static_cast<double>(run.y) / length * alongMm});
				 };
				 const Vec2i64 off = outward(standing[1], standing[2], 3000.0);
				 return Ring{along(step), along(step) + off, along(length - step) + off, along(length - step)};
			};
			const FoundationModifyResult result = judge(store, frame).validateModify(floor.id, chain(1000.0), false, nullptr);
			refused.count(refused.drawn, result.validation);

			refused.shortTaken += judge(store, frame).validateModify(floor.id, chain(1000.0 - kShortMm), false, nullptr).ok() ? 1 : 0;
			if (!result.ok()) {
				continue;
			}
			ConstructionWorld  grown = store;
			const CommitResult extension = grown.commitExtension(floor.id, frame, result.piece.outer);
			ASSERT_TRUE(extension.ok());
			const auto judgeOn = [&](FoundationId on, int& tally) {
				for (const world::Frame& reading : {spot.own, spot.other}) {
					const Ring now = readIn(reading, grown, on);
					for (std::size_t edge = 0; edge < now.size(); ++edge) {
						// The floor's far side, which the extension left alone.
						const Vec2i64 off = now[edge] - reading.millimeters(spot.own.point(spot.at(Vec2d{0, 6000})));
						if (geometry::dot(off, off).toDouble() < 100.0) {
							refused.count(tally, judge(grown, reading).validateRing(beside(now, edge, 4000.0), "Wood"));
						}
					}
				}
			};
			judgeOn(floor.id, refused.joined);
			ASSERT_TRUE(grown.setState(extension.id, FoundationState::Built));
			grown.mergeTouching(SiteStates{});
			ASSERT_EQ(grown.foundations().size(), 1U);
			judgeOn(floor.id, refused.judgedAgain);
			for (const world::Frame& reading : {spot.own, spot.other}) {
				const Ring now = readIn(reading, grown, floor.id);
				for (std::size_t edge = 0; edge < now.size(); ++edge) {
					const Vec2i64 off = now[edge] - reading.millimeters(spot.own.point(spot.at(Vec2d{0, 6000})));
					if (geometry::dot(off, off).toDouble() < 100.0) {
						refused.count(refused.modified, judge(grown, reading).validateModify(floor.id, bump(now, edge), false, nullptr).validation);
					}
				}
			}
		}
	}
	expectNone(refused, "an extension with 1 m steps");
}

TEST_F(LeastDistanceTest, AnEndTheLeastSpacingFromACornerIsTaken) {
	Refusals refused;
	for (const Spot& spot : spots()) {
		ConstructionWorld  store;
		const CommitResult floor = store.commitFoundation(spot.own, spot.at(std::vector<Vec2d>{{0, 0}, {6000, 0}, {6000, 6000}, {0, 6000}}), "Wood");
		ASSERT_TRUE(floor.ok());
		for (const world::Frame& frame : {spot.own, spot.other}) {
			const Ring	  standing = readIn(frame, store, floor.id);
			const Vec2i64 run = standing[1] - standing[0];
			const auto	  end = [&](double alongMm) {
				   const double length = std::sqrt(geometry::dot(run, run).toDouble());
				   return standing[0] + nearest({static_cast<double>(run.x) / length * alongMm, static_cast<double>(run.y) / length * alongMm});
			};
			refused.count(refused.drawn, judge(store, frame).validateModifyPoint(floor.id, {}, end(500.0)));
			refused.shortTaken += judge(store, frame).validateModifyPoint(floor.id, {}, end(500.0 - kShortMm)).ok() ? 1 : 0;
			refused.count(refused.drawn, judge(store, frame).validatePoint({standing[0] + Vec2i64{20000, 0}}, end(500.0) + Vec2i64{20000, 0}));
		}
	}
	expectNone(refused, "an end 0.5 m from a corner");
}

TEST_F(LeastDistanceTest, TwoFloorsAtTheLeastGapAreTakenAndStayTaken) {
	Refusals refused;
	int		 slivers = 0;
	for (const Spot& spot : spots()) {
		ConstructionWorld  store;
		const CommitResult floor = store.commitFoundation(spot.own, spot.at(std::vector<Vec2d>{{0, 0}, {6000, 0}, {6000, 6000}, {0, 6000}}), "Wood");
		ASSERT_TRUE(floor.ok());
		ASSERT_TRUE(store.setState(floor.id, FoundationState::Built));
		for (const world::Frame& frame : {spot.own, spot.other}) {
			const Ring standing = readIn(frame, store, floor.id);
			const auto across = [&](double gap) {
				Ring		  ring = beside(standing, 1, 4000.0 + gap);
				const Vec2i64 off = outward(standing[1], standing[2], gap);
				ring[0] = ring[0] + off;
				ring[1] = ring[1] + off;
				return ring;
			};
			refused.count(refused.drawn, judge(store, frame).validateRing(across(700.0), "Wood"));
			refused.shortTaken += judge(store, frame).validateRing(across(700.0 - kShortMm), "Wood").ok() ? 1 : 0;
			slivers += judge(store, frame).validateRing(across(10.0), "Wood").ok() ? 1 : 0;

			ConstructionWorld  both = store;
			const CommitResult second = both.commitFoundation(frame, across(700.0), "Wood");
			ASSERT_TRUE(second.ok());
			for (const world::Frame& reading : {spot.own, spot.other}) {
				const Ring first = readIn(reading, both, floor.id);
				refused.count(refused.modified, judge(both, reading).validateModify(floor.id, bump(first, 3), false, nullptr).validation);
				refused.count(refused.joined, judge(both, reading).validateRing(beside(first, 3, 4000.0), "Wood"));
			}
		}
	}
	EXPECT_EQ(slivers, 0) << "a gap just past a touch";
	expectNone(refused, "two floors 0.7 m apart");
}

TEST_F(LeastDistanceTest, AFloorLeavingAnothersEdgeAtTheLeastAngleIsTaken) {
	Refusals refused;
	for (const Spot& spot : spots()) {
		ConstructionWorld  store;
		const CommitResult floor =
			store.commitFoundation(spot.own, spot.at(std::vector<Vec2d>{{0, 0}, {6000, 0}, {6000, 10000}, {0, 10000}}), "Wood");
		ASSERT_TRUE(floor.ok());
		const auto leaving = [&](double off) {
			const Vec2d side{std::sin(std::numbers::pi / 6.0), std::cos(std::numbers::pi / 6.0)};
			return spot.at(std::vector<Vec2d>{{6000, 2000}, {12000, 2000}, {6000 + side.x * 6000 - side.y * off, 2000 + side.y * 6000 + side.x * off}});
		};
		refused.count(refused.drawn, judge(store, spot.own).validateRing(leaving(0.0), "Stone"));
		refused.count(refused.drawn, judge(store, spot.other).validateRing(*movedToFrame(spot.own, spot.other, leaving(0.0)), "Stone"));
		refused.shortTaken += judge(store, spot.own).validateRing(leaving(10.0), "Stone").ok() ? 1 : 0;
	}
	expectNone(refused, "30 degrees off another floor's edge");
}

TEST_F(LeastDistanceTest, WallsAtTheirLeastLengthAndClearanceAreTakenAndStayTaken) {
	Refusals length;
	Refusals clearance;
	Refusals seam;
	const double apart = static_cast<double>(rules().minParallelClearanceMm + 2 * standard().halfThicknessMm);
	for (const Spot& spot : spots()) {
		for (const bool acrossSeam : {false, true}) {
			ConstructionWorld  store;
			const CommitResult floor =
				store.commitFoundation(spot.own, spot.at(std::vector<Vec2d>{{0, 0}, {10000, 0}, {10000, 5000}, {0, 5000}}), "Wood");
			ASSERT_TRUE(floor.ok());
			FoundationId host = floor.id;
			if (acrossSeam) {
				const CommitResult above =
					store.commitFoundation(spot.own, spot.at(std::vector<Vec2d>{{0, 5000}, {10000, 5000}, {10000, 10000}, {0, 10000}}), "Wood");
				ASSERT_TRUE(above.ok());
				host = above.id;
			}
			const double lower = acrossSeam ? 4500.0 : 1000.0;
			ASSERT_TRUE(store.commitSegment(spot.own, spot.at(Vec2d{2000, lower}), spot.at(Vec2d{8000, lower}), "Wood", "Standard", floor.id, store.version()).ok());
			for (const world::Frame& frame : {spot.own, spot.other}) {
				const auto					drawn = [&](double along, double across) { return spot.drawnIn(frame, {along, across}); };
				const ConstructionValidator validator = judge(store, frame);
				Refusals&					refused = acrossSeam ? seam : clearance;
				const Vec2i64				start = drawn(2000, lower + apart);
				const Vec2i64				end = drawn(8000, lower + apart);
				refused.count(refused.drawn, validator.validateWallSegment(start, end, standard(), host));
				// Read in another frame the standing wall is rounded twice more.
				const double shortBy = frame == spot.own ? kShortMm : kShortMm + 1.0;
				refused.shortTaken +=
					validator.validateWallSegment(drawn(2000, lower + apart - shortBy), drawn(8000, lower + apart - shortBy), standard(), host).ok() ? 1 : 0;
				ConstructionWorld after = store;
				const SegmentCommitResult second = after.commitSegment(frame, start, end, "Wood", "Standard", host, after.version());
				ASSERT_TRUE(second.ok());
				const std::vector<AddedWall> added{{.start = start, .end = end, .halfThicknessMm = standard().halfThicknessMm, .host = host}};
				refused.judgedAgain += judge(after, frame).checkWallClearance(after, added).ok() ? 0 : 1;
				refused.judgedAgain += judge(after, frame).checkSeamClosures(after, added).ok() ? 0 : 1;
				// A wall off the end of it, away from the other.
				const Vec2i64 corner = *vertexInFrame(frame, after, after.getSegment(second.id)->v1);
				if (frame == spot.own) { // where every wall is drawn: the tools work in the frame of the floor under them
					refused.count(refused.joined, judge(after, frame).validateWallSegment(corner, drawn(8000, lower + apart + 1500), standard(), host));
				}

				if (!acrossSeam) {
					const auto shortWall = [&](double long_) { return validator.validateWallSegment(drawn(4000, 3500), drawn(4000 + long_, 3500), standard(), host); };
					const auto shortEnd = [&](double long_) { return validator.validateWallPoint({drawn(4000, 3500)}, drawn(4000 + long_, 3500), standard(), host); };
					length.count(length.drawn, shortWall(500.0));
					length.count(length.drawn, shortEnd(500.0));
					length.shortTaken += shortWall(500.0 - kShortMm).ok() ? 1 : 0;
					length.shortTaken += shortEnd(500.0 - kShortMm).ok() ? 1 : 0;
				}
			}
		}
	}
	expectNone(length, "a wall 0.5 m long");
	expectNone(clearance, "walls 0.8 m apart");
	expectNone(seam, "walls 0.8 m apart across a seam");
}

TEST_F(LeastDistanceTest, OpeningsAtTheLeastMarginAreTaken) {
	const double margin = static_cast<double>(rules().openingMarginMeters) * 1000.0;
	Refusals	 fits;
	Refusals	 between;
	Refusals	 junction;
	for (const Spot& spot : spots()) {
		ConstructionWorld  store;
		const CommitResult floor =
			store.commitFoundation(spot.own, spot.at(std::vector<Vec2d>{{0, 0}, {10000, 0}, {10000, 10000}, {0, 10000}}), "Wood");
		ASSERT_TRUE(floor.ok());
		const auto wall = [&](double across, double lengthMm) {
			return store
				.commitSegment(spot.own, spot.at(Vec2d{2000, across}), spot.at(Vec2d{2000 + lengthMm, across}), "Wood", "Standard", floor.id, store.version())
				.id;
		};
		const SegmentId tight = wall(1000, 900 + 2 * margin);
		const SegmentId tooShort = wall(3000, 900 + 2 * margin - kShortMm);
		const SegmentId longWall = wall(6000, 6000);
		ASSERT_NE(store.addOpening(longWall, 0.5F, kDoor, "Wood", "Regular"), kInvalidOpening);

		const ConstructionValidator validator = judge(store, spot.own);
		fits.count(fits.drawn, validator.validateOpening(tight, 0.5F, kDoor, "Wood", "Regular"));
		fits.shortTaken += validator.validateOpening(tooShort, 0.5F, kDoor, "Wood", "Regular").ok() ? 1 : 0;
		const snap_test::WorldSnaps snapping(assets::ConstructionRegistry::Get().snapping(), store, spot.own);
		const auto		 over = [&](double across) { return geometry::dequantize(spot.at(Vec2d{2300, across})); };
		const OpeningSnap onTight = snapping.snapOpening(over(1000), 0.9F);
		ASSERT_TRUE(onTight.valid) << "the tool must offer what the validator takes";
		fits.count(fits.drawn, validator.validateOpening(onTight.segment, onTight.t, kDoor, "Wood", "Regular"));
		EXPECT_FALSE(snapping.snapOpening(over(3000), 0.9F).valid);

		const auto beside = [&](double gap) {
			return validator.validateOpening(longWall, static_cast<float>((3000.0 + 900.0 + gap) / 6000.0), kDoor, "Wood", "Regular");
		};
		between.count(between.drawn, beside(margin));
		between.shortTaken += beside(margin - kShortMm).ok() ? 1 : 0;

		ASSERT_EQ(store.frameAt(spot.own.point(spot.at(Vec2d{5000, 9000}))), spot.own);
		const auto stem = [&](double gap) {
			const double along = 5000.0 + 450.0 + gap + static_cast<double>(standard().halfThicknessMm);
			return validator.validateWallSegment(spot.at(Vec2d{along, 9000}), spot.at(Vec2d{along, 6000}), standard(), floor.id);
		};
		junction.count(junction.drawn, stem(margin));
		junction.shortTaken += stem(margin - kShortMm).ok() ? 1 : 0;
	}
	expectNone(fits, "a wall just long enough for a door");
	expectNone(between, "two doors the margin apart");
	expectNone(junction, "a wall ending the margin from a door");
}

// An end within the rounding of a wall's face, short of it or into it, joins that wall: from either side, square or slanted,
// on a wall flush with the floor's edge or a partition. Past the rounding it stays where it is, and is refused.
TEST_F(LeastDistanceTest, AWallEndOnAnothersFaceJoinsIt) {
	const std::int64_t half = standard().halfThicknessMm;
	// Raw points, and catches of 2 cm: nothing but the face itself brings the end onto the wall.
	const assets::SnappingConfig snapping = assets::snappingAtScale(assets::ConstructionRegistry::Get().snapping(), 640.0F);
	SnapInput					 input;
	input.freeform = true;
	input.wallHalfThicknessMm = half;
	int unjoined = 0;
	int unsplit = 0;
	int refused = 0;
	int touchingTaken = 0;
	int movedFromAfar = 0;
	int takenApart = 0;
	int takenFromAfar = 0;
	int cornersTouching = 0;
	int roomsOpen = 0;
	bool oldSeam = false;
	for (const Spot& spot : spots()) {
		ConstructionWorld  store;
		// Every other floor is two joined, the partition at 4 m along the seam they had.
		oldSeam = !oldSeam;
		const double	   firstHalf = oldSeam ? 4000 : 8000;
		const CommitResult floor =
			store.commitFoundation(spot.own, spot.at(std::vector<Vec2d>{{0, 0}, {firstHalf, 0}, {firstHalf, 6000}, {0, 6000}}), "Wood");
		ASSERT_TRUE(floor.ok());
		if (oldSeam) {
			const CommitResult other =
				store.commitFoundation(spot.own, spot.at(std::vector<Vec2d>{{4000, 0}, {8000, 0}, {8000, 6000}, {4000, 6000}}), "Wood");
			ASSERT_TRUE(other.ok());
			ASSERT_TRUE(store.setState(floor.id, FoundationState::Built));
			ASSERT_TRUE(store.setState(other.id, FoundationState::Built));
			store.mergeTouching(SiteStates{});
			ASSERT_EQ(store.foundations().size(), 1U);
			ASSERT_NE(store.get(floor.id), nullptr);
		}
		input.wallFoundation = floor.id;
		const auto wall = [&](Vec2d from, Vec2d to) {
			ASSERT_TRUE(store.commitSegment(spot.own, spot.at(from), spot.at(to), "Wood", "Standard", floor.id, store.version()).ok());
		};
		wall({102, 102}, {7898, 102});
		wall({7898, 102}, {7898, 5898});
		wall({7898, 5898}, {102, 5898});
		wall({102, 5898}, {102, 102});
		wall({4000, 102}, {4000, 5898});
		const auto buildAll = [](ConstructionWorld& world) {
			std::vector<SegmentId> ids;
			for (const WallSegment& segment : world.segments()) {
				ids.push_back(segment.id);
			}
			for (const SegmentId id : ids) {
				world.setSegmentState(id, FoundationState::Built);
			}
		};
		buildAll(store);
		const std::size_t rooms = detectRooms(store).size();
		ASSERT_EQ(rooms, 2U);

		const snap_test::WorldSnaps			engine(snapping, store, spot.own);
		const ConstructionValidator validator = judge(store, spot.own);
		const auto					snapped = [&](const Ring& chain, Vec2i64 cursor) {
			 std::vector<cedar::Vec2> points;
			 for (const Vec2i64 point : chain) {
				 points.push_back(geometry::dequantize(point));
			 }
			 return engine.snapWall(points, geometry::dequantize(cursor), input);
		};
		struct Approach {
			double line; // the wall's centre line
			double side; // -1 from the west, 1 from the east
			double lean; // how far the wall runs along for each step across
		};
		for (const Approach& approach :
			 {Approach{4000, -1, 0}, Approach{4000, 1, 0}, Approach{7898, -1, 0}, Approach{4000, -1, 0.5}, Approach{4000, 1, -0.5}}) {
			const double  capReach = static_cast<double>(half) * std::abs(approach.lean) / std::hypot(1.0, approach.lean);
			const Vec2i64 start = spot.at(Vec2d{approach.line + approach.side * 2000, 3000});
			const auto	  endAt = [&](double gap) {
				   const double across = static_cast<double>(half) + capReach + gap;
				   return spot.at(Vec2d{approach.line + approach.side * across, 3000 + approach.lean * (2000 - across)});
			};
			for (const double gap : {-2.0, -1.0, 0.0, 1.0, 2.0}) {
				touchingTaken += validator.validateWallSegment(start, endAt(gap), standard(), floor.id).ok() ? 1 : 0;
				const SnapResult end = snapped({start}, endAt(gap));
				unjoined += end.kind == SnapKind::WallSegment && wallUnderEnd(store, spot.own, committedPoint(end)) != kInvalidSegment ? 0 : 1;
				ConstructionWorld after = store;
				const auto		  result = after.commitSegment(spot.own, start, committedPoint(end), "Wood", "Standard", floor.id, after.version());
				unsplit += result.ok() && after.segments().size() == store.segments().size() + 2 ? 0 : 1;
				// Its start stands free, so only the span's own rules are asked.
				refused += validator.validateWallSpan(start, committedPoint(end), standard(), floor.id).ok() ? 0 : 1;
			}
			// All the way through where the snapping stops: an end the validator takes there has joined.
			for (double gap = -6.0; gap <= 9.0; gap += 0.5) {
				const Vec2i64 end = committedPoint(snapped({start}, endAt(gap)));
				if (validator.validateWallSegment(start, end, standard(), floor.id).ok()) {
					takenApart += wallUnderEnd(store, spot.own, end) == kInvalidSegment && store.vertexAt(spot.own.point(end)) == kInvalidVertex ? 1 : 0;
				}
			}
			for (const double gap : {-8.0, 8.0}) {
				movedFromAfar += committedPoint(snapped({start}, endAt(gap))) == endAt(gap) ? 0 : 1;
				takenFromAfar += validator.validateWallSegment(start, endAt(gap), standard(), floor.id).ok() ? 1 : 0;
			}
		}

		// A partition begun on one wall's face and ended on another's closes a room.
		const Vec2i64 from = committedPoint(snapped({}, spot.at(Vec2d{102.0 + static_cast<double>(half) - 1.0, 3000})));
		const Vec2i64 to = committedPoint(snapped({from}, spot.at(Vec2d{4000.0 - static_cast<double>(half) - 1.0, 3000})));
		refused += validator.validateWallSegment(from, to, standard(), floor.id).ok() ? 0 : 1;
		ConstructionWorld closed = store;
		ASSERT_TRUE(closed.commitSegment(spot.own, from, to, "Wood", "Standard", floor.id, closed.version()).ok());
		buildAll(closed);
		roomsOpen += detectRooms(closed).size() == rooms + 1 ? 0 : 1;

		// A wall drawn past the free end of another, its face on that end.
		ConstructionWorld withStub = store;
		ASSERT_TRUE(withStub.commitSegment(spot.own, spot.at(Vec2d{4000, 3000}), spot.at(Vec2d{6000, 3000}), "Wood", "Standard", floor.id, withStub.version()).ok());
		const double past = 6000.0 + static_cast<double>(half) + 1.0;
		// A wall whose free end comes corner to corner with that one's.
		for (const double off : {0.0, 1.0, 2.0, 3.0}) {
			const Vec2i64 corner = spot.at(Vec2d{6000.0 + off, 3000.0 + 2.0 * static_cast<double>(half) + off});
			cornersTouching += judge(withStub, spot.own).validateWallSegment(spot.at(Vec2d{7500, 3000.0 + 2.0 * static_cast<double>(half) + off}), corner, standard(), floor.id).ok() ? 1 : 0;
		}
		// Half off that end, on its long face: the wall joins the end itself.
		const Vec2i64			  above = spot.at(Vec2d{6050, 4600});
		const Vec2i64			  onCorner = spot.at(Vec2d{6050, 3000.0 + static_cast<double>(half) + 1.0});
		const snap_test::WorldSnaps		  besideStub(snapping, withStub, spot.own);
		const std::vector<cedar::Vec2> begun{geometry::dequantize(above)};
		const Vec2i64			  joinedEnd = committedPoint(besideStub.snapWall(begun, geometry::dequantize(onCorner), input));
		unjoined += withStub.vertexAt(spot.own.point(joinedEnd)) != kInvalidVertex ? 0 : 1;
		refused += judge(withStub, spot.own).validateWallSpan(above, joinedEnd, standard(), floor.id).ok() ? 0 : 1;
		touchingTaken += judge(withStub, spot.own).validateWallSegment(above, onCorner, standard(), floor.id).ok() ? 1 : 0;
		touchingTaken += judge(withStub, spot.own).validateWallSegment(spot.at(Vec2d{past, 1500}), spot.at(Vec2d{past, 4500}), standard(), floor.id).ok() ? 1 : 0;
	}
	EXPECT_EQ(unjoined, 0);
	EXPECT_EQ(unsplit, 0);
	EXPECT_EQ(refused, 0);
	EXPECT_EQ(touchingTaken, 0) << "a wall touching another and joined to nothing";
	EXPECT_EQ(movedFromAfar, 0);
	EXPECT_EQ(takenApart, 0) << "an end by a face, taken and not joined";
	EXPECT_EQ(cornersTouching, 0) << "two free ends corner to corner";
	EXPECT_EQ(takenFromAfar, 0);
	EXPECT_EQ(roomsOpen, 0);
}
