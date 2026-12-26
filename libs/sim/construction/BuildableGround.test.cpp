#include "BuildableGround.h"

#include "ConstructionValidator.h"
#include "ConstructionWorld.h"

#include <assets/ConstructionRegistry.h>

#include <core/Vec2i64.h>
#include <globe/Place.h>
#include <polygon/Polygon.h>
#include <world/coordinates/Frame.h>
#include <world/coordinates/WorldGrid.h>
#include <world/coordinates/WorldPoint.h>

#include <gtest/gtest.h>
#include <test-support/RepoRoot.h>

#include <cstdint>
#include <filesystem>
#include <numbers>
#include <string>
#include <utility>

namespace construction {
	namespace {

		using geometry::Ring;
		using geometry::Vec2i64;

		// `sign` is 1 for the north pole, -1 for the south.
		world::WorldPoint placeFromPole(double kilometers, int sign) {
			const geometry::globe::Planet& planet = world::WorldGrid::active().planet();
			const double				   degrees = kilometers * 1e6 / static_cast<double>(planet.radiusMillimeters()) * 180.0 / std::numbers::pi;
			return geometry::globe::placeAtLatitudeLongitude(planet, sign * (90.0 - degrees), 31.0);
		}

		Ring square(std::int64_t west, std::int64_t north, std::int64_t side) {
			return {{west, north}, {west + side, north}, {west + side, north + side}, {west, north + side}};
		}

		class BuildableGroundTest : public ::testing::Test {
		  protected:
			void SetUp() override {
				assets::ConstructionRegistry::Get().clear();
				const std::filesystem::path folder = test_support::repoRoot() / "assets" / "config" / "construction";
				ASSERT_TRUE(assets::ConstructionRegistry::Get().load(folder.string()));
			}
			void TearDown() override { assets::ConstructionRegistry::Get().clear(); }

			const assets::ConstraintConfig& rules = assets::ConstructionRegistry::Get().constraints();
		};

		TEST_F(BuildableGroundTest, NothingIsDrawnWithinFiftyKilometresOfAPole) {
			const assets::ThicknessPreset& thickness = *assets::ConstructionRegistry::Get().getThicknessPreset("Wood", "Standard");
			for (const int sign : {1, -1}) {
				for (const auto& [kilometers, expected] :
					 {std::pair{49.9, ValidationCode::TooCloseToPole}, std::pair{50.1, ValidationCode::Ok}}) {
					SCOPED_TRACE(std::to_string(kilometers) + " km from the " + (sign > 0 ? "north" : "south"));
					const world::Frame frame = world::Frame::at(placeFromPole(kilometers, sign));
					EXPECT_EQ(tooCloseToPole(frame.origin()), expected != ValidationCode::Ok);

					const ConstructionWorld		empty;
					const ConstructionValidator open(rules, empty, frame);
					EXPECT_EQ(open.validatePoint({}, {0, 0}).code, expected) << "the first click";
					EXPECT_EQ(open.validatePoint({{0, 0}}, {5000, 0}).code, expected);
					EXPECT_EQ(open.validateRing(square(0, 0, 5000), "Wood").code, expected);

					// A floor there all the same, as only a store with no validator before it takes one.
					ConstructionWorld  store;
					const FoundationId floor = store.commitFoundation(frame, square(0, 0, 10000), "Wood").id;
					store.setState(floor, FoundationState::Built);
					const ConstructionValidator onFloor(rules, store, frame);
					EXPECT_EQ(onFloor.validateWallPoint({}, {1000, 1000}, thickness, floor).code, expected);
					EXPECT_EQ(onFloor.validateWallPoint({{1000, 1000}}, {5000, 1000}, thickness, floor).code, expected);
					EXPECT_EQ(onFloor.validateWallSpan({1000, 1000}, {5000, 1000}, thickness, floor).code, expected);
					EXPECT_EQ(onFloor.validateWallSegment({1000, 1000}, {5000, 1000}, thickness, floor).code, expected);
					const Ring addition{{10000, 2000}, {15000, 2000}, {15000, 8000}, {10000, 8000}};
					EXPECT_EQ(onFloor.validateModify(floor, addition, false, nullptr).validation.code, expected);
					const Ring cut{{10000, 2000}, {6000, 2000}, {6000, 8000}, {10000, 8000}};
					EXPECT_EQ(onFloor.validateModify(floor, cut, true, nullptr).validation.code, ValidationCode::Ok) << "a cut builds nothing";
				}
			}
			EXPECT_EQ(validationReason(ValidationCode::TooCloseToPole), "the ground is unbuildable");
		}

		// A foundation begun outside the ring stops at it.
		TEST_F(BuildableGroundTest, NoCornerOfAFoundationReachesTowardThePole) {
			for (const int sign : {1, -1}) {
				const world::Frame frame = world::Frame::at(placeFromPole(50.002, sign));
				const std::int64_t toward = -sign; // south is down the page
				const ConstructionWorld		empty;
				const ConstructionValidator validator(rules, empty, frame);
				EXPECT_EQ(validator.validateRing(square(0, sign > 0 ? 0 : -10000, 10000), "Wood").code, ValidationCode::Ok);
				const Ring over = square(0, -5000, 10000);
				EXPECT_EQ(validator.validateRing(over, "Wood").code, ValidationCode::TooCloseToPole);
				EXPECT_EQ(validator.validatePoint({{0, 0}}, {0, toward * 5000}).code, ValidationCode::TooCloseToPole);
			}
		}

	} // namespace
} // namespace construction
