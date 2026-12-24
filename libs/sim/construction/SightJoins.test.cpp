#include "SightJoins.h"
#include <construction/ConstructionPoints.test.h>

#include "ConstructionWorld.h"
#include "SnapGuidesDetail.h"
#include "StructureFrame.h"

#include <assets/ConstructionRegistry.h>
#include <predicates/Predicates.h>

#include <algorithm>
#include <cstdint>
#include <filesystem>
#include <vector>

#include <gtest/gtest.h>
#include <test-support/RepoRoot.h>

using namespace construction;
using assets::ConstructionRegistry;
using geometry::Vec2i64;

namespace {

	constexpr std::int64_t kSide = 5000;

	// Two floors side by side with a wall flush along the line on each, two graphs that come together with no corner
	// shared. A window and a doorway are open to sight, and the wall between them is shut.
	TEST(SightJoinsTest, WallsBackToBackAreJoinedButForTheirOpenings) {
		ConstructionRegistry::Get().clear();
		const std::filesystem::path folder = test_support::repoRoot() / "assets" / "config" / "construction";
		ASSERT_TRUE(ConstructionRegistry::Get().load(folder.string()));
		const std::int64_t inset =
			ConstructionRegistry::Get().getThicknessPreset("Wood", "Standard")->halfThicknessMm + snap_guides::kFlushInsetSafetyMm;
		ConstructionWorld store;
		for (const std::int64_t side : {std::int64_t{-1}, std::int64_t{1}}) {
			const CommitResult floor =
				store.commitFoundation(construction::test::points({{0, 0}, {side * kSide, 0}, {side * kSide, kSide}, {0, kSide}}), "Wood");
			ASSERT_TRUE(floor.ok());
			const SegmentCommitResult wall = store.commitSegment(
				construction::test::at(side * inset, inset), construction::test::at(side * inset, kSide - inset), "Wood", "Standard", floor.id, store.version()
			);
			ASSERT_TRUE(wall.ok());
			store.setSegmentState(wall.id, FoundationState::Built);
			for (const auto& [type, along] : {std::pair{"Window", 0.3F}, std::pair{"Door", 0.7F}}) {
				const OpeningId placed = store.addOpening(wall.id, along, type, "Wood", ConstructionRegistry::Get().defaultOpeningThickness());
				ASSERT_NE(placed, kInvalidOpening);
				store.setOpeningState(placed, FoundationState::Built);
			}
		}
		ASSERT_EQ(store.structures().size(), 1U);
		const StructureGroup&		 structure = store.structures().front();
		const std::vector<SightJoin> joins = sightJoins(store, structure);
		const auto					 shutAt = [&](double along) {
			  const world::WorldPoint middle = construction::test::at(0, inset + static_cast<std::int64_t>(along * static_cast<double>(kSide - 2 * inset)));
			  return std::ranges::any_of(joins, [&](const SightJoin& join) {
				  return geometry::pointInPolygon(structure.frame.millimeters(middle), join.ring) != geometry::PointInPolygon::Outside;
			  });
		};
		EXPECT_TRUE(shutAt(0.5));
		EXPECT_FALSE(shutAt(0.3));
		EXPECT_FALSE(shutAt(0.7));
		ConstructionRegistry::Get().clear();
	}

} // namespace
