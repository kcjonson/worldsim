#include "FieldEntity.h"

#include "FieldGround.h"

#include <construction/BuildableGround.h>
#include <construction/ConstructionPoints.test.h>
#include <construction/ConstructionWorld.h>
#include <construction/DrawnAreas.h>
#include <ecs/EntityPosition.h>
#include <ecs/World.h>
#include <ecs/components/FieldArea.h>
#include <world/chunk/HoldKind.h>
#include <world/globe/MadeUpGround.h>
#include <worldgen/globe/LandingRules.h>

#include <gtest/gtest.h>

#include <cstddef>
#include <cstdint>
#include <memory>
#include <numbers>

namespace fields {
	namespace {

		using geometry::Ring;
		using world::HoldKind;

		Ring square(std::int64_t west, std::int64_t north, std::int64_t side) {
			return {{west, north}, {west + side, north}, {west + side, north + side}, {west, north + side}};
		}

		constexpr FieldConfig kRules{.outline = {.maxPoints = 100, .leastPointDistanceMm = 500, .leastAreaSquareMeters = 4.0}};

		class FieldEntityTest : public ::testing::Test {
		  protected:
			void SetUp() override { world->chunkHolds().attach(&ground.keeper()); }

			std::size_t fieldEntities() {
				std::size_t count = 0;
				world->visitEach<ecs::FieldArea>([&count](ecs::EntityID, const ecs::FieldArea&) {
					++count;
					return true;
				});
				return count;
			}

			world::globe::test_support::MadeUpGround ground{world::WorldGrid::active().planet()};
			// Declared after the ground, so it gives its holds back first.
			std::unique_ptr<ecs::World>		world = std::make_unique<ecs::World>();
			construction::ConstructionWorld floors;
			FieldStore						store{kRules};
			construction::DrawnAreas		areas{floors, store};
			const world::Frame				frame = world::Frame::at(construction::test::buildableAt(world::test::testPlace()));
		};

		TEST_F(FieldEntityTest, AFieldHoldsTheChunksUnderItUntilItIsRemoved) {
			const Ring				ring = square(0, 0, 700'000); // wider than a chunk
			const FieldStore::Added made = makeField(*world, store, areas, frame, ring, 0);
			ASSERT_EQ(made.refusal, "");
			const Field&		field = *store.get(made.id);
			const ecs::EntityID entity = field.entity;
			ASSERT_TRUE(world->isAlive(entity));
			EXPECT_EQ(world->getComponent<ecs::FieldArea>(entity)->fieldId, made.id);
			const auto held = [this](const world::WorldPoint& at) {
				return ground.keeper().loader().isHeldBy(at.chunk(), HoldKind::Field);
			};
			for (const world::WorldPoint& corner : field.outline) {
				EXPECT_TRUE(held(corner));
			}
			EXPECT_TRUE(held(ecs::placeOf(*world, entity)));
			EXPECT_TRUE(world->chunkHolds().strayHolders(*world).empty());

			const world::PointRing outline = field.outline;
			EXPECT_EQ(removeField(*world, store, made.id), "");
			EXPECT_FALSE(world->isAlive(entity));
			EXPECT_TRUE(store.all().empty());
			for (const world::WorldPoint& corner : outline) {
				EXPECT_FALSE(held(corner));
			}
			EXPECT_NE(removeField(*world, store, made.id), "");
		}

		TEST_F(FieldEntityTest, ARefusedFieldLeavesNothing) {
			ASSERT_EQ(makeField(*world, store, areas, frame, square(0, 0, 10'000), 0).refusal, "");
			ASSERT_TRUE(floors.commitFoundation(frame, square(20'000, 0, 10'000), "Wood").ok());
			EXPECT_EQ(makeField(*world, store, areas, frame, square(5000, 5000, 10'000), 0).refusal, "overlaps Field 1");
			EXPECT_EQ(makeField(*world, store, areas, frame, square(25'000, 5000, 10'000), 0).refusal, "overlaps a foundation");
			EXPECT_EQ(makeField(*world, store, areas, frame, square(50'000, 0, 1000), 0).refusal, "area too small");
			EXPECT_NE(makeField(*world, store, areas, frame, square(50'000, 0, 10'000), -1).refusal, "");
			EXPECT_EQ(store.all().size(), 1U);
			EXPECT_EQ(fieldEntities(), 1U);
		}

		// Fifty metres outside the limit, a field lies and is overlapped as anywhere; over the limit, none does.
		TEST_F(FieldEntityTest, BesideAPolesLimit) {
			const geometry::globe::Planet& planet = world::WorldGrid::active().planet();
			const auto					   outsideBy = [&planet](double meters) {
				const double fromPoleMillimeters = (worldgen::kUnbuildablePoleMeters + meters) * 1000.0;
				const double degrees = fromPoleMillimeters / static_cast<double>(planet.radiusMillimeters()) * 180.0 / std::numbers::pi;
				return world::Frame::at(geometry::globe::placeAtLatitudeLongitude(planet, 90.0 - degrees, 31.0));
			};
			// Its ends lie some 40 m farther from the pole than its middle.
			const Ring		   wide{{-1'990'000, 0}, {1'990'000, 0}, {1'990'000, 100'000}, {-1'990'000, 100'000}};
			const world::Frame inside = outsideBy(-10.0);
			for (const geometry::Vec2i64& corner : wide) {
				EXPECT_FALSE(construction::tooCloseToPole(inside.point(corner)));
			}
			EXPECT_EQ(judgeGround(*world, areas, inside, wide), "the ground is unbuildable");
			EXPECT_EQ(judgeGround(*world, areas, outsideBy(1.0), wide), "");

			const world::Frame beside = outsideBy(50.0);
			EXPECT_EQ(makeField(*world, store, areas, beside, square(0, 0, 10'000), 0).refusal, "");
			EXPECT_EQ(makeField(*world, store, areas, beside, square(9000, 9000, 10'000), 0).refusal, "overlaps Field 1");
			EXPECT_EQ(makeField(*world, store, areas, beside, square(10'000, 0, 10'000), 0).refusal, "");
			EXPECT_EQ(judgeGround(*world, areas, beside, square(-50'000, -100'000, 100'000)), "the ground is unbuildable");
		}

	} // namespace
} // namespace fields
