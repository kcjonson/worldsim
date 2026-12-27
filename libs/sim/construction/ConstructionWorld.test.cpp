#include "ConstructionWorld.h"

#include "ConstructionPoints.test.h"

#include "FloorShape.h"

#include <assets/ConstructionRegistry.h>
#include <ecs/PlaceRounding.test.h>
#include <core/Vec2i64.h>
#include <polygon/Polygon.h>

#include <gtest/gtest.h>
#include <test-support/RepoRoot.h>
#include <test-support/TempFolder.h>

#include <algorithm>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <string>
#include <utility>

namespace cw = construction;
using cw::CommitResult;
using cw::CommitStatus;
using cw::ConstructionWorld;
using cw::FoundationState;
using cw::kInvalidFoundation;
using cw::kInvalidOpening;
using cw::kInvalidSegment;
using cw::kInvalidVertex;
using cw::SegmentCommitResult;
using cw::SegmentStatus;
using construction::test::at;
using construction::test::millimeters;
using construction::test::points;
using geometry::Ring;
using geometry::Vec2i64;

// `Foundation` alone is ambiguous here: the struct vs. the math namespace from
// <math/Types.h>. Spell the topology record out where it is needed.
using FoundationRecord = cw::Foundation;

namespace {

	// 1000 mm == 1 m. Helper builds a CCW axis-aligned box [x0,x1] x [y0,y1].
	Ring box(std::int64_t x0, std::int64_t y0, std::int64_t x1, std::int64_t y1) {
		return {{x0, y0}, {x1, y0}, {x1, y1}, {x0, y1}};
	}

	// Same box wound clockwise, to exercise winding normalization.
	Ring boxCw(std::int64_t x0, std::int64_t y0, std::int64_t x1, std::int64_t y1) {
		return {{x0, y0}, {x0, y1}, {x1, y1}, {x1, y0}};
	}

} // namespace

// ============================================================================
// Commit: structural validation and winding
// ============================================================================

TEST(ConstructionWorldTests, CommitValidSquareReturnsId) {
	ConstructionWorld world;
	CommitResult	  result = world.commitFoundation(construction::test::landingFrame(), box(0, 0, 4000, 4000), "wood");

	ASSERT_TRUE(result.ok());
	EXPECT_NE(result.id, kInvalidFoundation);

	const FoundationRecord* foundation = world.get(result.id);
	ASSERT_NE(foundation, nullptr);
	EXPECT_EQ(foundation->material, "wood");
	EXPECT_EQ(foundation->state, FoundationState::Blueprint);
	EXPECT_EQ(foundation->entity, ecs::kInvalidEntity);
	EXPECT_EQ(geometry::windingOrder(foundation->ringMillimeters), geometry::Winding::CounterClockwise);
	EXPECT_FLOAT_EQ(world.areaSquareMeters(result.id), 16.0F);
}

TEST(ConstructionWorldTests, ClockwiseInputIsNormalizedToCcw) {
	ConstructionWorld world;
	CommitResult	  result = world.commitFoundation(construction::test::landingFrame(), boxCw(0, 0, 4000, 4000), "stone");

	ASSERT_TRUE(result.ok());
	const FoundationRecord* foundation = world.get(result.id);
	ASSERT_NE(foundation, nullptr);
	EXPECT_EQ(geometry::windingOrder(foundation->ringMillimeters), geometry::Winding::CounterClockwise);
}

TEST(ConstructionWorldTests, RejectsFewerThanThreeVertices) {
	ConstructionWorld world;
	Ring			  two = {{0, 0}, {1000, 0}};
	EXPECT_EQ(world.commitFoundation(construction::test::landingFrame(), two, "wood").status, CommitStatus::TooFewVertices);
	EXPECT_EQ(world.foundations().size(), 0u);
}

TEST(ConstructionWorldTests, RejectsNonSimpleRing) {
	ConstructionWorld world;
	// Bow-tie / figure-eight: edges cross.
	Ring bowtie = {{0, 0}, {4000, 4000}, {4000, 0}, {0, 4000}};
	EXPECT_EQ(world.commitFoundation(construction::test::landingFrame(), bowtie, "wood").status, CommitStatus::NotSimple);
	EXPECT_EQ(world.foundations().size(), 0u);
}

TEST(ConstructionWorldTests, RejectsZeroAreaRing) {
	ConstructionWorld world;
	// Three collinear points: zero signed area.
	Ring collinear = {{0, 0}, {2000, 0}, {4000, 0}};
	EXPECT_EQ(world.commitFoundation(construction::test::landingFrame(), collinear, "wood").status, CommitStatus::DegenerateArea);
	EXPECT_EQ(world.foundations().size(), 0u);
}

// ============================================================================
// Commit: overlap rejection vs. legal adjacency
// ============================================================================

TEST(ConstructionWorldTests, RejectsInteriorOverlap) {
	ConstructionWorld world;
	ASSERT_TRUE(world.commitFoundation(construction::test::landingFrame(), box(0, 0, 4000, 4000), "wood").ok());

	CommitResult overlapping = world.commitFoundation(construction::test::landingFrame(), box(2000, 2000, 6000, 6000), "wood");
	EXPECT_EQ(overlapping.status, CommitStatus::OverlapsExisting);
	EXPECT_EQ(world.foundations().size(), 1u);
}

TEST(ConstructionWorldTests, AllowsEdgeAdjacentFoundation) {
	ConstructionWorld world;
	ASSERT_TRUE(world.commitFoundation(construction::test::landingFrame(), box(0, 0, 4000, 4000), "wood").ok());

	// Shares the full x=4000 edge: no interior overlap, the legal snapped case.
	CommitResult adjacent = world.commitFoundation(construction::test::landingFrame(), box(4000, 0, 8000, 4000), "stone");
	EXPECT_TRUE(adjacent.ok());
	EXPECT_EQ(world.foundations().size(), 2u);
}

TEST(ConstructionWorldTests, AllowsVertexAdjacentFoundation) {
	ConstructionWorld world;
	ASSERT_TRUE(world.commitFoundation(construction::test::landingFrame(), box(0, 0, 4000, 4000), "wood").ok());

	// Touches only at the (4000,4000) corner: no interior overlap.
	CommitResult adjacent = world.commitFoundation(construction::test::landingFrame(), box(4000, 4000, 8000, 8000), "stone");
	EXPECT_TRUE(adjacent.ok());
	EXPECT_EQ(world.foundations().size(), 2u);
}

// ============================================================================
// Editing: reshape / remove
// ============================================================================

TEST(ConstructionWorldTests, ReshapeGrowsTheRingAndBumpsVersion) {
	ConstructionWorld world;
	CommitResult	  base = world.commitFoundation(construction::test::landingFrame(), box(0, 0, 4000, 4000), "wood");
	ASSERT_TRUE(base.ok());

	const std::uint64_t before = world.version();
	EXPECT_EQ(world.reshapeFoundation(base.id, construction::test::landingFrame(), box(0, 0, 8000, 4000)), CommitStatus::Ok);
	EXPECT_GT(world.version(), before);
	EXPECT_FLOAT_EQ(world.areaSquareMeters(base.id), 32.0F);
}

TEST(ConstructionWorldTests, ReshapeShrinksTheRingAndNormalizesItsWinding) {
	ConstructionWorld world;
	CommitResult	  base = world.commitFoundation(construction::test::landingFrame(), box(0, 0, 8000, 4000), "wood");
	ASSERT_TRUE(base.ok());

	const Ring			notched{{0, 0}, {0, 4000}, {8000, 4000}, {8000, 0}, {6000, 0}, {6000, 2000}, {2000, 2000}, {2000, 0}};
	const std::uint64_t before = world.version();
	EXPECT_EQ(world.reshapeFoundation(base.id, construction::test::landingFrame(), notched), CommitStatus::Ok);
	EXPECT_GT(world.version(), before);
	EXPECT_FLOAT_EQ(world.areaSquareMeters(base.id), 24.0F);
	EXPECT_GT(geometry::signedAreaDoubled(world.get(base.id)->ringMillimeters).sign(), 0) << "stored counter-clockwise";
}

TEST(ConstructionWorldTests, ReshapeThatCrossesItselfOrOverlapsAnotherIsRejectedAndLeavesTheRing) {
	ConstructionWorld world;
	CommitResult	  base = world.commitFoundation(construction::test::landingFrame(), box(0, 0, 4000, 4000), "wood");
	ASSERT_TRUE(base.ok());
	ASSERT_TRUE(world.commitFoundation(construction::test::landingFrame(), box(6000, 0, 10000, 4000), "wood").ok());

	const Ring			before = world.get(base.id)->ringMillimeters;
	const std::uint64_t versionBefore = world.version();
	EXPECT_EQ(world.reshapeFoundation(base.id, construction::test::landingFrame(), Ring{{0, 0}, {4000, 4000}, {4000, 0}, {0, 4000}}), CommitStatus::NotSimple);
	EXPECT_EQ(world.reshapeFoundation(base.id, construction::test::landingFrame(), box(0, 0, 8000, 4000)), CommitStatus::OverlapsExisting);
	EXPECT_EQ(world.get(base.id)->ringMillimeters, before);
	EXPECT_EQ(world.version(), versionBefore);
}

TEST(ConstructionWorldTests, ReshapeOfAnUnknownFoundationIsRejected) {
	ConstructionWorld world;
	EXPECT_EQ(world.reshapeFoundation(999, construction::test::landingFrame(), box(0, 0, 1000, 1000)), CommitStatus::UnknownFoundation);
}

TEST(ConstructionWorldTests, RemoveFoundation) {
	ConstructionWorld world;
	CommitResult	  base = world.commitFoundation(construction::test::landingFrame(), box(0, 0, 4000, 4000), "wood");
	ASSERT_TRUE(base.ok());

	const std::uint64_t before = world.version();
	EXPECT_TRUE(world.removeFoundation(base.id));
	EXPECT_EQ(world.get(base.id), nullptr);
	EXPECT_EQ(world.foundations().size(), 0u);
	EXPECT_GT(world.version(), before);

	EXPECT_FALSE(world.removeFoundation(base.id));
}

// ============================================================================
// Queries: foundationAt, AABB, area
// ============================================================================

TEST(ConstructionWorldTests, FoundationAtHitMissBoundary) {
	ConstructionWorld world;
	CommitResult	  base = world.commitFoundation(construction::test::landingFrame(), box(0, 0, 4000, 4000), "wood");
	ASSERT_TRUE(base.ok());

	EXPECT_EQ(world.foundationAt(at({2000, 2000})), base.id);			 // interior hit
	EXPECT_EQ(world.foundationAt(at({9000, 9000})), kInvalidFoundation); // miss
	EXPECT_EQ(world.foundationAt(at({0, 2000})), base.id);				 // on boundary edge
}

TEST(ConstructionWorldTests, APointOnASharedEdgeIsOnBothAndFoundationAtTieBreaksToHighestId) {
	ConstructionWorld world;
	CommitResult	  first = world.commitFoundation(construction::test::landingFrame(), box(0, 0, 4000, 4000), "wood");
	CommitResult	  second = world.commitFoundation(construction::test::landingFrame(), box(4000, 0, 8000, 4000), "stone");
	ASSERT_TRUE(first.ok());
	ASSERT_TRUE(second.ok());
	EXPECT_GT(second.id, first.id);

	// The shared x=4000 edge is a boundary of both; tie-break is the highest id.
	EXPECT_EQ(world.foundationAt(at({4000, 2000})), second.id);
	EXPECT_TRUE(world.isOnFoundation(first.id, at({4000, 2000})));
	EXPECT_TRUE(world.isOnFoundation(second.id, at({4000, 2000})));
	EXPECT_FALSE(world.isOnFoundation(first.id, at({4001, 2000})));
	EXPECT_EQ(world.foundationsAt(at({4000, 2000})), (std::vector{first.id, second.id}));
	EXPECT_EQ(world.foundationsAt(at({4001, 2000})), std::vector{second.id});
	EXPECT_EQ(world.lowestFoundationAt(at({4000, 2000})), first.id);

	// A wall vertex is on the foundation its walls are hosted on, wherever it lies.
	const SegmentCommitResult wall = world.commitSegment(construction::test::landingFrame(), {3900, 1000}, {3900, 3000}, "wood", "Standard", first.id, world.version());
	ASSERT_TRUE(wall.ok());
	const auto* end = world.getVertex(world.getSegment(wall.createdSegments.front())->v0);
	ASSERT_NE(end, nullptr);
	EXPECT_TRUE(world.vertexOnFoundation(*end, first.id));
	EXPECT_FALSE(world.vertexOnFoundation(*end, second.id));
}

// The floor under a point is the topmost Built foundation there, by foundationAt's tie-break among the built
// ones, and its speed modifier is its material's; a blueprint is not floor, and off every built floor there is none.
TEST(ConstructionWorldTests, HousesOnEverySideOfThePlanetAreEachFoundWhereTheyStand) {
	const geometry::globe::Planet& planet = world::WorldGrid::active().planet();
	std::vector<world::WorldPoint> places;
	for (const auto& [latitude, longitude] : std::vector<std::pair<double, double>>{
			 {28.7, 24.4}, {-28.7, -155.6}, {60.0, 45.0}, {89.5413, -90.0}, {-89.5413, 90.0}, {0.0, 180.0}, {0.0, 0.0}, {0.0, -90.0}
		 }) {
		places.emplace_back(geometry::globe::placeAtLatitudeLongitude(planet, latitude, longitude));
	}
	ConstructionWorld				 world;
	std::vector<cw::FoundationId> floors;
	for (const world::WorldPoint& place : places) {
		const CommitResult commit = world.commitFoundation(world::Frame::at(place).ring(box(0, 0, 8000, 6000)), "Wood");
		ASSERT_TRUE(commit.ok());
		floors.push_back(commit.id);
	}
	for (std::size_t index = 0; index < places.size(); ++index) {
		const cw::StructureId own = world.get(floors[index])->structure;
		EXPECT_EQ(world.foundationAt(places[index] + glm::dvec2(4.0, 3.0)), floors[index]) << index;
		EXPECT_EQ(world.foundationAt(places[index] + glm::dvec2(9.0, 3.0)), cw::kInvalidFoundation) << index;
		EXPECT_EQ(world.structuresAbout(places[index], 50.0), std::vector<cw::StructureId>{own}) << index;
	}
	EXPECT_TRUE(world.structuresAbout(geometry::globe::placeAtLatitudeLongitude(planet, 30.0, 100.0), 50.0).empty());
}

TEST(ConstructionWorldTests, FloorSpeedModifierIsTheTopmostBuiltFloors) {
	assets::ConstructionRegistry& registry = assets::ConstructionRegistry::Get();
	registry.clear();
	// Two floor materials, one of which leaves the pace alone, so two built floors on a shared edge answer differently.
	const test_support::TempFolder temporary{"floor-speed-modifier"};
	const std::filesystem::path	   materialsPath = temporary.path() / "materials.xml";
	{
		const std::string rates = "<costRatePerSquareMeter>2</costRatePerSquareMeter><workRatePerSquareMeter>12</workRatePerSquareMeter>"
								  "<hp>40</hp><flammability>0.8</flammability><beauty>1</beauty>";
		std::ofstream materials(materialsPath);
		materials << "<ConstructionMaterials><Foundation>";
		for (const auto& [name, speedModifier] : {std::pair{"Wood", "1.15"}, std::pair{"Plain", "1.0"}}) {
			materials << "<Material name=\"" << name << "\">" << rates << "<speedModifier>" << speedModifier << "</speedModifier>"
					  << "<pattern><palette><color>#808080FF</color></palette></pattern></Material>";
		}
		materials << "</Foundation></ConstructionMaterials>";
	}
	ASSERT_TRUE(registry.loadMaterials(materialsPath.string()));
	const assets::MaterialDef* wood = registry.getMaterial("Wood");
	ASSERT_NE(wood, nullptr);
	ASSERT_NE(wood->speedModifier, 1.0F);
	ASSERT_NE(registry.getMaterial("Plain"), nullptr);

	ConstructionWorld  world;
	const CommitResult first = world.commitFoundation(construction::test::landingFrame(), box(0, 0, 4000, 4000), "Wood");
	const CommitResult second = world.commitFoundation(construction::test::landingFrame(), box(4000, 0, 8000, 4000), "Plain");
	ASSERT_TRUE(first.ok());
	ASSERT_TRUE(second.ok());
	EXPECT_EQ(world.floorSpeedModifierAt(ecs::test::kLanding + glm::vec2{2.0F, 2.0F}), std::nullopt) << "a blueprint is not floor";

	ASSERT_TRUE(world.setState(first.id, FoundationState::Built));
	EXPECT_EQ(world.floorSpeedModifierAt(ecs::test::kLanding + glm::vec2{2.0F, 2.0F}), wood->speedModifier);
	EXPECT_EQ(world.floorSpeedModifierAt(ecs::test::kLanding + glm::vec2{0.0F, 2.0F}), wood->speedModifier) << "on the outline";
	EXPECT_EQ(world.floorSpeedModifierAt(ecs::test::kLanding + glm::vec2{9.0F, 9.0F}), std::nullopt) << "off every floor";
	EXPECT_EQ(world.foundationAt(at({4000, 2000})), second.id);
	EXPECT_EQ(world.floorSpeedModifierAt(ecs::test::kLanding + glm::vec2{4.0F, 2.0F}), wood->speedModifier) << "a higher blueprint on the edge is not floor";

	// Built on both sides of a shared edge, the higher id answers, whichever material that is.
	ASSERT_TRUE(world.setState(second.id, FoundationState::Built));
	EXPECT_EQ(world.floorSpeedModifierAt(ecs::test::kLanding + glm::vec2{4.0F, 2.0F}), 1.0F) << "the higher id is Plain, a floor that leaves the pace alone";
	const CommitResult third = world.commitFoundation(construction::test::landingFrame(), box(8000, 0, 12000, 4000), "Wood");
	ASSERT_TRUE(third.ok());
	ASSERT_TRUE(world.setState(third.id, FoundationState::Built));
	EXPECT_EQ(world.floorSpeedModifierAt(ecs::test::kLanding + glm::vec2{8.0F, 2.0F}), wood->speedModifier) << "the higher id is Wood";

	ASSERT_TRUE(world.removeFoundation(first.id));
	EXPECT_EQ(world.floorSpeedModifierAt(ecs::test::kLanding + glm::vec2{2.0F, 2.0F}), std::nullopt) << "a removed floor";
	registry.clear();
}

// ============================================================================
// Lifecycle / ECS wiring mutators
// ============================================================================

TEST(ConstructionWorldTests, SetStateAndEntity) {
	ConstructionWorld world;
	CommitResult	  base = world.commitFoundation(construction::test::landingFrame(), box(0, 0, 4000, 4000), "wood");
	ASSERT_TRUE(base.ok());

	const std::uint64_t v0 = world.version();
	EXPECT_TRUE(world.setState(base.id, FoundationState::Built));
	EXPECT_EQ(world.get(base.id)->state, FoundationState::Built);
	EXPECT_GT(world.version(), v0);

	const std::uint64_t v1 = world.version();
	const ecs::EntityID handle = ecs::makeEntityID(7, 1);
	EXPECT_TRUE(world.setEntity(base.id, handle));
	EXPECT_EQ(world.get(base.id)->entity, handle);
	EXPECT_GT(world.version(), v1);

	EXPECT_FALSE(world.setState(999, FoundationState::Built));
	EXPECT_FALSE(world.setEntity(999, handle));
}

// ============================================================================
// Versioning & deterministic iteration
// ============================================================================

TEST(ConstructionWorldTests, VersionBumpsOnMutationNotOnQuery) {
	ConstructionWorld world;
	EXPECT_EQ(world.version(), 0u);

	CommitResult base = world.commitFoundation(construction::test::landingFrame(), box(0, 0, 4000, 4000), "wood");
	ASSERT_TRUE(base.ok());
	const std::uint64_t afterCommit = world.version();
	EXPECT_GT(afterCommit, 0u);

	// Pure queries do not bump the version.
	(void)world.foundationAt(at({2000, 2000}));
	(void)world.areaSquareMeters(base.id);
	(void)world.get(base.id);
	(void)world.foundations();
	EXPECT_EQ(world.version(), afterCommit);

	// A rejected commit does not bump the version either.
	(void)world.commitFoundation(construction::test::landingFrame(), box(1000, 1000, 3000, 3000), "wood"); // overlaps
	EXPECT_EQ(world.version(), afterCommit);
}

TEST(ConstructionWorldTests, DeterministicInsertionOrder) {
	ConstructionWorld world;
	CommitResult	  a = world.commitFoundation(construction::test::landingFrame(), box(0, 0, 1000, 1000), "wood");
	CommitResult	  b = world.commitFoundation(construction::test::landingFrame(), box(2000, 0, 3000, 1000), "wood");
	CommitResult	  c = world.commitFoundation(construction::test::landingFrame(), box(4000, 0, 5000, 1000), "wood");
	ASSERT_TRUE(a.ok());
	ASSERT_TRUE(b.ok());
	ASSERT_TRUE(c.ok());

	const auto& all = world.foundations();
	ASSERT_EQ(all.size(), 3u);
	EXPECT_EQ(all[0].id, a.id);
	EXPECT_EQ(all[1].id, b.id);
	EXPECT_EQ(all[2].id, c.id);
	EXPECT_LT(a.id, b.id);
	EXPECT_LT(b.id, c.id);

	// Removing the middle preserves the relative order of the rest.
	ASSERT_TRUE(world.removeFoundation(b.id));
	const auto& after = world.foundations();
	ASSERT_EQ(after.size(), 2u);
	EXPECT_EQ(after[0].id, a.id);
	EXPECT_EQ(after[1].id, c.id);
}

// ============================================================================
// Walls: helpers and a host foundation
// ============================================================================

namespace {

	// Most wall tests need a foundation to host segments. A generous 100x100 m
	// box covers every coordinate used below.
	cw::FoundationId makeHost(ConstructionWorld& world) {
		CommitResult host = world.commitFoundation(construction::test::landingFrame(), box(-10000, -10000, 100000, 100000), "wood");
		EXPECT_TRUE(host.ok());
		return host.id;
	}

	// Degree (incident-segment count) of the vertex at an exact position, or 0
	// if there is no vertex there.
	std::size_t degreeAt(const ConstructionWorld& world, const Vec2i64& pos) {
		const cw::VertexId vid = world.vertexAt(at(pos));
		return vid == kInvalidVertex ? 0u : world.segmentsOfVertex(vid).size();
	}

} // namespace

// ============================================================================
// Walls: commit basics
// ============================================================================

TEST(ConstructionWorldWallTests, CommitSegmentCreatesIdsAndVertices) {
	ConstructionWorld	   world;
	const cw::FoundationId host = makeHost(world);

	SegmentCommitResult result = world.commitSegment(construction::test::landingFrame(), {0, 0}, {4000, 0}, "wood", "thin", host, world.version());
	ASSERT_TRUE(result.ok());
	EXPECT_NE(result.id, kInvalidSegment);

	// A simple commit reports exactly one created segment, and `id` mirrors it.
	ASSERT_EQ(result.createdSegments.size(), 1u);
	EXPECT_EQ(result.createdSegments.front(), result.id);

	ASSERT_EQ(world.segments().size(), 1u);
	ASSERT_EQ(world.vertices().size(), 2u);

	const cw::WallSegment* segment = world.getSegment(result.id);
	ASSERT_NE(segment, nullptr);
	EXPECT_EQ(segment->material, "wood");
	EXPECT_EQ(segment->thicknessPreset, "thin");
	EXPECT_EQ(segment->hostFoundation, host);
	EXPECT_EQ(segment->state, FoundationState::Blueprint);
	EXPECT_EQ(segment->entity, ecs::kInvalidEntity);

	// Both endpoints exist as degree-1 vertices joined to this segment.
	EXPECT_EQ(degreeAt(world, {0, 0}), 1u);
	EXPECT_EQ(degreeAt(world, {4000, 0}), 1u);
}

TEST(ConstructionWorldWallTests, RejectsZeroLength) {
	ConstructionWorld	   world;
	const cw::FoundationId host = makeHost(world);

	const std::uint64_t before = world.version();
	SegmentCommitResult result = world.commitSegment(construction::test::landingFrame(), {2000, 2000}, {2000, 2000}, "wood", "thin", host, world.version());
	EXPECT_EQ(result.status, SegmentStatus::ZeroLength);
	EXPECT_EQ(result.id, kInvalidSegment);
	EXPECT_EQ(world.segments().size(), 0u);
	EXPECT_EQ(world.version(), before);
}

TEST(ConstructionWorldWallTests, RejectsUnknownHost) {
	ConstructionWorld	world;
	SegmentCommitResult result = world.commitSegment(construction::test::landingFrame(), {0, 0}, {4000, 0}, "wood", "thin", 999, world.version());
	EXPECT_EQ(result.status, SegmentStatus::UnknownHost);
	EXPECT_EQ(world.segments().size(), 0u);
}

TEST(ConstructionWorldWallTests, SharedEndpointMergesVertex) {
	ConstructionWorld	   world;
	const cw::FoundationId host = makeHost(world);

	SegmentCommitResult first = world.commitSegment(construction::test::landingFrame(), {0, 0}, {4000, 0}, "wood", "thin", host, world.version());
	SegmentCommitResult second = world.commitSegment(construction::test::landingFrame(), {4000, 0}, {4000, 4000}, "wood", "thin", host, world.version());
	ASSERT_TRUE(first.ok());
	ASSERT_TRUE(second.ok());

	// Three vertices total: the shared (4000,0) is one merged vertex of degree 2.
	EXPECT_EQ(world.vertices().size(), 3u);
	EXPECT_EQ(world.segments().size(), 2u);
	EXPECT_EQ(degreeAt(world, {4000, 0}), 2u);
}

TEST(ConstructionWorldWallTests, RejectsExactDuplicate) {
	ConstructionWorld	   world;
	const cw::FoundationId host = makeHost(world);

	ASSERT_TRUE(world.commitSegment(construction::test::landingFrame(), {0, 0}, {4000, 0}, "wood", "thin", host, world.version()).ok());
	const std::uint64_t before = world.version();

	// Same endpoints (either order) join the same vertex pair: a duplicate.
	SegmentCommitResult dupForward = world.commitSegment(construction::test::landingFrame(), {0, 0}, {4000, 0}, "stone", "thick", host, world.version());
	EXPECT_EQ(dupForward.status, SegmentStatus::Duplicate);
	SegmentCommitResult dupReverse = world.commitSegment(construction::test::landingFrame(), {4000, 0}, {0, 0}, "stone", "thick", host, world.version());
	EXPECT_EQ(dupReverse.status, SegmentStatus::Duplicate);

	EXPECT_EQ(world.segments().size(), 1u);
	EXPECT_EQ(world.version(), before);
}

TEST(ConstructionWorldWallTests, RejectedDuplicateRequiringSplitIsAtomic) {
	ConstructionWorld	   world;
	const cw::FoundationId host = makeHost(world);

	// One long base wall (0,0)->(8000,0).
	SegmentCommitResult base = world.commitSegment(construction::test::landingFrame(), {0, 0}, {8000, 0}, "stone", "thick", host, world.version());
	ASSERT_TRUE(base.ok());
	const cw::SegmentId baseId = base.id;

	// Snapshot topology before the rejected commit.
	const std::size_t	beforeSegments = world.segments().size();
	const std::size_t	beforeVertices = world.vertices().size();
	const std::uint64_t beforeVersion = world.version();

	// Commit (0,0)->(4000,0): (4000,0) lands on the base's interior, so resolving
	// it would split the base into (0,0)..(4000,0) and (4000,0)..(8000,0). But the
	// span (0,0)..(4000,0) then duplicates the first half, so the commit creates
	// nothing and must reject Duplicate -- WITHOUT having performed the split.
	SegmentCommitResult rejected = world.commitSegment(construction::test::landingFrame(), {0, 0}, {4000, 0}, "wood", "thin", host, world.version());
	EXPECT_EQ(rejected.status, SegmentStatus::Duplicate);
	EXPECT_EQ(rejected.id, kInvalidSegment);

	// The split must not have happened: the base segment still exists by its
	// original id, no new vertex at (4000,0), and counts + version are unchanged.
	EXPECT_NE(world.getSegment(baseId), nullptr);
	EXPECT_EQ(world.vertexAt(at({4000, 0})), kInvalidVertex);
	EXPECT_EQ(world.segments().size(), beforeSegments);
	EXPECT_EQ(world.vertices().size(), beforeVertices);
	EXPECT_EQ(world.version(), beforeVersion);
}

// ============================================================================
// Walls: T-junction splitting
// ============================================================================

TEST(ConstructionWorldWallTests, TJunctionSplitsHostSegment) {
	ConstructionWorld	   world;
	const cw::FoundationId host = makeHost(world);

	// Horizontal host wall, then a perpendicular wall whose endpoint lands on its
	// interior at the midpoint.
	SegmentCommitResult base = world.commitSegment(construction::test::landingFrame(), {0, 0}, {8000, 0}, "stone", "thick", host, world.version());
	ASSERT_TRUE(base.ok());
	const cw::SegmentId baseId = base.id;

	SegmentCommitResult branch = world.commitSegment(construction::test::landingFrame(), {4000, 0}, {4000, 5000}, "wood", "thin", host, world.version());
	ASSERT_TRUE(branch.ok());

	// Three segments: the base split into two halves plus the branch.
	EXPECT_EQ(world.segments().size(), 3u);
	// The original base segment id is gone (replaced by two new ids).
	EXPECT_EQ(world.getSegment(baseId), nullptr);

	// The mid vertex has degree 3: two base halves + the branch.
	EXPECT_EQ(degreeAt(world, {4000, 0}), 3u);

	// Both halves carry the original base's material/thickness/host.
	int halvesFound = 0;
	for (const cw::WallSegment& s : world.segments()) {
		const Vec2i64 p0 = world.getVertex(s.v0)->millimeters;
		const Vec2i64 p1 = world.getVertex(s.v1)->millimeters;
		const bool	  isHalf = (p0 == Vec2i64(0, 0) && p1 == Vec2i64(4000, 0)) || (p0 == Vec2i64(4000, 0) && p1 == Vec2i64(8000, 0));
		if (isHalf) {
			++halvesFound;
			EXPECT_EQ(s.material, "stone");
			EXPECT_EQ(s.thicknessPreset, "thick");
			EXPECT_EQ(s.hostFoundation, host);
		}
	}
	EXPECT_EQ(halvesFound, 2);
}

TEST(ConstructionWorldWallTests, NewSegmentSplitsAtExistingVertex) {
	ConstructionWorld	   world;
	const cw::FoundationId host = makeHost(world);

	// A T-stem rising from (4000,0) creates an isolated junction vertex there
	// (degree 1). Then a horizontal wall drawn straight through that vertex must
	// split into two halves at it.
	ASSERT_TRUE(world.commitSegment(construction::test::landingFrame(), {4000, 0}, {4000, 5000}, "wood", "thin", host, world.version()).ok());
	EXPECT_EQ(degreeAt(world, {4000, 0}), 1u);

	SegmentCommitResult through = world.commitSegment(construction::test::landingFrame(), {0, 0}, {8000, 0}, "stone", "thick", host, world.version());
	ASSERT_TRUE(through.ok());

	// The horizontal wall is two segments (0..4000 and 4000..8000) plus the stem.
	EXPECT_EQ(world.segments().size(), 3u);
	// The junction is now degree 3.
	EXPECT_EQ(degreeAt(world, {4000, 0}), 3u);
}

TEST(ConstructionWorldWallTests, RejectsXCrossing) {
	ConstructionWorld	   world;
	const cw::FoundationId host = makeHost(world);

	// Two segments whose interiors properly cross at (4000,4000).
	ASSERT_TRUE(world.commitSegment(construction::test::landingFrame(), {0, 4000}, {8000, 4000}, "wood", "thin", host, world.version()).ok());
	const std::uint64_t before = world.version();

	SegmentCommitResult crossing = world.commitSegment(construction::test::landingFrame(), {4000, 0}, {4000, 8000}, "wood", "thin", host, world.version());
	EXPECT_EQ(crossing.status, SegmentStatus::XCrossing);
	EXPECT_EQ(crossing.id, kInvalidSegment);
	EXPECT_EQ(world.segments().size(), 1u);
	EXPECT_EQ(world.version(), before);
}

// ============================================================================
// Walls: commitSegment reports every created/changed segment
// ============================================================================
//
// The ECS-spawning caller (DrawingSystem) must give EVERY segment a correctly-
// sized blueprint entity, so commitSegment reports all segment ids it created:
// the new chain span(s) AND the two halves of any existing segment a T-junction
// split. These tests pin that contract.

namespace {

	// True if `id` names a live segment in the store.
	bool isLiveSegment(const ConstructionWorld& world, cw::SegmentId id) {
		return world.getSegment(id) != nullptr;
	}

	// True if `ids` contains a segment whose endpoints (either order) are p0/p1.
	bool createdHasSpan(const ConstructionWorld& world, const std::vector<cw::SegmentId>& ids, const Vec2i64& p0, const Vec2i64& p1) {
		for (const cw::SegmentId id : ids) {
			const cw::WallSegment* s = world.getSegment(id);
			if (s == nullptr) {
				continue;
			}
			const Vec2i64 a = world.getVertex(s->v0)->millimeters;
			const Vec2i64 b = world.getVertex(s->v1)->millimeters;
			if ((a == p0 && b == p1) || (a == p1 && b == p0)) {
				return true;
			}
		}
		return false;
	}

} // namespace

TEST(ConstructionWorldWallTests, ReportsSingleCreatedSegmentForSimpleCommit) {
	ConstructionWorld	   world;
	const cw::FoundationId host = makeHost(world);

	SegmentCommitResult r = world.commitSegment(construction::test::landingFrame(), {0, 0}, {4000, 0}, "wood", "thin", host, world.version());
	ASSERT_TRUE(r.ok());
	ASSERT_EQ(r.createdSegments.size(), 1u);
	EXPECT_TRUE(isLiveSegment(world, r.createdSegments.front()));
	EXPECT_TRUE(createdHasSpan(world, r.createdSegments, {0, 0}, {4000, 0}));
}

TEST(ConstructionWorldWallTests, ReportsBothSegmentsWhenSpanCrossesExistingVertex) {
	ConstructionWorld	   world;
	const cw::FoundationId host = makeHost(world);

	// A stem creates an isolated junction vertex at (4000,0). A horizontal wall
	// drawn straight through it splits into two new segments at that vertex; both
	// must be reported so each gets its own entity.
	ASSERT_TRUE(world.commitSegment(construction::test::landingFrame(), {4000, 0}, {4000, 5000}, "wood", "thin", host, world.version()).ok());

	SegmentCommitResult through = world.commitSegment(construction::test::landingFrame(), {0, 0}, {8000, 0}, "stone", "thick", host, world.version());
	ASSERT_TRUE(through.ok());

	ASSERT_EQ(through.createdSegments.size(), 2u);
	for (const cw::SegmentId id : through.createdSegments) {
		EXPECT_TRUE(isLiveSegment(world, id));
	}
	EXPECT_TRUE(createdHasSpan(world, through.createdSegments, {0, 0}, {4000, 0}));
	EXPECT_TRUE(createdHasSpan(world, through.createdSegments, {4000, 0}, {8000, 0}));
	// `id` is one of the reported segments.
	EXPECT_TRUE(isLiveSegment(world, through.id));
}

TEST(ConstructionWorldWallTests, ReportsSplitHalvesAndNewSegmentForTJunction) {
	ConstructionWorld	   world;
	const cw::FoundationId host = makeHost(world);

	// A long base wall; then a branch whose endpoint lands on the base interior.
	// The commit splits the base into two halves AND adds the branch: three new
	// segments, all reported (the base's old id and its entity are orphaned).
	SegmentCommitResult base = world.commitSegment(construction::test::landingFrame(), {0, 0}, {8000, 0}, "stone", "thick", host, world.version());
	ASSERT_TRUE(base.ok());
	const cw::SegmentId baseId = base.id;

	SegmentCommitResult branch = world.commitSegment(construction::test::landingFrame(), {4000, 0}, {4000, 5000}, "wood", "thin", host, world.version());
	ASSERT_TRUE(branch.ok());

	// The two split halves plus the branch == three created segments.
	ASSERT_EQ(branch.createdSegments.size(), 3u);
	for (const cw::SegmentId id : branch.createdSegments) {
		EXPECT_TRUE(isLiveSegment(world, id));
		EXPECT_NE(id, baseId); // the old base id is gone, never reported
	}

	// The created/changed set includes BOTH halves of the split base and the branch.
	EXPECT_TRUE(createdHasSpan(world, branch.createdSegments, {0, 0}, {4000, 0}));
	EXPECT_TRUE(createdHasSpan(world, branch.createdSegments, {4000, 0}, {8000, 0}));
	EXPECT_TRUE(createdHasSpan(world, branch.createdSegments, {4000, 0}, {4000, 5000}));

	// The old base id is dead: a caller mirroring it must destroy that entity.
	EXPECT_EQ(world.getSegment(baseId), nullptr);
}

// ============================================================================
// Walls: opening re-attach across a split
// ============================================================================

TEST(ConstructionWorldWallTests, OpeningsReattachByParamRangeAcrossSplit) {
	ConstructionWorld	   world;
	const cw::FoundationId host = makeHost(world);

	SegmentCommitResult base = world.commitSegment(construction::test::landingFrame(), {0, 0}, {8000, 0}, "stone", "thick", host, world.version());
	ASSERT_TRUE(base.ok());

	// Two openings: one in each half once the segment is split at t=0.5.
	cw::OpeningId low = world.addOpening(base.id, 0.25F, "door", "wood", "Regular");
	cw::OpeningId high = world.addOpening(base.id, 0.75F, "window", "glass", "Regular");
	ASSERT_NE(low, kInvalidOpening);
	ASSERT_NE(high, kInvalidOpening);

	// Split at the midpoint (param 0.5 along the 8 m base).
	ASSERT_TRUE(world.commitSegment(construction::test::landingFrame(), {4000, 0}, {4000, 5000}, "wood", "thin", host, world.version()).ok());

	// The low opening (t=0.25) maps to the first half (0..4000), rescaled to 0.5.
	const cw::Opening* lowAfter = world.getOpening(low);
	ASSERT_NE(lowAfter, nullptr);
	const cw::WallSegment* lowSeg = world.getSegment(lowAfter->segment);
	ASSERT_NE(lowSeg, nullptr);
	EXPECT_EQ(world.getVertex(lowSeg->v0)->millimeters, Vec2i64(0, 0));
	EXPECT_EQ(world.getVertex(lowSeg->v1)->millimeters, Vec2i64(4000, 0));
	EXPECT_FLOAT_EQ(lowAfter->t, 0.5F);

	// The high opening (t=0.75) maps to the second half (4000..8000), rescaled to
	// (0.75-0.5)/0.5 = 0.5.
	const cw::Opening* highAfter = world.getOpening(high);
	ASSERT_NE(highAfter, nullptr);
	const cw::WallSegment* highSeg = world.getSegment(highAfter->segment);
	ASSERT_NE(highSeg, nullptr);
	EXPECT_EQ(world.getVertex(highSeg->v0)->millimeters, Vec2i64(4000, 0));
	EXPECT_EQ(world.getVertex(highSeg->v1)->millimeters, Vec2i64(8000, 0));
	EXPECT_FLOAT_EQ(highAfter->t, 0.5F);
}

TEST(ConstructionWorldWallTests, SplitKeepsOpeningThickness) {
	ConstructionWorld	   world;
	const cw::FoundationId host = makeHost(world);

	SegmentCommitResult base = world.commitSegment(construction::test::landingFrame(), {0, 0}, {8000, 0}, "stone", "thick", host, world.version());
	ASSERT_TRUE(base.ok());
	const cw::OpeningId low = world.addOpening(base.id, 0.25F, "door", "wood", "Thin");
	const cw::OpeningId high = world.addOpening(base.id, 0.75F, "window", "glass", "Thick");
	ASSERT_EQ(world.getOpening(low)->thicknessPreset, "Thin");

	ASSERT_TRUE(world.commitSegment(construction::test::landingFrame(), {4000, 0}, {4000, 5000}, "wood", "thin", host, world.version()).ok());

	// Each is on its own half of the split wall, with the thickness it was placed with.
	ASSERT_NE(world.getOpening(low), nullptr);
	ASSERT_NE(world.getOpening(high), nullptr);
	EXPECT_NE(world.getOpening(low)->segment, world.getOpening(high)->segment);
	EXPECT_NE(world.getOpening(low)->segment, base.id);
	EXPECT_EQ(world.getOpening(low)->thicknessPreset, "Thin");
	EXPECT_EQ(world.getOpening(high)->thicknessPreset, "Thick");
}

// Doors, technical design section 2: the setting moves its own counter alone, only for a door and only when it changes, and
// is kept through a split.
TEST(ConstructionWorldWallTests, ADoorsSettingMovesOnlyItsOwnCounterAndIsKeptByASplit) {
	assets::ConstructionRegistry& registry = assets::ConstructionRegistry::Get();
	registry.clear();
	ASSERT_TRUE(registry.load((test_support::repoRoot() / "assets" / "config" / "construction").string()));
	ConstructionWorld		  world;
	const SegmentCommitResult base =
		world.commitSegment(construction::test::landingFrame(), {0, 0}, {8000, 0}, "Wood", "Standard", kInvalidFoundation, world.version());
	ASSERT_TRUE(base.ok());
	const cw::OpeningId locked = world.addOpening(base.id, 0.25F, "Door", "Wood", "Regular");
	const cw::OpeningId kept = world.addOpening(base.id, 0.75F, "Door", "Wood", "Regular");
	const cw::OpeningId window = world.addOpening(base.id, 0.9F, "Window", "Wood", "Regular");
	EXPECT_EQ(world.getOpening(locked)->setting, cw::DoorSetting::Ordinary);

	const std::uint64_t version = world.version();
	EXPECT_EQ(world.doorSettingVersion(), 0U);
	EXPECT_TRUE(world.setDoorSetting(locked, cw::DoorSetting::Ordinary));
	EXPECT_EQ(world.doorSettingVersion(), 0U) << "the setting it had";
	EXPECT_TRUE(world.setDoorSetting(locked, cw::DoorSetting::LockedClosed));
	EXPECT_TRUE(world.setDoorSetting(kept, cw::DoorSetting::AlwaysOpen));
	EXPECT_EQ(world.doorSettingVersion(), 2U);
	EXPECT_FALSE(world.setDoorSetting(window, cw::DoorSetting::LockedClosed));
	EXPECT_EQ(world.getOpening(window)->setting, cw::DoorSetting::Ordinary);
	EXPECT_FALSE(world.setDoorSetting(kInvalidOpening, cw::DoorSetting::LockedClosed));
	EXPECT_EQ(world.doorSettingVersion(), 2U);
	EXPECT_EQ(world.version(), version);

	ASSERT_TRUE(
		world.commitSegment(construction::test::landingFrame(), {4000, 0}, {4000, 5000}, "Wood", "Standard", kInvalidFoundation, world.version()).ok()
	);
	ASSERT_NE(world.getOpening(locked)->segment, world.getOpening(kept)->segment);
	EXPECT_EQ(world.getOpening(locked)->setting, cw::DoorSetting::LockedClosed);
	EXPECT_EQ(world.getOpening(kept)->setting, cw::DoorSetting::AlwaysOpen);
	EXPECT_EQ(world.doorSettingVersion(), 2U);
	registry.clear();
}

TEST(ConstructionWorldWallTests, SplitClearsOldSegmentEntity) {
	ConstructionWorld	   world;
	const cw::FoundationId host = makeHost(world);

	SegmentCommitResult base = world.commitSegment(construction::test::landingFrame(), {0, 0}, {8000, 0}, "stone", "thick", host, world.version());
	ASSERT_TRUE(base.ok());
	ASSERT_TRUE(world.setSegmentEntity(base.id, ecs::makeEntityID(42, 1)));

	ASSERT_TRUE(world.commitSegment(construction::test::landingFrame(), {4000, 0}, {4000, 5000}, "wood", "thin", host, world.version()).ok());

	// The old segment id no longer resolves; its entity is not carried onto
	// either half (both halves start with kInvalidEntity for the caller to wire).
	EXPECT_EQ(world.getSegment(base.id), nullptr);
	for (const cw::WallSegment& s : world.segments()) {
		EXPECT_EQ(s.entity, ecs::kInvalidEntity);
	}
}

// ============================================================================
// Walls: segmentAt hit-testing
// ============================================================================

TEST(ConstructionWorldWallTests, SegmentAtHitMissAndRadiusBoundary) {
	ConstructionWorld	   world;
	const cw::FoundationId host = makeHost(world);

	SegmentCommitResult seg = world.commitSegment(construction::test::landingFrame(), {0, 0}, {8000, 0}, "wood", "thin", host, world.version());
	ASSERT_TRUE(seg.ok());

	// On the centerline: hit at any radius.
	EXPECT_EQ(world.segmentAt(at({4000, 0}), 100), seg.id);
	// 200 mm off, radius 300: within tolerance, hit.
	EXPECT_EQ(world.segmentAt(at({4000, 200}), 300), seg.id);
	// 200 mm off, radius 100: outside tolerance, miss.
	EXPECT_EQ(world.segmentAt(at({4000, 200}), 100), kInvalidSegment);
	// Exactly at the radius boundary: at-threshold passes (<=).
	EXPECT_EQ(world.segmentAt(at({4000, 200}), 200), seg.id);
	// Far away: miss.
	EXPECT_EQ(world.segmentAt(at({4000, 5000}), 300), kInvalidSegment);
}

TEST(ConstructionWorldWallTests, SegmentAtTieBreaksToHighestId) {
	ConstructionWorld	   world;
	const cw::FoundationId host = makeHost(world);

	// Two parallel segments equidistant (500 mm each) from y=500: tie-break to the
	// higher id (committed second).
	SegmentCommitResult lower = world.commitSegment(construction::test::landingFrame(), {0, 0}, {8000, 0}, "wood", "thin", host, world.version());
	SegmentCommitResult upper = world.commitSegment(construction::test::landingFrame(), {0, 1000}, {8000, 1000}, "wood", "thin", host, world.version());
	ASSERT_TRUE(lower.ok());
	ASSERT_TRUE(upper.ok());
	EXPECT_GT(upper.id, lower.id);

	EXPECT_EQ(world.segmentAt(at({4000, 500}), 600), upper.id);
}

// ============================================================================
// Walls: removeSegment, adjacency, orphan cleanup
// ============================================================================

TEST(ConstructionWorldWallTests, RemoveSegmentCleansAdjacencyAndOrphans) {
	ConstructionWorld	   world;
	const cw::FoundationId host = makeHost(world);

	SegmentCommitResult a = world.commitSegment(construction::test::landingFrame(), {0, 0}, {4000, 0}, "wood", "thin", host, world.version());
	SegmentCommitResult b = world.commitSegment(construction::test::landingFrame(), {4000, 0}, {4000, 4000}, "wood", "thin", host, world.version());
	ASSERT_TRUE(a.ok());
	ASSERT_TRUE(b.ok());
	ASSERT_EQ(world.vertices().size(), 3u);

	const std::uint64_t before = world.version();
	EXPECT_TRUE(world.removeSegment(a.id));
	EXPECT_GT(world.version(), before);

	// Segment a is gone; its lone endpoint (0,0) is now orphaned and pruned. The
	// shared vertex (4000,0) survives (still held by b) and drops to degree 1.
	EXPECT_EQ(world.getSegment(a.id), nullptr);
	EXPECT_EQ(world.vertexAt(at({0, 0})), kInvalidVertex);
	EXPECT_EQ(degreeAt(world, {4000, 0}), 1u);
	EXPECT_EQ(world.vertices().size(), 2u);

	// Removing an unknown segment is a no-op false.
	EXPECT_FALSE(world.removeSegment(a.id));
}

TEST(ConstructionWorldWallTests, RemoveSegmentDropsItsOpenings) {
	ConstructionWorld	   world;
	const cw::FoundationId host = makeHost(world);

	SegmentCommitResult seg = world.commitSegment(construction::test::landingFrame(), {0, 0}, {4000, 0}, "wood", "thin", host, world.version());
	ASSERT_TRUE(seg.ok());
	cw::OpeningId opening = world.addOpening(seg.id, 0.5F, "door", "wood", "Regular");
	ASSERT_NE(opening, kInvalidOpening);
	ASSERT_EQ(world.openings().size(), 1u);

	EXPECT_TRUE(world.removeSegment(seg.id));
	EXPECT_EQ(world.openings().size(), 0u);
	EXPECT_EQ(world.getOpening(opening), nullptr);
}

TEST(ConstructionWorldWallTests, RemoveSegmentSurfacesOpeningEntitiesForDespawn) {
	ConstructionWorld	   world;
	const cw::FoundationId host = makeHost(world);

	SegmentCommitResult seg = world.commitSegment(construction::test::landingFrame(), {0, 0}, {4000, 0}, "wood", "thin", host, world.version());
	ASSERT_TRUE(seg.ok());
	const cw::OpeningId linked = world.addOpening(seg.id, 0.4F, "door", "wood", "Regular");
	const cw::OpeningId unlinked = world.addOpening(seg.id, 0.7F, "window", "wood", "Regular");
	ASSERT_NE(linked, kInvalidOpening);
	ASSERT_NE(unlinked, kInvalidOpening);
	ASSERT_TRUE(world.setOpeningEntity(linked, ecs::EntityID{42}));
	// `unlinked` keeps kInvalidEntity (never mirrored to an ECS entity).

	// removeSegment must hand back the live ECS handles of the openings it drops,
	// so the caller can despawn them (no leaked door/window blueprint entities).
	std::vector<ecs::EntityID> removed;
	EXPECT_TRUE(world.removeSegment(seg.id, &removed));
	ASSERT_EQ(removed.size(), 1u); // only the linked opening had a live handle
	EXPECT_EQ(removed[0], ecs::EntityID{42});
	EXPECT_EQ(world.openings().size(), 0u);
}

TEST(ConstructionWorldWallTests, SegmentsOnFoundationReturnsHostedInStableOrder) {
	ConstructionWorld world;
	// Two non-overlapping host foundations and a freestanding (host=0) wall.
	const cw::FoundationId hostA = makeHost(world);
	CommitResult		   b = world.commitFoundation(construction::test::landingFrame(), box(200000, 0, 240000, 40000), "wood");
	ASSERT_TRUE(b.ok());
	const cw::FoundationId hostB = b.id;

	SegmentCommitResult a0 = world.commitSegment(construction::test::landingFrame(), {0, 0}, {4000, 0}, "wood", "thin", hostA, world.version());
	SegmentCommitResult a1 = world.commitSegment(construction::test::landingFrame(), {4000, 0}, {4000, 4000}, "wood", "thin", hostA, world.version());
	SegmentCommitResult onB = world.commitSegment(construction::test::landingFrame(), {201000, 1000}, {205000, 1000}, "wood", "thin", hostB, world.version());
	SegmentCommitResult free = world.commitSegment(construction::test::landingFrame(), {0, 20000}, {4000, 20000}, "wood", "thin", kInvalidFoundation, world.version());
	ASSERT_TRUE(a0.ok());
	ASSERT_TRUE(a1.ok());
	ASSERT_TRUE(onB.ok());
	ASSERT_TRUE(free.ok());

	// hostA returns exactly its two walls, in segments() order; the other-host and
	// freestanding walls are excluded.
	const std::vector<cw::SegmentId> onA = world.segmentsOnFoundation(hostA);
	ASSERT_EQ(onA.size(), 2u);
	EXPECT_EQ(onA[0], a0.id);
	EXPECT_EQ(onA[1], a1.id);

	EXPECT_EQ(world.segmentsOnFoundation(hostB).size(), 1u);
	EXPECT_EQ(world.segmentsOnFoundation(hostB).front(), onB.id);

	// An unknown id and the invalid sentinel both return empty.
	EXPECT_TRUE(world.segmentsOnFoundation(98765).empty());
	EXPECT_TRUE(world.segmentsOnFoundation(kInvalidFoundation).empty());

	// foundationHasWalls is the allocation-free boolean for the same predicate.
	EXPECT_TRUE(world.foundationHasWalls(hostA));
	EXPECT_TRUE(world.foundationHasWalls(hostB));
	EXPECT_FALSE(world.foundationHasWalls(98765));
	EXPECT_FALSE(world.foundationHasWalls(kInvalidFoundation));
}

// ============================================================================
// Walls: ECS-mirror mutators and versioning
// ============================================================================

TEST(ConstructionWorldWallTests, SegmentStateAndEntityMutators) {
	ConstructionWorld	   world;
	const cw::FoundationId host = makeHost(world);
	SegmentCommitResult	   seg = world.commitSegment(construction::test::landingFrame(), {0, 0}, {4000, 0}, "wood", "thin", host, world.version());
	ASSERT_TRUE(seg.ok());

	const std::uint64_t v0 = world.version();
	EXPECT_TRUE(world.setSegmentState(seg.id, FoundationState::Built));
	EXPECT_EQ(world.getSegment(seg.id)->state, FoundationState::Built);
	EXPECT_GT(world.version(), v0);

	const std::uint64_t v1 = world.version();
	const ecs::EntityID handle = ecs::makeEntityID(9, 2);
	EXPECT_TRUE(world.setSegmentEntity(seg.id, handle));
	EXPECT_EQ(world.getSegment(seg.id)->entity, handle);
	EXPECT_GT(world.version(), v1);

	EXPECT_FALSE(world.setSegmentState(12345, FoundationState::Built));
	EXPECT_FALSE(world.setSegmentEntity(12345, handle));
}

TEST(ConstructionWorldWallTests, VersionBumpsOnWallMutationNotOnQuery) {
	ConstructionWorld	   world;
	const cw::FoundationId host = makeHost(world);

	const std::uint64_t v0 = world.version();
	SegmentCommitResult seg = world.commitSegment(construction::test::landingFrame(), {0, 0}, {4000, 0}, "wood", "thin", host, world.version());
	ASSERT_TRUE(seg.ok());
	const std::uint64_t afterCommit = world.version();
	EXPECT_GT(afterCommit, v0);

	// Pure wall queries do not bump the version.
	(void)world.segmentAt(at({2000, 0}), 100);
	(void)world.vertexAt(at({0, 0}));
	(void)world.getSegment(seg.id);
	(void)world.getVertex(world.vertexAt(at({0, 0})));
	(void)world.segmentsOfVertex(world.vertexAt(at({0, 0})));
	(void)world.segments();
	(void)world.vertices();
	EXPECT_EQ(world.version(), afterCommit);

	// A rejected commit (zero-length) does not bump either.
	(void)world.commitSegment(construction::test::landingFrame(), {1000, 0}, {1000, 0}, "wood", "thin", host, world.version());
	EXPECT_EQ(world.version(), afterCommit);

	// addOpening bumps; split (a real commit) bumps.
	const std::uint64_t beforeOpening = world.version();
	(void)world.addOpening(seg.id, 0.5F, "door", "wood", "Regular");
	EXPECT_GT(world.version(), beforeOpening);
}

TEST(ConstructionWorldWallTests, DeterministicIterationAcrossInsertionOrders) {
	ConstructionWorld	   world;
	const cw::FoundationId host = makeHost(world);

	SegmentCommitResult a = world.commitSegment(construction::test::landingFrame(), {0, 0}, {1000, 0}, "wood", "thin", host, world.version());
	SegmentCommitResult b = world.commitSegment(construction::test::landingFrame(), {2000, 0}, {3000, 0}, "wood", "thin", host, world.version());
	SegmentCommitResult c = world.commitSegment(construction::test::landingFrame(), {4000, 0}, {5000, 0}, "wood", "thin", host, world.version());
	ASSERT_TRUE(a.ok());
	ASSERT_TRUE(b.ok());
	ASSERT_TRUE(c.ok());

	const auto& segs = world.segments();
	ASSERT_EQ(segs.size(), 3u);
	EXPECT_EQ(segs[0].id, a.id);
	EXPECT_EQ(segs[1].id, b.id);
	EXPECT_EQ(segs[2].id, c.id);
	EXPECT_LT(a.id, b.id);
	EXPECT_LT(b.id, c.id);

	// Removing the middle preserves the relative order of the rest.
	ASSERT_TRUE(world.removeSegment(b.id));
	const auto& after = world.segments();
	ASSERT_EQ(after.size(), 2u);
	EXPECT_EQ(after[0].id, a.id);
	EXPECT_EQ(after[1].id, c.id);
}

TEST(ConstructionWorldWallTests, FoundationAndWallIdSpacesAreIndependent) {
	ConstructionWorld	   world;
	const cw::FoundationId host = makeHost(world);

	// First segment gets SegmentId 1 even though FoundationId 1 is already taken:
	// separate counters, separate id spaces.
	SegmentCommitResult seg = world.commitSegment(construction::test::landingFrame(), {0, 0}, {4000, 0}, "wood", "thin", host, world.version());
	ASSERT_TRUE(seg.ok());
	EXPECT_EQ(seg.id, 1u);
	EXPECT_EQ(host, 1u);
}

// ============================================================================
// Extensions: Add onto a built foundation (G3)
// ============================================================================

namespace {

	cw::FoundationId builtBox(ConstructionWorld& world, std::int64_t x0, std::int64_t y0, std::int64_t x1, std::int64_t y1) {
		const CommitResult r = world.commitFoundation(construction::test::landingFrame(), box(x0, y0, x1, y1), "Stone");
		EXPECT_TRUE(r.ok());
		world.setState(r.id, FoundationState::Built);
		return r.id;
	}

} // namespace

TEST(ConstructionWorldExtensionTests, CommitExtensionTakesTargetMaterialAndLinks) {
	ConstructionWorld	   world;
	const cw::FoundationId target = builtBox(world, 0, 0, 4000, 4000);

	const CommitResult ext = world.commitExtension(target, construction::test::landingFrame(), box(4000, 0, 7000, 4000));
	ASSERT_TRUE(ext.ok());
	const FoundationRecord* record = world.get(ext.id);
	ASSERT_NE(record, nullptr);
	EXPECT_EQ(record->material, "Stone");
	EXPECT_EQ(record->state, FoundationState::Blueprint);
	EXPECT_EQ(record->mergeTarget, target);
	EXPECT_EQ(world.pendingExtensionOf(target), ext.id);
	EXPECT_EQ(world.pendingExtensionOf(ext.id), kInvalidFoundation);
}

TEST(ConstructionWorldExtensionTests, PlacementOrderIsTheVersionAPlacementBegan) {
	ConstructionWorld	   world;
	const cw::FoundationId target = builtBox(world, 0, 0, 4000, 4000);
	EXPECT_EQ(world.get(target)->placementOrder, 0U);

	// An extension is a placement of its own; an edit in place and a merge are not.
	std::uint64_t	   before = world.version();
	const CommitResult ext = world.commitExtension(target, construction::test::landingFrame(), box(4000, 0, 7000, 4000));
	ASSERT_TRUE(ext.ok());
	EXPECT_EQ(world.get(ext.id)->placementOrder, before);
	before = world.version();
	const CommitResult shed = world.commitFoundation(construction::test::landingFrame(), box(0, 10000, 3000, 13000), "Wood");
	EXPECT_EQ(world.get(shed.id)->placementOrder, before);
	ASSERT_EQ(world.reshapeFoundation(shed.id, construction::test::landingFrame(), box(0, 10000, 5000, 13000)), CommitStatus::Ok);
	EXPECT_EQ(world.get(shed.id)->placementOrder, before);
	world.setState(ext.id, FoundationState::Built);
	ASSERT_EQ(world.mergeTouching({}).floors.size(), 1U);
	EXPECT_EQ(world.get(target)->placementOrder, 0U);

	// A segment takes the order its caller passes, not version(): the drawing tool reads version()
	// once per chain and passes it to every call, so the calls of one chain share it.
	constexpr std::uint64_t kStub = 7;
	constexpr std::uint64_t kChain = 40;
	constexpr std::uint64_t kTee = 60;
	ASSERT_TRUE(world.commitSegment(construction::test::landingFrame(), {10000, 0}, {10000, 3000}, "Wood", "Standard", kInvalidFoundation, kStub).ok());
	// Drawn through the stub's vertex, so split there: both pieces are the chain's.
	const SegmentCommitResult through = world.commitSegment(construction::test::landingFrame(), {8000, 0}, {14000, 0}, "Wood", "Standard", kInvalidFoundation, kChain);
	ASSERT_EQ(through.createdSegments.size(), 2U);
	const SegmentCommitResult onward = world.commitSegment(construction::test::landingFrame(), {14000, 0}, {14000, 4000}, "Wood", "Standard", kInvalidFoundation, kChain);
	ASSERT_TRUE(onward.ok());
	for (const cw::SegmentId id : through.createdSegments) {
		EXPECT_EQ(world.getSegment(id)->placementOrder, kChain);
	}
	EXPECT_EQ(world.getSegment(onward.id)->placementOrder, kChain);
	EXPECT_EQ(world.getSegment(world.segments().front().id)->placementOrder, kStub);

	// A T-junction's split halves keep the split segment's order; the new segment takes its own.
	const SegmentCommitResult tee = world.commitSegment(construction::test::landingFrame(), {12000, -2000}, {12000, 0}, "Wood", "Standard", kInvalidFoundation, kTee);
	ASSERT_EQ(tee.createdSegments.size(), 3U);
	for (const cw::SegmentId id : tee.createdSegments) {
		const bool split = world.getSegment(id)->v0 != world.vertexAt(at({12000, -2000})) && world.getSegment(id)->v1 != world.vertexAt(at({12000, -2000}));
		EXPECT_EQ(world.getSegment(id)->placementOrder, split ? kChain : kTee) << id;
	}
}

TEST(ConstructionWorldExtensionTests, CommitExtensionRejectsBlueprintUnknownAndSecondPending) {
	ConstructionWorld  world;
	const CommitResult blueprint = world.commitFoundation(construction::test::landingFrame(), box(0, 0, 4000, 4000), "Wood");
	ASSERT_TRUE(blueprint.ok());
	EXPECT_EQ(world.commitExtension(blueprint.id, construction::test::landingFrame(), box(4000, 0, 7000, 4000)).status, CommitStatus::TargetNotBuilt);
	EXPECT_EQ(world.commitExtension(999, construction::test::landingFrame(), box(4000, 0, 7000, 4000)).status, CommitStatus::UnknownFoundation);

	const cw::FoundationId target = builtBox(world, 20000, 0, 24000, 4000);
	ASSERT_TRUE(world.commitExtension(target, construction::test::landingFrame(), box(24000, 0, 27000, 4000)).ok());
	EXPECT_EQ(world.commitExtension(target, construction::test::landingFrame(), box(20000, 4000, 24000, 7000)).status, CommitStatus::ExtensionPending);
}

TEST(ConstructionWorldExtensionTests, CommitExtensionRejectsDisjointAndOverlapWithOthers) {
	ConstructionWorld	   world;
	const cw::FoundationId target = builtBox(world, 0, 0, 4000, 4000);
	EXPECT_EQ(world.commitExtension(target, construction::test::landingFrame(), box(6000, 0, 9000, 4000)).status, CommitStatus::BooleanDisjoint);

	ASSERT_TRUE(world.commitFoundation(construction::test::landingFrame(), box(0, 6000, 4000, 9000), "Wood").ok());
	EXPECT_EQ(world.commitExtension(target, construction::test::landingFrame(), box(0, 4000, 4000, 7000)).status, CommitStatus::OverlapsExisting);
	EXPECT_EQ(world.pendingExtensionOf(target), kInvalidFoundation);
}

TEST(ConstructionWorldExtensionTests, MergeUnionsRingRehostsWallsAndRemovesExtension) {
	ConstructionWorld	   world;
	const cw::FoundationId target = builtBox(world, 0, 0, 4000, 4000);
	const CommitResult	   ext = world.commitExtension(target, construction::test::landingFrame(), box(4000, 0, 7000, 4000));
	ASSERT_TRUE(ext.ok());
	const SegmentCommitResult wall = world.commitSegment(construction::test::landingFrame(), {4500, 1000}, {6500, 1000}, "Stone", "Standard", ext.id, world.version());
	ASSERT_TRUE(wall.ok());

	EXPECT_TRUE(world.mergeTouching({}).empty()) << "not built";
	world.setState(ext.id, FoundationState::Built);

	const std::uint64_t before = world.version();
	ASSERT_EQ(world.mergeTouching({}).floors.size(), 1U);
	EXPECT_GT(world.version(), before);
	EXPECT_EQ(world.get(ext.id), nullptr);
	EXPECT_EQ(world.foundations().size(), 1U);
	EXPECT_FLOAT_EQ(world.areaSquareMeters(target), 28.0F);
	EXPECT_EQ(world.getSegment(wall.id)->hostFoundation, target);
	EXPECT_EQ(world.pendingExtensionOf(target), kInvalidFoundation);
}

// The dev verbs hand pieces over as places rather than in the building's millimetres: they are stored within the
// places' rounding of what a tool stores.
TEST(ConstructionWorldExtensionTests, PiecesGivenAsPlacesAreStoredWithinTheirRounding) {
	const auto expectNear = [](const Ring& stored, const Ring& drawn) {
		ASSERT_EQ(stored.size(), drawn.size());
		for (std::size_t corner = 0; corner < drawn.size(); ++corner) {
			const Vec2i64 off = stored[corner] - drawn[corner];
			EXPECT_LE(std::max(std::abs(off.x), std::abs(off.y)), ecs::test::kPlaceRoundingMillimeters);
		}
	};
	ConstructionWorld	   world;
	const cw::FoundationId target = builtBox(world, 0, 0, 4000, 4000);
	const CommitResult	   beside = world.commitFoundation(points(box(9000, 0, 12000, 4000)), "Wood");
	ASSERT_TRUE(beside.ok());
	expectNear(world.get(beside.id)->ringMillimeters, box(9000, 0, 12000, 4000));
	EXPECT_EQ(world.structures().size(), 1U);
	ASSERT_EQ(world.reshapeFoundation(beside.id, points(box(9000, 0, 13000, 4000))), CommitStatus::Ok);
	expectNear(world.get(beside.id)->ringMillimeters, box(9000, 0, 13000, 4000));

	const CommitResult extension = world.commitExtension(target, points(box(4000, 0, 7000, 4000)));
	ASSERT_TRUE(extension.ok());
	expectNear(world.get(extension.id)->ringMillimeters, box(4000, 0, 7000, 4000));

	const SegmentCommitResult wall = world.commitSegment(construction::test::landingFrame(), {500, 1000}, {3500, 1000}, "Wood", "Standard", target, world.version());
	ASSERT_TRUE(wall.ok());
	expectNear({world.getSegment(wall.id)->lineStart, world.getSegment(wall.id)->lineEnd}, {{500, 1000}, {3500, 1000}});
}

TEST(ConstructionWorldExtensionTests, RemovingTargetDetachesExtension) {
	ConstructionWorld	   world;
	const cw::FoundationId target = builtBox(world, 0, 0, 4000, 4000);
	const CommitResult	   ext = world.commitExtension(target, construction::test::landingFrame(), box(4000, 0, 7000, 4000));
	ASSERT_TRUE(ext.ok());

	ASSERT_TRUE(world.removeFoundation(target));
	ASSERT_NE(world.get(ext.id), nullptr);
	EXPECT_EQ(world.get(ext.id)->mergeTarget, kInvalidFoundation);
}

// ============================================================================
// Floor removals: a cut on a built foundation
// ============================================================================

namespace {

	// The 4 m square's bottom-right 1 m by 2 m corner, and what it leaves.
	const Ring kCornerPiece{{3000, 0}, {4000, 0}, {4000, 2000}, {3000, 2000}};
	const Ring kCornerOutline{{0, 0}, {3000, 0}, {3000, 2000}, {4000, 2000}, {4000, 4000}, {0, 4000}};

} // namespace

TEST(ConstructionWorldRemovalTests, CommitKeepsTheOutlineUntilTheRemovalCompletes) {
	ConstructionWorld			  world;
	const cw::FoundationId		  target = builtBox(world, 0, 0, 4000, 4000);
	const auto					  before = world.version();
	const cw::RemovalCommitResult removal = world.commitRemoval(target, construction::test::landingFrame(), kCornerPiece, kCornerOutline);
	ASSERT_TRUE(removal.ok());
	EXPECT_GT(world.version(), before);
	EXPECT_EQ(world.pendingRemovalOf(target), removal.id);
	EXPECT_FLOAT_EQ(world.areaSquareMeters(target), 16.0F) << "the floor stays whole while the order is pending";
	EXPECT_EQ(world.removalAt(at({3500, 1000})), removal.id);
	EXPECT_EQ(world.removalAt(at({2000, 1000})), cw::kInvalidRemoval);
	EXPECT_EQ(world.removalAt(at({3000, 1000})), cw::kInvalidRemoval) << "on the cut line";
	EXPECT_EQ(world.removalMeeting(points(box(2500, 500, 3500, 1500))), removal.id);
	EXPECT_EQ(world.removalMeeting(points(box(2000, 500, 3000, 1500))), cw::kInvalidRemoval) << "flush along the cut line";

	ASSERT_EQ(world.completeRemoval(removal.id), CommitStatus::Ok);
	EXPECT_EQ(world.pendingRemovalOf(target), cw::kInvalidRemoval);
	EXPECT_EQ(world.getRemoval(removal.id), nullptr);
	EXPECT_EQ(world.get(target)->ringMillimeters, kCornerOutline);
	EXPECT_FLOAT_EQ(world.areaSquareMeters(target) + 2.0F, 16.0F) << "the areas sum to the whole";
	EXPECT_EQ(world.completeRemoval(removal.id), CommitStatus::UnknownRemoval);
}

TEST(ConstructionWorldRemovalTests, CommitRefusesAnUnbuiltOrBusyTargetAndABadOutline) {
	ConstructionWorld  world;
	const CommitResult blueprint = world.commitFoundation(construction::test::landingFrame(), box(10000, 0, 14000, 4000), "Stone");
	ASSERT_TRUE(blueprint.ok());
	EXPECT_EQ(world.commitRemoval(blueprint.id, construction::test::landingFrame(), kCornerPiece, kCornerOutline).status, CommitStatus::TargetNotBuilt);
	EXPECT_EQ(world.commitRemoval(999, construction::test::landingFrame(), kCornerPiece, kCornerOutline).status, CommitStatus::UnknownFoundation);

	const cw::FoundationId target = builtBox(world, 0, 0, 4000, 4000);
	const Ring			   bowtie{{0, 0}, {4000, 4000}, {4000, 0}, {0, 4000}};
	EXPECT_EQ(world.commitRemoval(target, construction::test::landingFrame(), kCornerPiece, bowtie).status, CommitStatus::NotSimple);

	ASSERT_TRUE(world.commitRemoval(target, construction::test::landingFrame(), kCornerPiece, kCornerOutline).ok());
	EXPECT_EQ(world.commitRemoval(target, construction::test::landingFrame(), kCornerPiece, kCornerOutline).status, CommitStatus::RemovalPending) << "one at a time";
	EXPECT_EQ(world.commitExtension(target, construction::test::landingFrame(), box(4000, 2000, 7000, 4000)).status, CommitStatus::RemovalPending)
		<< "the outline is frozen while the order is pending";

	const cw::FoundationId extended = builtBox(world, 0, 10000, 4000, 14000);
	ASSERT_TRUE(world.commitExtension(extended, construction::test::landingFrame(), box(4000, 10000, 7000, 14000)).ok());
	EXPECT_EQ(world.commitRemoval(extended, construction::test::landingFrame(), kCornerPiece, kCornerOutline).status, CommitStatus::ExtensionPending);
}

TEST(ConstructionWorldRemovalTests, RemovingTheTargetOrTheOrderLeavesNoRemoval) {
	ConstructionWorld	   world;
	const cw::FoundationId target = builtBox(world, 0, 0, 4000, 4000);
	const cw::RemovalId	   removal = world.commitRemoval(target, construction::test::landingFrame(), kCornerPiece, kCornerOutline).id;
	ASSERT_TRUE(world.removeRemoval(removal));
	EXPECT_FALSE(world.removeRemoval(removal));
	EXPECT_FLOAT_EQ(world.areaSquareMeters(target), 16.0F) << "the floor left whole";

	ASSERT_TRUE(world.commitRemoval(target, construction::test::landingFrame(), kCornerPiece, kCornerOutline).ok());
	ASSERT_TRUE(world.removeFoundation(target));
	EXPECT_TRUE(world.removals().empty()) << "the removal goes with its foundation";
}

// ============================================================================
// The board direction a foundation stores (walls-with-height 17.3)
// ============================================================================

namespace {

	// The bearing a foundation's boards run on: 90 east to west, 0 north to south.
	double bearingOf(const ConstructionWorld& world, cw::FoundationId id) {
		return cw::floorBearingDegrees(world.get(id)->floorDirection);
	}

} // namespace

TEST(ConstructionWorldFloorDirectionTests, FloorDirectionSetAtCommit) {
	ConstructionWorld  world;
	const CommitResult wide = world.commitFoundation(construction::test::landingFrame(), box(0, 0, 9000, 7000), "wood");
	const CommitResult tall = world.commitFoundation(construction::test::landingFrame(), box(20000, 0, 24000, 6000), "wood");
	ASSERT_TRUE(wide.ok() && tall.ok());
	EXPECT_DOUBLE_EQ(bearingOf(world, wide.id), 90.0);
	EXPECT_DOUBLE_EQ(bearingOf(world, tall.id), 0.0);
}

TEST(ConstructionWorldFloorDirectionTests, BlueprintReshapeRetakesIt) {
	ConstructionWorld  world;
	const CommitResult blueprint = world.commitFoundation(construction::test::landingFrame(), box(0, 0, 9000, 7000), "wood");
	ASSERT_TRUE(blueprint.ok());
	ASSERT_EQ(world.reshapeFoundation(blueprint.id, construction::test::landingFrame(), box(0, 0, 5000, 7000)), CommitStatus::Ok);
	EXPECT_DOUBLE_EQ(bearingOf(world, blueprint.id), 0.0);
}

TEST(ConstructionWorldFloorDirectionTests, BuiltCutKeepsIt) {
	// A cut that leaves the 7 m sides longest: the boards already laid keep running east to west.
	ConstructionWorld			  world;
	const cw::FoundationId		  target = builtBox(world, 0, 0, 9000, 7000);
	const cw::RemovalCommitResult removal = world.commitRemoval(target, construction::test::landingFrame(), box(5000, 0, 9000, 7000), box(0, 0, 5000, 7000));
	ASSERT_TRUE(removal.ok());
	ASSERT_EQ(world.completeRemoval(removal.id), CommitStatus::Ok);
	EXPECT_FLOAT_EQ(world.areaSquareMeters(target), 35.0F);
	EXPECT_DOUBLE_EQ(bearingOf(world, target), 90.0);
}

TEST(ConstructionWorldFloorDirectionTests, ExtensionTakesItsTargetsDirection) {
	// Alone, the 4 by 6 m extension would run north to south.
	ConstructionWorld	   world;
	const cw::FoundationId target = builtBox(world, 0, 0, 9000, 7000);
	const CommitResult	   extension = world.commitExtension(target, construction::test::landingFrame(), box(0, 7000, 4000, 13000));
	ASSERT_TRUE(extension.ok());
	EXPECT_EQ(world.get(extension.id)->floorDirection, world.get(target)->floorDirection);
	EXPECT_DOUBLE_EQ(bearingOf(world, extension.id), 90.0);
	// Its target gone, it is a blueprint of its own, and its boards run by its own outline.
	ASSERT_TRUE(world.removeFoundation(target));
	EXPECT_EQ(world.get(extension.id)->mergeTarget, cw::kInvalidFoundation);
	EXPECT_DOUBLE_EQ(bearingOf(world, extension.id), 0.0);
}

TEST(ConstructionWorldFloorDirectionTests, ExtensionReshapeKeepsItsDirection) {
	// reshapeFoundation called on the pending extension itself, with no validator before it.
	ConstructionWorld	   world;
	const cw::FoundationId target = builtBox(world, 0, 0, 9000, 7000);
	const CommitResult	   extension = world.commitExtension(target, construction::test::landingFrame(), box(0, 7000, 4000, 13000));
	ASSERT_TRUE(extension.ok());
	ASSERT_EQ(world.reshapeFoundation(extension.id, construction::test::landingFrame(), box(0, 7000, 4000, 14000)), CommitStatus::Ok);
	EXPECT_DOUBLE_EQ(bearingOf(world, extension.id), 90.0);
}

TEST(ConstructionWorldFloorDirectionTests, MergeKeepsIt) {
	// The merged outline's longest run is its 13 m west side, north to south.
	ConstructionWorld	   world;
	const cw::FoundationId target = builtBox(world, 0, 0, 9000, 7000);
	const CommitResult	   extension = world.commitExtension(target, construction::test::landingFrame(), box(0, 7000, 4000, 13000));
	ASSERT_TRUE(extension.ok());
	ASSERT_TRUE(world.setState(extension.id, FoundationState::Built));
	ASSERT_EQ(world.mergeTouching({}).floors.size(), 1U);
	EXPECT_FLOAT_EQ(world.areaSquareMeters(target), 87.0F);
	EXPECT_DOUBLE_EQ(bearingOf(world, target), 90.0);
}

// ============================================================================
// Floors with holes
// ============================================================================

namespace {

	// 9 m square round a 3 m courtyard, the hole wound clockwise.
	const Ring					  kCourtyardHole = boxCw(3000, 3000, 6000, 6000);
	const geometry::RegionPolygon kRoundACourtyard{box(0, 0, 9000, 9000), {kCourtyardHole}};

	cw::FoundationId roundACourtyard(ConstructionWorld& world) {
		const CommitResult floor = world.commitFoundation(construction::test::landingFrame(), box(0, 0, 9000, 9000), "Wood");
		EXPECT_TRUE(floor.ok());
		EXPECT_EQ(world.reshapeFoundation(floor.id, construction::test::landingFrame(), kRoundACourtyard), CommitStatus::Ok);
		return floor.id;
	}

} // namespace

TEST(ConstructionWorldHoleTests, TheCourtyardIsNotFloorAndItsEdgeIs) {
	ConstructionWorld	   world;
	const cw::FoundationId floor = roundACourtyard(world);
	EXPECT_EQ(world.get(floor)->region().copy(), kRoundACourtyard);
	EXPECT_EQ(world.get(floor)->holes, std::vector<world::PointRing>{points(kCourtyardHole)});
	EXPECT_FLOAT_EQ(world.areaSquareMeters(floor), 72.0F);
	EXPECT_EQ(world.lowestFoundationAt(at({4500, 4500})), kInvalidFoundation);
	EXPECT_EQ(world.foundationAt(at({4500, 4500})), kInvalidFoundation);
	EXPECT_FALSE(world.isOnFoundation(floor, at({4500, 4500})));
	EXPECT_TRUE(world.isOnFoundation(floor, at({3000, 4500})));
	EXPECT_EQ(world.lowestFoundationAt(at({1500, 4500})), floor);
}

TEST(ConstructionWorldHoleTests, AHoleIsRewoundAndMustLieInTheFloorClearOfTheRest) {
	ConstructionWorld	   world;
	const cw::FoundationId floor = roundACourtyard(world);
	const Ring			   outer = box(0, 0, 9000, 9000);
	const auto			   reshaped = [&](const std::vector<Ring>& holes) {
		return world.reshapeFoundation(floor, construction::test::landingFrame(), geometry::RegionPolygon{outer, holes});
	};
	EXPECT_EQ(reshaped({box(3000, 3000, 6000, 6000)}), CommitStatus::Ok);
	EXPECT_LT(geometry::signedAreaSquareMeters(world.get(floor)->holesMillimeters.front()), 0.0);
	const auto version = world.version();
	EXPECT_EQ(reshaped({boxCw(7000, 7000, 11000, 8000)}), CommitStatus::HoleMisplaced) << "across the outline";
	EXPECT_EQ(reshaped({boxCw(20000, 0, 21000, 1000)}), CommitStatus::HoleMisplaced) << "outside";
	EXPECT_EQ(reshaped({kCourtyardHole, boxCw(5000, 5000, 7000, 7000)}), CommitStatus::HoleMisplaced) << "over another";
	EXPECT_EQ(reshaped({kCourtyardHole, boxCw(4000, 4000, 5000, 5000)}), CommitStatus::HoleMisplaced) << "in another";
	EXPECT_EQ(reshaped({kCourtyardHole, boxCw(6000, 6000, 7000, 7000)}), CommitStatus::HoleMisplaced) << "meeting another at a corner";
	EXPECT_EQ(reshaped({Ring{{3000, 3000}, {6000, 6000}, {6000, 3000}, {3000, 6000}}}), CommitStatus::NotSimple);
	EXPECT_EQ(world.version(), version);
	EXPECT_EQ(world.get(floor)->holesMillimeters.size(), 1U);
	EXPECT_EQ(reshaped({kCourtyardHole, boxCw(7000, 7000, 8000, 8000)}), CommitStatus::Ok);
	EXPECT_FLOAT_EQ(world.areaSquareMeters(floor), 71.0F);
}

TEST(ConstructionWorldHoleTests, AFloorStandsInACourtyardAndNotOverItsEdge) {
	ConstructionWorld	   world;
	const cw::FoundationId floor = roundACourtyard(world);
	EXPECT_EQ(world.commitFoundation(construction::test::landingFrame(), box(2000, 4000, 5000, 5000), "Stone").status, CommitStatus::OverlapsExisting);
	EXPECT_EQ(world.commitFoundation(construction::test::landingFrame(), box(-1000, -1000, 10000, 10000), "Stone").status, CommitStatus::OverlapsExisting);
	const CommitResult inside = world.commitFoundation(construction::test::landingFrame(), box(3000, 3000, 6000, 6000), "Stone");
	ASSERT_TRUE(inside.ok());
	EXPECT_EQ(world.lowestFoundationAt(at({4500, 4500})), inside.id);
	EXPECT_EQ(world.lowestFoundationAt(at({1500, 4500})), floor);
}

TEST(ConstructionWorldHoleTests, AnExtensionMayCloseRoundOpenGround) {
	ConstructionWorld  world;
	const CommitResult horseshoe = world.commitFoundation(
		construction::test::landingFrame(), Ring{{0, 0}, {9000, 0}, {9000, 9000}, {6000, 9000}, {6000, 3000}, {3000, 3000}, {3000, 9000}, {0, 9000}}, "Wood"
	);
	ASSERT_TRUE(horseshoe.ok());
	world.setState(horseshoe.id, FoundationState::Built);
	const CommitResult across = world.commitExtension(horseshoe.id, construction::test::landingFrame(), box(3000, 6000, 6000, 9000));
	ASSERT_TRUE(across.ok()) << static_cast<int>(across.status);
	world.setState(across.id, FoundationState::Built);
	(void)world.mergeTouching({});
	ASSERT_EQ(world.foundations().size(), 1U);
	EXPECT_EQ(world.foundations().front().ringMillimeters.size(), 4U);
	ASSERT_EQ(world.foundations().front().holesMillimeters.size(), 1U);
	EXPECT_FLOAT_EQ(world.areaSquareMeters(horseshoe.id), 72.0F);
}

// Joined, the slot and the ground outside would meet at one corner, so there is no one outline to give the floor.
TEST(ConstructionWorldHoleTests, AFloorThatWouldMeetItselfAtACornerIsRefused) {
	const Ring		   horseshoe{{0, 0}, {9000, 0}, {9000, 9000}, {6000, 9000}, {6000, 3000}, {3000, 3000}, {3000, 9000}, {0, 9000}};
	const Ring		   lid = box(0, 9000, 6000, 12000);
	ConstructionWorld  world;
	const CommitResult floor = world.commitFoundation(construction::test::landingFrame(), horseshoe, "Wood");
	ASSERT_TRUE(floor.ok());
	EXPECT_EQ(world.commitFoundation(construction::test::landingFrame(), lid, "Wood").status, CommitStatus::NoOneOutline);
	world.setState(floor.id, FoundationState::Built);
	EXPECT_EQ(world.commitExtension(floor.id, construction::test::landingFrame(), lid).status, CommitStatus::BooleanPinchVertex);
	EXPECT_EQ(world.foundations().size(), 1U);
	EXPECT_TRUE(world.commitFoundation(construction::test::landingFrame(), lid, "Stone").ok()) << "of another material it never joins";
}

// A part taken off with a courtyard in it: the open ground is no part of the work, and what is left has no hole.
TEST(ConstructionWorldHoleTests, ARemovalTakesACourtyardWithIt) {
	ConstructionWorld	   world;
	const cw::FoundationId floor = roundACourtyard(world);
	world.setState(floor, FoundationState::Built);
	const geometry::RegionPolygon piece{box(2000, 0, 9000, 9000), {kCourtyardHole}};
	const cw::RemovalCommitResult removal = world.commitRemoval(floor, construction::test::landingFrame(), piece, box(0, 0, 2000, 9000));
	ASSERT_TRUE(removal.ok());
	EXPECT_FLOAT_EQ(world.removalAreaSquareMeters(removal.id), 54.0F);
	EXPECT_EQ(world.removalAt(at({4500, 4500})), cw::kInvalidRemoval);
	EXPECT_EQ(world.removalAt(at({7500, 4500})), removal.id);
	EXPECT_EQ(world.removalMeeting(points(box(4000, 4000, 5000, 5000))), cw::kInvalidRemoval);
	EXPECT_EQ(world.removalMeeting(points(box(5000, 4000, 7000, 5000))), removal.id);
	ASSERT_EQ(world.completeRemoval(removal.id), CommitStatus::Ok);
	EXPECT_TRUE(world.get(floor)->holesMillimeters.empty());
	EXPECT_TRUE(world.get(floor)->holes.empty());
	EXPECT_FLOAT_EQ(world.areaSquareMeters(floor), 18.0F);
}
