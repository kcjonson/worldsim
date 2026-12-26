#include "ItemClearance.h"
#include <construction/ConstructionPoints.test.h>

#include "ConstructionValidator.h"
#include "ConstructionWorld.h"
#include "CourtyardFloor.test.h"
#include "RoomDetection.h"
#include "SnapTestFixtures.h"

#include <assets/AssetDefinition.h>
#include <assets/AssetRegistry.h>
#include <assets/ConstructionRegistry.h>
#include <assets/PartsAsset.h>
#include <ecs/ColliderEntityIndex.h>
#include <ecs/EntityPosition.h>
#include <ecs/World.h>
#include <ecs/components/Appearance.h>
#include <ecs/components/Packaged.h>
#include <ecs/components/Transform.h>

#include <glm/geometric.hpp>

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <gtest/gtest.h>
#include <memory>
#include <numbers>
#include <optional>
#include <random>
#include <test-support/RepoRoot.h>
#include <utility>
#include <vector>

using namespace construction;
using assets::AssetDefinition;
using assets::AssetRegistry;
using snap_test::millimeters;

namespace {

	constexpr const char* kBench = "Test_ClearanceBench";
	constexpr const char* kBox = "Test_ClearanceBox";
	constexpr const char* kLetterL = "Test_ClearanceL";
	constexpr const char* kPeg = "Test_ClearancePeg";
	constexpr float		  kPi = std::numbers::pi_v<float>;

	geometry::Ring chainOf(std::initializer_list<glm::vec2> meters) {
		geometry::Ring chain;
		for (const glm::vec2 point : meters) {
			chain.push_back(geometry::quantize(cedar::Vec2{point.x, point.y}));
		}
		return chain;
	}

	std::vector<glm::vec2> rect(float minX, float minY, float maxX, float maxY) {
		return {{minX, minY}, {maxX, minY}, {maxX, maxY}, {minX, maxY}};
	}

	void registerParts(const char* defName, const std::vector<glm::vec2>& collider, const std::vector<glm::vec2>& clearance) {
		AssetDefinition def;
		def.defName = defName;
		def.assetType = assets::AssetType::Parts;
		assets::PartsAsset parts{.bodyTopMeters = 0.9F};
		if (!clearance.empty()) {
			parts.clearance.polygons.push_back({.outer = clearance});
		}
		def.parts = std::make_shared<const assets::PartsAsset>(std::move(parts));
		def.partsColliders.push_back({.type = assets::CollisionShapeType::Polygon, .pointsMeters = collider});
		AssetRegistry::Get().registerTestDefinition(def);
	}

	// Rotatable-placed-items 13 and 20: a bench 1.6 m by 0.5 m keeping 0.6 m clear in front of it (+y at turn 0), a box
	// 0.6 m square and an L 1 m across with arms 0.4 m wide, neither with clearance; Wood Standard walls (0.2 m thick)
	// from the shipped construction config.
	class ItemClearanceTest : public ::testing::Test {
	  protected:
		void SetUp() override {
			registerParts(kBench, rect(-0.8F, -0.25F, 0.8F, 0.25F), rect(-0.8F, 0.25F, 0.8F, 0.85F));
			registerParts(kBox, rect(-0.3F, -0.3F, 0.3F, 0.3F), {});
			registerParts(kPeg, rect(-0.075F, -0.075F, 0.075F, 0.075F), {});
			registerParts(kLetterL, {{-0.5F, -0.5F}, {0.5F, -0.5F}, {0.5F, -0.1F}, {-0.1F, -0.1F}, {-0.1F, 0.5F}, {-0.5F, 0.5F}}, {});
			assets::ConstructionRegistry::Get().clear();
			const std::filesystem::path folder = test_support::repoRoot() / "assets" / "config" / "construction";
			ASSERT_TRUE(assets::ConstructionRegistry::Get().load(folder.string()));
		}
		void TearDown() override {
			AssetRegistry::Get().clearDefinitions();
			assets::ConstructionRegistry::Get().clear();
		}

		void refresh() {
			static_cast<void>(obstacles.refresh(world, AssetRegistry::Get()));
			items.refresh(obstacles, world, AssetRegistry::Get());
		}

		// `turnRadians` is from the landing's south, and an item keeps its turn from the south where it stands: near a
		// pole that is another way.
		ecs::EntityID install(const char* defName, glm::vec2 at, float turnRadians = 0.0F) {
			const ecs::EntityID entity = world.createEntity();
			ecs::setPosition(world, entity, ecs::test::kLanding + at);
			constexpr float	   kArmMeters = 50.0F;
			const world::Frame own = world::Frame::at(ecs::test::kLanding + at);
			const glm::vec2	   arm = own.meters(landing.point(at + glm::vec2{kArmMeters, 0.0F}));
			world.addComponent<ecs::Rotation>(entity, ecs::Rotation{turnRadians + std::atan2(arm.y, arm.x)});
			world.addComponent<ecs::Appearance>(entity, ecs::Appearance{defName});
			refresh();
			return entity;
		}

		[[nodiscard]] ecs::ItemOutlines held(const char* defName, glm::vec2 at, float turnRadians = 0.0F) const {
			return ecs::placedOutlines(items.outlinesOf(defName, AssetRegistry::Get()), at, turnRadians);
		}

		// The body rules, then the clearance rule, against the items and the walls.
		[[nodiscard]] std::optional<PlacementRefusal> refusal(const char* defName, glm::vec2 at, float turnRadians = 0.0F) const {
			const std::vector<std::vector<glm::vec2>> wallRings = wallOutlines(walls, landing);
			const ecs::ItemOutlines					  outlines = held(defName, at, turnRadians);
			if (std::optional<PlacementRefusal> body = bodyRefusal(items, landing, wallRings, outlines, ecs::kInvalidEntity)) {
				return body;
			}
			return clearanceRefusal(items, landing, wallRings, outlines, ecs::kInvalidEntity);
		}

		void wall(glm::vec2 start, glm::vec2 end) {
			ASSERT_TRUE(walls.commitSegment(construction::test::landingFrame(), millimeters(start.x, start.y), millimeters(end.x, end.y), "Wood", "Standard", kInvalidFoundation, 0).ok());
		}

		// A built wall, and the segment that runs from `start`.
		SegmentId builtWall(glm::vec2 start, glm::vec2 end) {
			const SegmentCommitResult result =
				walls.commitSegment(construction::test::landingFrame(), millimeters(start.x, start.y), millimeters(end.x, end.y), "Wood", "Standard", kInvalidFoundation, 0);
			EXPECT_TRUE(result.ok());
			for (const SegmentId id : result.createdSegments) {
				walls.setSegmentState(id, FoundationState::Built);
			}
			return result.id;
		}

		// Four built walls, their centrelines the rectangle from `lower` to `upper`; the south wall's id.
		SegmentId builtRoom(glm::vec2 lower, glm::vec2 upper) {
			builtWall(lower, {upper.x, lower.y});
			builtWall({upper.x, lower.y}, upper);
			const SegmentId south = builtWall(upper, {lower.x, upper.y});
			builtWall({lower.x, upper.y}, lower);
			return south;
		}

		// The indoor height rule for an item `heightMeters` tall, against the rooms the built walls enclose and the shipped
		// wall height.
		[[nodiscard]] std::optional<PlacementRefusal> indoors(const ecs::ItemOutlines& outlines, float heightMeters) const {
			const std::vector<RoomFace> rooms = detectRooms(walls);
			return indoorHeightRefusal(outlines, landing, heightMeters, rooms, assets::ConstructionRegistry::Get().constraints().wallHeightMm);
		}

		// The frame the cases are written in: their metres are metres from the landing.
		const world::Frame landing = construction::test::landingFrame();
		ecs::World				 world;
		ecs::ColliderEntityIndex obstacles;
		ecs::PlacedItemIndex	 items;
		ConstructionWorld		 walls;
	};

} // namespace

// Shapes meeting along an edge don't meet; sharing ground past the tolerance they do. A box turned 45 degrees and set
// against another's edge by float arithmetic is flush, not overlapping.
TEST_F(ItemClearanceTest, FlushShapesDoNotMeetAndOverlappingOnesDo) {
	EXPECT_FALSE(ringsMeet(rect(0.0F, 0.0F, 1.0F, 1.0F), rect(1.0F, 0.0F, 2.0F, 1.0F)));
	EXPECT_FALSE(ringsMeet(rect(0.0F, 0.0F, 1.0F, 1.0F), rect(1.0F, 1.0F, 2.0F, 2.0F))) << "a corner";
	EXPECT_TRUE(ringsMeet(rect(0.0F, 0.0F, 1.0F, 1.0F), rect(0.99F, 0.0F, 2.0F, 1.0F)));
	EXPECT_TRUE(ringsMeet(rect(0.0F, 0.0F, 1.0F, 1.0F), rect(0.2F, 0.2F, 0.8F, 0.8F))) << "inside";

	const glm::vec2 corner{31.234F, 27.71F};
	const float		turn = kPi / 4.0F;
	const glm::vec2 along{std::cos(turn), std::sin(turn)};
	const glm::vec2 across{-along.y, along.x};
	const auto		turnedSquare = [&](glm::vec2 origin) {
		 return std::vector<glm::vec2>{origin, origin + along * 0.6F, origin + along * 0.6F + across * 0.6F, origin + across * 0.6F};
	};
	EXPECT_FALSE(ringsMeet(turnedSquare(corner), turnedSquare(corner + along * 0.6F))) << "turned, flush";
	EXPECT_TRUE(ringsMeet(turnedSquare(corner), turnedSquare(corner + along * 0.55F))) << "turned, 5 cm in";
}

// Two points that round to one micrometre are one point, so the ring still tests as it should; a ring that rounds to
// fewer than three points meets anything its box meets, never nothing.
TEST_F(ItemClearanceTest, ARingDegenerateInMicrometresFailsClosed) {
	std::vector<glm::vec2> doubled = rect(0.0F, 0.0F, 1.0F, 1.0F);
	doubled.insert(doubled.begin() + 1, glm::vec2{0.0000003F, 0.0F});
	EXPECT_FALSE(ringsMeet(doubled, rect(1.0F, 0.0F, 2.0F, 1.0F))) << "a repeat point dropped, still flush";
	EXPECT_TRUE(ringsMeet(doubled, rect(0.5F, 0.0F, 2.0F, 1.0F)));

	const std::vector<glm::vec2> sliver{{0.5F, 0.5F}, {0.5000004F, 0.5F}, {0.5000002F, 0.5000003F}};
	EXPECT_TRUE(ringsMeet(sliver, rect(0.0F, 0.0F, 1.0F, 1.0F)));
	EXPECT_TRUE(ringsMeet(rect(0.0F, 0.0F, 1.0F, 1.0F), sliver));
	EXPECT_FALSE(ringsMeet(sliver, rect(3.0F, 3.0F, 4.0F, 4.0F))) << "nowhere near";
}

// A concave collider is taken in like any other: an L flush against a box, along its outer edge and inside its notch,
// is accepted, and one 3 mm into it refused.
TEST_F(ItemClearanceTest, AConcaveColliderSitsFlush) {
	install(kBox, {10.0F, 10.0F});
	EXPECT_EQ(refusal(kLetterL, {10.8F, 10.0F}), std::nullopt) << "the L's left edge on the box's right";
	EXPECT_EQ(refusal(kLetterL, {10.797F, 10.0F}), PlacementRefusal::OverlapsItem) << "3 mm in";
	// The box in the notch: the notch's walls at local x = -0.1 and y = -0.1, the box's 0.3 m from its centre.
	EXPECT_EQ(refusal(kLetterL, {9.8F, 9.8F}), std::nullopt) << "the box in the notch, both its walls flush";
	EXPECT_EQ(refusal(kLetterL, {9.803F, 9.8F}), PlacementRefusal::OverlapsItem);
}

// A body may not enter another item's clearance, whichever was placed first; a box may sit flush against a box.
TEST_F(ItemClearanceTest, ABodyIntoAClearanceIsRefusedBothWays) {
	install(kBench, {10.0F, 10.0F});
	EXPECT_EQ(refusal(kBox, {10.0F, 10.7F}), PlacementRefusal::TooClose) << "the box in front of the bench";
	EXPECT_EQ(refusal(kBox, {10.0F, 11.15F}), std::nullopt) << "past the clearance, flush with its edge";
	EXPECT_EQ(refusal(kBox, {10.0F, 9.45F}), std::nullopt) << "flush against the bench's back, which keeps nothing clear";
	EXPECT_EQ(refusal(kBox, {10.0F, 9.6F}), PlacementRefusal::OverlapsItem);

	install(kBox, {20.0F, 20.7F});
	EXPECT_EQ(refusal(kBench, {20.0F, 20.0F}), PlacementRefusal::TooClose) << "the bench placed with the box in its clearance";
	EXPECT_EQ(refusal(kBench, {20.0F, 20.0F}, kPi), std::nullopt) << "turned round, its clearance is behind it";

	install(kBox, {14.0F, 10.0F});
	EXPECT_EQ(refusal(kBox, {14.6F, 10.0F}), std::nullopt) << "box against box";
}

// Two benches facing each other 1.0 m apart share the aisle their clearances overlap in.
TEST_F(ItemClearanceTest, ClearancesMayOverlap) {
	install(kBench, {10.0F, 10.0F});
	EXPECT_EQ(refusal(kBench, {10.0F, 11.5F}, kPi), std::nullopt);
	EXPECT_EQ(refusal(kBench, {10.0F, 10.9F}, kPi), PlacementRefusal::TooClose) << "0.4 m apart, each body in the other's clearance";
}

// A crate's install target is taken like an installed item; a crate with none stands nowhere; the item being moved
// is not tested against its own target.
TEST_F(ItemClearanceTest, APendingTargetRefusesLikeAnInstalledItem) {
	const ecs::EntityID crate = world.createEntity();
	ecs::setPosition(world, crate, ecs::test::kLanding + glm::vec2{2.0F, 2.0F});
	world.addComponent<ecs::Appearance>(crate, ecs::Appearance{kBox});
	world.addComponent<ecs::Packaged>(crate, ecs::Packaged{});
	refresh();
	EXPECT_EQ(refusal(kBox, {2.0F, 2.0F}), std::nullopt);

	world.getComponent<ecs::Packaged>(crate)->targetPosition = ecs::test::kLanding + glm::vec2{30.0F, 30.0F};
	refresh();
	EXPECT_EQ(refusal(kBox, {30.2F, 30.0F}), PlacementRefusal::OverlapsItem);
	EXPECT_EQ(bodyRefusal(items, landing, {}, held(kBox, {30.2F, 30.0F}), crate), std::nullopt) << "its own target";
}

// A body across a wall is "A wall is in the way"; a clearance into a wall is "Too close". A wall's band, not its
// centreline, is tested, both ways; an item backed onto the face is allowed.
TEST_F(ItemClearanceTest, AWallIsTestedByItsBandBothWays) {
	install(kBench, {10.0F, 10.0F});
	// The clearance's front edge is at y = 10.85; a centreline 0.05 m past it puts the band 0.05 m into it.
	const auto drawn = [&](glm::vec2 start, glm::vec2 end) { return wallMeetsItems(items, landing, drawnWallOutline(walls, landing, chainOf({start, end}), 100)); };
	EXPECT_TRUE(drawn({5.0F, 10.9F}, {15.0F, 10.9F}));
	EXPECT_FALSE(drawn({5.0F, 10.95F}, {15.0F, 10.95F})) << "its face on the clearance's edge";
	EXPECT_TRUE(drawn({10.0F, 5.0F}, {10.0F, 15.0F})) << "through the body";

	wall({0.0F, 20.9F}, {20.0F, 20.9F});
	EXPECT_EQ(refusal(kBench, {10.0F, 20.0F}), PlacementRefusal::TooClose) << "the bench placed after the wall, its clearance in the band";
	EXPECT_EQ(refusal(kBench, {10.0F, 21.25F}), std::nullopt) << "backed onto the wall's face, its clearance away from it";
	EXPECT_EQ(refusal(kBox, {10.0F, 20.9F}), PlacementRefusal::WallInTheWay) << "a body across the wall";
}

// A box backed onto a wall's face, and a wall drawn along the edge of a bench's clearance, are taken however the wall is
// turned: its corners are rounded where it stands and again in the item's own frame. 5 mm nearer is refused.
TEST_F(ItemClearanceTest, AWallFlushWithAnItemIsTakenAtAnyTurn) {
	std::mt19937 seeded(1665);
	const auto	 between = [&seeded](double low, double high) {
		  return low + (high - low) * static_cast<double>(seeded()) / static_cast<double>(std::mt19937::max());
	};
	int refused = 0;
	int taken = 0;
	for (int spot = 0; spot < 200; ++spot) {
		const double	 turn = between(0.0, 2.0 * std::numbers::pi);
		const glm::dvec2 middle{between(-300.0, 300.0), between(-300.0, 300.0)};
		const glm::dvec2 along{std::cos(turn), std::sin(turn)};
		const glm::dvec2 across{-along.y, along.x};
		const auto		 onGrid = [](glm::dvec2 meters) { return geometry::Vec2i64{std::llround(meters.x * 1000.0), std::llround(meters.y * 1000.0)}; };

		walls = ConstructionWorld{};
		ASSERT_TRUE(walls
						.commitSegment(
							landing, onGrid(middle - along * 2.0), onGrid(middle + along * 2.0), "Wood", "Standard", kInvalidFoundation, 0
						)
						.ok());
		for (const double nearer : {0.0, 0.005}) {
			// The placement tool judges in the frame at the item.
			const world::WorldPoint place = landing.point(middle + across * (0.1 + 0.3 - nearer));
			const world::Frame		frame = world::Frame::at(place);
			const glm::vec2			arm = frame.meters(landing.point(middle + across * 0.4 + along * 50.0));
			const auto outlines =
				ecs::placedOutlines(items.outlinesOf(kBox, AssetRegistry::Get()), frame.meters(place), std::atan2(arm.y, arm.x));
			const bool free = !bodyRefusal(items, frame, wallOutlines(walls, frame), outlines, ecs::kInvalidEntity).has_value();
			(nearer == 0.0 ? refused : taken) += free == (nearer == 0.0) ? 0 : 1;
		}

		const ecs::EntityID bench = install(kBench, glm::vec2(middle), static_cast<float>(turn));
		walls = ConstructionWorld{};
		for (const double nearer : {0.0, 0.005}) {
			const glm::dvec2	 face = middle + across * (0.85 + 0.1 - nearer);
			const geometry::Ring line{onGrid(face - along * 2.0), onGrid(face + along * 2.0)};
			const bool			 free = !wallMeetsItems(items, landing, drawnWallOutline(walls, landing, line, 100));
			(nearer == 0.0 ? refused : taken) += free == (nearer == 0.0) ? 0 : 1;
		}
		world.destroyEntity(bench);
	}
	EXPECT_EQ(refused, 0);
	EXPECT_EQ(taken, 0);
}

// Two foundations meeting along x = 4 m, three Standard walls on each, the top walls ending 0.204 m apart across the
// seam: the gap between them is wall (SeamClosure.h's fill), so a peg 0.15 m square in it, clear of both bands, meets
// the wall. With the east top wall gone nothing closes there and the peg stands.
TEST_F(ItemClearanceTest, AnItemInTheGapAWallEndClosesAcrossASeamMeetsTheWall) {
	for (const std::int64_t left : {std::int64_t{0}, std::int64_t{4000}}) {
		const CommitResult foundation =
			walls.commitFoundation(construction::test::landingFrame(), geometry::Ring{{left, 0}, {left + 4000, 0}, {left + 4000, 4000}, {left, 4000}}, "Wood");
		ASSERT_TRUE(foundation.ok());
		walls.setState(foundation.id, FoundationState::Built);
		const std::int64_t inner = left == 0 ? 3898 : 4102;
		const std::int64_t outer = left == 0 ? 102 : 7898;
		for (const auto& [from, to] :
			 {std::pair{geometry::Vec2i64{inner, 102}, geometry::Vec2i64{outer, 102}},
			  std::pair{geometry::Vec2i64{outer, 102}, geometry::Vec2i64{outer, 3898}},
			  std::pair{geometry::Vec2i64{outer, 3898}, geometry::Vec2i64{inner, 3898}}}) {
			ASSERT_TRUE(walls.commitSegment(construction::test::landingFrame(), from, to, "Wood", "Standard", foundation.id, walls.version()).ok());
		}
	}
	const glm::vec2 inTheGap{4.0F, 3.898F};
	EXPECT_EQ(refusal(kPeg, inTheGap), PlacementRefusal::WallInTheWay);
	walls.removeSegment(walls.segmentsOfVertex(walls.vertexAt(construction::test::at({4102, 3898}))).front());
	EXPECT_EQ(refusal(kPeg, inTheGap), std::nullopt);
}

// At an L joint the junction fills the outer corner square: an item there meets the wall whichever came first, the
// wall drawn to the joint resolved with the junction it will have.
TEST_F(ItemClearanceTest, AWallsOuterCornerIsWall) {
	wall({0.0F, 0.0F}, {10.0F, 0.0F});
	// The outer corner square runs from (10, -0.1) to (10.1, 0); a box with its corner 5 cm into it.
	const glm::vec2 inCorner{10.35F - 0.05F, -0.35F + 0.05F};
	const ecs::EntityID cornerBox = install(kBox, inCorner);
	EXPECT_TRUE(wallMeetsItems(items, landing, drawnWallOutline(walls, landing, chainOf({{10.0F, 0.0F}, {10.0F, 10.0F}}), 100))) << "the wall drawn after the box";
	EXPECT_FALSE(wallMeetsItems(items, landing, drawnWallOutline(walls, landing, chainOf({{10.0F, 1.0F}, {10.0F, 10.0F}}), 100))) << "a wall clear of the joint";

	world.destroyEntity(cornerBox);
	refresh();
	wall({10.0F, 0.0F}, {10.0F, 10.0F});
	EXPECT_EQ(refusal(kBox, inCorner), PlacementRefusal::WallInTheWay) << "the box placed after the wall";
	EXPECT_EQ(refusal(kBox, {10.4F, -0.4F}), std::nullopt) << "clear of the corner";
}

// At a 30 degree joint the miter reaches far past the joint (about 3.9 half thicknesses): an item in its tip meets the
// wall whichever came first, and one past the tip meets nothing.
TEST_F(ItemClearanceTest, AnAcuteJointsMiterIsWallBothWays) {
	wall({0.0F, 0.0F}, {10.0F, 0.0F});
	const glm::vec2 back{10.0F - 8.660254F, 5.0F};
	// The miter's tip lies near (10.37, -0.1); a box whose left edge reaches 10.25 there, and one whose reaches 10.55.
	const glm::vec2 inTip{10.55F, -0.1F};
	const glm::vec2 pastTip{10.85F, -0.1F};
	install(kBox, inTip);
	EXPECT_TRUE(wallMeetsItems(items, landing, drawnWallOutline(walls, landing, chainOf({{10.0F, 0.0F}, back}), 100))) << "drawn after the box";

	const ecs::PlacedItemIndex noItems;
	wall({10.0F, 0.0F}, back);
	EXPECT_EQ(bodyRefusal(noItems, landing, wallOutlines(walls, landing), held(kBox, inTip), ecs::kInvalidEntity), PlacementRefusal::WallInTheWay)
		<< "the box placed after the wall";
	EXPECT_EQ(bodyRefusal(noItems, landing, wallOutlines(walls, landing), held(kBox, pastTip), ecs::kInvalidEntity), std::nullopt) << "past the tip";
}

// The flush tolerance is the same in either order: a box turned 45 degrees with its corner 2.5 mm into a square box's
// edge meets it placed first or second, and with its corner 2.3 mm in (under the 2.41 mm a right corner reaches) meets
// it neither way.
TEST_F(ItemClearanceTest, TheToleranceIsTheSameInEitherOrder) {
	const auto turnedBoxDown = [](float into) {
		const float		half = 0.3F * std::numbers::sqrt2_v<float>;
		const glm::vec2 apex{0.5F, 1.0F - into};
		return std::vector<glm::vec2>{apex, apex + glm::vec2{half, half}, apex + glm::vec2{0.0F, 2.0F * half}, apex + glm::vec2{-half, half}};
	};
	const std::vector<glm::vec2> square = rect(0.0F, 0.0F, 1.0F, 1.0F);
	EXPECT_TRUE(ringsMeet(turnedBoxDown(0.0025F), square));
	EXPECT_TRUE(ringsMeet(square, turnedBoxDown(0.0025F)));
	EXPECT_FALSE(ringsMeet(turnedBoxDown(0.0023F), square));
	EXPECT_FALSE(ringsMeet(square, turnedBoxDown(0.0023F)));
}

// What stands in a courtyard isn't on the floor cut away round it.
TEST_F(ItemClearanceTest, ACutTakingInACourtyardMindsOnlyTheItemsOnTheFloor) {
	const world::Frame& frame = construction::test::landingFrame();
	const FoundationId	floor = construction::test::placeFloor(walls, frame, construction::test::courtyardFloor(), FoundationState::Built);
	const ConstructionValidator validator(assets::ConstructionRegistry::Get().constraints(), walls, frame, &items);
	const geometry::Ring		round{{3000, 0}, {3000, 11000}, {9000, 11000}, {9000, 0}};
	const ecs::EntityID			box = install(kBox, {6.0F, 7.0F});
	EXPECT_TRUE(validator.validateModify(floor, round, true, nullptr).ok());
	ecs::setPosition(world, box, ecs::test::kLanding + glm::vec2{6.0F, 10.0F});
	refresh();
	EXPECT_EQ(validator.validateModify(floor, round, true, nullptr).validation.code, ValidationCode::ItemInstalledThere) << "half on it";
}

// A cut on a built foundation is refused while an installed item or a pending install target meets the part it removes
// (until uninstalling exists), and accepted once the item stands clear of it. While a removal is pending, an item whose
// body would stand on the part reads "Being removed".
TEST_F(ItemClearanceTest, AnItemOnTheCutRefusesItAndThePartBeingRemovedRefusesAnItem) {
	const CommitResult floor =
		walls.commitFoundation(construction::test::landingFrame(), construction::test::millimetersAt(std::vector<::cedar::Vec2>{{0.0F, 0.0F}, {10.0F, 0.0F}, {10.0F, 10.0F}, {0.0F, 10.0F}}), "Wood");
	ASSERT_TRUE(floor.ok());
	ASSERT_TRUE(walls.setState(floor.id, FoundationState::Built));
	const geometry::Ring		cornerCut{millimeters(7.0F, 0.0F), millimeters(7.0F, 4.0F), millimeters(10.0F, 4.0F)};
	const ConstructionValidator validator(assets::ConstructionRegistry::Get().constraints(), walls, construction::test::landingFrame(), &items);

	const ecs::EntityID box = install(kBox, {8.5F, 2.0F});
	EXPECT_EQ(validator.validateModify(floor.id, cornerCut, true, nullptr).validation.code, ValidationCode::ItemInstalledThere);
	EXPECT_EQ(validationReason(ValidationCode::ItemInstalledThere), "an item is installed there");
	EXPECT_TRUE(
		ConstructionValidator(assets::ConstructionRegistry::Get().constraints(), walls, construction::test::landingFrame())
			.validateModify(floor.id, cornerCut, true, nullptr)
			.ok()
	) << "with no item index nothing refuses it";

	ecs::setPosition(world, box, ecs::test::kLanding + glm::vec2{3.0F, 3.0F});
	refresh();
	const FoundationModifyResult cut = validator.validateModify(floor.id, cornerCut, true, nullptr);
	ASSERT_TRUE(cut.ok()) << validationReason(cut.validation.code);

	const ecs::EntityID crate = world.createEntity();
	ecs::setPosition(world, crate, ecs::test::kLanding + glm::vec2{1.0F, 1.0F});
	world.addComponent<ecs::Appearance>(crate, ecs::Appearance{kBox});
	world.addComponent<ecs::Packaged>(crate, ecs::Packaged{ecs::test::kLanding + glm::vec2{9.0F, 3.0F}});
	refresh();
	EXPECT_EQ(validator.validateModify(floor.id, cornerCut, true, nullptr).validation.code, ValidationCode::ItemInstalledThere)
		<< "a pending install target too";

	ASSERT_TRUE(walls.commitRemoval(floor.id, construction::test::landingFrame(), cut.piece, cut.outline).ok());
	EXPECT_TRUE(bodyMeetsRemoval(walls, landing, held(kBox, {8.5F, 2.0F})));
	EXPECT_TRUE(bodyMeetsRemoval(walls, landing, held(kBox, {7.0F, 2.0F}))) << "half on it";
	EXPECT_FALSE(bodyMeetsRemoval(walls, landing, held(kBox, {6.7F, 2.0F}))) << "flush against the cut line";
	EXPECT_EQ(placementRefusalLabel(PlacementRefusal::BeingRemoved), "Being removed");
}

// The part taken off may have the courtyard in it: what stands there, flush with its edge included, is not on the part.
TEST_F(ItemClearanceTest, AnItemInACourtyardIsNotOnThePartBeingRemovedRoundIt) {
	const FoundationId		  floor = construction::test::floorRoundACourtyard(walls, landing);
	const RemovalCommitResult removal = walls.commitRemoval(
		floor,
		landing,
		geometry::RegionPolygon{construction::test::boxRing({2000, 0}, {12000, 12000}), {construction::test::kCourtyardOpen}},
		construction::test::boxRing({0, 0}, {2000, 12000})
	);
	ASSERT_TRUE(removal.ok());
	EXPECT_TRUE(bodyMeetsRemoval(walls, landing, held(kBox, {3.0F, 6.0F})));
	EXPECT_TRUE(bodyMeetsRemoval(walls, landing, held(kBox, {4.0F, 6.0F}))) << "half in the courtyard";
	EXPECT_TRUE(bodyMeetsRemoval(walls, landing, held(kBox, {4.2F, 6.0F}))) << "0.1 m over its edge";
	EXPECT_FALSE(bodyMeetsRemoval(walls, landing, held(kBox, {4.3F, 6.0F}))) << "flush with its edge";
	EXPECT_FALSE(bodyMeetsRemoval(walls, landing, held(kBox, {4.3F, 7.7F}))) << "in its corner";
	EXPECT_FALSE(bodyMeetsRemoval(walls, landing, held(kBox, {6.0F, 6.0F})));
}

// The indoor height rule (walls-with-height 12): an item over the wall height is refused where it would stand in a room,
// anywhere in it, by its body or by a flat footprint, and whatever walls stand inside the room: a stub standing free (a
// hole of no area), one running in from a corner (a spur on the room's ring), or a room of its own (a hole the inner room
// fills).
TEST_F(ItemClearanceTest, TallItemRefusedIndoors) {
	builtRoom({0.0F, 0.0F}, {8.0F, 6.0F});
	EXPECT_EQ(indoors(held(kBox, {4.0F, 3.0F}), 3.0F), PlacementRefusal::TooTallIndoors);
	EXPECT_EQ(indoors(held(kBox, {0.4F, 0.4F}), 3.0F), PlacementRefusal::TooTallIndoors) << "flush in a corner, against two inner faces";
	EXPECT_EQ(bodyRefusal(items, landing, wallOutlines(walls, landing), held(kBox, {0.4F, 0.4F}), ecs::kInvalidEntity), std::nullopt)
		<< "which no wall refuses";
	ecs::ItemOutlines mat;
	mat.flat.push_back(rect(3.0F, 2.0F, 4.0F, 3.0F));
	EXPECT_EQ(indoors(mat, 3.0F), PlacementRefusal::TooTallIndoors) << "a flat footprint is ground the item covers";
	EXPECT_EQ(placementRefusalLabel(PlacementRefusal::TooTallIndoors), "Too tall for indoors");

	builtWall({1.0F, 3.0F}, {2.5F, 3.0F});
	builtWall({0.0F, 6.0F}, {2.0F, 4.5F});
	builtRoom({5.0F, 2.0F}, {7.0F, 4.0F});
	ASSERT_EQ(detectRooms(walls).size(), 2U);
	EXPECT_EQ(indoors(held(kBox, {6.0F, 3.0F}), 3.0F), PlacementRefusal::TooTallIndoors) << "in the inner room";
	EXPECT_EQ(indoors(held(kBox, {3.5F, 5.0F}), 3.0F), PlacementRefusal::TooTallIndoors)
		<< "in the outer room, round its holes and the wall that runs into it from a corner";
}

// The rule is over the wall height, not at it, and both heights are whole millimetres: an item exactly as tall as the
// shipped 2.5 m wall stands indoors, and one a millimetre taller does not. The item's height rounds to the nearest
// millimetre as the wall's does, so 2.5004 m is the wall's height and 2.5006 m is over it.
TEST_F(ItemClearanceTest, ItemAsTallAsTheWallStandsIndoors) {
	ASSERT_EQ(assets::ConstructionRegistry::Get().constraints().wallHeightMm, 2500);
	builtRoom({0.0F, 0.0F}, {8.0F, 6.0F});
	EXPECT_EQ(indoors(held(kBox, {4.0F, 3.0F}), 2.5F), std::nullopt);
	EXPECT_EQ(indoors(held(kBox, {4.0F, 3.0F}), 2.501F), PlacementRefusal::TooTallIndoors);
	EXPECT_EQ(indoors(held(kBox, {4.0F, 3.0F}), 2.0F), std::nullopt);
	EXPECT_EQ(indoors(held(kBox, {4.0F, 3.0F}), 2.5004F), std::nullopt) << "under half a millimetre over rounds to the wall's height";
	EXPECT_EQ(indoors(held(kBox, {4.0F, 3.0F}), 2.5006F), PlacementRefusal::TooTallIndoors);
	EXPECT_FALSE(isOverWallHeight(2.5004F, 2500));
	EXPECT_TRUE(isOverWallHeight(2.5006F, 2500));
}

// Outdoors is everywhere no built walls enclose: open ground, the ground against a room's outer face, the inside of
// walls still planned, and the inside of built walls that leave a side open.
TEST_F(ItemClearanceTest, TallItemStandsOutdoors) {
	EXPECT_EQ(indoors(held(kBox, {4.0F, 3.0F}), 3.0F), std::nullopt) << "no walls at all";
	builtRoom({0.0F, 0.0F}, {8.0F, 6.0F});
	EXPECT_EQ(indoors(held(kBox, {12.0F, 3.0F}), 3.0F), std::nullopt);
	// The east wall's centreline is x = 8 and its outer face x = 8.1; the box's edge is 0.3 m from its centre.
	EXPECT_EQ(indoors(held(kBox, {8.4F, 3.0F}), 3.0F), std::nullopt) << "flush against the room's outer face";

	wall({20.0F, 0.0F}, {24.0F, 0.0F});
	wall({24.0F, 0.0F}, {24.0F, 4.0F});
	wall({24.0F, 4.0F}, {20.0F, 4.0F});
	wall({20.0F, 4.0F}, {20.0F, 0.0F});
	EXPECT_EQ(indoors(held(kBox, {22.0F, 2.0F}), 3.0F), std::nullopt) << "planned walls enclose nothing";

	builtWall({30.0F, 0.0F}, {34.0F, 0.0F});
	builtWall({34.0F, 0.0F}, {34.0F, 4.0F});
	builtWall({34.0F, 4.0F}, {30.0F, 4.0F});
	EXPECT_EQ(indoors(held(kBox, {32.0F, 2.0F}), 3.0F), std::nullopt) << "three built walls with the fourth side open";
}

// A door or a window in a wall leaves the room a room, built or still planned.
TEST_F(ItemClearanceTest, RoomWithADoorIsIndoors) {
	const SegmentId south = builtRoom({0.0F, 0.0F}, {8.0F, 6.0F});
	const OpeningId door = walls.addOpening(south, 0.5F, "Door", "Wood", "Regular");
	ASSERT_NE(door, kInvalidOpening);
	ASSERT_TRUE(walls.setOpeningState(door, FoundationState::Built));
	ASSERT_NE(walls.addOpening(south, 0.2F, "Window", "Wood", "Regular"), kInvalidOpening);
	EXPECT_EQ(indoors(held(kBox, {4.0F, 3.0F}), 3.0F), PlacementRefusal::TooTallIndoors);
	EXPECT_EQ(indoors(held(kBox, {4.0F, 5.5F}), 3.0F), PlacementRefusal::TooTallIndoors) << "just inside the door";
}

// A doorway is wall to an item: a wall's band runs whole across its openings, so the wall rule refuses an item standing
// in one whatever its height, before the indoor rule is asked. Read alone, the room's face follows the wall's centreline
// through the door, so the inner half of the doorway is the room and the outer half is not.
TEST_F(ItemClearanceTest, AnItemInADoorwayMeetsTheWall) {
	constexpr const char* kSlat = "Test_ClearanceSlat";
	registerParts(kSlat, rect(-0.3F, -0.03F, 0.3F, 0.03F), {});
	const SegmentId south = builtRoom({0.0F, 0.0F}, {8.0F, 6.0F});
	const OpeningId door = walls.addOpening(south, 0.5F, "Door", "Wood", "Regular");
	ASSERT_NE(door, kInvalidOpening);
	ASSERT_TRUE(walls.setOpeningState(door, FoundationState::Built));
	// The door is at (4, 6) on the centreline y = 6, the wall's faces at 5.9 and 6.1; the slat is 0.6 m by 0.06 m.
	for (const float y : {5.95F, 6.0F, 6.05F}) {
		EXPECT_EQ(refusal(kSlat, {4.0F, y}), PlacementRefusal::WallInTheWay) << y;
	}
	EXPECT_EQ(indoors(held(kSlat, {4.0F, 5.95F}), 3.0F), PlacementRefusal::TooTallIndoors) << "inside the centreline";
	EXPECT_EQ(indoors(held(kSlat, {4.0F, 6.0F}), 3.0F), PlacementRefusal::TooTallIndoors) << "across it";
	EXPECT_EQ(indoors(held(kSlat, {4.0F, 6.05F}), 3.0F), std::nullopt) << "outside it";
}

// The rule reads the footprint at the item's turn. A box turned 45 degrees in a room is indoors; a bench lying along a
// room's outer face stands outdoors, and turned a quarter its end reaches through the wall into the room, where it is too
// tall (the wall rule names the wall first).
TEST_F(ItemClearanceTest, TurnedTallItemReachingIntoARoomIsRefused) {
	builtRoom({0.0F, 0.0F}, {8.0F, 6.0F});
	EXPECT_EQ(indoors(held(kBox, {4.0F, 3.0F}, kPi / 4.0F), 3.0F), PlacementRefusal::TooTallIndoors);
	// The bench's body runs from y = -0.85 to -0.35 as it lies, clear of the wall's outer face at -0.1, and from -1.4 to
	// 0.2 turned a quarter.
	const glm::vec2 beside{4.0F, -0.6F};
	EXPECT_EQ(indoors(held(kBench, beside), 3.0F), std::nullopt);
	EXPECT_EQ(indoors(held(kBench, beside, kPi / 2.0F), 3.0F), PlacementRefusal::TooTallIndoors);
	EXPECT_EQ(refusal(kBench, beside, kPi / 2.0F), PlacementRefusal::WallInTheWay);
}

// A corner added on a side changes no shape, and takes a convex ring through the exact test: near, apart, and across each
// other, two rectangles meet the same both ways.
TEST(RingsMeetTest, TheSameAnswerForAConvexRingWithACornerOnASide) {
	std::mt19937						  random(7);
	std::uniform_real_distribution<float> unit(0.0F, 1.0F);
	const auto							  rectangle = [&](glm::vec2 center) {
		   const float	   turn = unit(random) < 0.5F ? 0.0F : unit(random) * std::numbers::pi_v<float>;
		   const glm::vec2 along = glm::vec2{std::cos(turn), std::sin(turn)} * (0.01F + unit(random));
		   const glm::vec2 across = glm::vec2{-std::sin(turn), std::cos(turn)} * (0.01F + 0.5F * unit(random));
		   return std::vector<glm::vec2>{center - along - across, center + along - across, center + along + across, center - along + across};
	};
	int meeting = 0;
	for (int i = 0; i < 400; ++i) {
		const std::vector<glm::vec2> first = rectangle({30.0F, 20.0F});
		std::vector<glm::vec2>		 second = rectangle({30.0F + 2.0F * unit(random), 20.0F + unit(random)});
		const bool					 meet = ringsMeet(first, second);
		meeting += meet ? 1 : 0;
		second.insert(second.begin() + 1, (second[0] + second[1]) * 0.5F);
		EXPECT_EQ(ringsMeet(first, second), meet) << "pair " << i;
	}
	EXPECT_GT(meeting, 80);
	EXPECT_LT(meeting, 320);
}

// Shapes meet when they share ground deeper than 2 mm (kFlushToleranceMm), near it as well as far from it, whichever is
// first and whichever way either is wound.
TEST(RingsMeetTest, MeetsPastTwoMillimeters) {
	using Ring = std::vector<glm::vec2>;
	const auto box = [](float x, float y) { return Ring{{x, y}, {x + 1.0F, y}, {x + 1.0F, y + 1.0F}, {x, y + 1.0F}}; };
	const Ring triangle{{0.0F, 1.0F}, {1.0F, 1.0F}, {0.5F, 2.0F}};
	const Ring octagon{{0.25F, 1.0F}, {0.75F, 1.0F}, {1.0F, 1.25F}, {1.0F, 1.75F}, {0.75F, 2.0F}, {0.25F, 2.0F}, {0.0F, 1.75F}, {0.0F, 1.25F}};
	// `second` flush against the unit box at the origin, and the way it moves off.
	struct Pair {
		const char* name;
		Ring		second;
		glm::vec2	away;
		glm::vec2	offset{0.0F, 0.0F};
		float		turn = 0.0F;
	};
	const std::vector<Pair> pairs{
		{"an edge", box(1.0F, 0.0F), {1.0F, 0.0F}},
		{"a corner", box(1.0F, 1.0F), {1.0F, 1.0F}},
		{"a triangle", triangle, {0.0F, 1.0F}},
		{"an octagon", octagon, {0.0F, 1.0F}},
		{"an edge, turned", box(1.0F, 0.0F), {1.0F, 0.0F}, {}, 0.5F},
		{"a corner, turned", box(1.0F, 1.0F), {1.0F, 1.0F}, {}, 0.5F},
		{"an edge, far out", box(1.0F, 0.0F), {1.0F, 0.0F}, {300.0F, -400.0F}},
	};
	for (const Pair& pair : pairs) {
		const bool exact = pair.turn == 0.0F && pair.offset == glm::vec2{0.0F, 0.0F};
		const auto placed = [&](Ring ring, glm::vec2 moved) {
			for (glm::vec2& point : ring) {
				const glm::vec2 at = point + moved;
				const float		cosine = std::cos(pair.turn);
				const float		sine = std::sin(pair.turn);
				point = pair.offset + glm::vec2{at.x * cosine - at.y * sine, at.x * sine + at.y * cosine};
			}
			return ring;
		};
		for (const float gapMm : {-5.0F, -3.0F, -2.0F, -1.0F, 0.0F, 0.2F}) {
			if (gapMm == -2.0F && !exact) {
				continue; // rounded either side of the tolerance
			}
			const Ring first = placed(box(0.0F, 0.0F), {0.0F, 0.0F});
			const Ring second = placed(pair.second, pair.away * (gapMm * 0.001F));
			const Ring firstReversed(first.rbegin(), first.rend());
			const Ring secondReversed(second.rbegin(), second.rend());
			const bool meet = gapMm < -2.0F;
			EXPECT_EQ(ringsMeet(first, second), meet) << pair.name << ", " << gapMm << " mm";
			EXPECT_EQ(ringsMeet(second, first), meet) << pair.name << ", " << gapMm << " mm, the other first";
			EXPECT_EQ(ringsMeet(firstReversed, second), meet) << pair.name << ", " << gapMm << " mm, the first reversed";
			EXPECT_EQ(ringsMeet(first, secondReversed), meet) << pair.name << ", " << gapMm << " mm, the second reversed";
		}
	}

	// A five-pointed star drawn in one stroke crosses itself, so it meets what is only in the notch between two points.
	Ring star;
	for (int point = 0; point < 5; ++point) {
		const float angle = std::numbers::pi_v<float> * (0.5F + 0.8F * static_cast<float>(point));
		star.emplace_back(std::cos(angle), std::sin(angle));
	}
	const Ring inTheNotch{{0.5F, 0.6F}, {0.6F, 0.6F}, {0.6F, 0.7F}, {0.5F, 0.7F}};
	EXPECT_TRUE(ringsMeet(star, inTheNotch));
	EXPECT_TRUE(ringsMeet(inTheNotch, star));
}

// The rule is the placement check's alone. Walls drawn and built round a tall item already standing are not refused for
// its height, and the item stays; what the room changes is the next placement there, the item's own move included.
TEST_F(ItemClearanceTest, WallRoundATallItemIsNotRefused) {
	const glm::vec2		standing{4.0F, 3.0F};
	const ecs::EntityID item = install(kBox, standing);
	ASSERT_EQ(indoors(held(kBox, standing), 3.0F), std::nullopt) << "it was set up outdoors";

	const std::vector<glm::vec2> corners{{0.0F, 0.0F}, {8.0F, 0.0F}, {8.0F, 6.0F}, {0.0F, 6.0F}};
	for (std::size_t index = 0; index < corners.size(); ++index) {
		const glm::vec2 start = corners[index];
		const glm::vec2 end = corners[(index + 1) % corners.size()];
		EXPECT_FALSE(wallMeetsItems(items, landing, drawnWallOutline(walls, landing, chainOf({start, end}), 100))) << "wall " << index;
		builtWall(start, end);
	}
	ASSERT_EQ(detectRooms(walls).size(), 1U);
	ASSERT_NE(items.find(item), nullptr) << "the item stands where it stood";
	EXPECT_EQ(indoors(held(kBox, {5.0F, 3.0F}), 3.0F), PlacementRefusal::TooTallIndoors) << "a second one beside it";
	EXPECT_EQ(indoors(held(kBox, standing), 3.0F), PlacementRefusal::TooTallIndoors) << "its own spot, picked again";
}

// An item is placed in a frame of its own. Near a pole that is turned from the frame its building was begun in, by 5 m
// over the 1.4 km between them here, and the walls and rooms round it are still where they stand.
TEST_F(ItemClearanceTest, WallsAndRoomsFarOutInABuildingByThePoleAreWhereTheyStand) {
	const world::Frame building = world::Frame::at(world::test::pointAt(world::test::kTestPlaces[5]));
	const geometry::Vec2i64 corner{1'400'000, 100'000};
	const auto at = [&](std::int64_t eastMillimeters, std::int64_t southMillimeters) { return corner + geometry::Vec2i64{eastMillimeters, southMillimeters}; };
	const auto wallIn = [&](const geometry::Vec2i64& from, const geometry::Vec2i64& to) {
		const SegmentCommitResult result = walls.commitSegment(building, from, to, "Wood", "Standard", kInvalidFoundation, walls.version());
		ASSERT_TRUE(result.ok());
		for (const SegmentId id : result.createdSegments) {
			walls.setSegmentState(id, FoundationState::Built);
		}
	};
	wallIn(corner, at(6000, 0));
	wallIn(at(6000, 0), at(6000, 6000));
	wallIn(at(6000, 6000), at(0, 6000));
	wallIn(at(0, 6000), corner);
	const std::vector<RoomFace> rooms = detectRooms(walls);
	ASSERT_EQ(rooms.size(), 1U);
	ASSERT_EQ(rooms.front().frame, building);

	// The box's middle against the room's west wall, whose face is 100 mm in, and in from it.
	const float		 half = 0.3F;
	const auto		 refusalAt = [&](std::int64_t eastMillimeters) {
		  const world::Frame frame = world::Frame::at(building.point(at(eastMillimeters, 3000)));
		  return bodyRefusal(items, frame, wallOutlines(walls, frame), ecs::ItemOutlines{.collider = {{{-half, -half}, {half, -half}, {half, half}, {-half, half}}}}, ecs::kInvalidEntity);
	};
	EXPECT_EQ(refusalAt(400 + 160), std::nullopt) << "clear of the wall";
	EXPECT_EQ(refusalAt(400 - 60), PlacementRefusal::WallInTheWay);
	EXPECT_EQ(refusalAt(-400 - 160), std::nullopt) << "clear of it outside";

	const auto tallAt = [&](std::int64_t eastMillimeters) {
		const world::Frame		frame = world::Frame::at(building.point(at(eastMillimeters, 3000)));
		const ecs::ItemOutlines tall{.collider = {{{-half, -half}, {half, -half}, {half, half}, {-half, half}}}};
		return indoorHeightRefusal(tall, frame, 9.0F, rooms, assets::ConstructionRegistry::Get().constraints().wallHeightMm);
	};
	EXPECT_EQ(tallAt(560), PlacementRefusal::TooTallIndoors);
	EXPECT_EQ(tallAt(-560), std::nullopt) << "outdoors";
	EXPECT_EQ(tallAt(6560), std::nullopt) << "outdoors on the other side";
}
