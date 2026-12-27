#include "ConstructionValidator.h"
#include <construction/ConstructionPoints.test.h>
#include "SnapTestFixtures.h"

#include "ConstructionWorld.h"
#include "CourtyardFloor.test.h"
#include "OpeningGeometry.h"
#include "SnapEngine.h"
#include "SnapGuidesDetail.h"
#include "WallHostInvariant.test.h"
#include "WallJoin.h"

#include "../ecs/components/StructureBlueprint.h"

#include <assets/ConstructionRegistry.h>
#include <core/Vec2i64.h>
#include <offset/WallOffset.h>
#include <polygon/ChainSplice.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <gtest/gtest.h>
#include <limits>
#include <numbers>
#include <optional>
#include <string>
#include <test-support/RepoRoot.h>
#include <test-support/TempFolder.h>
#include <utility>
#include <vector>

using namespace construction;
using assets::ConstraintConfig;
using assets::ConstructionRegistry;
using assets::ThicknessPreset;
using ::cedar::Vec2;

namespace {

	// Default config matches assets/config/construction/constraints.xml defaults:
	// minVertexSpacing 0.5 m, minCornerAngle 30 deg, segmentClearance 1.0 m,
	// minArea 4 m^2, maxArea 2500 m^2, maxPoints 32.
	ConstraintConfig defaults() {
		return ConstraintConfig{};
	}

	// A clean 5x5 m square: well above min area, right-angle corners, ample spacing.
	std::vector<Vec2> squareRing() {
		return {{0.0F, 0.0F}, {5.0F, 0.0F}, {5.0F, 5.0F}, {0.0F, 5.0F}};
	}

} // namespace

TEST(ConstructionValidator, FirstPointAlwaysOk) {
	ConstraintConfig	  cfg = defaults();
	ConstructionWorld	  world;
	ConstructionValidator validator(cfg, world, construction::test::drawing::landingFrame());
	EXPECT_TRUE(validator.validatePoint(geometry::Ring{}, snap_test::stored({0.0F, 0.0F})).ok());
}

TEST(ConstructionValidator, GoodSquareCommits) {
	ConstraintConfig	  cfg = defaults();
	ConstructionWorld	  world;
	ConstructionValidator validator(cfg, world, construction::test::drawing::landingFrame());
	EXPECT_TRUE(validator.validateRing(snap_test::stored(squareRing()), "Wood").ok());
}

// Non-square rings are first-class: the tools draw freeform polygons (3+ points),
// not just rectangles. A triangle (60 deg corners), a regular pentagon, and a
// concave L all clear every shape constraint and must validate.
TEST(ConstructionValidator, AcceptsTriangle) {
	ConstraintConfig	  cfg = defaults();
	ConstructionWorld	  world;
	ConstructionValidator validator(cfg, world, construction::test::drawing::landingFrame());
	// Equilateral-ish triangle, ~10 m base: corners ~60 deg, area well above 4 m^2.
	std::vector<Vec2> triangle = {{0.0F, 0.0F}, {10.0F, 0.0F}, {5.0F, 8.66F}};
	EXPECT_TRUE(validator.validateRing(snap_test::stored(triangle), "Wood").ok());
}

TEST(ConstructionValidator, AcceptsPentagon) {
	ConstraintConfig	  cfg = defaults();
	ConstructionWorld	  world;
	ConstructionValidator validator(cfg, world, construction::test::drawing::landingFrame());
	// Regular pentagon, radius 6 m: interior corners 108 deg, edges ~7 m apart.
	std::vector<Vec2> pentagon;
	for (int i = 0; i < 5; ++i) {
		const float angle = static_cast<float>(i) * (2.0F * 3.14159265F / 5.0F) - 3.14159265F / 2.0F;
		pentagon.push_back({6.0F * std::cos(angle), 6.0F * std::sin(angle)});
	}
	EXPECT_TRUE(validator.validateRing(snap_test::stored(pentagon), "Wood").ok());
}

TEST(ConstructionValidator, AcceptsConcaveLShape) {
	ConstraintConfig	  cfg = defaults();
	ConstructionWorld	  world;
	ConstructionValidator validator(cfg, world, construction::test::drawing::landingFrame());
	// L-shape with a 90 deg concave (reflex-interior) notch. Simple, no self-cross,
	// every corner >= 30 deg, opposite faces > 1 m apart.
	std::vector<Vec2> lshape = {{0.0F, 0.0F}, {8.0F, 0.0F}, {8.0F, 3.0F}, {3.0F, 3.0F}, {3.0F, 8.0F}, {0.0F, 8.0F}};
	EXPECT_TRUE(validator.validateRing(snap_test::stored(lshape), "Wood").ok());
}

TEST(ConstructionValidator, RejectsTooFewPoints) {
	ConstraintConfig	  cfg = defaults();
	ConstructionWorld	  world;
	ConstructionValidator validator(cfg, world, construction::test::drawing::landingFrame());
	std::vector<Vec2>	  two = {{0.0F, 0.0F}, {5.0F, 0.0F}};
	EXPECT_EQ(validator.validateRing(snap_test::stored(two), "Wood").code, ValidationCode::TooFewPoints);
}

TEST(ConstructionValidator, RejectsVerticesTooClose) {
	ConstraintConfig	  cfg = defaults();
	ConstructionWorld	  world;
	ConstructionValidator validator(cfg, world, construction::test::drawing::landingFrame());
	// Candidate only 0.2 m from the previous point (< 0.5 m spacing).
	std::vector<Vec2> chain = {{0.0F, 0.0F}};
	auto			  r = validator.validatePoint(snap_test::stored(chain), snap_test::stored({0.2F, 0.0F}));
	EXPECT_EQ(r.code, ValidationCode::VerticesTooClose);
}

TEST(ConstructionValidator, RejectsSharpCorner) {
	ConstraintConfig	  cfg = defaults();
	ConstructionWorld	  world;
	ConstructionValidator validator(cfg, world, construction::test::drawing::landingFrame());
	// Two points going +x, candidate doubles back nearly on top of the line: the
	// corner at the middle vertex is far below 30 deg.
	std::vector<Vec2> chain = {{0.0F, 0.0F}, {5.0F, 0.0F}};
	auto			  r = validator.validatePoint(snap_test::stored(chain), snap_test::stored({0.5F, 0.2F}));
	EXPECT_EQ(r.code, ValidationCode::AngleTooSharp);
}

TEST(ConstructionValidator, RejectsSelfIntersection) {
	ConstraintConfig	  cfg = defaults();
	ConstructionWorld	  world;
	ConstructionValidator validator(cfg, world, construction::test::drawing::landingFrame());
	// Bowtie: the closing edges cross.
	std::vector<Vec2> bowtie = {{0.0F, 0.0F}, {5.0F, 5.0F}, {5.0F, 0.0F}, {0.0F, 5.0F}};
	EXPECT_EQ(validator.validateRing(snap_test::stored(bowtie), "Wood").code, ValidationCode::SelfIntersects);
}

TEST(ConstructionValidator, RejectsAreaTooSmall) {
	ConstraintConfig	  cfg = defaults();
	ConstructionWorld	  world;
	ConstructionValidator validator(cfg, world, construction::test::drawing::landingFrame());
	// 1.9x1.9 m square = 3.61 m^2, below the 4 m^2 floor, but with opposite edges
	// 1.9 m apart (clears the 1.0 m segment clearance) so area is the live reason.
	std::vector<Vec2> tiny = {{0.0F, 0.0F}, {1.9F, 0.0F}, {1.9F, 1.9F}, {0.0F, 1.9F}};
	EXPECT_EQ(validator.validateRing(snap_test::stored(tiny), "Wood").code, ValidationCode::AreaTooSmall);
}

TEST(ConstructionValidator, RejectsTooManyPoints) {
	ConstraintConfig cfg = defaults();
	cfg.maxPoints = 4;
	ConstructionWorld	  world;
	ConstructionValidator validator(cfg, world, construction::test::drawing::landingFrame());
	std::vector<Vec2>	  chain = {{0.0F, 0.0F}, {5.0F, 0.0F}, {5.0F, 5.0F}, {0.0F, 5.0F}};
	auto				  r = validator.validatePoint(snap_test::stored(chain), snap_test::stored({-1.0F, 2.5F}));
	EXPECT_EQ(r.code, ValidationCode::TooManyPoints);
}

TEST(ConstructionValidator, RejectsOverlapWithCommitted) {
	ConstraintConfig  cfg = defaults();
	ConstructionWorld world;
	// Commit a 5x5 m square at the origin.
	auto first = world.commitFoundation(construction::test::drawing::landingFrame(), construction::test::drawing::millimetersAt(squareRing()), "Wood");
	ASSERT_TRUE(first.ok());

	ConstructionValidator validator(cfg, world, construction::test::drawing::landingFrame());
	// A square overlapping the committed one's interior.
	std::vector<Vec2> overlapping = {{2.0F, 2.0F}, {7.0F, 2.0F}, {7.0F, 7.0F}, {2.0F, 7.0F}};
	EXPECT_EQ(validator.validateRing(snap_test::stored(overlapping), "Wood").code, ValidationCode::OverlapsExisting);
}

TEST(ConstructionValidator, EdgeClearanceAtThresholdPasses) {
	ConstraintConfig	  cfg = defaults(); // segmentClearance 1.0 m
	ConstructionWorld	  world;
	ConstructionValidator validator(cfg, world, construction::test::drawing::landingFrame());
	// A 5 x 1.0 m rectangle: the long top/bottom edges are exactly 1.0 m apart,
	// equal to segmentClearance. Strict-< clearance must permit the at-threshold
	// gap (area 5.0 m^2 clears the floor, every edge >= 0.5 m spacing).
	std::vector<Vec2> atThreshold = {{0.0F, 0.0F}, {5.0F, 0.0F}, {5.0F, 1.0F}, {0.0F, 1.0F}};
	EXPECT_TRUE(validator.validateRing(snap_test::stored(atThreshold), "Wood").ok());
}

TEST(ConstructionValidator, EdgeClearanceJustBelowThresholdFails) {
	ConstraintConfig	  cfg = defaults(); // segmentClearance 1.0 m
	ConstructionWorld	  world;
	ConstructionValidator validator(cfg, world, construction::test::drawing::landingFrame());
	// Short of the threshold by more than the rounding.
	std::vector<Vec2> tooClose = {{0.0F, 0.0F}, {5.0F, 0.0F}, {5.0F, 0.995F}, {0.0F, 0.995F}};
	EXPECT_EQ(validator.validateRing(snap_test::stored(tooClose), "Wood").code, ValidationCode::EdgeClearanceTooSmall);
}

// --- Snap-to-close routing (the foundation tool's dead-zone fix) -----------
// The DrawingSystem fix routes a near-start blocked click to a close instead of
// erroring. These two pin the validator halves it relies on: the imperfect hand-
// drawn square is a VALID closed ring (so the rescue commits a real foundation),
// while the same near-origin point placed as a 5th OPEN-chain vertex is still
// rejected (so the fix lives in click-routing, not in loosening checkShape).

TEST(ConstructionValidator, SlightlyLongSquareClosesClean) {
	ConstraintConfig	  cfg = defaults();
	ConstructionWorld	  world;
	ConstructionValidator validator(cfg, world, construction::test::drawing::landingFrame());
	// A hand-drawn "square" whose third segment overshoots a little (top edge 5.3 m
	// vs the 5.0 m bottom): still a clean closed quad -- right-ish angles, edges far
	// apart, area ~26 m^2.
	std::vector<Vec2> imperfect = {{0.0F, 0.0F}, {5.0F, 0.0F}, {5.3F, 5.0F}, {0.0F, 5.0F}};
	EXPECT_TRUE(validator.validateRing(snap_test::stored(imperfect), "Wood").ok());
}

TEST(ConstructionValidator, NearOriginClosingVertexStillRejectedAsOpenChain) {
	ConstraintConfig	  cfg = defaults(); // segmentClearance 1.0 m
	ConstructionWorld	  world;
	ConstructionValidator validator(cfg, world, construction::test::drawing::landingFrame());
	// Three sides of a square placed; a candidate near the start (0.2, 0.5) is ~0.5 m
	// from the first edge, so as a 5th open-chain vertex its closing edge violates the
	// 1.0 m edge clearance -- the very "too close" block the rescue sidesteps by
	// closing instead. checkShape must still reject it here.
	std::vector<Vec2> chain = {{0.0F, 0.0F}, {5.0F, 0.0F}, {5.0F, 5.0F}, {0.0F, 5.0F}};
	EXPECT_EQ(validator.validatePoint(snap_test::stored(chain), snap_test::stored({0.2F, 0.5F})).code, ValidationCode::EdgeClearanceTooSmall);
}

TEST(ConstructionValidator, DisjointFoundationOk) {
	ConstraintConfig  cfg = defaults();
	ConstructionWorld world;
	auto			  first = world.commitFoundation(construction::test::drawing::landingFrame(), construction::test::drawing::millimetersAt(squareRing()), "Wood");
	ASSERT_TRUE(first.ok());

	ConstructionValidator validator(cfg, world, construction::test::drawing::landingFrame());
	// A square well clear of the first one.
	std::vector<Vec2> far = {{20.0F, 20.0F}, {25.0F, 20.0F}, {25.0F, 25.0F}, {20.0F, 25.0F}};
	EXPECT_TRUE(validator.validateRing(snap_test::stored(far), "Wood").ok());
}

// --- Wall validation ------------------------------------------------------

namespace {

	geometry::Vec2i64 mm(float x, float y) {
		return geometry::quantize(Vec2{x, y});
	}

	// Standard Wood preset: 0.20 m thick -> 100 mm half-thickness. Matches
	// materials.xml so registry-resolved existing-wall thickness lines up.
	ThicknessPreset standardWood() {
		ThicknessPreset p;
		p.name = "Standard";
		p.material = "Wood";
		p.thicknessMeters = 0.20F;
		p.thicknessMm = 200;
		p.halfThicknessMm = 100;
		return p;
	}

	// A 12x12 m Wood foundation as the host. Returns its id.
	FoundationId hostFoundation(ConstructionWorld& world) {
		std::vector<Vec2> sq = {{0.0F, 0.0F}, {12.0F, 0.0F}, {12.0F, 12.0F}, {0.0F, 12.0F}};
		auto			  f = world.commitFoundation(construction::test::drawing::landingFrame(), construction::test::drawing::millimetersAt(sq), "Wood");
		EXPECT_TRUE(f.ok());
		return f.id;
	}

	// Tests that exercise overlap/clearance against EXISTING walls need the registry
	// loaded so the validator can resolve the committed segment's half-thickness.
	std::filesystem::path constructionConfigFolder() {
		return test_support::repoRoot() / "assets" / "config" / "construction";
	}

} // namespace

TEST(ConstructionValidator, WallFirstPointAlwaysOk) {
	ConstraintConfig	  cfg = defaults();
	ConstructionWorld	  world;
	FoundationId		  host = hostFoundation(world);
	ConstructionValidator validator(cfg, world, construction::test::drawing::landingFrame());
	EXPECT_TRUE(validator.validateWallPoint(geometry::Ring{}, snap_test::stored({2.0F, 2.0F}), standardWood(), host).ok());
}

TEST(ConstructionValidator, WallGoodSegmentOk) {
	ConstraintConfig	  cfg = defaults();
	ConstructionWorld	  world;
	FoundationId		  host = hostFoundation(world);
	ConstructionValidator validator(cfg, world, construction::test::drawing::landingFrame());
	// A 6 m wall comfortably inside the 12x12 foundation.
	std::vector<Vec2> chain = {{3.0F, 3.0F}};
	EXPECT_TRUE(validator.validateWallPoint(snap_test::stored(chain), snap_test::stored({9.0F, 3.0F}), standardWood(), host).ok());
	EXPECT_TRUE(validator.validateWallSegment(snap_test::stored({3.0F, 3.0F}), snap_test::stored({9.0F, 3.0F}), standardWood(), host).ok());
}

TEST(ConstructionValidator, WallSegmentExactlyMinLengthPasses) {
	ConstraintConfig	  cfg = defaults(); // minSegmentLength 0.5 m
	ConstructionWorld	  world;
	FoundationId		  host = hostFoundation(world);
	ConstructionValidator validator(cfg, world, construction::test::drawing::landingFrame());
	// Exactly 0.5 m: strict-< rejects only BELOW the threshold, so this passes.
	std::vector<Vec2> chain = {{3.0F, 3.0F}};
	auto			  r = validator.validateWallPoint(snap_test::stored(chain), snap_test::stored({3.5F, 3.0F}), standardWood(), host);
	EXPECT_TRUE(r.ok()) << "0.5 m segment should pass at threshold";
}

TEST(ConstructionValidator, WallSegmentJustUnderMinLengthFails) {
	ConstraintConfig	  cfg = defaults();
	ConstructionWorld	  world;
	FoundationId		  host = hostFoundation(world);
	ConstructionValidator validator(cfg, world, construction::test::drawing::landingFrame());
	// Short of the least by more than the rounding.
	std::vector<Vec2> chain = {{3.0F, 3.0F}};
	auto			  r = validator.validateWallPoint(snap_test::stored(chain), snap_test::stored({3.495F, 3.0F}), standardWood(), host);
	EXPECT_EQ(r.code, ValidationCode::SegmentTooShort);
}

TEST(ConstructionValidator, WallJunctionAngleExactlyAtThresholdPasses) {
	ConstraintConfig	  cfg = defaults(); // minWallJunctionAngle 30 deg
	ConstructionWorld	  world;
	FoundationId		  host = hostFoundation(world);
	ConstructionValidator validator(cfg, world, construction::test::drawing::landingFrame());
	// Prior segment along +x into the corner at (6,6); candidate turns by exactly
	// 30 deg from straight-through, i.e. the interior junction angle is 150 deg,
	// well above 30. Build a tight-but-legal 30 deg interior angle instead: prior
	// runs +x, candidate doubles back at 30 deg above the reverse direction.
	// interior angle between (prev->before)=(-x) and (prev->cand) = 30 deg.
	const float		  rad = 30.0F * 3.14159265F / 180.0F;
	std::vector<Vec2> chain = {{2.0F, 6.0F}, {6.0F, 6.0F}};
	const float		  len = 3.0F;
	Vec2			  cand{6.0F - len * std::cos(rad), 6.0F + len * std::sin(rad)};
	auto			  r = validator.validateWallPoint(snap_test::stored(chain), snap_test::stored(cand), standardWood(), host);
	EXPECT_TRUE(r.ok()) << "30 deg junction should pass at threshold (measured " << r.measuredValue << ")";
}

TEST(ConstructionValidator, WallJunctionAngleTooSharpFails) {
	ConstraintConfig	  cfg = defaults();
	ConstructionWorld	  world;
	FoundationId		  host = hostFoundation(world);
	ConstructionValidator validator(cfg, world, construction::test::drawing::landingFrame());
	// Candidate doubles back almost on top of the prior segment: ~10 deg interior
	// junction angle, far below 30.
	const float		  rad = 10.0F * 3.14159265F / 180.0F;
	std::vector<Vec2> chain = {{2.0F, 6.0F}, {6.0F, 6.0F}};
	const float		  len = 3.0F;
	Vec2			  cand{6.0F - len * std::cos(rad), 6.0F + len * std::sin(rad)};
	auto			  r = validator.validateWallPoint(snap_test::stored(chain), snap_test::stored(cand), standardWood(), host);
	EXPECT_EQ(r.code, ValidationCode::AngleTooSharp);
}

TEST(ConstructionValidator, WallChainSelfIntersectionFails) {
	ConstraintConfig	  cfg = defaults();
	ConstructionWorld	  world;
	FoundationId		  host = hostFoundation(world);
	ConstructionValidator validator(cfg, world, construction::test::drawing::landingFrame());
	// A chain that loops back across an earlier segment. Points form three legs;
	// the candidate fourth leg crosses the first leg.
	std::vector<Vec2> chain = {{2.0F, 2.0F}, {8.0F, 2.0F}, {8.0F, 5.0F}, {5.0F, 5.0F}};
	auto			  r = validator.validateWallPoint(snap_test::stored(chain), snap_test::stored({5.0F, 1.0F}), standardWood(), host);
	EXPECT_EQ(r.code, ValidationCode::SelfIntersects);
}

TEST(ConstructionValidator, WallChainClosesOnItsFirstPoint) {
	ConstraintConfig	  cfg = defaults();
	ConstructionWorld	  world;
	FoundationId		  host = hostFoundation(world);
	ConstructionValidator validator(cfg, world, construction::test::drawing::landingFrame());
	const std::vector<Vec2> room = {{2.0F, 2.0F}, {8.0F, 2.0F}, {8.0F, 8.0F}, {2.0F, 8.0F}};
	EXPECT_TRUE(closesWallChain(snap_test::stored(room), snap_test::stored({2.0F, 2.0F})));
	EXPECT_TRUE(validator.validateWallPoint(snap_test::stored(room), snap_test::stored({2.0F, 2.0F}), standardWood(), host).ok());
	const std::vector<Vec2> triangle = {{2.0F, 2.0F}, {10.0F, 2.0F}, {6.0F, 9.0F}};
	EXPECT_TRUE(validator.validateWallPoint(snap_test::stored(triangle), snap_test::stored({2.0F, 2.0F}), standardWood(), host).ok());
}

TEST(ConstructionValidator, WallChainClosingAcrossTheChainFails) {
	ConstraintConfig	  cfg = defaults();
	ConstructionWorld	  world;
	FoundationId		  host = hostFoundation(world);
	ConstructionValidator validator(cfg, world, construction::test::drawing::landingFrame());
	// The closing segment runs along y = 4 and crosses the third segment at (6, 4).
	const std::vector<Vec2> chain = {{2.0F, 4.0F}, {2.0F, 10.0F}, {6.0F, 10.0F}, {6.0F, 2.0F}, {10.0F, 2.0F}, {10.0F, 4.0F}};
	const auto				r = validator.validateWallPoint(snap_test::stored(chain), snap_test::stored({2.0F, 4.0F}), standardWood(), host);
	EXPECT_EQ(r.code, ValidationCode::SelfIntersects);
	EXPECT_EQ(r.otherIndex, 2U);
}

TEST(ConstructionValidator, WallChainClosingCornerTooSharpFails) {
	ConstraintConfig	  cfg = defaults();
	ConstructionWorld	  world;
	FoundationId		  host = hostFoundation(world);
	ConstructionValidator validator(cfg, world, construction::test::drawing::landingFrame());
	// The closing corner at (2, 2) is about 14 degrees.
	const std::vector<Vec2> sliver = {{2.0F, 2.0F}, {10.0F, 2.0F}, {10.0F, 4.0F}};
	const auto				r = validator.validateWallPoint(snap_test::stored(sliver), snap_test::stored({2.0F, 2.0F}), standardWood(), host);
	EXPECT_EQ(r.code, ValidationCode::AngleTooSharp);
	EXPECT_EQ(r.vertexIndex, 0U);
}

TEST(ConstructionValidator, WallTwoPointChainBackOnItsStartFails) {
	ConstraintConfig	  cfg = defaults();
	ConstructionWorld	  world;
	FoundationId		  host = hostFoundation(world);
	ConstructionValidator validator(cfg, world, construction::test::drawing::landingFrame());
	const std::vector<Vec2> chain = {{2.0F, 2.0F}, {8.0F, 2.0F}};
	EXPECT_FALSE(closesWallChain(snap_test::stored(chain), snap_test::stored({2.0F, 2.0F})));
	EXPECT_EQ(validator.validateWallPoint(snap_test::stored(chain), snap_test::stored({2.0F, 2.0F}), standardWood(), host).code, ValidationCode::AngleTooSharp);
}

TEST(ConstructionValidator, WallChainOnAMiddleVertexFails) {
	ConstraintConfig	  cfg = defaults();
	ConstructionWorld	  world;
	FoundationId		  host = hostFoundation(world);
	ConstructionValidator validator(cfg, world, construction::test::drawing::landingFrame());
	const std::vector<Vec2> room = {{2.0F, 2.0F}, {8.0F, 2.0F}, {8.0F, 8.0F}, {2.0F, 8.0F}};
	EXPECT_FALSE(closesWallChain(snap_test::stored(room), snap_test::stored({8.0F, 2.0F})));
	EXPECT_EQ(validator.validateWallPoint(snap_test::stored(room), snap_test::stored({8.0F, 2.0F}), standardWood(), host).code, ValidationCode::SelfIntersects);
}

TEST(ConstructionValidator, WallBandInsideHostPasses) {
	ConstraintConfig	  cfg = defaults();
	ConstructionWorld	  world;
	FoundationId		  host = hostFoundation(world);
	ConstructionValidator validator(cfg, world, construction::test::drawing::landingFrame());
	// Centered well inside; the 0.1 m half-thickness band stays inside the ring.
	EXPECT_TRUE(validator.validateWallSegment(snap_test::stored({2.0F, 2.0F}), snap_test::stored({10.0F, 2.0F}), standardWood(), host).ok());
}

TEST(ConstructionValidator, WallBandPokingOutsideHostFails) {
	ConstraintConfig	  cfg = defaults();
	ConstructionWorld	  world;
	FoundationId		  host = hostFoundation(world);
	ConstructionValidator validator(cfg, world, construction::test::drawing::landingFrame());
	// Centerline ON the bottom edge (y = 0): the band's lower half (100 mm) hangs
	// outside the foundation, so containment must fail.
	auto r = validator.validateWallSegment(snap_test::stored({2.0F, 0.0F}), snap_test::stored({10.0F, 0.0F}), standardWood(), host);
	EXPECT_EQ(r.code, ValidationCode::NotContainedInHostFoundation);
}

TEST(ConstructionValidator, WallEndpointOutsideHostFails) {
	ConstraintConfig	  cfg = defaults();
	ConstructionWorld	  world;
	FoundationId		  host = hostFoundation(world);
	ConstructionValidator validator(cfg, world, construction::test::drawing::landingFrame());
	// One endpoint past the right edge (x = 14 > 12): clearly outside the host.
	auto r = validator.validateWallSegment(snap_test::stored({3.0F, 6.0F}), snap_test::stored({14.0F, 6.0F}), standardWood(), host);
	EXPECT_EQ(r.code, ValidationCode::NotContainedInHostFoundation);
}

// Tracing a wall along every foundation edge is the core build flow ("build walls
// all around its edges"). Each perimeter wall spans the two outer-face-flush mitered
// corners the WallTool's snap produces, so its full band sits ON the foundation and
// containment passes. This is the regression guard for "can't build walls along
// foundation edges": the validator stays strict (a raw on-edge centerline is still
// rejected, see WallBandPokingOutsideHostFails); the inset snap is what keeps the
// band inside.
TEST(ConstructionValidator, PerimeterWallsAlongEdgesAreContained) {
	ConstraintConfig	  cfg = defaults();
	ConstructionWorld	  world;
	FoundationId		  host = hostFoundation(world); // 12x12 axis-aligned
	ConstructionValidator validator(cfg, world, construction::test::drawing::landingFrame());

	const auto&		  ring = world.get(host)->ringMillimeters;
	const std::size_t n = ring.size();
	for (std::size_t i = 0; i < n; ++i) {
		const Vec2 a = geometry::dequantize(outerFaceFlushCorner(ring, i, standardWood().halfThicknessMm));
		const Vec2 b = geometry::dequantize(outerFaceFlushCorner(ring, (i + 1) % n, standardWood().halfThicknessMm));
		EXPECT_TRUE(validator.validateWallSegment(snap_test::stored(a), snap_test::stored(b), standardWood(), host).ok())
			<< "perimeter wall on edge " << i << " should be contained after outer-face-flush inset";
	}
}

TEST(ConstructionValidator, PerimeterWallsOnDiagonalEdgesAreContained) {
	ConstraintConfig  cfg = defaults();
	ConstructionWorld world;
	// A diamond host (square rotated 45 deg): every edge is diagonal, so the inward
	// offset is irrational and stresses the millimeter-rounding safety bias.
	std::vector<Vec2> diamond = {{12.0F, 0.0F}, {24.0F, 12.0F}, {12.0F, 24.0F}, {0.0F, 12.0F}};
	auto			  f = world.commitFoundation(construction::test::drawing::landingFrame(), construction::test::drawing::millimetersAt(diamond), "Wood");
	ASSERT_TRUE(f.ok());
	ConstructionValidator validator(cfg, world, construction::test::drawing::landingFrame());

	const auto&		  ring = world.get(f.id)->ringMillimeters;
	const std::size_t n = ring.size();
	for (std::size_t i = 0; i < n; ++i) {
		const Vec2 a = geometry::dequantize(outerFaceFlushCorner(ring, i, standardWood().halfThicknessMm));
		const Vec2 b = geometry::dequantize(outerFaceFlushCorner(ring, (i + 1) % n, standardWood().halfThicknessMm));
		EXPECT_TRUE(validator.validateWallSegment(snap_test::stored(a), snap_test::stored(b), standardWood(), f.id).ok())
			<< "diagonal perimeter wall on edge " << i << " should be contained";
	}
}

TEST(ConstructionValidator, PerimeterWallsOnAcuteCornerFoundationContained) {
	ConstraintConfig  cfg = defaults();
	ConstructionWorld world;
	// A tall isosceles triangle whose apex is a 30 deg interior corner (the legal
	// minimum, minCornerAngle). The outer-face-flush miter extends farthest from the
	// corner at the sharpest angle (d / sin(theta/2) ~ 3.9*d here), so this is the
	// worst case for the miter landing outside or the band poking out. All three
	// perimeter walls must still be contained.
	std::vector<Vec2> triangle = {{0.0F, 10.0F}, {-2.68F, 0.0F}, {2.68F, 0.0F}};
	auto			  f = world.commitFoundation(construction::test::drawing::landingFrame(), construction::test::drawing::millimetersAt(triangle), "Wood");
	ASSERT_TRUE(f.ok());
	ConstructionValidator validator(cfg, world, construction::test::drawing::landingFrame());

	const auto&		  ring = world.get(f.id)->ringMillimeters;
	const std::size_t n = ring.size();
	for (std::size_t i = 0; i < n; ++i) {
		const Vec2 a = geometry::dequantize(outerFaceFlushCorner(ring, i, standardWood().halfThicknessMm));
		const Vec2 b = geometry::dequantize(outerFaceFlushCorner(ring, (i + 1) % n, standardWood().halfThicknessMm));
		EXPECT_TRUE(validator.validateWallSegment(snap_test::stored(a), snap_test::stored(b), standardWood(), f.id).ok())
			<< "acute-corner perimeter wall on edge " << i << " should be contained";
	}
}

// Overlap / clearance / crossing all compare against existing committed walls, so
// they need the registry loaded to resolve the existing wall's thickness.
class WallVsExisting : public ::testing::Test {
  protected:
	void SetUp() override {
		ConstructionRegistry::Get().clear();
		ASSERT_TRUE(ConstructionRegistry::Get().load(constructionConfigFolder().string()))
			<< "load construction config from " << constructionConfigFolder().string();
	}
	void TearDown() override { ConstructionRegistry::Get().clear(); }
};

TEST_F(WallVsExisting, ParallelWallsAtClearancePass) {
	ConstraintConfig  cfg = defaults(); // minParallelClearance 0.8 m
	ConstructionWorld world;
	FoundationId	  host = hostFoundation(world);
	// Existing wall at y=2, Wood/Standard (0.2 m thick, faces at 1.9 and 2.1).
	ASSERT_TRUE(world.commitSegment(construction::test::drawing::landingFrame(), mm(2.0F, 2.0F), mm(10.0F, 2.0F), "Wood", "Standard", host, world.version()).ok());

	ConstructionValidator validator(cfg, world, construction::test::drawing::landingFrame());
	// New parallel wall whose near face is exactly 0.8 m from the existing near
	// face. Existing top face at y=2.1; new bottom face must be at 2.9, so the new
	// centerline (0.1 m half) sits at y=3.0. Face-to-face gap = 2.9 - 2.1 = 0.8 m.
	auto r = validator.validateWallSegment(snap_test::stored({2.0F, 3.0F}), snap_test::stored({10.0F, 3.0F}), standardWood(), host);
	EXPECT_TRUE(r.ok()) << "0.8 m face-to-face clearance should pass at threshold";
}

TEST_F(WallVsExisting, ParallelWallsBelowClearanceFail) {
	ConstraintConfig  cfg = defaults();
	ConstructionWorld world;
	FoundationId	  host = hostFoundation(world);
	ASSERT_TRUE(world.commitSegment(construction::test::drawing::landingFrame(), mm(2.0F, 2.0F), mm(10.0F, 2.0F), "Wood", "Standard", host, world.version()).ok());

	ConstructionValidator validator(cfg, world, construction::test::drawing::landingFrame());
	// New centerline at y=2.95: bottom face at 2.85, gap to existing top (2.1) is
	// 0.75 m < 0.8 m. Must reject.
	auto r = validator.validateWallSegment(snap_test::stored({2.0F, 2.95F}), snap_test::stored({10.0F, 2.95F}), standardWood(), host);
	EXPECT_EQ(r.code, ValidationCode::WallClearanceTooSmall);
}

namespace {

	// Points in a frame turned by `degrees` about `origin` (mm), rounded to the millimetre.
	struct TurnedFrame {
		geometry::Vec2d origin;
		double			alongX;
		double			alongY;

		TurnedFrame(geometry::Vec2d originMm, double degrees)
			: origin(originMm),
			  alongX(std::cos(degrees * std::numbers::pi / 180.0)),
			  alongY(std::sin(degrees * std::numbers::pi / 180.0)) {}

		[[nodiscard]] geometry::Vec2i64 at(double along, double across) const {
			return {std::llround(origin.x + alongX * along - alongY * across), std::llround(origin.y + alongY * along + alongX * across)};
		}
	};

	// Near the origin, and 1.98 km out, as far as one building reaches from where it began.
	const std::array<geometry::Vec2d, 2> kSweepOrigins{geometry::Vec2d{30000.0, 20000.0}, geometry::Vec2d{1400000.0, 1400000.0}};

	// Rotations every 7.3 degrees, all the way round: few enough for a sweep, and landing on odd angles.
	constexpr int	 kSweepTurns = 50;
	constexpr double kSweepTurnDegrees = 7.3;

	const ThicknessPreset& woodPreset(const std::string& name) {
		return *ConstructionRegistry::Get().getThicknessPreset("Wood", name);
	}

	ValidationResult validateSpan(
		const ConstructionWorld& world, geometry::Vec2i64 start, geometry::Vec2i64 end, FoundationId host, const ThicknessPreset& thickness = standardWood()
	) {
		return ConstructionValidator(defaults(), world, construction::test::drawing::landingFrame()).validateWallSegment(start, end, thickness, host);
	}

	ValidationCode spanCode(
		const ConstructionWorld& world, geometry::Vec2i64 start, geometry::Vec2i64 end, FoundationId host, const ThicknessPreset& thickness
	) {
		return ConstructionValidator(defaults(), world, construction::test::drawing::landingFrame()).validateWallSpan(start, end, thickness, host).code;
	}

	// The clearance's verdict on `world` with the chain through `points` committed into it, in one owner, judged whole.
	ClearanceVerdict judgeChain(
		const ConstructionWorld& world, const std::vector<geometry::Vec2i64>& points, FoundationId host, const ThicknessPreset& thickness = standardWood()
	) {
		ConstructionWorld			 after = world;
		std::vector<AddedWall>		 added;
		const std::uint64_t			 owner = after.version();
		for (std::size_t index = 0; index + 1 < points.size(); ++index) {
			EXPECT_TRUE(after.commitSegment(construction::test::drawing::landingFrame(), points[index], points[index + 1], "Wood", thickness.name, host, owner).ok());
			added.push_back({.start = points[index], .end = points[index + 1], .halfThicknessMm = thickness.halfThicknessMm, .host = host});
		}
		return ConstructionValidator(defaults(), world, construction::test::drawing::landingFrame()).checkWallClearance(after, added);
	}

	FoundationId wideFoundation(ConstructionWorld& world, const TurnedFrame& frame) {
		return world.commitFoundation(construction::test::drawing::landingFrame(), geometry::Ring{frame.at(-10000, -10000), frame.at(10000, -10000), frame.at(10000, 10000), frame.at(-10000, 10000)}, "Wood").id;
	}

} // namespace

// Two walls flush on the long edges of a rotated foundation, at rotations all the way round, near the origin and 2 km
// out: faces 0.6 to 0.79 m apart are refused at every rotation, alone and as the far side of a closed room; 0.8 m (the
// clearance, measured a few millimetres under it at some rotations) and more is taken at every one.
TEST_F(WallVsExisting, OppositeFlushWallsKeepTheClearanceAtEveryRotation) {
	const std::int64_t half = standardWood().halfThicknessMm;
	int				   judged = 0;
	int				   refused = 0;
	for (const geometry::Vec2d origin : kSweepOrigins) {
		for (int turn = 0; turn < kSweepTurns; ++turn) {
			const TurnedFrame frame(origin, turn * kSweepTurnDegrees);
			for (const std::int64_t gap : {600, 790, 800, 850}) {
				const double width = static_cast<double>(gap + 2 * (2 * half + snap_guides::kFlushInsetSafetyMm));
				ConstructionWorld  world;
				const FoundationId host =
					world.commitFoundation(construction::test::drawing::landingFrame(), geometry::Ring{frame.at(0, 0), frame.at(8000, 0), frame.at(8000, width), frame.at(0, width)}, "Wood").id;
				ASSERT_NE(host, kInvalidFoundation);
				const geometry::Ring&			 ring = world.get(host)->ringMillimeters;
				std::array<geometry::Vec2i64, 4> corners{};
				for (std::size_t index = 0; index < corners.size(); ++index) {
					corners[index] = outerFaceFlushCorner(ring, index, half);
				}
				ASSERT_TRUE(world.commitSegment(construction::test::drawing::landingFrame(), corners[0], corners[1], "Wood", "Standard", host, world.version()).ok());
				const ValidationResult alone = validateSpan(world, corners[2], corners[3], host);
				const ClearanceVerdict room = judgeChain(world, {corners[1], corners[2], corners[3], corners[0]}, host);
				const auto			   label = [&] {
					  return std::to_string(turn * kSweepTurnDegrees) + " degrees at " + std::to_string(origin.x) + ", gap " + std::to_string(gap);
				};
				if (gap < 800) {
					EXPECT_EQ(alone.code, ValidationCode::WallClearanceTooSmall) << label();
					EXPECT_FALSE(room.ok()) << label();
				} else {
					EXPECT_TRUE(alone.ok()) << label() << ": code " << static_cast<int>(alone.code);
					EXPECT_TRUE(room.ok()) << label();
				}
				judged += 2;
				refused += (alone.ok() ? 0 : 1) + (room.ok() ? 0 : 1);
			}
		}
	}
	EXPECT_EQ(judged, 800);
	EXPECT_EQ(refused, 400);
}

// A wall arriving at an 8 m wall at 30 to 150 degrees, at rotations all the way round, near the origin and 2 km out:
// its end 0.1 to 0.7 m short of the wall's face, nearest corner first, is refused; on the wall's line it joins it as a
// T; 0.8 and 1 m short it stands clear.
TEST_F(WallVsExisting, AWallEndShortOfAWallsFaceIsRefusedAtEveryAngle) {
	const std::int64_t half = standardWood().halfThicknessMm;
	int				   judged = 0;
	int				   refused = 0;
	for (const geometry::Vec2d origin : kSweepOrigins) {
		for (int turn = 0; turn < kSweepTurns; turn += 2) {
			const TurnedFrame  frame(origin, turn * kSweepTurnDegrees);
			ConstructionWorld  world;
			const FoundationId host = wideFoundation(world, frame);
			ASSERT_TRUE(world.commitSegment(construction::test::drawing::landingFrame(), frame.at(-4000, 0), frame.at(4000, 0), "Wood", "Standard", host, world.version()).ok());
			for (int degrees = 30; degrees <= 150; degrees += 20) {
				const double angle = degrees * std::numbers::pi / 180.0;
				for (const std::int64_t gap : {-1, 100, 400, 700, 800, 1000}) {
					const double			cornerReach = static_cast<double>(half) * std::abs(std::cos(angle));
					const double			across = gap < 0 ? 0.0 : static_cast<double>(half + gap) + cornerReach;
					const geometry::Vec2i64 end = frame.at(0, across);
					const geometry::Vec2i64 start = frame.at(3000.0 * std::cos(angle), across + 3000.0 * std::sin(angle));
					const ValidationResult	result = validateSpan(world, start, end, host);
					const auto				label = [&] {
						 return std::to_string(turn * kSweepTurnDegrees) + " degree turn at " + std::to_string(origin.x) + ", arriving at " +
								std::to_string(degrees) + ", gap " + std::to_string(gap);
					};
					if (gap > 0 && gap < 800) {
						EXPECT_EQ(result.code, ValidationCode::WallClearanceTooSmall) << label();
					} else {
						EXPECT_TRUE(result.ok()) << label() << ": code " << static_cast<int>(result.code);
					}
					++judged;
					refused += result.ok() ? 0 : 1;
				}
			}
		}
	}
	EXPECT_EQ(judged, 2100);
	EXPECT_EQ(refused, 1050);
}

// A 0.7 m stub square to a wall, at rotations all the way round, is taken whichever end it is drawn from: from open
// floor into the wall, or out of the wall onto open floor. Its free end is 0.6 m from the wall's face, but that wall
// is the one the stub joins, so there is no gap.
TEST_F(WallVsExisting, AShortStubIsTakenDrawnEitherWay) {
	const geometry::Vec2d origin = kSweepOrigins[0];
	for (int turn = 0; turn < kSweepTurns; ++turn) {
		const TurnedFrame  frame(origin, turn * kSweepTurnDegrees);
		ConstructionWorld  world;
		const FoundationId host = wideFoundation(world, frame);
		ASSERT_TRUE(world.commitSegment(construction::test::drawing::landingFrame(), frame.at(-4000, 0), frame.at(4000, 0), "Wood", "Standard", host, world.version()).ok());
		const ConstructionValidator validator(defaults(), world, construction::test::drawing::landingFrame());
		const ::cedar::Vec2			onTheWall = geometry::dequantize(frame.at(0, 0));
		const ::cedar::Vec2			onTheFloor = geometry::dequantize(frame.at(0, 700));
		for (const bool intoTheWall : {true, false}) {
			const ::cedar::Vec2 from = intoTheWall ? onTheFloor : onTheWall;
			const ::cedar::Vec2 to = intoTheWall ? onTheWall : onTheFloor;
			const auto			label = [&] {
				 return std::to_string(turn * kSweepTurnDegrees) + " degrees, " + (intoTheWall ? "drawn into the wall" : "drawn out of it");
			};
			EXPECT_TRUE(validator.validateWallPoint(geometry::Ring{}, snap_test::stored(from), standardWood(), host).ok()) << label() << ": the first point";
			EXPECT_TRUE(validator.validateWallPoint(snap_test::stored(std::vector<Vec2>{from}), snap_test::stored(to), standardWood(), host).ok()) << label() << ": the second point";
			EXPECT_TRUE(validator.validateWallSegment(snap_test::stored(from), snap_test::stored(to), standardWood(), host).ok()) << label() << ": the stub";
		}
	}
}

// Gaps that are corners of joined walls, at rotations all the way round: a partition landing on a wall half a metre
// from where the wall goes on straight, or bends by 30 degrees, with a third wall leaving that junction on the other
// side at 45 degrees. Taken. The same partition half a metre from where the wall turns a right angle runs side by side
// with the wall it turns into, and is refused.
TEST_F(WallVsExisting, GapsThatAreCornersOfJoinedWallsAreTakenAndSlotsAreNot) {
	const geometry::Vec2d origin = kSweepOrigins[0];
	int					  judged = 0;
	int					  refused = 0;
	for (int turn = 0; turn < kSweepTurns; ++turn) {
		const TurnedFrame frame(origin, turn * kSweepTurnDegrees);
		const auto		  judge = [&](double bendDegrees, double otherSideDegrees) {
			 ConstructionWorld	world;
			 const FoundationId host = wideFoundation(world, frame);
			 const double		bend = bendDegrees * std::numbers::pi / 180.0;
			 EXPECT_TRUE(world.commitSegment(construction::test::drawing::landingFrame(), frame.at(-5000, 0), frame.at(0, 0), "Wood", "Standard", host, world.version()).ok());
			 EXPECT_TRUE(world.commitSegment(construction::test::drawing::landingFrame(), frame.at(0, 0), frame.at(4000 * std::cos(bend), 4000 * std::sin(bend)), "Wood", "Standard", host, world.version()).ok());
			 const double other = otherSideDegrees * std::numbers::pi / 180.0;
			 EXPECT_TRUE(world.commitSegment(construction::test::drawing::landingFrame(), frame.at(0, 0), frame.at(3000 * std::cos(other), -3000 * std::sin(other)), "Wood", "Standard", host, world.version()).ok());
			 const ValidationCode code = validateSpan(world, frame.at(-500, 3000), frame.at(-500, 0), host).code;
			 ++judged;
			 refused += code == ValidationCode::Ok ? 0 : 1;
			 return code;
		};
		const auto label = [&] { return std::to_string(turn * kSweepTurnDegrees) + " degrees"; };
		EXPECT_EQ(judge(0.0, 45.0), ValidationCode::Ok) << label() << ": the wall going on straight";
		EXPECT_EQ(judge(30.0, 45.0), ValidationCode::Ok) << label() << ": the wall bending by 30 degrees";
		EXPECT_EQ(judge(90.0, 45.0), ValidationCode::WallClearanceTooSmall) << label() << ": the wall turning a right angle";
	}
	EXPECT_EQ(judged, 150);
	EXPECT_EQ(refused, 50);
}

// A room's corner cut by a short last wall: the wall before it comes within the clearance of the room's first wall.
// The room closed is taken, judged whole, at rotations all the way round; the chain stopping one wall short leaves two
// free ends within the clearance of each other's walls, and is refused.
TEST_F(WallVsExisting, ARoomsShortLastWallClosesTheGapTheWallBeforeItLeaves) {
	const geometry::Vec2d origin = kSweepOrigins[0];
	int					  judged = 0;
	int					  refused = 0;
	for (int turn = 0; turn < kSweepTurns; ++turn) {
		const TurnedFrame  frame(origin, turn * kSweepTurnDegrees);
		ConstructionWorld  world;
		const FoundationId host =
			world.commitFoundation(construction::test::drawing::landingFrame(), geometry::Ring{frame.at(-1000, -1000), frame.at(8000, -1000), frame.at(8000, 8000), frame.at(-1000, 8000)}, "Wood").id;
		const std::vector<geometry::Vec2i64> room{frame.at(400, 0), frame.at(6000, 0), frame.at(6000, 6000), frame.at(0, 6000), frame.at(0, 400)};
		std::vector<geometry::Vec2i64>		 closed = room;
		closed.push_back(room.front());
		const auto label = [&] { return std::to_string(turn * kSweepTurnDegrees) + " degrees"; };
		const bool closedTaken = judgeChain(world, closed, host).ok();
		const bool openTaken = judgeChain(world, room, host).ok();
		EXPECT_TRUE(closedTaken) << label();
		EXPECT_FALSE(openTaken) << label();
		judged += 2;
		refused += (closedTaken ? 0 : 1) + (openTaken ? 0 : 1);
	}
	EXPECT_EQ(judged, 100);
	EXPECT_EQ(refused, 50);
}

// A room on a 6 m by 4 m foundation against a wall already standing along its west side, its south-west corner cut by a
// 0.85 m wall from 0.6 m up that wall to 0.6 m along the south wall. As a set the walls leave a gap, whatever the order
// they are drawn in: the standing west wall runs on past the cut to the corner, and its free end there stands 0.6 m
// from the end of the south wall, a 0.5 m slot between their faces into the pocket behind the cut. The same room drawn as one chain with
// no wall standing has no wall past the cut, and is taken.
TEST_F(WallVsExisting, ACutCornerAgainstAStandingWallLeavesItsEndPastTheCut) {
	for (const double degrees : {0.0, 28.7}) {
		const TurnedFrame  frame(kSweepOrigins[0], degrees);
		ConstructionWorld  world;
		const FoundationId host =
			world.commitFoundation(construction::test::drawing::landingFrame(), geometry::Ring{frame.at(-3000, -2000), frame.at(3000, -2000), frame.at(3000, 2000), frame.at(-3000, 2000)}, "Wood").id;
		const geometry::Vec2i64 northWest = frame.at(-2900, -1900);
		const geometry::Vec2i64 southWest = frame.at(-2900, 1900);
		const geometry::Vec2i64 northEast = frame.at(2900, -1900);
		const geometry::Vec2i64 southEast = frame.at(2900, 1900);
		const geometry::Vec2i64 alongTheSouthWall = frame.at(-2300, 1900);
		const geometry::Vec2i64 upTheWestWall = frame.at(-2900, 1300);
		const std::string		label = std::to_string(degrees) + " degrees";

		EXPECT_TRUE(judgeChain(world, {northWest, northEast, southEast, alongTheSouthWall, upTheWestWall, northWest}, host).ok()) << label;

		ASSERT_TRUE(world.commitSegment(construction::test::drawing::landingFrame(), northWest, southWest, "Wood", "Standard", host, world.version()).ok());
		ConstructionWorld			   after = world;
		const std::vector<geometry::Vec2i64> chain{northEast, southEast, alongTheSouthWall, upTheWestWall};
		std::vector<AddedWall>		   added;
		for (std::size_t index = 0; index + 1 < chain.size(); ++index) {
			ASSERT_TRUE(after.commitSegment(construction::test::drawing::landingFrame(), chain[index], chain[index + 1], "Wood", "Standard", host, after.version()).ok());
			added.push_back({.start = chain[index], .end = chain[index + 1], .halfThicknessMm = standardWood().halfThicknessMm, .host = host});
		}
		const ClearanceVerdict verdict = ConstructionValidator(defaults(), world, construction::test::drawing::landingFrame()).checkWallClearance(after, added);
		ASSERT_EQ(verdict.gaps.size(), 1U) << label;
		const auto ends = [&](SegmentId id) {
			const WallSegment* wall = after.getSegment(id);
			std::array<geometry::Vec2i64, 2> points{after.getVertex(wall->v0)->millimeters, after.getVertex(wall->v1)->millimeters};
			std::ranges::sort(points, {}, [](const geometry::Vec2i64& point) { return std::pair{point.x, point.y}; });
			return points;
		};
		const auto sorted = [](geometry::Vec2i64 first, geometry::Vec2i64 second) {
			std::array<geometry::Vec2i64, 2> points{first, second};
			std::ranges::sort(points, {}, [](const geometry::Vec2i64& point) { return std::pair{point.x, point.y}; });
			return points;
		};
		const std::array<std::array<geometry::Vec2i64, 2>, 2> expected{sorted(upTheWestWall, southWest), sorted(southEast, alongTheSouthWall)};
		const auto [one, other] = verdict.gaps.front();
		EXPECT_TRUE((ends(one) == expected[0] && ends(other) == expected[1]) || (ends(one) == expected[1] && ends(other) == expected[0]))
			<< label << ": the west wall past the cut and the south wall";
	}
}

// Ground a wall stands in is no gap, at rotations all the way round, near the origin and 2 km out, for every
// thickness. Partitions meeting an 8 m wall from either side, the second 0.3 to 0.9 m along from the first, are taken
// in either order; on the same side of it they leave a slot between them, and are refused. The span's own rules take
// them too. Heavy ones 0.3 m along are left out of that: their joins take exactly 0.3 m of the wall, so rounding to the
// millimetre decides it (APartitionTooCloseToAnotherJoinSaysSo has it unrotated).
TEST_F(WallVsExisting, PartitionsStaggeredAcrossAWallAreTakenAndOnOneSideAreNot) {
	int judged = 0;
	int refused = 0;
	for (const std::string& preset : {std::string{"Light"}, std::string{"Standard"}, std::string{"Heavy"}}) {
		const ThicknessPreset& thickness = woodPreset(preset);
		for (const geometry::Vec2d origin : kSweepOrigins) {
			for (int turn = 0; turn < kSweepTurns; ++turn) {
				const TurnedFrame  frame(origin, turn * kSweepTurnDegrees);
				ConstructionWorld  world;
				const FoundationId host = wideFoundation(world, frame);
				ASSERT_TRUE(world.commitSegment(construction::test::drawing::landingFrame(), frame.at(0, 0), frame.at(8000, 0), "Wood", preset, host, world.version()).ok());
				for (const double offset : {300.0, 500.0, 700.0, 900.0}) {
					const geometry::Vec2i64 first = frame.at(3000, 0);
					const geometry::Vec2i64 second = frame.at(3000 + offset, 0);
					const auto				label = [&] {
						 return preset + ", " + std::to_string(turn * kSweepTurnDegrees) + " degrees at " + std::to_string(origin.x) + ", " +
								std::to_string(offset) + " mm along";
					};
					ConstructionWorld above = world;
					ASSERT_TRUE(above.commitSegment(construction::test::drawing::landingFrame(), frame.at(3000, 3000), first, "Wood", preset, host, above.version()).ok());
					const bool		  belowTaken = judgeChain(above, {frame.at(3000 + offset, -3000), second}, host, thickness).ok();
					EXPECT_TRUE(belowTaken) << label() << ": below";
					const bool roomIsExact = offset == 2.0 * static_cast<double>(thickness.halfThicknessMm);
					if (!roomIsExact) {
						EXPECT_EQ(spanCode(above, frame.at(3000 + offset, -3000), second, host, thickness), ValidationCode::Ok) << label() << ": below";
					}
					ConstructionWorld below = world;
					ASSERT_TRUE(below.commitSegment(construction::test::drawing::landingFrame(), frame.at(3000 + offset, -3000), second, "Wood", preset, host, below.version()).ok());
					const bool aboveTaken = judgeChain(below, {frame.at(3000, 3000), first}, host, thickness).ok();
					EXPECT_TRUE(aboveTaken) << label() << ": above, drawn second";
					if (!roomIsExact) {
						EXPECT_EQ(spanCode(below, frame.at(3000, 3000), first, host, thickness), ValidationCode::Ok) << label() << ": above, drawn second";
					}
					const bool slot = offset - 2.0 * static_cast<double>(thickness.halfThicknessMm) < 800.0;
					const bool sameSideTaken = judgeChain(above, {frame.at(3000 + offset, 3000), second}, host, thickness).ok();
					EXPECT_EQ(sameSideTaken, !slot) << label() << ": same side";
					judged += 3;
					refused += (belowTaken ? 0 : 1) + (aboveTaken ? 0 : 1) + (sameSideTaken ? 0 : 1);
				}
			}
		}
	}
	EXPECT_EQ(judged, 3600);
	EXPECT_EQ(refused, 1200);
}

// A room built against another room's outside wall off its corner, its first wall a few tenths of a metre from the
// other room's wall in line with it: the other room's wall the two meet stands in the ground between them, so it is
// no gap, at rotations all the way round, near the origin and 2 km out, for every thickness. A partition in the first
// room as near the corner on the same side, along the room's wall, leaves a slot, and is refused.
TEST_F(WallVsExisting, ARoomAgainstAnotherRoomsWallOffItsCornerIsTakenAndAPartitionAsNearInsideIsNot) {
	int judged = 0;
	int refused = 0;
	for (const std::string& preset : {std::string{"Light"}, std::string{"Standard"}, std::string{"Heavy"}}) {
		const ThicknessPreset& thickness = woodPreset(preset);
		const double		   half = static_cast<double>(thickness.halfThicknessMm);
		for (const geometry::Vec2d origin : kSweepOrigins) {
			for (int turn = 0; turn < kSweepTurns; ++turn) {
				const TurnedFrame  frame(origin, turn * kSweepTurnDegrees);
				ConstructionWorld  world;
				const FoundationId host = wideFoundation(world, frame);
				const std::array<geometry::Vec2i64, 4> room{frame.at(0, 0), frame.at(5000, 0), frame.at(5000, 4000), frame.at(0, 4000)};
				for (std::size_t index = 0; index < room.size(); ++index) {
					ASSERT_TRUE(world.commitSegment(construction::test::drawing::landingFrame(), room[index], room[(index + 1) % room.size()], "Wood", preset, host, 1).ok());
				}
				for (const double gap : {100.0, 400.0, 700.0}) {
					const double offset = gap + 2.0 * half;
					const auto	 label = [&] {
						  return preset + ", " + std::to_string(turn * kSweepTurnDegrees) + " degrees at " + std::to_string(origin.x) + ", gap " +
								 std::to_string(gap);
					};
					const bool roomTaken =
						judgeChain(world, {frame.at(5000, offset), frame.at(9000, offset), frame.at(9000, 6000), frame.at(5000, 6000)}, host, thickness).ok();
					const bool partitionTaken = judgeChain(world, {frame.at(5000 - offset, 3000), frame.at(5000 - offset, 0)}, host, thickness).ok();
					EXPECT_TRUE(roomTaken) << label() << ": the room against the wall";
					EXPECT_FALSE(partitionTaken) << label() << ": the partition beside the room's wall";
					judged += 2;
					refused += (roomTaken ? 0 : 1) + (partitionTaken ? 0 : 1);
				}
			}
		}
	}
	EXPECT_EQ(judged, 1800);
	EXPECT_EQ(refused, 900);
}

// A room split in two by a dividing wall, a partition in the west half meeting it: a partition in the east half meeting
// it 0.3 to 0.9 m along from the first is taken, the dividing wall standing in the ground between them, at rotations
// all the way round, for every thickness. The span's own rules take it too, Heavy at 0.3 m left out as above.
TEST_F(WallVsExisting, PartitionsMeetingAPartitionFromEitherSideAreTaken) {
	const geometry::Vec2d origin = kSweepOrigins[0];
	int					  judged = 0;
	int					  refused = 0;
	for (const std::string& preset : {std::string{"Light"}, std::string{"Standard"}, std::string{"Heavy"}}) {
		const ThicknessPreset& thickness = woodPreset(preset);
		for (int turn = 0; turn < kSweepTurns; ++turn) {
			const TurnedFrame  frame(origin, turn * kSweepTurnDegrees);
			ConstructionWorld  world;
			const FoundationId host = wideFoundation(world, frame);
			const std::array<geometry::Vec2i64, 4> room{frame.at(0, 0), frame.at(10000, 0), frame.at(10000, 6000), frame.at(0, 6000)};
			for (std::size_t index = 0; index < room.size(); ++index) {
				ASSERT_TRUE(world.commitSegment(construction::test::drawing::landingFrame(), room[index], room[(index + 1) % room.size()], "Wood", preset, host, 1).ok());
			}
			ASSERT_TRUE(world.commitSegment(construction::test::drawing::landingFrame(), frame.at(5000, 0), frame.at(5000, 6000), "Wood", preset, host, 2).ok());
			ASSERT_TRUE(world.commitSegment(construction::test::drawing::landingFrame(), frame.at(0, 3000), frame.at(5000, 3000), "Wood", preset, host, 3).ok());
			for (const double offset : {300.0, 600.0, 900.0}) {
				const bool taken = judgeChain(world, {frame.at(10000, 3000 + offset), frame.at(5000, 3000 + offset)}, host, thickness).ok();
				EXPECT_TRUE(taken) << preset << ", " << turn * kSweepTurnDegrees << " degrees, " << offset << " mm along";
				// From inside the room: its far wall runs along the foundation's edge, half off it.
				if (offset != 2.0 * static_cast<double>(thickness.halfThicknessMm)) {
					EXPECT_EQ(spanCode(world, frame.at(8000, 3000 + offset), frame.at(5000, 3000 + offset), host, thickness), ValidationCode::Ok)
						<< preset << ", " << turn * kSweepTurnDegrees << " degrees, " << offset << " mm along";
				}
				++judged;
				refused += taken ? 0 : 1;
			}
		}
	}
	EXPECT_EQ(judged, 450);
	EXPECT_EQ(refused, 0);
}

TEST_F(WallVsExisting, OverlappingWallsFail) {
	ConstraintConfig  cfg = defaults();
	ConstructionWorld world;
	FoundationId	  host = hostFoundation(world);
	ASSERT_TRUE(world.commitSegment(construction::test::drawing::landingFrame(), mm(2.0F, 6.0F), mm(10.0F, 6.0F), "Wood", "Standard", host, world.version()).ok());

	ConstructionValidator validator(cfg, world, construction::test::drawing::landingFrame());
	// A wall running right on top of the existing one (same centerline, parallel):
	// the bands coincide, a clear overlap. Offset slightly in x so they don't share
	// an endpoint vertex (which would make them "joined" and exempt).
	auto r = validator.validateWallSegment(snap_test::stored({3.0F, 6.0F}), snap_test::stored({9.0F, 6.0F}), standardWood(), host);
	EXPECT_EQ(r.code, ValidationCode::WallsOverlap);
}

TEST_F(WallVsExisting, CrossingWallsReportXCrossing) {
	ConstraintConfig  cfg = defaults();
	ConstructionWorld world;
	FoundationId	  host = hostFoundation(world);
	// Existing horizontal wall.
	ASSERT_TRUE(world.commitSegment(construction::test::drawing::landingFrame(), mm(2.0F, 6.0F), mm(10.0F, 6.0F), "Wood", "Standard", host, world.version()).ok());

	ConstructionValidator validator(cfg, world, construction::test::drawing::landingFrame());
	// A vertical wall whose centerline properly crosses the existing one's interior.
	auto r = validator.validateWallSegment(snap_test::stored({6.0F, 2.0F}), snap_test::stored({6.0F, 10.0F}), standardWood(), host);
	EXPECT_EQ(r.code, ValidationCode::XCrossing);
}

TEST_F(WallVsExisting, JoinedWallsAtJunctionPass) {
	ConstraintConfig  cfg = defaults();
	ConstructionWorld world;
	FoundationId	  host = hostFoundation(world);
	// Existing wall ends at the shared vertex (6,6).
	ASSERT_TRUE(world.commitSegment(construction::test::drawing::landingFrame(), mm(2.0F, 6.0F), mm(6.0F, 6.0F), "Wood", "Standard", host, world.version()).ok());

	ConstructionValidator validator(cfg, world, construction::test::drawing::landingFrame());
	// New wall starts at the same vertex and turns 90 deg up. Their bands meet at
	// the junction (gap zero) but joining is allowed: must pass.
	auto r = validator.validateWallSegment(snap_test::stored({6.0F, 6.0F}), snap_test::stored({6.0F, 10.0F}), standardWood(), host);
	EXPECT_TRUE(r.ok()) << "walls joined at a junction must be exempt from overlap/clearance";
}

TEST_F(WallVsExisting, TJunctionOnExistingInteriorPasses) {
	ConstraintConfig  cfg = defaults();
	ConstructionWorld world;
	FoundationId	  host = hostFoundation(world);
	// Existing horizontal wall (2,6)->(10,6), Wood/Standard. Its vertices are the
	// two endpoints; (6,6) is interior, NOT a stored vertex.
	ASSERT_TRUE(world.commitSegment(construction::test::drawing::landingFrame(), mm(2.0F, 6.0F), mm(10.0F, 6.0F), "Wood", "Standard", host, world.version()).ok());

	ConstructionValidator validator(cfg, world, construction::test::drawing::landingFrame());
	// A perpendicular wall whose lower endpoint lands ON the existing wall's
	// interior at (6,6) and rises to (6,10). The two bands necessarily touch at
	// that junction, but it is a legitimate T-junction (commitSegment splits the
	// host there), so it must be exempt from overlap/clearance and PASS -- not be
	// mis-rejected as WallsOverlap the way a shared-endpoint join is exempt.
	auto r = validator.validateWallSegment(snap_test::stored({6.0F, 6.0F}), snap_test::stored({6.0F, 10.0F}), standardWood(), host);
	EXPECT_TRUE(r.ok()) << "T-junction (endpoint on existing interior) must pass; got code " << static_cast<int>(r.code);
}

TEST_F(WallVsExisting, ParallelOverlapStillFailsDespiteTouchingJunction) {
	ConstraintConfig  cfg = defaults();
	ConstructionWorld world;
	FoundationId	  host = hostFoundation(world);
	// Existing horizontal wall (2,6)->(10,6).
	ASSERT_TRUE(world.commitSegment(construction::test::drawing::landingFrame(), mm(2.0F, 6.0F), mm(10.0F, 6.0F), "Wood", "Standard", host, world.version()).ok());

	ConstructionValidator validator(cfg, world, construction::test::drawing::landingFrame());
	// A wall collinear with the existing one and overlapping it along its length
	// (4,6)->(8,6): same line, bands fully coincident. intersectSegments reports
	// CollinearOverlap (not EndpointTouch), so the T-junction exemption must NOT
	// fire and the overlap must still be rejected.
	auto r = validator.validateWallSegment(snap_test::stored({4.0F, 6.0F}), snap_test::stored({8.0F, 6.0F}), standardWood(), host);
	EXPECT_EQ(r.code, ValidationCode::WallsOverlap);
}

// A wall arriving at the wall (2,6)->(10,6) from above at angles from 0.5 to 179.5 degrees, its end `offset` mm
// off that wall's centre line (negative: short of it, positive: past it). Within sqrt(2) mm it joins when it
// makes the junction angle with both halves of the wall, 30 to 150 degrees as drawn, and is refused as a tight
// corner otherwise, exact touches included. The first whole millimetre beyond the rounding is refused, past as
// a crossing and short as an overlap of the bands.
TEST_F(WallVsExisting, AWallEndJoinsWithinTheRoundingAtTheJunctionAngle) {
	for (const double degrees : {0.5, 1.0, 5.0, 10.0, 20.0, 29.0, 30.0, 45.0, 90.0, 120.0, 150.0, 151.0, 160.0, 175.0, 179.5}) {
		for (const std::int64_t offset : {-50, -3, -2, -1, 0, 1, 2, 3}) {
			ConstructionWorld world;
			const FoundationId host = hostFoundation(world);
			ASSERT_TRUE(world.commitSegment(construction::test::drawing::landingFrame(), {2000, 6000}, {10000, 6000}, "Wood", "Standard", host, world.version()).ok());
			const geometry::Vec2i64 end{6000, 6000 - offset};
			const double			angle = degrees * std::numbers::pi / 180.0;
			const geometry::Vec2i64 start{
				end.x + static_cast<std::int64_t>(std::lround(4000.0 * std::cos(angle))), end.y + static_cast<std::int64_t>(std::lround(4000.0 * std::sin(angle)))
			};
			const ValidationResult result =
				ConstructionValidator(defaults(), world, construction::test::drawing::landingFrame()).validateWallSegment(start, end, standardWood(), host);
			const std::string label = std::to_string(degrees) + " degrees, " + std::to_string(offset) + " mm";
			if (std::abs(offset) <= 1 && degrees >= 30.0 && degrees <= 150.0) {
				EXPECT_TRUE(result.ok()) << label << ": code " << static_cast<int>(result.code);
				const SegmentCommitResult commit = world.commitSegment(construction::test::drawing::landingFrame(), start, end, "Wood", "Standard", host, world.version());
				ASSERT_TRUE(commit.ok()) << label;
				EXPECT_EQ(commit.createdSegments.size(), 3U) << label << ": the wall split at the end";
				const VertexId joint = world.vertexAt(construction::test::drawing::at(end));
				ASSERT_NE(joint, kInvalidVertex) << label;
				EXPECT_EQ(world.getVertex(joint)->segments.size(), 3U) << label;
			} else if (std::abs(offset) <= 1) {
				EXPECT_EQ(result.code, ValidationCode::AngleTooSharp) << label;
			} else if (offset > 0) {
				EXPECT_EQ(result.code, ValidationCode::XCrossing) << label;
				EXPECT_EQ(world.commitSegment(construction::test::drawing::landingFrame(), start, end, "Wood", "Standard", host, world.version()).status, SegmentStatus::XCrossing) << label;
			} else {
				EXPECT_EQ(result.code, ValidationCode::WallsOverlap) << label;
			}
		}
	}
}

// Walls that rest an end on another within the rounding and then run along it: half a degree off a wall flush
// at 28.7 degrees, its bands overlapping for metres; one a millimetre beside a wall for 7 m; one that starts a
// millimetre beside a wall and crosses it 1.5 m on. Each joins at one point, at far less than the junction angle.
TEST_F(WallVsExisting, AWallJoiningAtAShallowAngleIsATightCorner) {
	ConstructionWorld  world;
	const FoundationId host = hostFoundation(world);
	ASSERT_TRUE(world.commitSegment(construction::test::drawing::landingFrame(), {40, 138}, {3371, 1961}, "Wood", "Standard", host, world.version()).ok());
	ASSERT_TRUE(world.commitSegment(construction::test::drawing::landingFrame(), {2000, 6000}, {10000, 6000}, "Wood", "Standard", host, world.version()).ok());
	const ConstructionValidator validator(defaults(), world, construction::test::drawing::landingFrame());
	const auto					code = [&](geometry::Vec2i64 start, geometry::Vec2i64 end) {
		 return validator.validateWallSegment(start, end, standardWood(), host).code;
	};
	EXPECT_EQ(code({706, 503}, {2888, 1722}), ValidationCode::AngleTooSharp);
	EXPECT_EQ(code({3000, 6001}, {10000, 6001}), ValidationCode::AngleTooSharp);
	EXPECT_EQ(code({3000, 6001}, {9000, 5997}), ValidationCode::AngleTooSharp);
}

// The join tolerance on a diagonal: (501, 499) and (502, 500) are sqrt(2) mm from the line from (0, 0) to
// (1000, 1000), on it to within the rounding, and a wall ending there joins it; (502, 499) is not.
TEST_F(WallVsExisting, TheJoinToleranceOnADiagonalIsTheRounding) {
	EXPECT_TRUE(restsOnWallInterior({501, 499}, {0, 0}, {1000, 1000}));
	EXPECT_TRUE(restsOnWallInterior({502, 500}, {0, 0}, {1000, 1000}));
	EXPECT_FALSE(restsOnWallInterior({502, 499}, {0, 0}, {1000, 1000}));
	EXPECT_FALSE(restsOnWallInterior({501, 498}, {0, 0}, {1000, 1000}));
	for (const geometry::Vec2i64 end : {geometry::Vec2i64{501, 499}, geometry::Vec2i64{502, 500}}) {
		ConstructionWorld  world;
		const FoundationId host = hostFoundation(world);
		ASSERT_TRUE(world.commitSegment(construction::test::drawing::landingFrame(), {1000, 1000}, {2000, 2000}, "Wood", "Standard", host, world.version()).ok());
		const geometry::Vec2i64 offset{1000, 1000};
		ASSERT_TRUE(world.commitSegment(construction::test::drawing::landingFrame(), end + offset, end + offset + geometry::Vec2i64{1000, -1000}, "Wood", "Standard", host, world.version()).ok());
		const VertexId joint = world.vertexAt(construction::test::drawing::at(end + offset));
		ASSERT_NE(joint, kInvalidVertex);
		EXPECT_EQ(world.getVertex(joint)->segments.size(), 3U) << end.x << ", " << end.y;
	}
}

// A wall from (0, 0) to (10000, 0) split at (5000, 1): (2500, -1) is a millimetre from the line the wall was drawn
// as and rests on it, though it is 1.5 mm from the piece (0, 0) to (5000, 1) and would rest on nothing measured
// against the piece.
TEST(ConstructionValidator, AnEndRestsOnTheLineAWallWasDrawnAsNotOnThePieceASplitLeft) {
	ConstructionWorld  world;
	const FoundationId host = world.commitFoundation(construction::test::drawing::landingFrame(), geometry::Ring{{-1000, -5000}, {11000, -5000}, {11000, 5000}, {-1000, 5000}}, "Wood").id;
	ASSERT_TRUE(world.commitSegment(construction::test::drawing::landingFrame(), {0, 0}, {10000, 0}, "Wood", "Standard", host, world.version()).ok());
	ASSERT_TRUE(world.commitSegment(construction::test::drawing::landingFrame(), {5000, 3000}, {5000, 1}, "Wood", "Standard", host, world.version()).ok());
	const VertexId	   origin = world.vertexAt(construction::test::drawing::at({0, 0}));
	const VertexId	   joint = world.vertexAt(construction::test::drawing::at({5000, 1}));
	const WallSegment* piece = nullptr;
	for (const WallSegment& wall : world.segments()) {
		if ((wall.v0 == origin && wall.v1 == joint) || (wall.v0 == joint && wall.v1 == origin)) {
			piece = &wall;
		}
	}
	ASSERT_NE(piece, nullptr) << "the wall split at (5000, 1)";
	EXPECT_FALSE(restsOnWallInterior({2500, -1}, {0, 0}, {5000, 1}));
	EXPECT_TRUE(restsOnWallInterior({2500, -1}, world, construction::test::drawing::landingFrame(), *piece));
}

// The same end to end: a wall ending at (3500, 5999), on the line of a wall split at (6000, 6001) but off the
// piece it lands on, validates and joins there.
TEST_F(WallVsExisting, AWallEndingOnTheDrawnLineOfASplitWallJoinsIt) {
	ConstructionWorld  world;
	const FoundationId host = hostFoundation(world);
	ASSERT_TRUE(world.commitSegment(construction::test::drawing::landingFrame(), {1000, 6000}, {11000, 6000}, "Wood", "Standard", host, world.version()).ok());
	ASSERT_TRUE(world.commitSegment(construction::test::drawing::landingFrame(), {6000, 9000}, {6000, 6001}, "Wood", "Standard", host, world.version()).ok());
	ASSERT_NE(world.vertexAt(construction::test::drawing::at({6000, 6001})), kInvalidVertex);
	const geometry::Vec2i64 end{3500, 5999};
	const ValidationResult	result =
		ConstructionValidator(defaults(), world, construction::test::drawing::landingFrame()).validateWallSegment({3500, 3000}, end, standardWood(), host);
	EXPECT_TRUE(result.ok()) << "code " << static_cast<int>(result.code);
	ASSERT_TRUE(world.commitSegment(construction::test::drawing::landingFrame(), {3500, 3000}, end, "Wood", "Standard", host, world.version()).ok());
	const VertexId joined = world.vertexAt(construction::test::drawing::at(end));
	ASSERT_NE(joined, kInvalidVertex);
	EXPECT_EQ(world.getVertex(joined)->segments.size(), 3U) << "the wall split where the new one ends";
}

// The allowance for rounding is what rounding can turn an angle by on the shortest wall: two walls' worth of
// asin(sqrt(2) / (0.5 m - sqrt(2) mm)), a third of a degree.
TEST(ConstructionValidator, TheJunctionAngleAllowsForRoundingOnTheShortestWall) {
	EXPECT_NEAR(wallAngleRoundingDegrees(500), 0.325, 0.001);
	EXPECT_LT(wallAngleRoundingDegrees(5000), wallAngleRoundingDegrees(500));
}

// Flush walls on a foundation whose corner the foundation check takes at 30.00 degrees: the walls' rounded inset
// corners measure 29.997 there. A wall on the next edge, filled along it or drawn as a chain of its own ending on
// the first wall's corner, joins it.
TEST_F(WallVsExisting, FlushWallsOnAThirtyDegreeCornerJoin) {
	const ThicknessPreset& heavy = *ConstructionRegistry::Get().getThicknessPreset("Wood", "Heavy");
	ASSERT_EQ(heavy.halfThicknessMm, 150);
	ConstructionWorld  world;
	const FoundationId host = world.commitFoundation(construction::test::drawing::landingFrame(), geometry::Ring{{-52354, 14174}, {-61705, 14412}, {-56231, 12065}}, "Wood").id;
	ASSERT_NE(host, kInvalidFoundation);
	const geometry::Ring& ring = world.get(host)->ringMillimeters;
	std::vector<geometry::Vec2i64> corners;
	for (std::size_t index = 0; index < ring.size(); ++index) {
		corners.push_back(outerFaceFlushCorner(ring, index, heavy.halfThicknessMm));
	}
	const auto at = [&](geometry::Vec2i64 point) {
		return static_cast<std::size_t>(std::ranges::find(corners, point) - corners.begin());
	};
	const std::size_t sharp = at({-52925, 14036});
	const std::size_t next = at({-60918, 14240});
	const std::size_t other = at({-56239, 12234});
	ASSERT_LT(std::max({sharp, next, other}), corners.size()) << "the inset corners are the reviewer's";
	ConstructionValidator validator(defaults(), world, construction::test::drawing::landingFrame());
	EXPECT_TRUE(validator.validateWallSegment(corners[sharp], corners[next], heavy, host).ok());

	ASSERT_TRUE(world.commitSegment(construction::test::drawing::landingFrame(), corners[sharp], corners[next], "Wood", "Heavy", host, world.version()).ok());
	const ValidationResult filled =
		validator.validateWallSegment(corners[other], corners[sharp], heavy, host);
	EXPECT_TRUE(filled.ok()) << "code " << static_cast<int>(filled.code) << ", " << filled.measuredValue << " degrees";
	const std::vector<Vec2> chain{geometry::dequantize(corners[other])};
	EXPECT_TRUE(validator.validateWallPoint(snap_test::stored(chain), corners[sharp], heavy, host).ok());
}

// A room's corner at every whole-degree rotation, 68 among them, and a wall leaving it at 30 degrees to one outer
// wall as drawn (60 to the other): it joins, though at some rotations its rounded ends measure under 30. At 29
// degrees it is a tight corner at every rotation.
TEST_F(WallVsExisting, AWallLeavingARoomCornerAtTheJunctionAngleJoinsAtEveryRotation) {
	int measuredUnder = 0;
	for (int rotation = 0; rotation < 90; ++rotation) {
		for (const double degrees : {30.0, 29.0}) {
			for (const bool fromFirst : {true, false}) {
				ConstructionWorld  world;
				const FoundationId host = world.commitFoundation(construction::test::drawing::landingFrame(), construction::test::drawing::millimetersAt(std::vector<Vec2>{{0.0F, 0.0F}, {40.0F, 0.0F}, {40.0F, 40.0F}, {0.0F, 40.0F}}), "Wood").id;
				const double	   turn = rotation * std::numbers::pi / 180.0;
				const double	   ux = std::cos(turn);
				const double	   uy = std::sin(turn);
				const auto		   point = [&](double along, double across) {
					  return geometry::Vec2i64{std::llround(20000.0 + ux * along - uy * across), std::llround(10000.0 + uy * along + ux * across)};
				};
				const std::array<geometry::Vec2i64, 4> room{point(0, 0), point(6000, 0), point(6000, 4000), point(0, 4000)};
				for (std::size_t index = 0; index < room.size(); ++index) {
					ASSERT_TRUE(world.commitSegment(construction::test::drawing::landingFrame(), room[index], room[(index + 1) % room.size()], "Wood", "Standard", host, world.version()).ok());
				}
				const double			 leave = (fromFirst ? degrees : 90.0 - degrees) * std::numbers::pi / 180.0;
				const geometry::Vec2i64 end = point(3000.0 * std::cos(leave), 3000.0 * std::sin(leave));
				const auto				 degreesFrom = [&](const geometry::Vec2i64& wallEnd) {
					const geometry::Vec2i64 wall = wallEnd - room[0];
					const geometry::Vec2i64 leaving = end - room[0];
					return std::abs(std::atan2(geometry::cross(wall, leaving).toDouble(), geometry::dot(wall, leaving).toDouble())) * 180.0 / std::numbers::pi;
				};
				const double measured = std::min(degreesFrom(room[1]), degreesFrom(room[3]));
				const ValidationResult result =
					ConstructionValidator(defaults(), world, construction::test::drawing::landingFrame()).validateWallSegment(room[0], end, standardWood(), host);
				const std::string label = std::to_string(rotation) + " degree room, " + std::to_string(degrees) + " degrees, measured " + std::to_string(measured);
				if (degrees == 30.0) {
					measuredUnder += measured < 30.0 ? 1 : 0;
					EXPECT_TRUE(result.ok()) << label << ": code " << static_cast<int>(result.code);
				} else {
					EXPECT_EQ(result.code, ValidationCode::AngleTooSharp) << label;
				}
			}
		}
	}
	EXPECT_GT(measuredUnder, 0) << "some rotation rounds the wall under 30 degrees";
}

// A partition joined to a wall 75 mm from its end leaves a 75 mm piece leaning a degree off the wall's line. A
// wall leaving that junction at 30.3 degrees to the wall makes 29.5 with the piece; it is judged on the line and
// joins. At 29 degrees to the wall it is a tight corner.
TEST_F(WallVsExisting, AJoinIsMeasuredOnTheLineAWallWasDrawnAsNotOnAShortPiece) {
	for (const double degrees : {30.3, 29.0}) {
		ConstructionWorld  world;
		const FoundationId host = hostFoundation(world);
		ASSERT_TRUE(world.commitSegment(construction::test::drawing::landingFrame(), {2000, 6000}, {10000, 6000}, "Wood", "Standard", host, world.version()).ok());
		const geometry::Vec2i64 joint{2075, 6001};
		ASSERT_TRUE(world.commitSegment(construction::test::drawing::landingFrame(), {2075, 9000}, joint, "Wood", "Standard", host, world.version()).ok());
		ASSERT_NE(world.vertexAt(construction::test::drawing::at(joint)), kInvalidVertex) << "the partition split the wall";
		const double			 angle = degrees * std::numbers::pi / 180.0;
		const geometry::Vec2i64 end{joint.x - std::llround(1500.0 * std::cos(angle)), joint.y - std::llround(1500.0 * std::sin(angle))};
		const ValidationResult	 result =
			ConstructionValidator(defaults(), world, construction::test::drawing::landingFrame()).validateWallSegment(joint, end, standardWood(), host);
		if (degrees > 30.0) {
			EXPECT_TRUE(result.ok()) << "code " << static_cast<int>(result.code);
		} else {
			EXPECT_EQ(result.code, ValidationCode::AngleTooSharp);
		}
	}
}

// A third wall already at the corner a new wall leaves: under the junction angle with it is a tight corner, over
// it joins, whatever the angle with the other wall there.
TEST_F(WallVsExisting, AWallAtACornerMakesTheJunctionAngleWithEveryWallThere) {
	ConstructionWorld  world;
	const FoundationId host = hostFoundation(world);
	ASSERT_TRUE(world.commitSegment(construction::test::drawing::landingFrame(), {2000, 6000}, {6000, 6000}, "Wood", "Standard", host, world.version()).ok());
	ASSERT_TRUE(world.commitSegment(construction::test::drawing::landingFrame(), {6000, 6000}, {6000, 10000}, "Wood", "Standard", host, world.version()).ok());
	const ConstructionValidator validator(defaults(), world, construction::test::drawing::landingFrame());
	const auto					leaving = [&](double degreesFromTheThirdWall) {
		 const double angle = (90.0 - degreesFromTheThirdWall) * std::numbers::pi / 180.0;
		 return validator.validateWallSegment(snap_test::stored({6.0F, 6.0F}), snap_test::stored({6.0F + 3.0F * static_cast<float>(std::cos(angle)), 6.0F + 3.0F * static_cast<float>(std::sin(angle))}), standardWood(), host).code;
	};
	EXPECT_EQ(leaving(20.0), ValidationCode::AngleTooSharp);
	EXPECT_EQ(leaving(40.0), ValidationCode::Ok);
}

// Two 0.5 m Heavy walls at 31 degrees: the corner cuts 0.54 m from each, more than there is of them. At 35 degrees, or
// with thinner walls, there is wall left and the corner is taken. The refusal has its own reason.
TEST_F(WallVsExisting, ACornerThatCutsAwayAWholeWallIsRefused) {
	const auto corner = [](const std::string& preset, double degrees) {
		ConstructionWorld  world;
		const FoundationId host = hostFoundation(world);
		const TurnedFrame  along({6000.0, 6000.0}, 0.0);
		const TurnedFrame  turned({6000.0, 6000.0}, degrees);
		EXPECT_TRUE(world.commitSegment(construction::test::drawing::landingFrame(), along.at(0, 0), along.at(500, 0), "Wood", preset, host, world.version()).ok());
		return validateSpan(world, turned.at(0, 0), turned.at(500, 0), host, woodPreset(preset)).code;
	};
	EXPECT_EQ(corner("Heavy", 31.0), ValidationCode::WallTooShortToJoin);
	EXPECT_EQ(corner("Heavy", 35.0), ValidationCode::Ok);
	EXPECT_EQ(corner("Standard", 31.0), ValidationCode::Ok);
	EXPECT_EQ(corner("Light", 31.0), ValidationCode::Ok);
	EXPECT_EQ(std::string(validationReason(ValidationCode::WallTooShortToJoin)), "wall too short to join here");
}

// A Heavy wall between two 4 m Heavy walls, at 45 degrees to each: 0.6 m is less than the two corners cut from it, and
// 0.8 m leaves some. Neither wall it joins is short, so only the new wall's own length can say so.
TEST_F(WallVsExisting, AShortWallBetweenTwoLongOnesIsRefused) {
	const auto between = [](std::int64_t length) {
		ConstructionWorld		world;
		const FoundationId		host = hostFoundation(world);
		const geometry::Vec2i64 left{6000, 6000};
		const geometry::Vec2i64 right{6000 + length, 6000};
		EXPECT_TRUE(world.commitSegment(construction::test::drawing::landingFrame(), left, {left.x + 2828, left.y + 2828}, "Wood", "Heavy", host, world.version()).ok());
		EXPECT_TRUE(world.commitSegment(construction::test::drawing::landingFrame(), right, {right.x - 2828, right.y - 2828}, "Wood", "Heavy", host, world.version()).ok());
		return validateSpan(world, left, right, host, woodPreset("Heavy")).code;
	};
	EXPECT_EQ(between(600), ValidationCode::WallTooShortToJoin);
	EXPECT_EQ(between(800), ValidationCode::Ok);
}

// A 3 m partition square to a wall, on the other side of it from another one: with 0.2 m between them the two joins
// leave nothing of the Standard wall between, which is the reason given, since a longer partition would not help. Just
// over is taken, and so it is at the numbers the design gives for Light and Heavy.
TEST_F(WallVsExisting, APartitionTooCloseToAnotherJoinSaysSo) {
	const auto beside = [](const std::string& preset, std::int64_t along) {
		ConstructionWorld  world;
		const FoundationId host = hostFoundation(world);
		EXPECT_TRUE(world.commitSegment(construction::test::drawing::landingFrame(), {2000, 6000}, {10000, 6000}, "Wood", preset, host, world.version()).ok());
		EXPECT_TRUE(world.commitSegment(construction::test::drawing::landingFrame(), {6000, 6000}, {6000, 9000}, "Wood", preset, host, world.version()).ok());
		return validateSpan(world, {6000 + along, 3000}, {6000 + along, 6000}, host, woodPreset(preset)).code;
	};
	for (const auto& [preset, needed] : std::vector<std::pair<std::string, std::int64_t>>{{"Light", 150}, {"Standard", 200}, {"Heavy", 300}}) {
		EXPECT_EQ(beside(preset, needed), ValidationCode::WallJoinsTooClose) << preset;
		EXPECT_EQ(beside(preset, needed + 20), ValidationCode::Ok) << preset;
	}
	EXPECT_EQ(std::string(validationReason(ValidationCode::WallJoinsTooClose)), "too close to another join");
}

// A corner with no room, what a removal can leave, turns the rule off for its own wall and no other: a 40 mm stub on the
// long wall's end is passed over, and a partition too close to another join on that wall is still refused (WOR-1544).
TEST_F(WallVsExisting, ACornerWithNoRoomDoesNotTurnTheRuleOffElsewhere) {
	ConstructionWorld  world;
	const FoundationId host = hostFoundation(world);
	const auto		   commit = [&](geometry::Vec2i64 from, geometry::Vec2i64 to) {
		EXPECT_TRUE(world.commitSegment(construction::test::drawing::landingFrame(), from, to, "Wood", "Standard", host, world.version()).ok());
	};
	commit({2000, 6000}, {10000, 6000});
	commit({6000, 6000}, {6000, 9000});
	commit({10000, 6000}, {10000, 6040});
	EXPECT_EQ(validateSpan(world, {6200, 3000}, {6200, 6000}, host).code, ValidationCode::WallJoinsTooClose);
	EXPECT_EQ(validateSpan(world, {6220, 3000}, {6220, 6000}, host).code, ValidationCode::Ok);
	EXPECT_EQ(validateSpan(world, {10000, 6000}, {10000, 3000}, host).code, ValidationCode::Ok) << "at the stub's own corner";

	// The end of a wall 50 mm long, walls away from a corner with no room: a Heavy wall there would take all of it.
	struct Drawn {
		geometry::Vec2i64 from;
		geometry::Vec2i64 to;
		const char*		  thickness;
	};
	ConstructionWorld  building;
	const FoundationId ground = hostFoundation(building);
	for (const Drawn& wall : std::initializer_list<Drawn>{
			 {{3200, 1400}, {3624, 1249}, "Heavy"}, {{3624, 1249}, {2200, 600}, "Standard"}, {{3624, 1249}, {3400, 3000}, "Light"},
			 {{3624, 1249}, {3812, 1182}, "Heavy"}, {{5800, 2100}, {3812, 1182}, "Light"}, {{3624, 1249}, {3604, 325}, "Standard"},
			 {{1880, 1860}, {2683, 1580}, "Heavy"}, {{2683, 1580}, {3200, 1400}, "Heavy"}, {{1560, 1620}, {1600, 1650}, "Light"},
			 {{1600, 1650}, {1880, 1860}, "Light"}}) {
		EXPECT_TRUE(building.commitSegment(construction::test::drawing::landingFrame(), wall.from, wall.to, "Wood", wall.thickness, ground, building.version()).ok());
	}
	EXPECT_EQ(validateSpan(building, {1600, 1650}, {2200, 600}, ground, woodPreset("Heavy")).code, ValidationCode::WallTooShortToJoin);
}

// A wall leaning at 45 degrees off a long wall 0.2 m from its free end leaves nothing past the join.
TEST_F(WallVsExisting, AWallTooCloseToAFreeEndSaysSo) {
	ConstructionWorld  world;
	const FoundationId host = hostFoundation(world);
	ASSERT_TRUE(world.commitSegment(construction::test::drawing::landingFrame(), {2000, 6000}, {8000, 6000}, "Wood", "Standard", host, world.version()).ok());
	EXPECT_EQ(validateSpan(world, {7800, 6000}, {9921, 8121}, host).code, ValidationCode::WallEndTooClose);
	EXPECT_EQ(validateSpan(world, {7000, 6000}, {9121, 8121}, host).code, ValidationCode::Ok);
	EXPECT_EQ(std::string(validationReason(ValidationCode::WallEndTooClose)), "too close to the wall's end");
}

// A wall landing where a partition already meets a long one, 0.15 m from its free end, and leaning over that end: what ran
// out is the end past the join. With the partition and the rest of the long wall gone, that end is a short wall by itself.
TEST_F(WallVsExisting, AWallLeaningOverTheEndPastAnExistingJoinSaysSo) {
	ConstructionWorld		world;
	const FoundationId		host = hostFoundation(world);
	const geometry::Vec2i64 join{7850, 6000};
	ASSERT_TRUE(world.commitSegment(construction::test::drawing::landingFrame(), {2000, 6000}, {8000, 6000}, "Wood", "Standard", host, world.version()).ok());
	ASSERT_EQ(validateSpan(world, join, {7850, 9000}, host).code, ValidationCode::Ok);
	ASSERT_TRUE(world.commitSegment(construction::test::drawing::landingFrame(), join, {7850, 9000}, "Wood", "Standard", host, world.version()).ok());
	EXPECT_EQ(validateSpan(world, join, {9971, 3879}, host).code, ValidationCode::WallEndTooClose);

	std::vector<SegmentId> others;
	for (const WallSegment& wall : world.segments()) {
		if (world.getVertex(wall.v0)->point != construction::test::drawing::at({8000, 6000}) && world.getVertex(wall.v1)->point != construction::test::drawing::at({8000, 6000})) {
			others.push_back(wall.id);
		}
	}
	ASSERT_EQ(others.size(), 2U);
	for (const SegmentId wall : others) {
		world.removeSegment(wall);
	}
	EXPECT_EQ(validateSpan(world, join, {9971, 3879}, host).code, ValidationCode::WallTooShortToJoin);
}

// The point check runs before the span's, and a door near the join is refused by it: the reason is still the joins'.
TEST_F(WallVsExisting, NoRoomForTheJoinsIsNotBlamedOnADoorNearThem) {
	ConstructionWorld  world;
	const FoundationId host = hostFoundation(world);
	const SegmentId	   wall = world.commitSegment(construction::test::drawing::landingFrame(), {2000, 6000}, {6000, 6000}, "Wood", "Standard", host, world.version()).id;
	ASSERT_TRUE(world.commitSegment(construction::test::drawing::landingFrame(), {6000, 6000}, {6000, 9000}, "Wood", "Standard", host, world.version()).ok());
	ASSERT_NE(world.addOpening(wall, 0.7F, "Door", "Wood", "Regular"), kInvalidOpening);
	const ConstructionValidator validator(defaults(), world, construction::test::drawing::landingFrame());
	EXPECT_EQ(validator.validateWallPoint({{5750, 6000}}, {7871, 3879}, standardWood(), host).code, ValidationCode::WallJoinsTooClose);
	EXPECT_EQ(validator.validateWallPoint({{5400, 6000}}, {7521, 3879}, standardWood(), host).code, ValidationCode::WallEndsOnOpening);
}

// A wall leaning at 45 degrees off a room's wall, 0.25 m from the room's corner: the piece between the two joins has
// nothing left, so it is refused, with no door anywhere near. Half a metre further along it is taken.
TEST_F(WallVsExisting, AWallLeavingAShortPieceBetweenTwoJoinsIsRefused) {
	ConstructionWorld					 world;
	const FoundationId					 host = hostFoundation(world);
	const std::vector<geometry::Vec2i64> room{{2000, 2000}, {6000, 2000}, {6000, 5000}, {2000, 5000}};
	for (std::size_t index = 0; index < room.size(); ++index) {
		ASSERT_TRUE(world.commitSegment(construction::test::drawing::landingFrame(), room[index], room[(index + 1) % room.size()], "Wood", "Standard", host, world.version()).ok());
	}
	EXPECT_EQ(validateSpan(world, {5750, 5000}, {6811, 6061}, host).code, ValidationCode::WallJoinsTooClose);
	EXPECT_EQ(validateSpan(world, {5250, 5000}, {6311, 6061}, host).code, ValidationCode::Ok);
}

// A 0.65 m Light wall with a Heavy wall at 30 degrees on its far end: a Light wall joining the near end at 30 degrees
// is judged with the Heavy one's cut, though it does not touch it.
TEST_F(WallVsExisting, AThickWallOnTheFarEndCountsAgainstAShortWall) {
	ConstructionWorld		world;
	const FoundationId		host = hostFoundation(world);
	const geometry::Vec2i64 nearEnd{5000, 6000};
	const geometry::Vec2i64 farEnd{5650, 6000};
	ASSERT_TRUE(world.commitSegment(construction::test::drawing::landingFrame(), nearEnd, farEnd, "Wood", "Light", host, world.version()).ok());
	ASSERT_EQ(validateSpan(world, farEnd, {farEnd.x - 2598, farEnd.y + 1500}, host, woodPreset("Heavy")).code, ValidationCode::Ok);
	ASSERT_TRUE(world.commitSegment(construction::test::drawing::landingFrame(), farEnd, {farEnd.x - 2598, farEnd.y + 1500}, "Wood", "Heavy", host, world.version()).ok());
	EXPECT_EQ(validateSpan(world, nearEnd, {nearEnd.x + 2598, nearEnd.y - 1500}, host, woodPreset("Light")).code, ValidationCode::WallTooShortToJoin);
}

// An existing wall ending on the new wall's interior at 20 degrees to it, from either side, is a tight corner.
TEST_F(WallVsExisting, AWallEndingOnANewWallAtAShallowAngleIsATightCornerFromEitherSide) {
	for (const int side : {-1, 1}) {
		ConstructionWorld  world;
		const FoundationId host = hostFoundation(world);
		const double	   angle = 20.0 * std::numbers::pi / 180.0;
		const geometry::Vec2i64 start{6000 + side * std::llround(3000.0 * std::cos(angle)), 6000 + std::llround(3000.0 * std::sin(angle))};
		ASSERT_TRUE(world.commitSegment(construction::test::drawing::landingFrame(), start, {6000, 6000}, "Wood", "Standard", host, world.version()).ok());
		EXPECT_EQ(ConstructionValidator(defaults(), world, construction::test::drawing::landingFrame()).validateWallSegment(snap_test::stored({2.0F, 6.0F}), snap_test::stored({10.0F, 6.0F}), standardWood(), host).code, ValidationCode::AngleTooSharp)
			<< "side " << side;
	}
}

// A wall with its face on the foundation's edge, and a raw point a millimetre outside its line: joining there
// would leave both pieces poking a millimetre off the foundation, so it is refused.
TEST_F(WallVsExisting, AJoinThatWouldBendAWallOffItsFoundationIsRefused) {
	ConstructionWorld  world;
	const FoundationId host = hostFoundation(world);
	ASSERT_TRUE(world.commitSegment(construction::test::drawing::landingFrame(), {1000, 100}, {11000, 100}, "Wood", "Standard", host, world.version()).ok());
	const ConstructionValidator validator(defaults(), world, construction::test::drawing::landingFrame());
	EXPECT_EQ(validator.validateWallSegment(snap_test::stored({6.0F, 4.0F}), {6000, 99}, standardWood(), host).code, ValidationCode::NotContainedInHostFoundation);
	EXPECT_EQ(validator.validateWallSegment(snap_test::stored({6.0F, 4.0F}), {6000, 101}, standardWood(), host).code, ValidationCode::Ok);
}


// A wall along another to within the rounding at both ends overlaps it, and is refused as the exact one is. An
// end a millimetre from another wall's end, not on it, joins neither wall: a junction there would leave a
// millimetre of wall, so the two overlap. A continuation from the end itself joins.
TEST_F(WallVsExisting, AWallAlongAnotherWithinTheRoundingOverlapsIt) {
	ConstructionWorld  world;
	const FoundationId host = hostFoundation(world);
	ASSERT_TRUE(world.commitSegment(construction::test::drawing::landingFrame(), {2000, 6000}, {10000, 6000}, "Wood", "Standard", host, world.version()).ok());
	const ConstructionValidator validator(defaults(), world, construction::test::drawing::landingFrame());
	EXPECT_EQ(validator.validateWallSegment(snap_test::stored({3.0F, 6.001F}), snap_test::stored({9.0F, 6.0F}), standardWood(), host).code, ValidationCode::WallsOverlap);
	EXPECT_EQ(validator.validateWallSegment(snap_test::stored({1.0F, 6.001F}), snap_test::stored({6.0F, 5.999F}), standardWood(), host).code, ValidationCode::WallsOverlap);
	EXPECT_EQ(validator.validateWallSegment(snap_test::stored({10.0F, 6.001F}), snap_test::stored({11.5F, 6.0F}), standardWood(), host).code, ValidationCode::WallsOverlap);
	EXPECT_EQ(validator.validateWallSegment(snap_test::stored({10.001F, 6.0F}), snap_test::stored({10.0F, 9.0F}), standardWood(), host).code, ValidationCode::WallsOverlap);
	EXPECT_EQ(validator.validateWallSegment(snap_test::stored({10.0F, 6.0F}), snap_test::stored({11.5F, 6.001F}), standardWood(), host).code, ValidationCode::Ok);
}

TEST_F(WallVsExisting, DistantParallelWallOk) {
	ConstraintConfig  cfg = defaults();
	ConstructionWorld world;
	FoundationId	  host = hostFoundation(world);
	ASSERT_TRUE(world.commitSegment(construction::test::drawing::landingFrame(), mm(2.0F, 2.0F), mm(10.0F, 2.0F), "Wood", "Standard", host, world.version()).ok());

	ConstructionValidator validator(cfg, world, construction::test::drawing::landingFrame());
	// A parallel wall 5 m away: ample clearance, no overlap.
	auto r = validator.validateWallSegment(snap_test::stored({2.0F, 7.0F}), snap_test::stored({10.0F, 7.0F}), standardWood(), host);
	EXPECT_TRUE(r.ok());
}

// --- Opening validation ---------------------------------------------------
//
// validateOpening resolves the opening type's width and the material from the
// ConstructionRegistry (the same way validateWallSegment resolves existing-wall
// thickness), so these tests load the real construction config.

class OpeningValidation : public ::testing::Test {
  protected:
	void SetUp() override {
		ConstructionRegistry::Get().clear();
		ASSERT_TRUE(ConstructionRegistry::Get().load(constructionConfigFolder().string()))
			<< "load construction config from " << constructionConfigFolder().string();
	}
	void TearDown() override { ConstructionRegistry::Get().clear(); }

	// Commit a single wall of `lengthMeters` along +x at y=6 inside a 20x20 host,
	// returning its segment id. The host is wide enough for any test length here.
	SegmentId buildWall(ConstructionWorld& world, float lengthMeters, const std::string& presetName = "Standard") {
		std::vector<Vec2> sq = {{0.0F, 0.0F}, {20.0F, 0.0F}, {20.0F, 20.0F}, {0.0F, 20.0F}};
		auto			  f = world.commitFoundation(construction::test::drawing::landingFrame(), construction::test::drawing::millimetersAt(sq), "Wood");
		EXPECT_TRUE(f.ok());
		auto seg = world.commitSegment(construction::test::drawing::landingFrame(), mm(2.0F, 6.0F), mm(2.0F + lengthMeters, 6.0F), "Wood", presetName, f.id, world.version());
		EXPECT_TRUE(seg.ok());
		return seg.id;
	}
};

TEST_F(OpeningValidation, DoorAtMidpointValid) {
	ConstraintConfig  cfg = defaults();
	ConstructionWorld world;
	SegmentId		  seg = buildWall(world, 6.0F); // plenty long for a 0.9 m door

	ConstructionValidator validator(cfg, world, construction::test::drawing::landingFrame());
	EXPECT_TRUE(validator.validateOpening(seg, 0.5F, "Door", "Wood", "Regular").ok());
}

// A wall ending on another wall splits it and re-hosts its openings by t. The door (0.9 m) is at x = 6
// on a wall (2,6)-(10,6); the opening keeps the clearance openingMargin (0.3 m) from the band end the
// junction leaves it, so an end near it is refused. A stem ends at (x, 6) leaning left (toward the door)
// by `angleDegrees` from the host, or square to it at 90. Boundaries are tested a few centimetres either
// side, never on the line.
class WallEndOnOpening : public OpeningValidation {
  protected:
	static ThicknessPreset presetOf(const std::string& name) { return *ConstructionRegistry::Get().getThicknessPreset("Wood", name); }

	static Vec2 stemStart(float x, float angleDegrees, float lengthMeters = 5.0F) {
		const float radians = angleDegrees * std::numbers::pi_v<float> / 180.0F;
		return {x - lengthMeters * std::cos(radians), 6.0F + lengthMeters * std::sin(radians)};
	}

	// The stem is refused as WallEndsOnOpening, from both validators.
	static bool refused(const ConstructionValidator& validator, const ThicknessPreset& stem, float x, float angleDegrees) {
		const Vec2 start = stemStart(x, angleDegrees);
		const ValidationCode segmentCode = validator.validateWallSegment(snap_test::stored(start), snap_test::stored({x, 6.0F}), stem, kInvalidFoundation).code;
		const ValidationCode pointCode = validator.validateWallPoint(snap_test::stored(std::vector<Vec2>{start}), snap_test::stored({x, 6.0F}), stem, kInvalidFoundation).code;
		const bool			 segmentRefused = segmentCode == ValidationCode::WallEndsOnOpening;
		const bool			 pointRefused = pointCode == ValidationCode::WallEndsOnOpening;
		EXPECT_EQ(segmentRefused, pointRefused) << "the two validators agree at x = " << x;
		return segmentRefused;
	}
};

TEST_F(WallEndOnOpening, ASquareStemIsRefusedNearTheDoorAndAcceptedPastIt) {
	ConstraintConfig  cfg = defaults();
	ConstructionWorld world;
	SegmentId		  seg = buildWall(world, 8.0F);
	ASSERT_NE(world.addOpening(seg, 0.5F, "Door", "Wood", "Regular"), kInvalidOpening);
	const ConstructionValidator validator(cfg, world, construction::test::drawing::landingFrame());

	for (const float x : {6.0F, 6.8F, 5.2F}) {
		SCOPED_TRACE(x);
		EXPECT_TRUE(refused(validator, standardWood(), x, 90.0F));
		EXPECT_EQ(
			validator.validateWallSegment(snap_test::stored({x, 6.0F}), snap_test::stored({x, 11.0F}), standardWood(), kInvalidFoundation).code, ValidationCode::WallEndsOnOpening
		);
	}
	for (const float x : {6.9F, 5.1F, 3.0F}) {
		SCOPED_TRACE(x);
		EXPECT_FALSE(refused(validator, standardWood(), x, 90.0F));
	}
	EXPECT_EQ(std::string(validationReason(ValidationCode::WallEndsOnOpening)), "an opening is in the way");
}

// A chain's first point has no direction yet: only the lower bound (the margin from the door's edge) applies.
TEST_F(WallEndOnOpening, AFirstPointOnTheDoorsSpanIsRefused) {
	ConstraintConfig  cfg = defaults();
	ConstructionWorld world;
	SegmentId		  seg = buildWall(world, 8.0F);
	ASSERT_NE(world.addOpening(seg, 0.5F, "Door", "Wood", "Regular"), kInvalidOpening);
	const ConstructionValidator validator(cfg, world, construction::test::drawing::landingFrame());

	for (const float x : {6.0F, 6.7F, 5.3F}) {
		SCOPED_TRACE(x);
		EXPECT_EQ(validator.validateWallPoint(geometry::Ring{}, snap_test::stored({x, 6.0F}), standardWood(), kInvalidFoundation).code, ValidationCode::WallEndsOnOpening);
	}
	for (const float x : {6.8F, 5.2F}) {
		SCOPED_TRACE(x);
		EXPECT_TRUE(validator.validateWallPoint(geometry::Ring{}, snap_test::stored({x, 6.0F}), standardWood(), kInvalidFoundation).ok());
	}
}

// The host's trim at the junction is the wedge the stem makes, not the stem's half thickness: a slanted
// stem on the door's side needs more room, and one leaning away needs less.
TEST_F(WallEndOnOpening, AnAngledStemNeedsMoreRoomThanASquareOneAndOneLeaningAwayLess) {
	ConstraintConfig  cfg = defaults();
	ConstructionWorld world;
	SegmentId		  seg = buildWall(world, 8.0F);
	ASSERT_NE(world.addOpening(seg, 0.5F, "Door", "Wood", "Regular"), kInvalidOpening);
	const ConstructionValidator validator(cfg, world, construction::test::drawing::landingFrame());

	EXPECT_FALSE(refused(validator, standardWood(), 6.9F, 90.0F));
	EXPECT_TRUE(refused(validator, standardWood(), 6.9F, 30.0F)) << "square would pass here; 30 degrees trims 0.37 m";
	EXPECT_TRUE(refused(validator, standardWood(), 6.95F, 45.0F));
	EXPECT_FALSE(refused(validator, standardWood(), 7.05F, 45.0F));
	EXPECT_FALSE(refused(validator, standardWood(), 7.3F, 30.0F));
	EXPECT_TRUE(refused(validator, standardWood(), 6.8F, 90.0F));
	EXPECT_FALSE(refused(validator, standardWood(), 6.8F, 150.0F)) << "leaning away from the door trims only 0.03 m";
}

TEST_F(WallEndOnOpening, TheHostsOwnThicknessCountsToo) {
	ConstraintConfig  cfg = defaults();
	ConstructionWorld standardHost;
	ASSERT_NE(standardHost.addOpening(buildWall(standardHost, 8.0F, "Standard"), 0.5F, "Door", "Wood", "Regular"), kInvalidOpening);
	ConstructionWorld heavyHost;
	ASSERT_NE(heavyHost.addOpening(buildWall(heavyHost, 8.0F, "Heavy"), 0.5F, "Door", "Wood", "Regular"), kInvalidOpening);

	EXPECT_FALSE(refused(ConstructionValidator(cfg, standardHost, construction::test::drawing::landingFrame()), standardWood(), 7.17F, 30.0F));
	EXPECT_TRUE(refused(ConstructionValidator(cfg, heavyHost, construction::test::drawing::landingFrame()), standardWood(), 7.17F, 30.0F));
	EXPECT_FALSE(refused(ConstructionValidator(cfg, heavyHost, construction::test::drawing::landingFrame()), standardWood(), 7.3F, 30.0F));
}

TEST_F(WallEndOnOpening, AHeavyStemIsRefusedWhereALightOneIsAccepted) {
	ConstraintConfig  cfg = defaults();
	ConstructionWorld world;
	ASSERT_NE(world.addOpening(buildWall(world, 8.0F), 0.5F, "Door", "Wood", "Regular"), kInvalidOpening);
	const ConstructionValidator validator(cfg, world, construction::test::drawing::landingFrame());

	EXPECT_FALSE(refused(validator, presetOf("Light"), 6.86F, 90.0F));
	EXPECT_TRUE(refused(validator, presetOf("Heavy"), 6.86F, 90.0F));
}

TEST_F(WallEndOnOpening, AWindowHasItsOwnBoundary) {
	ConstraintConfig  cfg = defaults();
	ConstructionWorld world;
	ASSERT_NE(world.addOpening(buildWall(world, 8.0F), 0.5F, "Window", "Wood", "Regular"), kInvalidOpening);
	const ConstructionValidator validator(cfg, world, construction::test::drawing::landingFrame());

	EXPECT_TRUE(refused(validator, standardWood(), 6.65F, 90.0F));
	EXPECT_FALSE(refused(validator, standardWood(), 6.75F, 90.0F));
	EXPECT_FALSE(refused(validator, standardWood(), 6.85F, 90.0F));
}

// The commonest wall of all: one that joins another's end or a corner, with no opening near.
TEST_F(WallEndOnOpening, AWallJoiningAnEndOrACornerWithNoOpeningNearIsAccepted) {
	ConstraintConfig  cfg = defaults();
	ConstructionWorld world;
	ASSERT_NE(world.addOpening(buildWall(world, 8.0F), 0.5F, "Door", "Wood", "Regular"), kInvalidOpening);
	const ConstructionValidator validator(cfg, world, construction::test::drawing::landingFrame());

	EXPECT_TRUE(validator.validateWallSegment(snap_test::stored({10.0F, 11.0F}), snap_test::stored({10.0F, 6.0F}), standardWood(), kInvalidFoundation).ok());
	EXPECT_TRUE(validator.validateWallSegment(snap_test::stored({2.0F, 11.0F}), snap_test::stored({2.0F, 6.0F}), standardWood(), kInvalidFoundation).ok());
	EXPECT_TRUE(validator.validateWallSegment(snap_test::stored({12.0F, 6.0F}), snap_test::stored({10.0F, 6.0F}), standardWood(), kInvalidFoundation).ok());
	EXPECT_TRUE(validator.validateWallPoint(snap_test::stored({{10.0F, 11.0F}}), snap_test::stored({10.0F, 6.0F}), standardWood(), kInvalidFoundation).ok());
}

// A host drawn as two collinear segments trims nothing at the joint; a stem ending on the joint
// trims the door's segment there, so a door a margin and a half width from the joint loses its margin.
TEST_F(WallEndOnOpening, AStemEndingOnAnExistingJointNearADoorIsRefused) {
	ConstraintConfig  cfg = defaults();
	ConstructionWorld world;
	std::vector<Vec2> sq = {{0.0F, 0.0F}, {20.0F, 0.0F}, {20.0F, 20.0F}, {0.0F, 20.0F}};
	const auto		  foundation = world.commitFoundation(construction::test::drawing::landingFrame(), construction::test::drawing::millimetersAt(sq), "Wood");
	ASSERT_TRUE(foundation.ok());
	ASSERT_TRUE(world.commitSegment(construction::test::drawing::landingFrame(), mm(2.0F, 6.0F), mm(6.0F, 6.0F), "Wood", "Standard", foundation.id, world.version()).ok());
	const auto second = world.commitSegment(construction::test::drawing::landingFrame(), mm(6.0F, 6.0F), mm(10.0F, 6.0F), "Wood", "Standard", foundation.id, world.version());
	ASSERT_TRUE(second.ok());
	ASSERT_NE(world.addOpening(second.id, 0.2F, "Door", "Wood", "Regular"), kInvalidOpening); // centre x = 6.8
	const ConstructionValidator validator(cfg, world, construction::test::drawing::landingFrame());

	EXPECT_EQ(
		validator.validateWallSegment(snap_test::stored({6.0F, 11.0F}), snap_test::stored({6.0F, 6.0F}), standardWood(), foundation.id).code, ValidationCode::WallEndsOnOpening
	);
	EXPECT_TRUE(validator.validateWallSegment(snap_test::stored({8.0F, 11.0F}), snap_test::stored({8.0F, 6.0F}), standardWood(), foundation.id).ok());
}

// A door snapped against a wall end sits exactly on minT (or maxT). A wall that T's in on the other side rescales
// t in float on the trial split, and openingRange recomputes the range in double: the door can land a float ulp
// (about 2e-7 m) short of its margin, which is round-off, not a lost margin, so the wall is accepted. Run over
// host lengths that round differently, with the stem 2 m past the door's edge (the far exit) and 0.45 m past it
// (just outside that exit, so the trial split decides).
TEST_F(WallEndOnOpening, ADoorSnappedToAWallEndSurvivesAWallSplittingItsOtherSideAtEveryLength) {
	ConstraintConfig cfg = defaults();
	const double	 margin = static_cast<double>(cfg.openingMarginMeters);
	int				 checked = 0;
	for (float length = 5.0F; length < 15.0F; length += 0.0173F) {
		for (const bool atMin : {true, false}) {
			ConstructionWorld world;
			const SegmentId	  seg = buildWall(world, length);
			const auto		  range = openingRange(world, seg, 0.9, margin);
			ASSERT_TRUE(range.has_value());
			const float t = atMin ? range->minT : range->maxT;
			ASSERT_NE(world.addOpening(seg, t, "Door", "Wood", "Regular"), kInvalidOpening);
			const ConstructionValidator validator(cfg, world, construction::test::drawing::landingFrame());
			ASSERT_TRUE(validator.validateOpening(seg, t, "Door", "Wood", "Regular", world.openings().front().id).ok());
			const float centre = 2.0F + t * length;
			for (const float pastTheEdge : {2.0F, 0.45F}) {
				const float x = atMin ? centre + 0.45F + pastTheEdge : centre - 0.45F - pastTheEdge;
				EXPECT_FALSE(refused(validator, standardWood(), x, 90.0F))
					<< "length " << length << (atMin ? ", door at minT, " : ", door at maxT, ") << pastTheEdge << " m past its edge";
				++checked;
			}
		}
	}
	EXPECT_GT(checked, 2000);
}

// A door already wrong where it stands is not a wall's doing, but a wall may not end on it or take more of the
// room it has left: the junction's trim counts, not only the distance to the door. The door (centre 2.16, edge
// 2.61) is inside the end margin of a wall (2,6)-(10,6).
TEST_F(WallEndOnOpening, ADoorAlreadyTooNearItsWallEndStillCannotHaveAWallEndOnIt) {
	ConstraintConfig  cfg = defaults();
	ConstructionWorld world;
	const SegmentId	  seg = buildWall(world, 8.0F);
	ASSERT_NE(world.addOpening(seg, 0.02F, "Door", "Wood", "Regular"), kInvalidOpening);
	const ConstructionValidator validator(cfg, world, construction::test::drawing::landingFrame());

	EXPECT_TRUE(refused(validator, standardWood(), 2.5F, 90.0F)) << "on the door";
	EXPECT_TRUE(refused(validator, standardWood(), 3.0F, 90.0F)) << "0.39 m from its edge: 0.29 m of room once trimmed";
	EXPECT_TRUE(refused(validator, standardWood(), 2.92F, 90.0F));
	EXPECT_TRUE(refused(validator, standardWood(), 2.92F, 30.0F)) << "a slanted stem trims 0.37 m";
	EXPECT_FALSE(refused(validator, standardWood(), 3.06F, 90.0F)) << "0.35 m of room left: not worse than the margin";
	EXPECT_FALSE(refused(validator, standardWood(), 7.0F, 90.0F)) << "far from it";
}

// A door a tenth of a metre from a free wall end, and a Heavy wall joining that very end at 45 degrees: the join trims the
// host by 0.31 m, into the door; a wall joining the other end does not touch it.
TEST_F(WallEndOnOpening, AnLJoinAtTheEndOfAWallCannotCutIntoADoorAlreadyNearIt) {
	ConstraintConfig  cfg = defaults();
	ConstructionWorld world;
	const SegmentId	  seg = buildWall(world, 8.0F);
	ASSERT_NE(world.addOpening(seg, 0.06875F, "Door", "Wood", "Regular"), kInvalidOpening); // centre 2.55, edge 2.10
	const ConstructionValidator validator(cfg, world, construction::test::drawing::landingFrame());

	EXPECT_EQ(
		validator.validateWallSegment(snap_test::stored({6.0F, 10.0F}), snap_test::stored({2.0F, 6.0F}), presetOf("Heavy"), kInvalidFoundation).code,
		ValidationCode::WallEndsOnOpening
	);
	EXPECT_TRUE(validator.validateWallSegment(snap_test::stored({10.0F, 11.0F}), snap_test::stored({10.0F, 6.0F}), presetOf("Heavy"), kInvalidFoundation).ok());
}

// Wherever the validator accepts a stem near a door, the door the split leaves is still placeable by the opening tool's
// own check (within float round-off). Stem and host presets, angles from shallow to obtuse, and contact points a few
// centimetres either side of the far exit's boundary, on both sides of the door.
TEST_F(WallEndOnOpening, EveryStemTheValidatorAcceptsLeavesTheRehostedDoorValid) {
	ConstraintConfig  cfg = defaults();
	const double	  margin = static_cast<double>(cfg.openingMarginMeters);
	const std::string presets[] = {"Light", "Standard", "Heavy"};
	int				  accepted = 0;
	int				  refusedNear = 0;
	for (const std::string& hostName : presets) {
		for (const std::string& stemName : presets) {
			const ThicknessPreset stem = presetOf(stemName);
			const double		  halfThicknesses = static_cast<double>(stem.halfThicknessMm + presetOf(hostName).halfThicknessMm) / 1000.0;
			for (const float angle : {12.0F, 20.0F, 30.0F, 45.0F, 60.0F, 75.0F, 90.0F, 105.0F, 120.0F, 135.0F, 150.0F, 168.0F}) {
				const double sine = std::sin(static_cast<double>(angle) * std::numbers::pi / 180.0);
				for (const float offset : {-0.02F, -0.01F, 0.0F, 0.01F, 0.02F}) {
					for (const bool rightOfDoor : {true, false}) {
						ConstructionWorld world;
						const SegmentId	  seg = buildWall(world, 12.0F, hostName); // (2,6)-(14,6), door centre 8
						ASSERT_NE(world.addOpening(seg, 0.5F, "Door", "Wood", "Regular"), kInvalidOpening);
						const double reach = 0.45 + margin + halfThicknesses / sine + 0.005 + static_cast<double>(offset);
						const float	 x = static_cast<float>(rightOfDoor ? 8.0 + reach : 8.0 - reach);
						// Below 90 degrees the stem leans toward the door, the acute side, so the trim is the widest it can be;
						// above, it leans away and the trim is the least.
						const float radians = angle * std::numbers::pi_v<float> / 180.0F;
						const float lean = 5.0F * std::cos(radians);
						const Vec2	start = {rightOfDoor ? x - lean : x + lean, 6.0F + 5.0F * std::sin(radians)};
						const ConstructionValidator validator(cfg, world, construction::test::drawing::landingFrame());
						const auto verdict = validator.validateWallSegment(snap_test::stored(start), snap_test::stored({x, 6.0F}), stem, kInvalidFoundation);
						if (!verdict.ok()) {
							++refusedNear;
							continue;
						}
						ConstructionWorld split = world;
						ASSERT_TRUE(
							split.commitSegment(construction::test::drawing::landingFrame(), mm(start.x, start.y), mm(x, 6.0F), "Wood", stem.name, kInvalidFoundation, split.version())
								.ok()
						);
						const Opening& door = split.openings().front();
						const ConstructionValidator tool(cfg, split, construction::test::drawing::landingFrame());
						const auto					after = tool.validateOpening(door.segment, door.t, door.type, door.material, door.thicknessPreset, door.id);
						const bool					measuredAgainstMargin =
							after.code == ValidationCode::OpeningMarginTooSmall || after.code == ValidationCode::OpeningOverlap;
						const bool roundOff = measuredAgainstMargin && margin - after.measuredValue <= kMarginToleranceMeters;
						EXPECT_TRUE(after.ok() || roundOff)
							<< hostName << " host, " << stemName << " stem, " << angle << " degrees, x = " << x << ", code "
							<< static_cast<int>(after.code) << ", measured " << after.measuredValue;
						++accepted;
					}
				}
			}
		}
	}
	EXPECT_GT(accepted, 100);
	EXPECT_GT(refusedNear, 8);
}

// A span that passes through a host's interior vertex trims both pieces there.
TEST_F(WallEndOnOpening, AWallPassingThroughAHostVertexNearADoorIsRefused) {
	ConstraintConfig  cfg = defaults();
	ConstructionWorld world;
	std::vector<Vec2> sq = {{0.0F, 0.0F}, {20.0F, 0.0F}, {20.0F, 20.0F}, {0.0F, 20.0F}};
	const auto		  foundation = world.commitFoundation(construction::test::drawing::landingFrame(), construction::test::drawing::millimetersAt(sq), "Wood");
	ASSERT_TRUE(foundation.ok());
	ASSERT_TRUE(world.commitSegment(construction::test::drawing::landingFrame(), mm(2.0F, 6.0F), mm(6.0F, 6.0F), "Wood", "Standard", foundation.id, world.version()).ok());
	const auto second = world.commitSegment(construction::test::drawing::landingFrame(), mm(6.0F, 6.0F), mm(10.0F, 6.0F), "Wood", "Standard", foundation.id, world.version());
	ASSERT_TRUE(second.ok());
	ASSERT_NE(world.addOpening(second.id, 0.2F, "Door", "Wood", "Regular"), kInvalidOpening); // centre x = 6.8
	const ConstructionValidator validator(cfg, world, construction::test::drawing::landingFrame());

	EXPECT_EQ(
		validator.validateWallSegment(snap_test::stored({6.0F, 11.0F}), snap_test::stored({6.0F, 3.0F}), standardWood(), foundation.id).code, ValidationCode::WallEndsOnOpening
	);
}

// An L joining a wall's end trims it by the corner; a door a margin and a bit from that end loses its margin.
TEST_F(WallEndOnOpening, AnLJoinAtTheCornerOfAWallWithADoorNearThatCornerIsRefused) {
	ConstraintConfig  cfg = defaults();
	ConstructionWorld world;
	const SegmentId	  seg = buildWall(world, 8.0F);
	ASSERT_NE(world.addOpening(seg, 0.1F, "Door", "Wood", "Regular"), kInvalidOpening); // centre x = 2.8, 0.35 m clear of the free end
	const ConstructionValidator validator(cfg, world, construction::test::drawing::landingFrame());

	EXPECT_EQ(
		validator.validateWallSegment(snap_test::stored({2.0F, 11.0F}), snap_test::stored({2.0F, 6.0F}), standardWood(), kInvalidFoundation).code,
		ValidationCode::WallEndsOnOpening
	);
	EXPECT_TRUE(validator.validateWallSegment(snap_test::stored({10.0F, 11.0F}), snap_test::stored({10.0F, 6.0F}), standardWood(), kInvalidFoundation).ok());
}

// After a split the validator accepted, the opening the wall re-hosted still passes the opening
// tool's own placement check on its new half, and has not moved in the world.
TEST_F(WallEndOnOpening, AnAcceptedSplitLeavesTheRehostedOpeningValidAndWhereItWas) {
	ConstraintConfig  cfg = defaults();
	ConstructionWorld world;
	ASSERT_NE(world.addOpening(buildWall(world, 8.0F, "Heavy"), 0.5F, "Door", "Wood", "Regular"), kInvalidOpening);
	const ThicknessPreset stem = standardWood();
	const Vec2			  start = stemStart(7.3F, 30.0F);
	ASSERT_TRUE(ConstructionValidator(cfg, world, construction::test::drawing::landingFrame()).validateWallSegment(snap_test::stored(start), snap_test::stored({7.3F, 6.0F}), stem, kInvalidFoundation).ok());
	ASSERT_TRUE(world.commitSegment(construction::test::drawing::landingFrame(), mm(start.x, start.y), mm(7.3F, 6.0F), "Wood", "Standard", kInvalidFoundation, world.version()).ok());

	const Opening&	   door = world.openings().front();
	const WallSegment* hosted = world.getSegment(door.segment);
	ASSERT_NE(hosted, nullptr);
	const double startX = static_cast<double>(world.getVertex(hosted->v0)->millimeters.x) / 1000.0;
	const double endX = static_cast<double>(world.getVertex(hosted->v1)->millimeters.x) / 1000.0;
	EXPECT_NEAR(startX + (endX - startX) * static_cast<double>(door.t), 6.0, 1e-3) << "the door is still at x = 6 m";
	EXPECT_NEAR(endX, 7.3, 1e-3) << "on the half that ends at the new junction";
	EXPECT_TRUE(ConstructionValidator(cfg, world, construction::test::drawing::landingFrame()).validateOpening(door.segment, door.t, door.type, door.material, door.thicknessPreset, door.id).ok());
}

TEST_F(OpeningValidation, UnknownSegmentRejected) {
	ConstraintConfig	  cfg = defaults();
	ConstructionWorld	  world;
	ConstructionValidator validator(cfg, world, construction::test::drawing::landingFrame());
	// No segment with id 999 exists.
	EXPECT_EQ(validator.validateOpening(999, 0.5F, "Door", "Wood", "Regular").code, ValidationCode::OpeningSegmentInvalid);
}

TEST_F(OpeningValidation, UnknownTypeRejected) {
	ConstraintConfig  cfg = defaults();
	ConstructionWorld world;
	SegmentId		  seg = buildWall(world, 6.0F);

	ConstructionValidator validator(cfg, world, construction::test::drawing::landingFrame());
	EXPECT_EQ(validator.validateOpening(seg, 0.5F, "Skylight", "Wood", "Regular").code, ValidationCode::OpeningTypeInvalid);
}

TEST_F(OpeningValidation, UnknownMaterialRejected) {
	ConstraintConfig  cfg = defaults();
	ConstructionWorld world;
	SegmentId		  seg = buildWall(world, 6.0F);

	ConstructionValidator validator(cfg, world, construction::test::drawing::landingFrame());
	EXPECT_EQ(validator.validateOpening(seg, 0.5F, "Door", "Adamantium", "Regular").code, ValidationCode::OpeningMaterialInvalid);
}

TEST_F(OpeningValidation, UnknownThicknessRejected) {
	ConstraintConfig  cfg = defaults();
	ConstructionWorld world;
	SegmentId		  seg = buildWall(world, 6.0F);

	ConstructionValidator validator(cfg, world, construction::test::drawing::landingFrame());
	EXPECT_EQ(validator.validateOpening(seg, 0.5F, "Door", "Wood", "Standard").code, ValidationCode::OpeningThicknessInvalid);
}

// A door or window is never thicker than its wall. The registry here is the test's own, with an opening
// thickness the same as the Light wall's (0.15 m) and one over it (0.18 m), which the shipped presets
// never are.
TEST_F(OpeningValidation, OpeningThickerThanWallIsRefused) {
	const test_support::TempFolder temporary("opening-thickness");
	const std::filesystem::path	   materials = temporary.path() / "materials.xml";
	std::ofstream(materials) << R"(<?xml version="1.0"?>
<ConstructionMaterials>
  <Foundation>
    <Material name="Wood">
      <costRatePerSquareMeter>2.0</costRatePerSquareMeter>
      <workRatePerSquareMeter>12.0</workRatePerSquareMeter>
      <hp>40.0</hp>
      <flammability>0.8</flammability>
      <beauty>1.0</beauty>
      <speedModifier>1.15</speedModifier>
    </Material>
  </Foundation>
  <Wall>
    <Material name="Wood">
      <Preset name="Light">
        <thicknessMeters>0.15</thicknessMeters>
        <costMultiplier>1.0</costMultiplier>
        <workMultiplier>1.0</workMultiplier>
        <hpMultiplier>1.0</hpMultiplier>
        <insulation>0.2</insulation>
      </Preset>
      <Preset name="Standard">
        <thicknessMeters>0.20</thicknessMeters>
        <costMultiplier>1.0</costMultiplier>
        <workMultiplier>1.0</workMultiplier>
        <hpMultiplier>1.0</hpMultiplier>
        <insulation>0.4</insulation>
      </Preset>
    </Material>
  </Wall>
  <Opening defaultThickness="Flush">
    <Thickness name="Flush"><thicknessMeters>0.15</thicknessMeters></Thickness>
    <Thickness name="Proud"><thicknessMeters>0.18</thicknessMeters></Thickness>
    <Type name="Door">
      <material>Wood</material>
      <widthMeters>0.9</widthMeters>
      <pathable>true</pathable>
      <transparentToSight>true</transparentToSight>
      <costItems>3.0</costItems>
      <workUnits>60.0</workUnits>
      <sillMeters>0</sillMeters>
      <headMeters>2.0</headMeters>
    </Type>
  </Opening>
</ConstructionMaterials>)";
	ConstructionRegistry::Get().clear();
	ASSERT_TRUE(ConstructionRegistry::Get().loadMaterials(materials.string()));

	ConstraintConfig  cfg = defaults();
	ConstructionWorld world;
	const SegmentId	  light = buildWall(world, 6.0F, "Light");
	const auto		  standard = world.commitSegment(construction::test::drawing::landingFrame(), mm(2.0F, 12.0F), mm(8.0F, 12.0F), "Wood", "Standard", world.foundations().front().id, world.version());
	ASSERT_TRUE(standard.ok());

	ConstructionValidator  validator(cfg, world, construction::test::drawing::landingFrame());
	const ValidationResult refused = validator.validateOpening(light, 0.5F, "Door", "Wood", "Proud");
	EXPECT_EQ(refused.code, ValidationCode::OpeningThickerThanWall);
	EXPECT_NEAR(refused.measuredValue, 0.18, 1e-6);
	EXPECT_EQ(validationReason(refused.code), "thicker than the wall");
	// It is the wall's answer, so it is the reason even where the spot is wrong too.
	EXPECT_EQ(validator.validateOpening(light, 0.01F, "Door", "Wood", "Proud").code, ValidationCode::OpeningThickerThanWall);

	EXPECT_TRUE(validator.validateOpening(light, 0.5F, "Door", "Wood", "Flush").ok());
	EXPECT_TRUE(validator.validateOpening(standard.id, 0.5F, "Door", "Wood", "Proud").ok());
}

TEST_F(OpeningValidation, ParamOutOfRangeRejected) {
	ConstraintConfig  cfg = defaults();
	ConstructionWorld world;
	SegmentId		  seg = buildWall(world, 6.0F);

	ConstructionValidator validator(cfg, world, construction::test::drawing::landingFrame());
	EXPECT_EQ(validator.validateOpening(seg, 1.5F, "Door", "Wood", "Regular").code, ValidationCode::OpeningParamOutOfRange);
	EXPECT_EQ(validator.validateOpening(seg, -0.1F, "Door", "Wood", "Regular").code, ValidationCode::OpeningParamOutOfRange);
}

TEST_F(OpeningValidation, NonFiniteParamRejected) {
	ConstraintConfig  cfg = defaults();
	ConstructionWorld world;
	SegmentId		  seg = buildWall(world, 6.0F);

	ConstructionValidator validator(cfg, world, construction::test::drawing::landingFrame());
	for (const float t : {std::numeric_limits<float>::quiet_NaN(), std::numeric_limits<float>::infinity(),
						  -std::numeric_limits<float>::infinity()}) {
		EXPECT_EQ(validator.validateOpening(seg, t, "Door", "Wood", "Regular").code, ValidationCode::OpeningParamOutOfRange) << t;
	}
}

TEST_F(OpeningValidation, FreeEndAndStraightJoinMeasureFromTheVertex) {
	ConstraintConfig  cfg = defaults();
	ConstructionWorld world;
	std::vector<Vec2> sq = {{0.0F, 0.0F}, {20.0F, 0.0F}, {20.0F, 20.0F}, {0.0F, 20.0F}};
	auto			  f = world.commitFoundation(construction::test::drawing::landingFrame(), construction::test::drawing::millimetersAt(sq), "Wood");
	ASSERT_TRUE(f.ok());
	// Two collinear Standard walls, (2,6)->(6,6) and (6,6)->(10,6): the first has a free end at v0 and a
	// straight join at v1. The nearest door centre is margin + half the door, 0.75 m, from the vertex.
	auto first = world.commitSegment(construction::test::drawing::landingFrame(), mm(2.0F, 6.0F), mm(6.0F, 6.0F), "Wood", "Standard", f.id, world.version());
	auto second = world.commitSegment(construction::test::drawing::landingFrame(), mm(6.0F, 6.0F), mm(10.0F, 6.0F), "Wood", "Standard", f.id, world.version());
	ASSERT_TRUE(first.ok());
	ASSERT_TRUE(second.ok());

	ConstructionValidator validator(cfg, world, construction::test::drawing::landingFrame());
	for (const SegmentId segment : {first.id, second.id}) {
		EXPECT_EQ(validator.validateOpening(segment, 0.745F / 4.0F, "Door", "Wood", "Regular").code, ValidationCode::OpeningMarginTooSmall);
		EXPECT_TRUE(validator.validateOpening(segment, 0.755F / 4.0F, "Door", "Wood", "Regular").ok());
		EXPECT_EQ(validator.validateOpening(segment, 1.0F - 0.745F / 4.0F, "Door", "Wood", "Regular").code, ValidationCode::OpeningMarginTooSmall);
		EXPECT_TRUE(validator.validateOpening(segment, 1.0F - 0.755F / 4.0F, "Door", "Wood", "Regular").ok());
	}
}

TEST_F(OpeningValidation, TooCloseToEndRejected) {
	ConstraintConfig  cfg = defaults(); // openingMargin 0.3 m
	ConstructionWorld world;
	// 6 m wall. A 0.9 m door (half 0.45) at t=0.05 sits 0.3 m from the v0 end:
	// near-edge clearance = 0.05*6 - 0.45 = -0.15 m, well below the 0.3 m margin.
	SegmentId seg = buildWall(world, 6.0F);

	ConstructionValidator validator(cfg, world, construction::test::drawing::landingFrame());
	auto				  r = validator.validateOpening(seg, 0.05F, "Door", "Wood", "Regular");
	EXPECT_EQ(r.code, ValidationCode::OpeningMarginTooSmall);
}

TEST_F(OpeningValidation, WallTooShortRejected) {
	ConstraintConfig  cfg = defaults(); // openingMargin 0.3 m
	ConstructionWorld world;
	// A 1.0 m wall cannot host a 0.9 m door plus 2*0.3 m margins (needs 1.5 m).
	SegmentId seg = buildWall(world, 1.0F);

	ConstructionValidator validator(cfg, world, construction::test::drawing::landingFrame());
	EXPECT_EQ(validator.validateOpening(seg, 0.5F, "Door", "Wood", "Regular").code, ValidationCode::OpeningWallTooShort);
}

TEST_F(OpeningValidation, SecondOpeningOverlappingFirstRejected) {
	ConstraintConfig  cfg = defaults();
	ConstructionWorld world;
	// 8 m wall: room for two doors if spaced apart. Place the first at t=0.4.
	SegmentId seg = buildWall(world, 8.0F);
	ASSERT_NE(world.addOpening(seg, 0.4F, "Door", "Wood", "Regular"), kInvalidOpening);

	ConstructionValidator validator(cfg, world, construction::test::drawing::landingFrame());
	// A second door at t=0.45 (0.4 m apart along an 8 m wall = 0.4 m between
	// centers). Each half-width is 0.45 m, so the near edges already overlap; the
	// inter-opening margin makes it worse. Must reject as OpeningOverlap.
	auto r = validator.validateOpening(seg, 0.45F, "Door", "Wood", "Regular");
	EXPECT_EQ(r.code, ValidationCode::OpeningOverlap);
}

TEST_F(OpeningValidation, SecondOpeningClearOfFirstValid) {
	ConstraintConfig  cfg = defaults();
	ConstructionWorld world;
	// 8 m wall. First door near the v0 end, second near the v1 end: well clear.
	SegmentId seg = buildWall(world, 8.0F);
	ASSERT_NE(world.addOpening(seg, 0.2F, "Door", "Wood", "Regular"), kInvalidOpening);

	ConstructionValidator validator(cfg, world, construction::test::drawing::landingFrame());
	EXPECT_TRUE(validator.validateOpening(seg, 0.8F, "Door", "Wood", "Regular").ok());
}

// --- Openings at corners (WOR-864) ------------------------------------------
//
// The end margin is measured from where the wall's band ends, which a corner
// trims back from the vertex: about 0.48 m for Heavy walls at 35 degrees. The
// expected trims come from resolveWallBands, the same offsetter the renderer
// draws with, not from the code under test.

namespace {

	// Every wall in `world` as the renderer resolves it; the trims (meters) of
	// `segment`'s band at its v0 and v1 ends.
	std::pair<double, double> drawnTrimsMeters(const ConstructionWorld& world, SegmentId segment) {
		std::vector<geometry::WallSegment> walls;
		std::size_t						   target = 0;
		for (const WallSegment& s : world.segments()) {
			const auto* preset = ConstructionRegistry::Get().getThicknessPreset(s.material, s.thicknessPreset);
			if (s.id == segment) {
				target = walls.size();
			}
			walls.push_back({world.getVertex(s.v0)->millimeters, world.getVertex(s.v1)->millimeters, preset->halfThicknessMm});
		}
		const geometry::WallBands bands = geometry::resolveWallBands(walls, geometry::kDefaultMiterLimit);
		EXPECT_EQ(bands.status, geometry::OffsetStatus::Ok);
		return {static_cast<double>(bands.trimAtA[target]) / 1000.0, static_cast<double>(bands.trimAtB[target]) / 1000.0};
	}

	// Two walls from (4,4): one 4 m along +x (returned), one 4 m at `degrees` from it.
	SegmentId buildCorner(ConstructionWorld& world, float degrees, const std::string& thickness, const std::string& otherThickness) {
		std::vector<Vec2> sq = {{0.0F, 0.0F}, {20.0F, 0.0F}, {20.0F, 20.0F}, {0.0F, 20.0F}};
		auto			  f = world.commitFoundation(construction::test::drawing::landingFrame(), construction::test::drawing::millimetersAt(sq), "Wood");
		EXPECT_TRUE(f.ok());
		const float radians = degrees * std::numbers::pi_v<float> / 180.0F;
		auto		seg = world.commitSegment(construction::test::drawing::landingFrame(), mm(4.0F, 4.0F), mm(8.0F, 4.0F), "Wood", thickness, f.id, world.version());
		auto		other = world.commitSegment(
			   construction::test::drawing::landingFrame(),
			   mm(4.0F, 4.0F),
			   mm(4.0F + 4.0F * std::cos(radians), 4.0F + 4.0F * std::sin(radians)),
			   "Wood",
			   otherThickness,
			   f.id,
			   world.version()
		   );
		EXPECT_TRUE(seg.ok());
		EXPECT_TRUE(other.ok());
		return seg.id;
	}

} // namespace

TEST_F(OpeningValidation, DoorAtTheOldNearestSpotInAnAcuteHeavyCornerRefused) {
	ConstraintConfig  cfg = defaults();
	ConstructionWorld world;
	const SegmentId	  seg = buildCorner(world, 35.0F, "Heavy", "Heavy");
	const double	  trim = drawnTrimsMeters(world, seg).first;
	ASSERT_NEAR(trim, 0.476, 0.01);

	ConstructionValidator validator(cfg, world, construction::test::drawing::landingFrame());
	// 0.75 m from the vertex was the nearest the margin allowed from the vertex; the
	// door's end would sit 0.18 m inside the corner piece.
	EXPECT_EQ(validator.validateOpening(seg, 0.75F / 4.0F, "Door", "Wood", "Regular").code, ValidationCode::OpeningMarginTooSmall);
	// The nearest now: trim + margin + half the door, about 1.226 m.
	EXPECT_EQ(validator.validateOpening(seg, 1.22F / 4.0F, "Door", "Wood", "Regular").code, ValidationCode::OpeningMarginTooSmall);
	EXPECT_TRUE(validator.validateOpening(seg, 1.23F / 4.0F, "Door", "Wood", "Regular").ok());
}

TEST_F(OpeningValidation, RightAngleCornerMeasuresFromTheCornerPiece) {
	ConstraintConfig  cfg = defaults();
	ConstructionWorld world;
	const SegmentId	  seg = buildCorner(world, 90.0F, "Heavy", "Heavy");
	ASSERT_NEAR(drawnTrimsMeters(world, seg).first, 0.15, 0.002);

	ConstructionValidator validator(cfg, world, construction::test::drawing::landingFrame());
	// The piece reaches the Heavy half-thickness along the wall: nearest centre
	// 0.15 + 0.3 + 0.45 = 0.9 m, where from the vertex it was 0.75 m.
	EXPECT_EQ(validator.validateOpening(seg, 0.895F / 4.0F, "Door", "Wood", "Regular").code, ValidationCode::OpeningMarginTooSmall);
	EXPECT_TRUE(validator.validateOpening(seg, 0.905F / 4.0F, "Door", "Wood", "Regular").ok());
}

TEST_F(OpeningValidation, SegmentBetweenTwoAcuteCornersTooShortForAnOpening) {
	ConstraintConfig  cfg = defaults();
	ConstructionWorld world;
	std::vector<Vec2> sq = {{0.0F, 0.0F}, {20.0F, 0.0F}, {20.0F, 20.0F}, {0.0F, 20.0F}};
	auto			  f = world.commitFoundation(construction::test::drawing::landingFrame(), construction::test::drawing::millimetersAt(sq), "Wood");
	ASSERT_TRUE(f.ok());
	// A 2 m Heavy wall with a 30 degree corner at each end. From the vertices it
	// held a door (2 >= 0.9 + 2 * 0.3); its band is trimmed about 0.56 m at each end.
	auto seg = world.commitSegment(construction::test::drawing::landingFrame(), mm(6.0F, 4.0F), mm(8.0F, 4.0F), "Wood", "Heavy", f.id, world.version());
	ASSERT_TRUE(seg.ok());
	const float cos30 = std::cos(std::numbers::pi_v<float> / 6.0F);
	ASSERT_TRUE(world.commitSegment(construction::test::drawing::landingFrame(), mm(6.0F, 4.0F), mm(6.0F + 3.0F * cos30, 5.5F), "Wood", "Heavy", f.id, world.version()).ok());
	ASSERT_TRUE(world.commitSegment(construction::test::drawing::landingFrame(), mm(8.0F, 4.0F), mm(8.0F - 3.0F * cos30, 2.5F), "Wood", "Heavy", f.id, world.version()).ok());
	const auto [trimV0, trimV1] = drawnTrimsMeters(world, seg.id);
	ASSERT_GT(trimV0, 0.55);
	ASSERT_GT(trimV1, 0.55);

	ConstructionValidator validator(cfg, world, construction::test::drawing::landingFrame());
	EXPECT_EQ(validator.validateOpening(seg.id, 0.5F, "Door", "Wood", "Regular").code, ValidationCode::OpeningWallTooShort);
	EXPECT_EQ(validator.validateOpening(seg.id, 0.5F, "Window", "Wood", "Regular").code, ValidationCode::OpeningWallTooShort);
}

TEST(ConstructionValidator, FoundationValidationUnchangedWithWalls) {
	// Committing a wall must not perturb foundation validatePoint/validateRing.
	ConstraintConfig  cfg = defaults();
	ConstructionWorld world;
	auto			  f = world.commitFoundation(construction::test::drawing::landingFrame(), construction::test::drawing::millimetersAt(squareRing()), "Wood");
	ASSERT_TRUE(f.ok());
	ASSERT_TRUE(world.commitSegment(construction::test::drawing::landingFrame(), mm(1.0F, 1.0F), mm(4.0F, 1.0F), "Wood", "Standard", f.id, world.version()).ok());

	ConstructionValidator validator(cfg, world, construction::test::drawing::landingFrame());
	// A disjoint square still validates clean.
	std::vector<Vec2> far = {{20.0F, 20.0F}, {25.0F, 20.0F}, {25.0F, 25.0F}, {20.0F, 25.0F}};
	EXPECT_TRUE(validator.validateRing(snap_test::stored(far), "Wood").ok());
	// And a good in-progress foundation point still passes.
	std::vector<Vec2> chain = {{20.0F, 20.0F}, {25.0F, 20.0F}};
	EXPECT_TRUE(validator.validatePoint(snap_test::stored(chain), snap_test::stored({25.0F, 25.0F})).ok());
}

// --- Foundation clearance -------------------------------------------------

TEST(ConstructionValidator, FoundationTooCloseToAnotherRejected) {
	ConstraintConfig  cfg = defaults(); // pathingClearance 0.7 m
	ConstructionWorld world;
	ASSERT_TRUE(world.commitFoundation(construction::test::drawing::landingFrame(), construction::test::drawing::millimetersAt(squareRing()), "Wood").ok());

	ConstructionValidator validator(cfg, world, construction::test::drawing::landingFrame());
	std::vector<Vec2>	  sliver = {{5.3F, 0.0F}, {10.0F, 0.0F}, {10.0F, 5.0F}, {5.3F, 5.0F}};
	EXPECT_EQ(validator.validateRing(snap_test::stored(sliver), "Wood").code, ValidationCode::TooCloseToFoundation);
}

TEST(ConstructionValidator, FoundationSnappedEdgeToEdgeOk) {
	ConstraintConfig  cfg = defaults();
	ConstructionWorld world;
	ASSERT_TRUE(world.commitFoundation(construction::test::drawing::landingFrame(), construction::test::drawing::millimetersAt(squareRing()), "Wood").ok());

	ConstructionValidator validator(cfg, world, construction::test::drawing::landingFrame());
	std::vector<Vec2>	  adjacent = {{5.0F, 0.0F}, {10.0F, 0.0F}, {10.0F, 5.0F}, {5.0F, 5.0F}};
	EXPECT_TRUE(validator.validateRing(snap_test::stored(adjacent), "Wood").ok());
	std::vector<Vec2> clear = {{5.7F, 0.0F}, {10.0F, 0.0F}, {10.0F, 5.0F}, {5.7F, 5.0F}};
	EXPECT_TRUE(validator.validateRing(snap_test::stored(clear), "Wood").ok());
}

TEST(ConstructionValidator, TouchingOneLegDoesNotExcuseASliverAtTheOther) {
	ConstraintConfig  cfg = defaults();
	ConstructionWorld world;
	// An L: its notch is the square x 4..10, y 4..10.
	std::vector<Vec2> ell = {{0.0F, 0.0F}, {10.0F, 0.0F}, {10.0F, 4.0F}, {4.0F, 4.0F}, {4.0F, 10.0F}, {0.0F, 10.0F}};
	ASSERT_TRUE(world.commitFoundation(construction::test::drawing::landingFrame(), construction::test::drawing::millimetersAt(ell), "Wood").ok());

	ConstructionValidator validator(cfg, world, construction::test::drawing::landingFrame());
	// Flush against the notch's vertical leg, 0.3 m off its horizontal one.
	std::vector<Vec2> inNotch = {{4.0F, 4.3F}, {9.0F, 4.3F}, {9.0F, 9.0F}, {4.0F, 9.0F}};
	EXPECT_EQ(validator.validateRing(snap_test::stored(inNotch), "Wood").code, ValidationCode::JoinedEdgesTooClose);
	EXPECT_EQ(validator.validateRing(snap_test::stored(inNotch), "Stone").code, ValidationCode::TooCloseToFoundation);
	// Flush against both legs is fine.
	std::vector<Vec2> fitted = {{4.0F, 4.0F}, {9.0F, 4.0F}, {9.0F, 9.0F}, {4.0F, 9.0F}};
	EXPECT_TRUE(validator.validateRing(snap_test::stored(fitted), "Wood").ok());
}

TEST(ConstructionValidator, SharedEdgeThatAnglesAwayOk) {
	ConstraintConfig  cfg = defaults();
	ConstructionWorld world;
	ASSERT_TRUE(world.commitFoundation(construction::test::drawing::landingFrame(), construction::test::drawing::millimetersAt(squareRing()), "Wood").ok());

	ConstructionValidator validator(cfg, world, construction::test::drawing::landingFrame());
	// Shares x = 5 from y 0 to 3 with the 5x5 square, then leaves it at an angle.
	// The vertex at the end of the shared run touches; nothing else comes close.
	std::vector<Vec2> angled = {{5.0F, 0.0F}, {10.0F, 0.0F}, {10.0F, 6.0F}, {7.0F, 6.0F}, {5.0F, 3.0F}};
	EXPECT_TRUE(validator.validateRing(snap_test::stored(angled), "Wood").ok());
}

// --- Foundation Modify ----------------------------------------------------

namespace {

	std::vector<Vec2> rect(float x0, float y0, float x1, float y1) {
		return {{x0, y0}, {x1, y0}, {x1, y1}, {x0, y1}};
	}

	geometry::Ring millimetres(const std::vector<Vec2>& chain) {
		geometry::Ring ring;
		for (const Vec2 point : chain) {
			ring.push_back(geometry::quantize(point));
		}
		return ring;
	}

	double areaOf(const geometry::Ring& ring) {
		return std::abs(geometry::signedAreaSquareMeters(ring));
	}

	// A 6 m by 4 m bump out of the 10 m square's right side, the addition most cases draw.
	const std::vector<Vec2> kRightBump{{10.0F, 2.0F}, {14.0F, 2.0F}, {14.0F, 8.0F}, {10.0F, 8.0F}};
	// A 3 m by 4 m corner cut from the square's bottom right.
	const std::vector<Vec2> kCornerCut{{7.0F, 0.0F}, {7.0F, 4.0F}, {10.0F, 4.0F}};

} // namespace

class FoundationModifyValidation : public ::testing::Test {
  protected:
	void SetUp() override {
		ConstructionRegistry::Get().clear();
		ASSERT_TRUE(ConstructionRegistry::Get().load(constructionConfigFolder().string()));
		const auto committed = world.commitFoundation(construction::test::drawing::landingFrame(), construction::test::drawing::millimetersAt(rect(0.0F, 0.0F, 10.0F, 10.0F)), "Wood");
		ASSERT_TRUE(committed.ok());
		target = committed.id;
	}
	void TearDown() override { ConstructionRegistry::Get().clear(); }

	FoundationModifyResult modify(const std::vector<Vec2>& chain, bool subtract) const {
		return ConstructionValidator(cfg, world, construction::test::drawing::landingFrame()).validateModify(target, millimetres(chain), subtract, &blueprint);
	}

	ConstraintConfig		cfg = defaults();
	ConstructionWorld		world;
	FoundationId			target = kInvalidFoundation;
	ecs::StructureBlueprint blueprint; // the target's mirror: fresh, so editable
};

TEST_F(FoundationModifyValidation, ABlueprintAdditionGrowsTheOutlineByThePiece) {
	const auto result = modify(kRightBump, false);
	ASSERT_TRUE(result.ok()) << validationReason(result.validation.code);
	EXPECT_NEAR(areaOf(result.outline.outer), 124.0, 1e-6);
	EXPECT_NEAR(areaOf(result.piece.outer), 24.0, 1e-6) << "the only new ground";
	EXPECT_EQ(result.outline.outer.size(), 8U) << "the square's four corners, the chain's two ends and its two points";
}

TEST_F(FoundationModifyValidation, ABlueprintCutKeepsTheLargerPart) {
	const auto result = modify(kCornerCut, true);
	ASSERT_TRUE(result.ok()) << validationReason(result.validation.code);
	EXPECT_NEAR(areaOf(result.outline.outer), 88.0, 1e-6);
	EXPECT_NEAR(areaOf(result.piece.outer), 12.0, 1e-6);
}

// Materials delivered or work done refuse an addition, from the state alone; a cut goes through.
TEST_F(FoundationModifyValidation, ASuppliedBlueprintRefusesAnAdditionAndTakesACut) {
	const ConstructionValidator validator(cfg, world, construction::test::drawing::landingFrame());
	blueprint.delivered = {{"Wood", 1}};
	EXPECT_EQ(modify(kRightBump, false).validation.code, ValidationCode::ModifyMaterialsDelivered);
	EXPECT_EQ(validator.validateModifyTarget(target, false, &blueprint).code, ValidationCode::ModifyMaterialsDelivered);
	EXPECT_TRUE(modify(kCornerCut, true).ok());
	EXPECT_TRUE(validator.validateModifyTarget(target, true, &blueprint).ok());
	EXPECT_EQ(validationReason(ValidationCode::ModifyMaterialsDelivered), "materials already delivered");

	blueprint.delivered.clear();
	blueprint.workDone = 1.0F;
	EXPECT_EQ(modify(kRightBump, false).validation.code, ValidationCode::ModifyMaterialsDelivered);
	EXPECT_TRUE(modify(kCornerCut, true).ok());
}

TEST_F(FoundationModifyValidation, AFoundationMarkedForDemolitionIsRefused) {
	blueprint.demolishing = true;
	EXPECT_EQ(modify(kCornerCut, true).validation.code, ValidationCode::BeingDemolished);

	// A built one too: an extension made now would hold the teardown open.
	world.setState(target, FoundationState::Built);
	blueprint.phase = ecs::StructureBlueprint::BuildPhase::Complete;
	EXPECT_EQ(modify(kRightBump, false).validation.code, ValidationCode::BeingDemolished);
	blueprint.demolishing = false;
	EXPECT_TRUE(modify(kRightBump, false).ok());
}

// A cut on a built foundation is judged like a blueprint's, and the wall over the part is listed.
TEST_F(FoundationModifyValidation, ABuiltCutIsAcceptedWithTheWallsItTakes) {
	world.setState(target, FoundationState::Built);
	blueprint.phase = ecs::StructureBlueprint::BuildPhase::Complete;
	const SegmentId over =
		world.commitSegment(construction::test::drawing::landingFrame(), geometry::quantize({1.0F, 2.0F}), geometry::quantize({9.0F, 2.0F}), "Wood", "Standard", target, world.version())
			.id;
	const SegmentId clear =
		world.commitSegment(construction::test::drawing::landingFrame(), geometry::quantize({1.0F, 8.0F}), geometry::quantize({9.0F, 8.0F}), "Wood", "Standard", target, world.version())
			.id;
	ASSERT_NE(clear, kInvalidSegment);
	EXPECT_TRUE(ConstructionValidator(cfg, world, construction::test::drawing::landingFrame()).validateModifyTarget(target, true, &blueprint).ok());
	const auto result = modify(kCornerCut, true);
	ASSERT_TRUE(result.ok()) << validationReason(result.validation.code);
	EXPECT_EQ(result.takenWalls, std::vector<SegmentId>{over}) << "the whole segment, the stretch on the kept floor too";
	EXPECT_EQ(wallsOutsideOutline(world, target, construction::test::drawing::landingFrame(), result.outline), result.takenWalls) << "the one rule the gate reads";
}

// One change at a time on a built foundation: a pending removal refuses an addition and a second cut, and a pending
// extension refuses a cut, from the state alone.
TEST_F(FoundationModifyValidation, APendingChangeRefusesTheNext) {
	world.setState(target, FoundationState::Built);
	blueprint.phase = ecs::StructureBlueprint::BuildPhase::Complete;
	const auto cut = modify(kCornerCut, true);
	ASSERT_TRUE(cut.ok());
	const RemovalCommitResult removal = world.commitRemoval(target, construction::test::drawing::landingFrame(), cut.piece, cut.outline);
	ASSERT_TRUE(removal.ok());
	EXPECT_EQ(modify({{0.0F, 6.0F}, {3.0F, 6.0F}, {3.0F, 10.0F}}, true).validation.code, ValidationCode::RemovalPending);
	EXPECT_EQ(modify(kRightBump, false).validation.code, ValidationCode::RemovalPending);
	EXPECT_EQ(validationReason(ValidationCode::RemovalPending), "finish the pending removal first");

	ASSERT_TRUE(world.removeRemoval(removal.id));
	const auto addition = modify(kRightBump, false);
	ASSERT_TRUE(addition.ok());
	ASSERT_TRUE(world.commitExtension(target, construction::test::drawing::landingFrame(), addition.piece.outer).ok());
	EXPECT_EQ(modify(kCornerCut, true).validation.code, ValidationCode::ExtensionPending);
	EXPECT_EQ(ConstructionValidator(cfg, world, construction::test::drawing::landingFrame()).validateModifyTarget(target, true, &blueprint).code, ValidationCode::ExtensionPending);
}

// While the floor of the corner is pending removal, nothing new is drawn on it: a wall's first point there, a segment whose
// band reaches into it, and a new foundation flush against its outer edge read "being removed". A wall along the cut line on
// the kept floor and a foundation flush against the kept part are fine.
TEST_F(FoundationModifyValidation, APartBeingRemovedTakesNothingNew) {
	world.setState(target, FoundationState::Built);
	blueprint.phase = ecs::StructureBlueprint::BuildPhase::Complete;
	const auto cut = modify(kCornerCut, true);
	ASSERT_TRUE(cut.ok());
	ASSERT_TRUE(world.commitRemoval(target, construction::test::drawing::landingFrame(), cut.piece, cut.outline).ok());
	const assets::ThicknessPreset* standard = ConstructionRegistry::Get().getThicknessPreset("Wood", "Standard");
	ASSERT_NE(standard, nullptr);
	const ConstructionValidator validator(cfg, world, construction::test::drawing::landingFrame());

	EXPECT_EQ(validator.validateWallPoint(geometry::Ring{}, snap_test::stored({8.5F, 1.0F}), *standard, target).code, ValidationCode::BeingRemoved);
	EXPECT_TRUE(validator.validateWallPoint(geometry::Ring{}, snap_test::stored({5.0F, 1.0F}), *standard, target).ok());
	EXPECT_EQ(validator.validateWallPoint(snap_test::stored({{5.0F, 1.0F}}), snap_test::stored({9.0F, 1.0F}), *standard, target).code, ValidationCode::BeingRemoved);
	EXPECT_EQ(validator.validateWallSegment(snap_test::stored({1.0F, 2.0F}), snap_test::stored({9.0F, 2.0F}), *standard, target).code, ValidationCode::BeingRemoved);
	EXPECT_TRUE(validator.validateWallSegment(snap_test::stored({6.9F, 0.5F}), snap_test::stored({6.9F, 3.5F}), *standard, target).ok()) << "its face on the cut line";
	EXPECT_EQ(validationReason(ValidationCode::BeingRemoved), "being removed");

	EXPECT_EQ(validator.validateRing(snap_test::stored(rect(10.0F, 0.0F, 13.0F, 3.0F)), "Wood").code, ValidationCode::BeingRemoved) << "against the part's side";
	EXPECT_EQ(validator.validateRing(snap_test::stored(rect(7.0F, -3.0F, 10.0F, 0.0F)), "Wood").code, ValidationCode::BeingRemoved) << "below the part";
	EXPECT_TRUE(validator.validateRing(snap_test::stored(rect(10.0F, 4.0F, 13.0F, 7.0F)), "Wood").ok()) << "against the kept part, touching the cut's end";
	EXPECT_TRUE(validator.validateRing(snap_test::stored(rect(0.0F, -3.0F, 7.0F, 0.0F)), "Wood").ok()) << "below the kept part, touching the cut's other end";
}

// A neighbour already flush against the part keeps that touch: a change on its far side is fine, and only a new touch
// of the part's outer edge is refused. Once with a square piece, once with a triangle.
TEST_F(FoundationModifyValidation, ANeighbourAlreadyFlushAgainstThePartMayStillChange) {
	world.setState(target, FoundationState::Built);
	blueprint.phase = ecs::StructureBlueprint::BuildPhase::Complete;
	for (const std::vector<Vec2>& cutChain : {kCornerCut, std::vector<Vec2>{{7.0F, 0.0F}, {10.0F, 3.0F}}}) {
		SCOPED_TRACE(cutChain.size() == 2 ? "a triangle" : "a square");
		ConstructionWorld  local;
		const FoundationId square = local.commitFoundation(construction::test::drawing::landingFrame(), construction::test::drawing::millimetersAt(rect(0.0F, 0.0F, 10.0F, 10.0F)), "Wood").id;
		const FoundationId beside = local.commitFoundation(construction::test::drawing::landingFrame(), construction::test::drawing::millimetersAt(rect(10.0F, 0.0F, 20.0F, 10.0F)), "Wood").id;
		const FoundationId apart = local.commitFoundation(construction::test::drawing::landingFrame(), construction::test::drawing::millimetersAt(rect(5.0F, -10.0F, 15.0F, -5.0F)), "Wood").id;
		for (const FoundationId id : {square, beside, apart}) {
			local.setState(id, FoundationState::Built);
		}
		const auto cut = ConstructionValidator(cfg, local, construction::test::drawing::landingFrame()).validateModify(square, millimetres(cutChain), true, &blueprint);
		ASSERT_TRUE(cut.ok()) << validationReason(cut.validation.code);
		ASSERT_TRUE(local.commitRemoval(square, construction::test::drawing::landingFrame(), cut.piece, cut.outline).ok());
		const ConstructionValidator validator(cfg, local, construction::test::drawing::landingFrame());

		const auto farSide =
			validator.validateModify(beside, millimetres({{20.0F, 2.0F}, {24.0F, 2.0F}, {24.0F, 8.0F}, {20.0F, 8.0F}}), false, &blueprint);
		EXPECT_TRUE(farSide.ok()) << validationReason(farSide.validation.code);
		// The foundation below grown up against the part's bottom edge touches it for the first time.
		const auto reaching =
			validator.validateModify(apart, millimetres({{6.0F, -5.0F}, {6.0F, 0.0F}, {9.0F, 0.0F}, {9.0F, -5.0F}}), false, &blueprint);
		EXPECT_EQ(reaching.validation.code, ValidationCode::BeingRemoved);
	}
}

// The touch is judged as stretches along each outer edge of the part, not sampled points: a neighbour that grows along
// the edge past where it touched before is refused even when its ends and the edge's middle were touched already, at
// either end; one that keeps its touch or shrinks it may change.
TEST_F(FoundationModifyValidation, ANeighbourMayNotLengthenItsTouchOfThePart) {
	ecs::StructureBlueprint built;
	built.phase = ecs::StructureBlueprint::BuildPhase::Complete;
	const auto setUp = [&](ConstructionWorld& local, const std::vector<Vec2>& cutChain, const std::vector<Vec2>& neighbour) {
		const FoundationId square = local.commitFoundation(construction::test::drawing::landingFrame(), construction::test::drawing::millimetersAt(rect(0.0F, 0.0F, 10.0F, 10.0F)), "Wood").id;
		const FoundationId beside = local.commitFoundation(construction::test::drawing::landingFrame(), construction::test::drawing::millimetersAt(neighbour), "Wood").id;
		local.setState(square, FoundationState::Built);
		local.setState(beside, FoundationState::Built);
		const auto cut = ConstructionValidator(cfg, local, construction::test::drawing::landingFrame()).validateModify(square, millimetres(cutChain), true, &built);
		EXPECT_TRUE(cut.ok()) << validationReason(cut.validation.code);
		EXPECT_TRUE(local.commitRemoval(square, construction::test::drawing::landingFrame(), cut.piece, cut.outline).ok());
		return beside;
	};
	{
		SCOPED_TRACE("the reviewer's triangle: touching 3 to 5, grown to 7");
		ConstructionWorld  local;
		const FoundationId beside = setUp(local, {{3.0F, 0.0F}, {5.0F, 2.0F}, {7.0F, 0.0F}}, rect(-2.0F, -4.0F, 5.0F, 0.0F));
		const auto		   grown =
			ConstructionValidator(cfg, local, construction::test::drawing::landingFrame())
				.validateModify(beside, millimetres({{5.0F, -3.0F}, {7.0F, -3.0F}, {7.0F, 0.0F}, {5.0F, 0.0F}}), false, &built);
		EXPECT_EQ(grown.validation.code, ValidationCode::BeingRemoved);
	}
	{
		SCOPED_TRACE("a rectangular notch, touched 4 to 6");
		ConstructionWorld  local;
		const FoundationId beside = setUp(local, {{1.0F, 0.0F}, {1.0F, 3.0F}, {9.0F, 3.0F}, {9.0F, 0.0F}}, rect(4.0F, -6.0F, 6.0F, 0.0F));
		const ConstructionValidator validator(cfg, local, construction::test::drawing::landingFrame());
		const auto					past =
			validator.validateModify(beside, millimetres({{6.0F, -4.0F}, {7.5F, -4.0F}, {7.5F, 0.0F}, {6.0F, 0.0F}}), false, &built);
		EXPECT_EQ(past.validation.code, ValidationCode::BeingRemoved) << "past its far end";
		const auto before =
			validator.validateModify(beside, millimetres({{4.0F, -4.0F}, {2.5F, -4.0F}, {2.5F, 0.0F}, {4.0F, 0.0F}}), false, &built);
		EXPECT_EQ(before.validation.code, ValidationCode::BeingRemoved) << "past its near end";
		const auto elsewhere = validator.validateModify(beside, millimetres({{6.0F, -5.0F}, {5.0F, -5.0F}, {5.0F, -6.0F}}), true, &built);
		EXPECT_TRUE(elsewhere.ok()) << "its touch kept: " << validationReason(elsewhere.validation.code);
		const auto shrunk = validator.validateModify(beside, millimetres({{5.0F, 0.0F}, {5.0F, -1.5F}, {6.0F, -1.5F}}), true, &built);
		EXPECT_TRUE(shrunk.ok()) << "its touch shrunk: " << validationReason(shrunk.validation.code);
	}
}

// A wall placed past the tools onto a part already taken off stands off its foundation: re-adding a smaller part does not
// cover its end, so any later cut takes it, as a wall off its host. One placed by the tool on the re-added part stays.
TEST_F(FoundationModifyValidation, AWallOffItsFoundationAfterARemovalIsTakenByAnyCut) {
	const ConstructionValidator validator(cfg, world, construction::test::drawing::landingFrame());
	ASSERT_EQ(
		world.reshapeFoundation(
			target, construction::test::drawing::landingFrame(), millimetres({{0.0F, 0.0F}, {6.0F, 0.0F}, {6.0F, 5.0F}, {10.0F, 5.0F}, {10.0F, 10.0F}, {0.0F, 10.0F}})),
		CommitStatus::Ok
	);
	world.setState(target, FoundationState::Built);
	blueprint.phase = ecs::StructureBlueprint::BuildPhase::Complete;
	const assets::ThicknessPreset* standard = ConstructionRegistry::Get().getThicknessPreset("Wood", "Standard");
	ASSERT_NE(standard, nullptr);
	EXPECT_EQ(
		validator.validateWallSegment(snap_test::stored({6.1F, 0.5F}), snap_test::stored({6.1F, 4.9F}), *standard, target).code, ValidationCode::NotContainedInHostFoundation
	) << "the tool refuses it: the part is no longer floor";
	const SegmentId offFloor =
		world.commitSegment(construction::test::drawing::landingFrame(), geometry::quantize({6.1F, 0.5F}), geometry::quantize({6.1F, 4.9F}), "Wood", "Standard", target, world.version())
			.id;

	const auto addition = validator.validateModify(target, millimetres({{6.0F, 1.0F}, {8.0F, 1.0F}, {8.0F, 5.0F}}), false, &blueprint);
	ASSERT_TRUE(addition.ok()) << validationReason(addition.validation.code);
	const FoundationId extension = world.commitExtension(target, construction::test::drawing::landingFrame(), addition.piece.outer).id;
	world.setState(extension, FoundationState::Built);
	ASSERT_EQ(world.mergeTouching({}).floors.size(), 1U);
	EXPECT_FALSE(bandContainedInRing(geometry::quantize({6.1F, 0.5F}), geometry::quantize({6.1F, 4.9F}), 100, world.get(target)->ringMillimeters))
		<< "y 0.5 to 1 is still off the floor";
	EXPECT_TRUE(validator.validateWallSegment(snap_test::stored({7.5F, 1.5F}), snap_test::stored({7.5F, 4.5F}), *standard, target).ok()) << "the re-added floor takes a wall";
	const SegmentId onFloor =
		world.commitSegment(construction::test::drawing::landingFrame(), geometry::quantize({7.5F, 1.5F}), geometry::quantize({7.5F, 4.5F}), "Wood", "Standard", target, world.version())
			.id;

	const auto farCut = validator.validateModify(target, millimetres({{2.0F, 10.0F}, {2.0F, 8.0F}, {0.0F, 8.0F}}), true, &blueprint);
	ASSERT_TRUE(farCut.ok()) << validationReason(farCut.validation.code);
	EXPECT_EQ(farCut.takenWalls, std::vector<SegmentId>{offFloor}) << "only the wall that was never on its floor";
	EXPECT_EQ(std::count(farCut.takenWalls.begin(), farCut.takenWalls.end(), onFloor), 0);
}

// The extension is the piece alone and the built target is never touched for it: cancelled, the
// target's ring is the one it had. Built, the merge finds the stretch the two share and gives the
// outline the validation judged, with no corner left on a straight line.
TEST_F(FoundationModifyValidation, ABuiltAdditionIsAnExtensionThatMergesIntoTheOutline) {
	world.setState(target, FoundationState::Built);
	const geometry::Ring before = world.get(target)->ringMillimeters;
	const auto			 result = modify(kRightBump, false);
	ASSERT_TRUE(result.ok()) << validationReason(result.validation.code);
	EXPECT_NEAR(areaOf(result.piece.outer), 24.0, 1e-6);
	EXPECT_NEAR(areaOf(result.outline.outer), 124.0, 1e-6);

	const auto cancelled = world.commitExtension(target, construction::test::drawing::landingFrame(), result.piece.outer);
	ASSERT_TRUE(cancelled.ok());
	EXPECT_EQ(world.get(target)->ringMillimeters, before) << "placed";
	ASSERT_TRUE(world.removeFoundation(cancelled.id));
	EXPECT_EQ(world.get(target)->ringMillimeters, before) << "cancelled";

	const auto extension = world.commitExtension(target, construction::test::drawing::landingFrame(), result.piece.outer);
	ASSERT_TRUE(extension.ok());
	world.setState(extension.id, FoundationState::Built);
	ASSERT_EQ(world.mergeTouching({}).floors.size(), 1U);
	EXPECT_NEAR(world.areaSquareMeters(target), 124.0, 1e-3);
	const geometry::Ring& merged = world.get(target)->ringMillimeters;
	EXPECT_EQ(merged.size(), 8U);
	for (std::size_t index = 0; index < merged.size(); ++index) {
		const auto& previous = merged[(index + merged.size() - 1) % merged.size()];
		const auto& next = merged[(index + 1) % merged.size()];
		EXPECT_NE(geometry::orientation(previous, merged[index], next), geometry::Orientation::Collinear) << index;
	}
}

// The extension's ends on a slanted edge sit off its line by a fraction of a millimetre; the merge
// still finds the stretch they share.
TEST_F(FoundationModifyValidation, AnExtensionOnASlantedEdgeMergesWithTheTargetUntouched) {
	const auto slanted = world.commitFoundation(construction::test::drawing::landingFrame(), construction::test::drawing::millimetersAt(std::vector<Vec2>{{30.0F, 0.0F}, {40.0F, 3.0F}, {40.0F, 10.0F}, {30.0F, 10.0F}}), "Wood");
	ASSERT_TRUE(slanted.ok());
	world.setState(slanted.id, FoundationState::Built);
	const geometry::Ring before = world.get(slanted.id)->ringMillimeters;
	const auto			 result =
		ConstructionValidator(cfg, world, construction::test::drawing::landingFrame())
			.validateModify(
				slanted.id, millimetres({{31.234F, 0.37F}, {31.234F, -2.0F}, {36.0F, -2.0F}, {36.0F, 1.8F}}), false, &blueprint
			);
	ASSERT_TRUE(result.ok()) << validationReason(result.validation.code);
	const auto extension = world.commitExtension(slanted.id, construction::test::drawing::landingFrame(), result.piece.outer);
	ASSERT_TRUE(extension.ok());
	EXPECT_EQ(world.get(slanted.id)->ringMillimeters, before);
	world.setState(extension.id, FoundationState::Built);
	ASSERT_EQ(world.mergeTouching({}).floors.size(), 1U);
	EXPECT_NEAR(world.areaSquareMeters(slanted.id), areaOf(result.outline.outer), 1e-2);
}

TEST_F(FoundationModifyValidation, ABuiltAdditionFromCornerToCornerExtendsByTheWholePiece) {
	world.setState(target, FoundationState::Built);
	const auto result = modify({{10.0F, 0.0F}, {14.0F, 0.0F}, {14.0F, 10.0F}, {10.0F, 10.0F}}, false);
	ASSERT_TRUE(result.ok()) << validationReason(result.validation.code);
	EXPECT_NEAR(areaOf(result.piece.outer), 40.0, 1e-6);
	EXPECT_NEAR(areaOf(result.outline.outer), 140.0, 1e-6);
}

TEST_F(FoundationModifyValidation, ASecondAdditionWhileAnExtensionIsPendingIsRefused) {
	world.setState(target, FoundationState::Built);
	const auto first = modify(kRightBump, false);
	ASSERT_TRUE(first.ok());
	const auto extension = world.commitExtension(target, construction::test::drawing::landingFrame(), first.piece.outer);
	ASSERT_TRUE(extension.ok());

	EXPECT_EQ(
		modify({{2.0F, 10.0F}, {2.0F, 14.0F}, {8.0F, 14.0F}, {8.0F, 10.0F}}, false).validation.code, ValidationCode::ExtensionPending
	);
	const auto onExtension =
		ConstructionValidator(cfg, world, construction::test::drawing::landingFrame())
			.validateModify(extension.id, millimetres({{14.0F, 3.0F}, {16.0F, 3.0F}, {16.0F, 7.0F}, {14.0F, 7.0F}}), false, &blueprint);
	EXPECT_EQ(onExtension.validation.code, ValidationCode::ExtensionNotEditable);
}

TEST_F(FoundationModifyValidation, AChainMustAttachAtTwoPoints) {
	EXPECT_EQ(
		modify({{10.5F, 2.0F}, {14.0F, 2.0F}, {14.0F, 8.0F}, {10.0F, 8.0F}}, false).validation.code, ValidationCode::ModifyStartOffEdge
	);
	EXPECT_EQ(
		modify({{10.0F, 5.0F}, {13.0F, 3.0F}, {13.0F, 7.0F}, {10.0F, 5.0F}}, false).validation.code, ValidationCode::ModifyAttachAtTwoPoints
	) << "a single point";
	EXPECT_EQ(
		modify(
			{{10.0F, 1.0F}, {13.0F, 1.0F}, {13.0F, 3.0F}, {10.0F, 3.0F}, {10.0F, 6.0F}, {13.0F, 6.0F}, {13.0F, 8.0F}, {10.0F, 8.0F}}, false
		)
			.validation.code,
		ValidationCode::ModifyAttachAtTwoPoints
	) << "along two stretches";
	EXPECT_EQ(modify({{10.0F, 2.0F}, {14.0F, 2.0F}, {8.0F, 6.0F}, {10.0F, 8.0F}}, false).validation.code, ValidationCode::ModifyCrossesEdge)
		<< "crossing the outline";
	EXPECT_EQ(validationReason(ValidationCode::ModifyAttachAtTwoPoints), "must attach to the foundation at two points");
	EXPECT_EQ(validationReason(ValidationCode::ModifyStartOffEdge), "start on the foundation's edge");
}

TEST_F(FoundationModifyValidation, AChainOfOnePointOrRoundTheWholeFoundationMustAttachAtTwoPoints) {
	EXPECT_EQ(modify({{10.0F, 2.0F}}, false).validation.code, ValidationCode::ModifyAttachAtTwoPoints);
	EXPECT_EQ(
		modify(
			{{3.0F, 0.0F}, {3.0F, -3.0F}, {-3.0F, -3.0F}, {-3.0F, 13.0F}, {13.0F, 13.0F}, {13.0F, -3.0F}, {7.0F, -3.0F}, {7.0F, 0.0F}},
			false
		)
			.validation.code,
		ValidationCode::ModifyAttachAtTwoPoints
	) << "round the whole foundation";
	EXPECT_EQ(validationReason(ValidationCode::ModifyCrossesEdge), "crosses the foundation's edge");
}

// An end on an edge closer than the vertex spacing (0.5 m) to a corner would leave the outline two
// points too close together; it is refused by the corner's name, at the point and at the commit.
TEST_F(FoundationModifyValidation, AnEndBesideACornerIsRefusedByTheCorner) {
	const ConstructionValidator validator(cfg, world, construction::test::drawing::landingFrame());
	EXPECT_EQ(
		validator.validateModifyPoint(target, {}, geometry::quantize(Vec2{10.0F, 0.3F})).code, ValidationCode::ModifyAttachNearCorner
	);
	EXPECT_TRUE(validator.validateModifyPoint(target, {}, geometry::quantize(Vec2{10.0F, 0.5F})).ok()) << "at the spacing";
	EXPECT_TRUE(validator.validateModifyPoint(target, {}, geometry::quantize(Vec2{10.0F, 0.0F})).ok()) << "on the corner";
	EXPECT_EQ(
		validator
			.validateModifyPoint(target, millimetres({{10.0F, 2.0F}, {14.0F, 2.0F}, {14.0F, 9.6F}}), geometry::quantize(Vec2{10.0F, 9.6F}))
			.code,
		ValidationCode::ModifyAttachNearCorner
	);
	EXPECT_EQ(
		modify({{10.0F, 0.3F}, {14.0F, 0.3F}, {14.0F, 8.0F}, {10.0F, 8.0F}}, false).validation.code, ValidationCode::ModifyAttachNearCorner
	);
	EXPECT_EQ(validationReason(ValidationCode::ModifyAttachNearCorner), "too close to the foundation's corner");
}

// An end the tool landed just beyond the corner catch is never refused as beside the corner: both
// judge the rounded point.
TEST_F(FoundationModifyValidation, AnEndJustBeyondTheCornerCatchIsNotRefusedAsBesideIt) {
	const auto slanted = world.commitFoundation(construction::test::drawing::landingFrame(), construction::test::drawing::millimetersAt(std::vector<Vec2>{{30.0F, 0.0F}, {40.0F, 5.0F}, {40.0F, 10.0F}, {30.0F, 10.0F}}), "Wood");
	ASSERT_TRUE(slanted.ok());
	const geometry::Ring		ring = world.get(slanted.id)->ringMillimeters;
	const ConstructionValidator validator(cfg, world, construction::test::drawing::landingFrame());
	for (int tenth = 0; tenth < 200; ++tenth) {
		const double along = 499.0 + 0.015 * tenth;
		const double x = along / std::sqrt(1.25);
		const auto	 attach = geometry::attachPoint(ring, geometry::Vec2d{30000.0 + x, 0.5 * x}, cfg.minVertexSpacingMm, 300.0);
		ASSERT_TRUE(attach.has_value());
		EXPECT_NE(validator.validateModifyPoint(slanted.id, {}, *attach).code, ValidationCode::ModifyAttachNearCorner) << along;
	}
}

// 1.8 km from where its building was begun, near the farthest a building reaches, the chain's ends are judged as the
// millimetres they landed on, so every chain landed on a slanted edge attaches there.
TEST_F(FoundationModifyValidation, AChainFarOutInItsBuildingAttachesWhereItLanded) {
	ConstructionWorld farOut;
	const auto		  far = farOut.commitFoundation(
		construction::test::drawing::landingFrame(),
		construction::test::drawing::millimetersAt(std::vector<Vec2>{{1300.0F, 1300.0F}, {1310.0F, 1303.0F}, {1310.0F, 1310.0F}, {1300.0F, 1310.0F}}), "Wood"
	);
	ASSERT_TRUE(far.ok());
	const geometry::Ring ring = farOut.get(far.id)->ringMillimeters;
	const auto			 landed = [&ring](double xMm) {
		  return *geometry::attachPoint(ring, geometry::Vec2d{xMm, 1300000.0 + 0.3 * (xMm - 1300000.0)}, 500.0, 300.0);
	};
	const ConstructionValidator validator(cfg, farOut, construction::test::drawing::landingFrame());
	int							refused = 0;
	for (int step = 0; step < 40; ++step) {
		const double			startMm = 1301000.0 + 37.0 * step;
		const geometry::Vec2i64 start = landed(startMm);
		const geometry::Vec2i64 end = landed(startMm + 3000.0);
		const geometry::Ring	chain{start, {start.x, start.y - 2000}, {end.x, start.y - 2000}, end};
		refused += validator.validateModify(far.id, chain, false, &blueprint).ok() ? 0 : 1;
		EXPECT_TRUE(validator.validateModifyPoint(far.id, {}, start).ok()) << step;
	}
	EXPECT_EQ(refused, 0);
}

// An end landed 500.5 mm from a corner, as far out: the chain keeps the landed millimetre, so it is not refused as
// beside the corner.
TEST_F(FoundationModifyValidation, AnEndLandedJustBeyondTheCornerFarOutIsJudgedWhereItLanded) {
	ConstructionWorld farOut;
	const auto		  far = farOut.commitFoundation(
		construction::test::drawing::landingFrame(),
		geometry::Ring{{1300000, 1300000}, {1310000, 1301000}, {1310000, 1310000}, {1300000, 1310000}}, "Wood"
	);
	ASSERT_TRUE(far.ok());
	const std::optional<geometry::Vec2i64> landed =
		geometry::attachPoint(farOut.get(far.id)->ringMillimeters, geometry::Vec2d{1300498.2, 1300049.8}, cfg.minVertexSpacingMm, 300.0);
	ASSERT_TRUE(landed.has_value());
	EXPECT_EQ(*landed, (geometry::Vec2i64{1300498, 1300050}));
	EXPECT_TRUE(ConstructionValidator(cfg, farOut, construction::test::drawing::landingFrame()).validateModifyPoint(far.id, {}, *landed).ok());
}

// A chain that runs along the outline encloses nothing: it attaches at two points and adds nothing.
TEST_F(FoundationModifyValidation, AChainAlongTheOutlineAddsOrRemovesNothing) {
	EXPECT_EQ(modify({{10.0F, 2.0F}, {10.0F, 6.0F}}, false).validation.code, ValidationCode::ModifyNothingToAdd);
	EXPECT_EQ(modify({{10.0F, 2.0F}, {10.0F, 6.0F}}, true).validation.code, ValidationCode::ModifyNothingToRemove);
	EXPECT_EQ(validationReason(ValidationCode::ModifyNothingToAdd), "nothing to add");
	EXPECT_EQ(validationReason(ValidationCode::ModifyNothingToRemove), "nothing to remove");
}

TEST_F(FoundationModifyValidation, TheSideTheChainRunsOnMustMatchTheMode) {
	EXPECT_EQ(modify(kCornerCut, false).validation.code, ValidationCode::ModifyAddFromInside);
	EXPECT_EQ(modify(kRightBump, true).validation.code, ValidationCode::ModifyCutFromOutside);
	EXPECT_EQ(validationReason(ValidationCode::ModifyAddFromInside), "hold Ctrl to cut");
	EXPECT_EQ(validationReason(ValidationCode::ModifyCutFromOutside), "must attach to the foundation from inside");
}

TEST_F(FoundationModifyValidation, OutlineChecksIgnoreTheTargetButNotOthers) {
	ASSERT_TRUE(world.commitFoundation(construction::test::drawing::landingFrame(), construction::test::drawing::millimetersAt(rect(12.0F, 0.0F, 16.0F, 10.0F)), "Wood").ok());
	EXPECT_EQ(modify(kRightBump, false).validation.code, ValidationCode::OverlapsExisting);
	EXPECT_EQ(
		modify({{10.0F, 2.0F}, {11.5F, 2.0F}, {11.5F, 8.0F}, {10.0F, 8.0F}}, false).validation.code, ValidationCode::TooCloseToFoundation
	);
	EXPECT_TRUE(modify({{10.0F, 2.0F}, {12.0F, 2.0F}, {12.0F, 8.0F}, {10.0F, 8.0F}}, false).ok());
}

TEST_F(FoundationModifyValidation, TheOutlineMustKeepTheShapeConstraints) {
	// A 0.6 m tongue: its two long edges sit closer than the 1 m edge clearance.
	EXPECT_EQ(
		modify({{10.0F, 4.0F}, {14.0F, 4.0F}, {14.0F, 4.6F}, {10.0F, 4.6F}}, false).validation.code, ValidationCode::EdgeClearanceTooSmall
	);
}

// A cut takes exactly the walls whose band would not lie wholly inside what it leaves, with the
// openings on them: one in the removed part, one whose band straddles the cut's edge. One the cut
// passes near with its whole band inside stays, its door with it. Taken away, every wall left is on
// its host; left standing, one is not.
TEST_F(FoundationModifyValidation, ACutTakesTheWallsItWouldLeaveOutsideWithTheirOpenings) {
	// Standard Wood is 0.2 m thick: this centre line sits 5 cm above a notch to y = 6, but the lower
	// face of its band dips into it.
	const auto straddling = world.commitSegment(construction::test::drawing::landingFrame(), mm(7.5F, 6.05F), mm(9.5F, 6.05F), "Wood", "Standard", target, world.version());
	const auto inNotch = world.commitSegment(construction::test::drawing::landingFrame(), mm(8.0F, 1.0F), mm(8.0F, 3.0F), "Wood", "Standard", target, world.version());
	const auto kept = world.commitSegment(construction::test::drawing::landingFrame(), mm(1.0F, 8.0F), mm(5.0F, 8.0F), "Wood", "Standard", target, world.version());
	ASSERT_TRUE(straddling.ok() && inNotch.ok() && kept.ok());
	const OpeningId door = world.addOpening(straddling.id, 0.5F, "Door", "Wood", "Regular");
	ASSERT_NE(world.addOpening(kept.id, 0.5F, "Door", "Wood", "Regular"), kInvalidOpening);

	const auto shallow = modify({{7.0F, 0.0F}, {7.0F, 5.0F}, {10.0F, 5.0F}}, true);
	ASSERT_TRUE(shallow.ok()) << validationReason(shallow.validation.code);
	EXPECT_EQ(shallow.takenWalls, std::vector<SegmentId>{inNotch.id}) << "the band 0.95 m above the notch stays";
	EXPECT_TRUE(shallow.takenOpenings.empty());

	const auto deep = modify({{7.0F, 0.0F}, {7.0F, 6.0F}, {10.0F, 6.0F}}, true);
	ASSERT_TRUE(deep.ok()) << validationReason(deep.validation.code);
	EXPECT_EQ(deep.takenWalls, (std::vector<SegmentId>{straddling.id, inNotch.id}));
	EXPECT_EQ(deep.takenOpenings, std::vector<OpeningId>{door});
	EXPECT_TRUE(modify(kRightBump, false).takenWalls.empty()) << "an addition takes nothing";

	ASSERT_EQ(world.reshapeFoundation(target, construction::test::drawing::landingFrame(), deep.outline), CommitStatus::Ok);
	EXPECT_FALSE(wall_host_test::wallsInsideHostsAndOpeningsOnWalls(world)) << "the taken walls still stand";
	for (const SegmentId wall : deep.takenWalls) {
		ASSERT_TRUE(world.removeSegment(wall));
	}
	EXPECT_TRUE(wall_host_test::wallsInsideHostsAndOpeningsOnWalls(world));
	EXPECT_NE(world.getSegment(kept.id), nullptr);
	EXPECT_EQ(world.openings().size(), 1U) << "the kept wall's door";
}

// Standard Wood is 0.2 m thick: a band whose face lies exactly on the new edge, y = 6, is inside and stays;
// one whose face reaches a centimetre over it goes.
TEST_F(FoundationModifyValidation, ABandOnTheNewEdgeStaysAndOneJustOverItGoes) {
	const auto onTheEdge = world.commitSegment(construction::test::drawing::landingFrame(), mm(7.2F, 6.1F), mm(8.4F, 6.1F), "Wood", "Standard", target, world.version());
	const auto justOver = world.commitSegment(construction::test::drawing::landingFrame(), mm(8.6F, 6.09F), mm(9.8F, 6.09F), "Wood", "Standard", target, world.version());
	ASSERT_TRUE(onTheEdge.ok() && justOver.ok());
	const auto cut = modify({{7.0F, 0.0F}, {7.0F, 6.0F}, {10.0F, 6.0F}}, true);
	ASSERT_TRUE(cut.ok()) << validationReason(cut.validation.code);
	EXPECT_EQ(cut.takenWalls, std::vector<SegmentId>{justOver.id});
}

// The band is measured at each wall's own thickness: at the same centre line, 0.12 m off the new edge, a
// Standard wall (0.1 m to its face) stays and a Heavy one (0.15 m) goes.
TEST_F(FoundationModifyValidation, EachWallsBandIsMeasuredAtItsOwnThickness) {
	const auto standard = world.commitSegment(construction::test::drawing::landingFrame(), mm(7.2F, 6.12F), mm(8.4F, 6.12F), "Wood", "Standard", target, world.version());
	const auto heavy = world.commitSegment(construction::test::drawing::landingFrame(), mm(8.6F, 6.12F), mm(9.8F, 6.12F), "Wood", "Heavy", target, world.version());
	ASSERT_TRUE(standard.ok() && heavy.ok());
	const auto cut = modify({{7.0F, 0.0F}, {7.0F, 6.0F}, {10.0F, 6.0F}}, true);
	ASSERT_TRUE(cut.ok()) << validationReason(cut.validation.code);
	EXPECT_EQ(cut.takenWalls, std::vector<SegmentId>{heavy.id});
}

TEST_F(FoundationModifyValidation, APointJudgesTheChainNotItsCorners) {
	const ConstructionValidator validator(cfg, world, construction::test::drawing::landingFrame());
	EXPECT_EQ(validator.validateModifyPoint(target, {}, geometry::quantize(Vec2{10.5F, 2.0F})).code, ValidationCode::ModifyStartOffEdge);
	EXPECT_TRUE(validator.validateModifyPoint(target, {}, geometry::quantize(Vec2{10.0F, 2.0F})).ok());

	// A 9 degree corner is fine on the chain (validatePoint would reject it); the outline judges corners.
	const std::vector<Vec2> chain = {{10.0F, 2.0F}, {14.0F, 2.0F}};
	const Vec2				sharp{10.3F, 2.6F};
	EXPECT_EQ(validator.validatePoint(snap_test::stored(chain), snap_test::stored(sharp)).code, ValidationCode::AngleTooSharp);
	EXPECT_TRUE(validator.validateModifyPoint(target, millimetres(chain), geometry::quantize(sharp)).ok());

	// Back across the outline, the chain crosses the foundation's edge.
	EXPECT_EQ(
		validator.validateModifyPoint(target, millimetres(chain), geometry::quantize(Vec2{8.0F, 5.0F})).code,
		ValidationCode::ModifyCrossesEdge
	);
	// It must stay a simple chain with spaced points.
	const std::vector<Vec2> bend = {{10.0F, 2.0F}, {14.0F, 2.0F}, {14.0F, 6.0F}};
	EXPECT_EQ(
		validator.validateModifyPoint(target, millimetres(bend), geometry::quantize(Vec2{12.0F, 0.0F})).code, ValidationCode::SelfIntersects
	);
	EXPECT_EQ(
		validator.validateModifyPoint(target, millimetres(bend), geometry::quantize(Vec2{14.2F, 6.1F})).code,
		ValidationCode::VerticesTooClose
	);
	// A point back on the outline finishes the chain; validateModify judges it.
	EXPECT_TRUE(
		validator
			.validateModifyPoint(target, millimetres({{10.0F, 2.0F}, {14.0F, 2.0F}, {14.0F, 8.0F}}), geometry::quantize(Vec2{10.0F, 8.0F}))
			.ok()
	);
}

// A floor whose hole lies where the 10 m square's middle was, as a ring of floors leaves one.
class FoundationHoleValidation : public FoundationModifyValidation {
  protected:
	void SetUp() override {
		FoundationModifyValidation::SetUp();
		ASSERT_EQ(world.reshapeFoundation(target, frame, geometry::RegionPolygon{world.get(target)->ringMillimeters, {hole}}), CommitStatus::Ok);
	}

	bool holds(const Vec2 start, const Vec2 end) const {
		return bandContainedInRing(geometry::quantize(start), geometry::quantize(end), 100, world.get(target)->region());
	}

	const world::Frame&	 frame = construction::test::drawing::landingFrame();
	const geometry::Ring hole{{4000, 4000}, {4000, 6000}, {6000, 6000}, {6000, 4000}};
};

TEST_F(FoundationHoleValidation, AWallStaysOnTheFloorRoundAHole) {
	EXPECT_TRUE(holds({3.9F, 1.0F}, {3.9F, 9.0F})) << "flush along the hole's edge";
	EXPECT_FALSE(holds({3.95F, 1.0F}, {3.95F, 9.0F})) << "half over it";
	EXPECT_FALSE(holds({1.0F, 5.0F}, {9.0F, 5.0F})) << "across the hole";
	EXPECT_FALSE(holds({4.0F, 5.0F}, {6.0F, 5.0F})) << "from edge to edge, no corner or side of it in the open";
	EXPECT_FALSE(holds({4.5F, 5.0F}, {5.5F, 5.0F})) << "in the hole";
	const geometry::RegionRings region = world.get(target)->region();
	EXPECT_FALSE(bandContainedInRing({4000, 5000}, {6000, 5000}, 0, region)) << "a centre line alone";
	EXPECT_TRUE(bandContainedInRing({4000, 1000}, {4000, 9000}, 0, region));

	const assets::ThicknessPreset& standard = *ConstructionRegistry::Get().getThicknessPreset("Wood", "Standard");
	const ConstructionValidator	   validator(cfg, world, frame);
	EXPECT_EQ(validator.validateWallSegment({1000, 5000}, {9000, 5000}, standard, target).code, ValidationCode::NotContainedInHostFoundation);
	EXPECT_TRUE(validator.validateWallSegment({2000, 1000}, {2000, 9000}, standard, target).ok());
}

// Every chain on a floor round a courtyard, from the outer edge and from the courtyard's, wherever the floor is and
// however it is turned: the hover takes each point of one the click takes, and the commit does as the verdict says.
TEST_F(FoundationHoleValidation, AModifyOnAFloorRoundACourtyardAddsToItAndCutsFromIt) {
	using geometry::Vec2d;
	struct Case {
		const char*		   name;
		bool			   subtract;
		std::vector<Vec2d> chain;
		ValidationCode	   code;
		double			   area = 0.0; // of the floor after it
		std::size_t		   holes = 0;
	};
	const std::vector<Case> cases{
		{"across the courtyard", false, {{4000, 6000}, {8000, 6000}}, ValidationCode::Ok, 152, 1},
		{"a bump into the courtyard", false, {{4000, 5000}, {5500, 5000}, {5500, 8000}, {4000, 8000}}, ValidationCode::Ok, 148.5, 1},
		{"off the outer edge", false, {{12000, 5000}, {14000, 5000}, {14000, 8000}, {12000, 8000}}, ValidationCode::Ok, 150, 1},
		{"leaving a gap in the courtyard",
		 false,
		 {{4000, 5000}, {7300, 5000}, {7300, 8000}, {4000, 8000}},
		 ValidationCode::EdgeClearanceTooSmall},
		{"leaving a sharp corner of open ground", false, {{4000, 9400}, {4900, 7000}, {8000, 7000}}, ValidationCode::AngleTooSharp},
		{"over the courtyard's edge",
		 false,
		 {{4000, 5000}, {5000, 5000}, {5000, 12000}, {7000, 12000}, {7000, 10000}},
		 ValidationCode::ModifyCrossesEdge},
		{"on the floor", false, {{4000, 5000}, {2000, 5000}, {2000, 8000}, {4000, 8000}}, ValidationCode::ModifyAddFromInside},
		{"along the courtyard's edge", false, {{4000, 5000}, {4000, 8000}}, ValidationCode::ModifyNothingToAdd},
		{"into the floor", true, {{4000, 5000}, {2000, 5000}, {2000, 8000}, {4000, 8000}}, ValidationCode::Ok, 138, 1},
		{"nearly to the outer edge", true, {{4000, 5000}, {500, 5000}, {500, 8000}, {4000, 8000}}, ValidationCode::EdgeClearanceTooSmall},
		{"out along the outer edge", true, {{4000, 5000}, {0, 5000}, {0, 8000}, {4000, 8000}}, ValidationCode::Ok, 132, 0},
		{"past the outer edge", true, {{4000, 5000}, {-1000, 5000}, {-1000, 8000}, {4000, 8000}}, ValidationCode::ModifyCrossesEdge},
		{"taking in the courtyard", true, {{3000, 0}, {3000, 11000}, {9000, 11000}, {9000, 0}}, ValidationCode::Ok, 102, 0},
		{"into the courtyard", true, {{5000, 0}, {5000, 5000}, {7000, 5000}, {7000, 0}}, ValidationCode::Ok, 136, 0},
		{"round the courtyard's own edges", true, {{4000, 0}, {4000, 10000}, {8000, 10000}, {8000, 0}}, ValidationCode::Ok, 128, 0},
		{"across the floor and the courtyard", true, {{0, 8000}, {12000, 8000}}, ValidationCode::Ok, 80, 0},
		{"through the courtyard and out of it",
		 true,
		 {{5000, 0}, {5000, 12000}, {7000, 12000}, {7000, 0}},
		 ValidationCode::ModifyTakesTwoParts},
		{"from the courtyard by way of both sides",
		 true,
		 {{4000, 5000},
		  {0, 5000},
		  {0, 3000},
		  {2000, 3000},
		  {2000, 1000},
		  {10000, 1000},
		  {10000, 3000},
		  {12000, 3000},
		  {12000, 5000},
		  {8000, 5000}},
		 ValidationCode::ModifyLeavesTwoParts},
		{"close by the courtyard", true, {{3500, 0}, {3500, 12000}, {0, 12000}}, ValidationCode::EdgeClearanceTooSmall},
		{"in the open ground", true, {{4000, 6000}, {8000, 6000}}, ValidationCode::ModifyCutFromOutside},
		{"from the outer edge to the courtyard's", true, {{0, 5000}, {4000, 5000}}, ValidationCode::ModifyEndsOnAnotherEdge},
		{"from the courtyard's edge to the outer", true, {{4000, 5000}, {0, 5000}}, ValidationCode::ModifyEndsOnAnotherEdge},
		{"wholly inside the floor", true, {{1000, 1000}, {3000, 1000}, {3000, 3000}, {1000, 3000}}, ValidationCode::ModifyStartOffEdge},
		{"from near the courtyard's corner",
		 true,
		 {{4000, 4300}, {2000, 4300}, {2000, 8000}, {4000, 8000}},
		 ValidationCode::ModifyAttachNearCorner},
		{"crossing itself",
		 true,
		 {{3000, 0}, {3000, 3000}, {1000, 3000}, {1000, 1000}, {5000, 1000}, {5000, 0}},
		 ValidationCode::SelfIntersects},
	};
	for (const world::test::TestPlace& place : world::test::kTestPlaces) {
		const world::Frame there = world::Frame::at(construction::test::buildableAt(place));
		for (const construction::test::Lay& lay : construction::test::kLays) {
			for (const FoundationState state : {FoundationState::Blueprint, FoundationState::Built}) {
				for (const Case& each : cases) {
					SCOPED_TRACE(
						std::string(each.name) + ", " + std::string(place.name) + ", " + std::to_string(lay.degrees) + " degrees" +
						(state == FoundationState::Built ? ", built" : "")
					);
					ConstructionWorld  store;
					const FoundationId floor = construction::test::placeFloor(store, there, construction::test::courtyardFloor(lay), state);
					geometry::Ring	   chain;
					for (const Vec2d& corner : each.chain) {
						chain.push_back(lay.point(corner.x, corner.y));
					}
					const ConstructionValidator	 validator(cfg, store, there);
					const FoundationModifyResult result = validator.validateModify(floor, chain, each.subtract, &blueprint);
					ASSERT_EQ(result.validation.code, each.code) << validationReason(result.validation.code);
					if (!result.ok()) {
						continue;
					}
					geometry::Ring drawn;
					for (const geometry::Vec2i64& point : chain) {
						EXPECT_TRUE(validator.validateModifyPoint(floor, drawn, point).ok()) << drawn.size();
						drawn.push_back(point);
					}
					if (state == FoundationState::Blueprint) {
						ASSERT_EQ(store.reshapeFoundation(floor, there, result.outline), CommitStatus::Ok);
					} else if (each.subtract) {
						const RemovalCommitResult removal = store.commitRemoval(floor, there, result.piece, result.outline);
						ASSERT_TRUE(removal.ok()) << static_cast<int>(removal.status);
						ASSERT_EQ(store.completeRemoval(removal.id), CommitStatus::Ok);
					} else {
						const CommitResult extension = store.commitExtension(floor, there, result.piece.outer);
						ASSERT_TRUE(extension.ok()) << static_cast<int>(extension.status);
						store.setState(extension.id, FoundationState::Built);
						(void)store.mergeTouching({});
					}
					ASSERT_EQ(store.foundations().size(), 1U);
					const Foundation& after = store.foundations().front();
					EXPECT_NEAR(geometry::regionAreaSquareMeters(after.region()), each.area, 0.05);
					EXPECT_EQ(after.holesMillimeters.size(), each.holes);
				}
			}
		}
	}
}

// The least open ground is the least floor's; what stood before the rule reached it stays.
TEST_F(FoundationHoleValidation, AHoleIsHeldToTheShapeRulesUnlessItStood) {
	const auto put = [&](const std::vector<geometry::Ring>& holes) {
		geometry::RegionPolygon floor{world.get(target)->ringMillimeters, holes};
		EXPECT_EQ(world.reshapeFoundation(target, frame, floor), CommitStatus::Ok);
	};
	put({{{4000, 3000}, {4000, 6000}, {6000, 6000}, {6000, 3000}}});
	const auto halved = modify({{4.0F, 4.4F}, {6.0F, 4.4F}}, false);
	EXPECT_EQ(halved.validation.code, ValidationCode::HoleTooSmall) << "3.2 of its 6 square metres left";
	EXPECT_NEAR(halved.validation.measuredValue, 3.2, 1e-6);

	put({{{4000, 4000}, {4000, 5000}, {5000, 5000}, {5000, 4000}}});
	EXPECT_TRUE(modify({{8.0F, 0.0F}, {8.0F, 2.0F}, {10.0F, 2.0F}}, true).ok()) << "one square metre, untouched";
	EXPECT_EQ(modify({{4.0F, 4.0F}, {4.0F, 3.0F}, {5.0F, 3.0F}, {5.0F, 4.0F}}, true).validation.code, ValidationCode::HoleTooSmall)
		<< "grown to two, still too small";

	put({{{4000, 3000}, {4000, 6000}, {6000, 6000}, {6000, 3000}}, {{6500, 3000}, {6500, 6000}, {8500, 6000}, {8500, 3000}}});
	EXPECT_TRUE(modify({{8.0F, 0.0F}, {8.0F, 1.0F}, {10.0F, 1.0F}}, true).ok()) << "half a metre between two holes, untouched";
	EXPECT_EQ(
		modify({{4.0F, 6.0F}, {4.0F, 8.0F}, {8.0F, 8.0F}, {8.0F, 6.6F}, {6.0F, 6.6F}, {6.0F, 6.0F}}, true).validation.code,
		ValidationCode::EdgeClearanceTooSmall
	);
}

// Beside a courtyard a new floor keeps to its edges as beside any other: on them, or the clearance off them.
TEST_F(FoundationHoleValidation, AFloorDrawnInACourtyardIsLegalOnItsEdgesOrClearOfThem) {
	for (const construction::test::Lay& lay : construction::test::kLays) {
		SCOPED_TRACE(lay.degrees);
		ConstructionWorld store;
		construction::test::placeFloor(store, frame, construction::test::courtyardFloor(lay));
		const ConstructionValidator validator(cfg, store, frame);
		const auto					verdict = [&](double lowX, double lowY, double highX, double highY) {
			 return validator.validateRing(lay.rectangle(lowX, lowY, highX, highY), "Wood").code;
		};
		EXPECT_EQ(verdict(4000, 4000, 8000, 10000), ValidationCode::Ok) << "all of it";
		EXPECT_EQ(verdict(4000, 4000, 8000, 7000), ValidationCode::Ok) << "half of it";
		EXPECT_EQ(verdict(4000, 6000, 8000, 8000), ValidationCode::Ok) << "across the middle";
		EXPECT_EQ(verdict(4000, 4000, 8000, 9000), ValidationCode::Ok) << "a metre left open";
		EXPECT_EQ(verdict(4900, 4900, 7100, 9100), ValidationCode::Ok) << "clear of it all round";
		EXPECT_EQ(verdict(4300, 4900, 7100, 9100), ValidationCode::TooCloseToFoundation);
		EXPECT_EQ(verdict(4000, 4000, 7500, 10000), ValidationCode::JoinedEdgesTooClose) << "half a metre left open";
		EXPECT_EQ(verdict(3000, 5000, 7000, 8000), ValidationCode::OverlapsExisting);
		EXPECT_EQ(verdict(4000, 4000, 8000, 9200), ValidationCode::JoinedEdgesTooClose) << "a strip left open";
	}
}

// What a cut leaving a hole takes: the wall over the hole, not the one beside it.
TEST_F(FoundationHoleValidation, AWallOverAHoleIsOutsideTheOutline) {
	ASSERT_EQ(world.reshapeFoundation(target, frame, world.get(target)->ringMillimeters), CommitStatus::Ok);
	const auto wall = [&](const Vec2 start, const Vec2 end) {
		return world.commitSegment(frame, geometry::quantize(start), geometry::quantize(end), "Wood", "Standard", target, world.version()).id;
	};
	const SegmentId over = wall({1.0F, 5.0F}, {9.0F, 5.0F});
	(void)wall({1.0F, 2.0F}, {9.0F, 2.0F});
	const geometry::RegionPolygon holed{world.get(target)->ringMillimeters, {hole}};
	EXPECT_EQ(wallsOutsideOutline(world, target, frame, holed), std::vector<SegmentId>{over});
	EXPECT_TRUE(wallsOutsideOutline(world, target, frame, holed.outer).empty());
}

// The edge a pending removal leaves open is the hole's too: nothing new is drawn against it from inside the courtyard.
TEST_F(FoundationHoleValidation, NothingNewTouchesAHolesEdgeBeingRemoved) {
	world.setState(target, FoundationState::Built);
	const geometry::RegionPolygon piece{{{3000, 0}, {10000, 0}, {10000, 10000}, {3000, 10000}}, {hole}};
	ASSERT_TRUE(world.commitRemoval(target, frame, piece, geometry::Ring{{0, 0}, {3000, 0}, {3000, 10000}, {0, 10000}}).ok());
	const ConstructionValidator validator(cfg, world, frame);
	EXPECT_EQ(
		validator.checkClearOfRemovals(geometry::Ring{{4000, 4000}, {6000, 4000}, {6000, 6000}, {4000, 6000}}, kInvalidFoundation).code,
		ValidationCode::BeingRemoved
	);
	EXPECT_TRUE(
		validator.checkClearOfRemovals(geometry::Ring{{4500, 4500}, {5500, 4500}, {5500, 5500}, {4500, 5500}}, kInvalidFoundation).ok()
	);
}
