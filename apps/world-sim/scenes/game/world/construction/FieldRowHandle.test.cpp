#include "scenes/game/world/construction/FieldRowHandle.h"

#include "scenes/game/world/PlayerVisibilityFixture.test.h"

#include <construction/ConstructionPoints.test.h>
#include <fields/FieldStore.h>
#include <polygon/Polygon.h>

#include <gtest/gtest.h>

#include <optional>

namespace world_sim {
	namespace {

		using testing::kViewportHeight;
		using testing::kViewportWidth;

		class FieldRowHandleTest : public ::testing::Test {
		  protected:
			void SetUp() override {
				const geometry::Ring			outline{{0, 0}, {10'000, 0}, {10'000, 8000}, {0, 8000}};
				const fields::FieldStore::Added added = store.add(construction::test::landingFrame(), outline, 0);
				ASSERT_EQ(added.refusal, "");
				field = added.id;
				handle.toggle(field);
			}
			// The pointer, logical pixels from the field's middle.
			[[nodiscard]] cedar::Vec2 fromMiddle(cedar::Vec2 pixels) const { return cedar::Vec2(seen.screenOf({5.0F, 4.0F})) + pixels; }
			bool					  press(cedar::Vec2 pixels) { return handle.press(view, fromMiddle(pixels)); }
			void					  drag(cedar::Vec2 pixels) { handle.drag(view, fromMiddle(pixels), false); }

			testing::SeenWorld	 seen;
			FieldRowHandle::View view{
				.camera = seen.camera,
				.viewportWidth = kViewportWidth,
				.viewportHeight = kViewportHeight,
				.pixelsPerMeter = testing::kPixelsPerMeter
			};
			fields::FieldStore store{fields::FieldConfig{}};
			FieldRowHandle	   handle{store};
			fields::FieldId	   field = fields::kInvalidField;
		};

		TEST_F(FieldRowHandleTest, TheGripTurnsTheRowsRoundTheMiddle) {
			EXPECT_FALSE(press({0.0F, 0.0F}));
			ASSERT_TRUE(press({56.0F, 0.0F}));
			drag({57.0F, 1.0F});
			EXPECT_EQ(handle.release(), std::nullopt) << "a press that never moved";

			ASSERT_TRUE(press({56.0F, 0.0F}));
			drag({100.0F, 96.0F});
			EXPECT_EQ(handle.turning(), (FieldRowTurn{.field = field, .rowMillidegrees = 45'000}));
			drag({-100.0F, 10.0F});
			EXPECT_EQ(handle.release(), (FieldRowTurn{.field = field, .rowMillidegrees = 0}));
			EXPECT_EQ(handle.turning(), std::nullopt);
			EXPECT_FALSE(press({56.0F, 0.0F}));
			EXPECT_TRUE(press({-56.0F, 0.0F})) << "it stays at the end it was dragged to";
		}

		TEST_F(FieldRowHandleTest, ADroppedDragSetsNothing) {
			ASSERT_TRUE(press({56.0F, 0.0F}));
			drag({0.0F, 80.0F});
			handle.drop();
			drag({0.0F, 90.0F});
			EXPECT_EQ(handle.turning(), std::nullopt);
			EXPECT_TRUE(handle.isHeld()) << "its release is still to come";
			EXPECT_EQ(handle.release(), std::nullopt);
			EXPECT_FALSE(handle.isHeld());
		}

		TEST_F(FieldRowHandleTest, ItGoesWithTheSelection) {
			handle.keepOn(field);
			EXPECT_TRUE(press({56.0F, 0.0F}));
			handle.keepOn(fields::kInvalidField);
			EXPECT_FALSE(handle.isHeld());
			EXPECT_FALSE(press({56.0F, 0.0F}));
			handle.toggle(field);
			handle.toggle(field);
			EXPECT_FALSE(press({56.0F, 0.0F})) << "asked for twice, it is off";
		}

	} // namespace
} // namespace world_sim
