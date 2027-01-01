#include "scenes/game/world/WorldPointer.h"
#include <construction/ConstructionPoints.test.h>
#include "scenes/game/world/construction/DrawingSystem.h"
#include "scenes/game/world/construction/DrawingSystemFixture.test.h"

#include <assets/ConstructionRegistry.h>
#include <construction/ConstructionValidator.h>
#include <construction/ConstructionWorld.h>
#include <construction/RoomDetection.h>
#include <construction/SeamClosure.h>
#include <construction/SnapEngine.h>
#include <construction/StructureFrame.h>
#include <construction/WallHostInvariant.test.h>
#include <ecs/components/AgentRadius.h>
#include <ecs/components/StructureBlueprint.h>
#include <nav/FlatNavMesh.h>
#include <nav/NavInputBuilder.h>

#include <glm/geometric.hpp>
#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <iterator>
#include <map>
#include <memory>
#include <numeric>
#include <optional>
#include <string>
#include <utility>
#include <vector>
#include <construction/StructureFrame.h>

using world_sim::testing::DrawingWallChainTest;
using ecs::test::pointFromLanding;
using world_sim::testing::landingFrame;
using world_sim::testing::landingMeters;
using world_sim::testing::kDrawingZoom;
using world_sim::testing::kViewportHeight;
using world_sim::testing::kViewportWidth;

namespace {

	// Two built foundations that meet, walled round their own corners as a player aims at them (WOR-902).
	// The pair is turned about the origin, where the camera looks.
	class DrawingWallNeighboursTest : public DrawingWallChainTest {
	  protected:
		enum class Meeting { WholeEdge, PartOfAnEdge, OffsetEdges, Corner };

		// The pair by shape, whichever was placed first: `first` west of where they meet, `second` east.
		struct Pair {
			construction::FoundationId first = construction::kInvalidFoundation;
			construction::FoundationId second = construction::kInvalidFoundation;
		};

		// A click the tool refused, with a toast or silently (it proposed nothing): the toast, or "Silent: "
		// and the verdict's reason; whether the point it showed was one of the walled foundation's own inset
		// corners, on a chain hosted there; the foundation the chain showed on; and the foundation the pointer
		// named (construction::pointedFoundation).
		struct Refusal {
			std::string				   text;
			bool					   onOwnCorner = false;
			construction::FoundationId shownHost = construction::kInvalidFoundation;
			construction::FoundationId pointerNamed = construction::kInvalidFoundation;
		};

		// A foundation walled one edge at a time, each edge a chain of its own: which edges (ring edge i runs
		// from corner i to corner i + 1) got their wall, hosted there and flush to both inset corners; the
		// clicks the tool refused; and whether every new wall ends on that foundation's inset corners.
		struct EdgeWalls {
			std::vector<bool>	 built;
			std::vector<Refusal> refusals;
			bool				 onOwnCorners = true;
		};

		// One foundation walled: the clicks the tool refused; whether the last click closed the loop into one
		// wall a corner, each hosted on that foundation; and whether every point the chain kept (the new
		// walls' ends, or an open chain's points) is one of that foundation's inset corners.
		struct Loop {
			std::vector<Refusal> refusals;
			bool				 closed = false;
			bool				 onOwnCorners = true;
		};

		// Where a player's aim lands round a corner, in screen pixels: on it, 2 px along an axis, and 2.83 px
		// (2 px on each axis) on a diagonal.
		static constexpr glm::vec2 kAimPixels[] = {
			{0.0F, 0.0F},
			{2.0F, 0.0F},
			{-2.0F, 0.0F},
			{0.0F, 2.0F},
			{0.0F, -2.0F},
			{2.0F, 2.0F},
			{-2.0F, -2.0F},
			{2.0F, -2.0F},
			{-2.0F, 2.0F},
			{1.0F, -1.0F},
		};
		static constexpr std::size_t kAimCount = std::size(kAimPixels);

		void freshTool(float pixelsPerMeter) {
			seen.camera.setZoom(pixelsPerMeter / world_sim::testing::kPixelsPerMeter);
			restartDrawing();
		}

		static std::vector<glm::vec2> rectangle(float x, float y, float width, float height) {
			return {{x, y}, {x + width, y}, {x + width, y + height}, {x, y + height}};
		}

		static glm::vec2 turned(glm::vec2 point, float degrees) {
			const float radians = glm::radians(degrees);
			return {point.x * std::cos(radians) - point.y * std::sin(radians), point.x * std::sin(radians) + point.y * std::cos(radians)};
		}

		// The millimetre nearest `point` that is not inside `ring`, as a corner snapped onto a neighbour's
		// slanted edge lands.
		static geometry::Vec2i64 besideRing(glm::vec2 point, const geometry::Ring& ring) {
			const geometry::Vec2i64			 nearest = geometry::quantize(cedar::Vec2{point.x, point.y});
			std::optional<geometry::Vec2i64> best;
			double							 bestDistance = 0.0;
			for (std::int64_t dx = -1; dx <= 1; ++dx) {
				for (std::int64_t dy = -1; dy <= 1; ++dy) {
					const geometry::Vec2i64 candidate{nearest.x + dx, nearest.y + dy};
					if (geometry::pointInPolygon(candidate, ring) == geometry::PointInPolygon::Inside) {
						continue;
					}
					const cedar::Vec2 place = geometry::dequantize(candidate);
					const double	  distance = std::hypot(static_cast<double>(place.x - point.x), static_cast<double>(place.y - point.y));
					if (!best || distance < bestDistance) {
						best = candidate;
						bestDistance = distance;
					}
				}
			}
			return *best;
		}

		Pair buildPair(Meeting meeting, float degrees, bool secondPlacedFirst = false) {
			std::vector<glm::vec2> first;
			std::vector<glm::vec2> second;
			switch (meeting) {
				case Meeting::WholeEdge:
					first = rectangle(-6.0F, -2.0F, 6.0F, 4.0F);
					second = rectangle(0.0F, -2.0F, 5.0F, 4.0F);
					break;
				case Meeting::PartOfAnEdge:
					first = rectangle(-6.0F, -3.0F, 6.0F, 6.0F);
					second = rectangle(0.0F, -1.0F, 4.0F, 2.0F);
					break;
				case Meeting::OffsetEdges:
					first = rectangle(-6.0F, -3.0F, 6.0F, 4.0F);
					second = rectangle(0.0F, -1.0F, 5.0F, 4.0F);
					break;
				case Meeting::Corner:
					first = rectangle(-6.0F, -4.0F, 6.0F, 4.0F);
					second = rectangle(0.0F, 0.0F, 5.0F, 4.0F);
					break;
			}
			geometry::Ring firstRing;
			for (const glm::vec2 corner : first) {
				const glm::vec2 place = turned(corner, degrees);
				firstRing.push_back(geometry::quantize(cedar::Vec2{place.x, place.y}));
			}
			geometry::Ring secondRing;
			for (const glm::vec2 corner : second) {
				secondRing.push_back(besideRing(turned(corner, degrees), firstRing));
			}
			construction::ConstructionWorld& built = drawing->world();
			const auto						 place = [&](const geometry::Ring& ring) {
				  const auto foundation = built.commitFoundation(construction::test::landingFrame(), ring, "Wood");
				  EXPECT_TRUE(foundation.ok());
				  built.setState(foundation.id, construction::FoundationState::Built);
				  return foundation.id;
			};
			Pair pair;
			if (secondPlacedFirst) {
				pair.second = place(secondRing);
				pair.first = place(firstRing);
			} else {
				pair.first = place(firstRing);
				pair.second = place(secondRing);
			}
			return pair;
		}

		[[nodiscard]] bool onInsetCorner(construction::FoundationId foundation, geometry::Vec2i64 point) const {
			const geometry::Ring& ring = construction::test::millimeters(drawing->world().get(foundation)->ring);
			const std::int64_t	  halfThicknessMm =
				assets::ConstructionRegistry::Get().getThicknessPreset("Wood", drawing->status().thicknessPreset)->halfThicknessMm;
			for (std::size_t corner = 0; corner < ring.size(); ++corner) {
				const geometry::Vec2i64 inset = construction::outerFaceFlushCorner(ring, corner, halfThicknessMm);
				if (std::abs(inset.x - point.x) <= 2 && std::abs(inset.y - point.y) <= 2) {
					return true;
				}
			}
			return false;
		}

		// Hovers and clicks `aimed`, adding the refusals it toasts to `refusals`.
		void clickRecording(construction::FoundationId foundation, glm::vec2 aimed, std::vector<Refusal>& refusals) {
			hover(aimed);
			const world_sim::DrawingSnapshot shown = drawing->snapshot();
			const std::size_t				 toastsBefore = toasts.size();
			clickWith(*drawing, aimed);
			const assets::SnappingConfig snapping = assets::snappingAtScale(
				assets::ConstructionRegistry::Get().snapping(), world_sim::testing::kPixelsPerMeter * seen.camera.zoom()
			);
			const Refusal refused{
				.onOwnCorner = shown.wallHost == foundation && onInsetCorner(foundation, geometry::quantize(landingMeters(shown, shown.snap->point))),
				.shownHost = shown.wallHost,
				.pointerNamed = construction::pointedFoundation(
					drawing->world(), drawing->toolFrame(), drawing->toolFrame().meters(pointFromLanding(aimed)), snapping, {}
				),
			};
			if (toasts.size() == toastsBefore && !shown.verdict.proposed) {
				refusals.push_back(refused);
				refusals.back().text = "Silent: " + shown.verdict.reason;
			}
			for (std::size_t index = toastsBefore; index < toasts.size(); ++index) {
				if (toasts[index].first != "Wall placed") {
					refusals.push_back(refused);
					refusals.back().text = toasts[index].first + ": " + toasts[index].second;
				}
			}
		}

		// Walls `foundation` one edge at a time, from corner `start` round in `step` (1 or -1): a click at each
		// end of the edge, then Enter. Click n aims kAimPixels[(aim + 3n) % kAimCount] off its corner.
		EdgeWalls wallEachEdge(construction::FoundationId foundation, std::size_t start, int step, std::size_t aim) {
			const geometry::Ring ring = construction::test::millimeters(drawing->world().get(foundation)->ring);
			const std::size_t	 count = ring.size();
			const float			 metersPerPixel = 1.0F / (world_sim::testing::kPixelsPerMeter * seen.camera.zoom());
			EdgeWalls			 walls;
			walls.built.assign(count, false);
			drawing->activateWallTool();
			std::size_t click = 0;
			for (std::size_t edge = 0; edge < count; ++edge) {
				const std::size_t					 from = step > 0 ? (start + edge) % count : (start + count - edge % count) % count;
				const std::size_t					 to = step > 0 ? (from + 1) % count : (from + count - 1) % count;
				std::vector<construction::SegmentId> before;
				for (const construction::WallSegment& wall : drawing->world().segments()) {
					before.push_back(wall.id);
				}
				for (const std::size_t corner : {from, to}) {
					const cedar::Vec2 place = geometry::dequantize(ring[corner]);
					clickRecording(
						foundation, glm::vec2{place.x, place.y} + kAimPixels[(aim + click * 3) % kAimCount] * metersPerPixel, walls.refusals
					);
					++click;
				}
				drawing->finishChain();
				const std::int64_t halfThicknessMm =
					assets::ConstructionRegistry::Get().getThicknessPreset("Wood", drawing->status().thicknessPreset)->halfThicknessMm;
				const geometry::Vec2i64 fromInset = construction::outerFaceFlushCorner(ring, from, halfThicknessMm);
				const geometry::Vec2i64 toInset = construction::outerFaceFlushCorner(ring, to, halfThicknessMm);
				const auto				near = [](geometry::Vec2i64 one, geometry::Vec2i64 other) {
					 return std::abs(one.x - other.x) <= 2 && std::abs(one.y - other.y) <= 2;
				};
				for (const construction::WallSegment& wall : drawing->world().segments()) {
					if (std::ranges::find(before, wall.id) != before.end()) {
						continue;
					}
					const geometry::Vec2i64 wallStart = construction::test::millimeters(drawing->world().getVertex(wall.v0)->point);
					const geometry::Vec2i64 wallEnd = construction::test::millimeters(drawing->world().getVertex(wall.v1)->point);
					walls.onOwnCorners = walls.onOwnCorners && wall.hostFoundation == foundation && onInsetCorner(foundation, wallStart) &&
										 onInsetCorner(foundation, wallEnd);
					if (wall.hostFoundation == foundation && ((near(wallStart, fromInset) && near(wallEnd, toInset)) ||
															  (near(wallStart, toInset) && near(wallEnd, fromInset)))) {
						walls.built[step > 0 ? from : to] = true;
					}
				}
			}
			drawing->deactivate();
			return walls;
		}

		// Walls `foundation` with one click at each of its corners, from corner `start` round in `step` (1 or
		// -1) and back to `start`. Click n aims kAimPixels[(aim + 3n) % kAimCount] off its corner; with no
		// aim, every click is on its corner exactly.
		Loop wallRound(construction::FoundationId foundation, std::size_t start, int step, std::optional<std::size_t> aim) {
			const geometry::Ring				 ring = construction::test::millimeters(drawing->world().get(foundation)->ring);
			const std::size_t					 count = ring.size();
			const float							 metersPerPixel = 1.0F / (world_sim::testing::kPixelsPerMeter * seen.camera.zoom());
			std::vector<construction::SegmentId> before;
			for (const construction::WallSegment& wall : drawing->world().segments()) {
				before.push_back(wall.id);
			}
			Loop loop;
			drawing->activateWallTool();
			for (std::size_t click = 0; click <= count; ++click) {
				const std::size_t corner = step > 0 ? (start + click) % count : (start + count - click % count) % count;
				const cedar::Vec2 place = geometry::dequantize(ring[corner]);
				const glm::vec2	  offset = aim ? kAimPixels[(*aim + click * 3) % kAimCount] * metersPerPixel : glm::vec2{0.0F, 0.0F};
				const glm::vec2	  aimed = glm::vec2{place.x, place.y} + offset;
				clickRecording(foundation, aimed, loop.refusals);
			}
			std::size_t added = 0;
			bool		hostedThere = true;
			for (const construction::WallSegment& wall : drawing->world().segments()) {
				if (std::ranges::find(before, wall.id) == before.end()) {
					++added;
					hostedThere = hostedThere && wall.hostFoundation == foundation;
					loop.onOwnCorners = loop.onOwnCorners && onInsetCorner(foundation, construction::test::millimeters(drawing->world().getVertex(wall.v0)->point)) &&
										onInsetCorner(foundation, construction::test::millimeters(drawing->world().getVertex(wall.v1)->point));
				}
			}
			const world_sim::DrawingSnapshot open = drawing->snapshot();
			if (!open.points.empty()) {
				loop.onOwnCorners = loop.onOwnCorners && open.wallHost == foundation;
				for (const cedar::Vec2 point : open.points) {
					loop.onOwnCorners = loop.onOwnCorners && onInsetCorner(foundation, geometry::quantize(landingMeters(open, point)));
				}
			}
			loop.closed = open.points.empty() && added == count && hostedThere;
			drawing->deactivate();
			return loop;
		}
	};

} // namespace

// The pointer's side of a shared corner shows the first point on that side; a later point only the
// other foundation can take moves the chain there, and the loop builds on it.
TEST_F(DrawingWallNeighboursTest, AChainStartedOnTheNeighboursSideOfASharedCornerMovesToTheFoundationItWalls) {
	freshTool(96.0F);
	const Pair	pair = buildPair(Meeting::WholeEdge, 0.0F);
	const float hair = 1.0F / 96.0F;
	drawing->activateWallTool();
	clickWith(*drawing, {-hair, -2.0F + hair}); // the shared corner (0, -2), a pixel inside the first foundation
	ASSERT_EQ(drawing->status().pointCount, 1) << lastToast();
	EXPECT_EQ(drawing->snapshot().wallHost, pair.first);
	EXPECT_LT(landingMeters(drawing->snapshot(), drawing->snapshot().points.front()).x, 0.0F);
	hover({5.0F, -2.0F});
	EXPECT_EQ(drawing->snapshot().wallHost, pair.second);
	EXPECT_GT(landingMeters(drawing->snapshot(), drawing->snapshot().points.front()).x, 0.0F);
	for (const glm::vec2 corner : {glm::vec2{5.0F, -2.0F}, glm::vec2{5.0F, 2.0F}, glm::vec2{0.0F, 2.0F}, glm::vec2{-hair, -2.0F + hair}}) {
		clickWith(*drawing, corner);
	}
	EXPECT_EQ(drawing->status().pointCount, 0) << lastToast();
	ASSERT_EQ(drawing->world().segments().size(), 4U) << lastToast();
	for (const construction::WallSegment& wall : drawing->world().segments()) {
		EXPECT_EQ(wall.hostFoundation, pair.second);
	}
	EXPECT_TRUE(construction::wall_host_test::wallsInsideHostsAndOpeningsOnWalls(drawing->world()));
}

// The seam along the edge of what is seen: the first foundation's side of it unexplored, the chain goes on the second.
// The pointer holds still while the ground is explored and back, and the chain follows on the next move.
TEST_F(DrawingWallNeighboursTest, AStillPointersFoundationFollowsTheGroundAsItIsNow) {
	freshTool(96.0F);
	const float seam = -world_sim::testing::kSeenRadiusMeters;
	seen.camera.setCenter(pointFromLanding(glm::vec2{seam, 0.0F}));
	const auto floorAt = [&](float west, float east) {
		const auto floor = construction::test::commitFoundation(
			drawing->world(), construction::test::pointsAtMeters({{west, -1.0F}, {east, -1.0F}, {east, 1.0F}, {west, 1.0F}}), "Wood"
		);
		EXPECT_TRUE(floor.ok());
		drawing->world().setState(floor.id, construction::FoundationState::Built);
		return floor.id;
	};
	const construction::FoundationId unexplored = floorAt(seam - 5.0F, seam);
	const construction::FoundationId explored = floorAt(seam, seam + 5.0F);
	const float						 hair = 1.0F / 96.0F;
	seen.visibility.setRevealed(true);
	drawing->activateWallTool();
	clickWith(*drawing, {seam - hair, -1.0F + hair});
	ASSERT_EQ(drawing->status().pointCount, 1) << lastToast();
	const glm::vec2 still{seam - hair, 1.0F - hair};
	hover(still);
	ASSERT_EQ(drawing->snapshot().wallHost, unexplored) << "the pointer's side";
	seen.visibility.setRevealed(false);
	ASSERT_FALSE(seen.visibility.isSeen(pointFromLanding(glm::vec2{seam - 0.1F, 0.9F})));
	ASSERT_TRUE(seen.visibility.isSeen(pointFromLanding(glm::vec2{seam + 0.1F, 0.9F})));
	hover(still);
	EXPECT_EQ(drawing->snapshot().wallHost, explored);
	EXPECT_TRUE(drawing->snapshot().verdict.valid) << drawing->snapshot().verdict.reason;
	seen.visibility.setRevealed(true);
	hover(still);
	EXPECT_EQ(drawing->snapshot().wallHost, unexplored);
}

// The pointer holds still on the side of a foundation that is then ordered down, and the chain goes to the other one.
TEST_F(DrawingWallNeighboursTest, AStillPointersChainLeavesAFoundationOrderedDown) {
	freshTool(96.0F);
	const Pair			pair = buildPair(Meeting::WholeEdge, 0.0F);
	const ecs::EntityID site = seen.world.createEntity();
	seen.world.addComponent<ecs::StructureBlueprint>(site, ecs::StructureBlueprint{});
	ASSERT_TRUE(drawing->world().setEntity(pair.first, site));
	const auto	order = [&](bool down) { seen.world.getComponent<ecs::StructureBlueprint>(site)->demolishing = down; };
	const float hair = 1.0F / 96.0F;
	drawing->activateWallTool();
	clickWith(*drawing, {-hair, -2.0F + hair});
	ASSERT_EQ(drawing->status().pointCount, 1) << lastToast();
	const glm::vec2 still{-hair, 2.0F - hair};
	hover(still);
	ASSERT_EQ(drawing->snapshot().wallHost, pair.first) << "the pointer's side";
	order(true);
	hover(still);
	EXPECT_EQ(drawing->snapshot().wallHost, pair.second);
	EXPECT_TRUE(drawing->snapshot().verdict.valid) << drawing->snapshot().verdict.reason;
	order(false);
	hover(still);
	EXPECT_EQ(drawing->snapshot().wallHost, pair.first);
}

// Two clicks at the ends of the shared edge leave the chain open to both foundations. A third at the second
// foundation's far corner settles it there; Backspace removes that point, both are open again, and the chain
// goes on round the first.
TEST_F(DrawingWallNeighboursTest, BackspaceReopensTheFoundationsTheEarlierPointsLeftOpen) {
	freshTool(96.0F);
	const Pair pair = buildPair(Meeting::WholeEdge, 0.0F);
	drawing->activateWallTool();
	clickWith(*drawing, {0.0F, -2.0F});
	clickWith(*drawing, {0.0F, 2.0F});
	ASSERT_EQ(drawing->status().pointCount, 2) << lastToast();
	clickWith(*drawing, {5.0F, 2.0F});
	ASSERT_EQ(drawing->status().pointCount, 3) << lastToast();
	EXPECT_EQ(drawing->snapshot().wallHost, pair.second);
	hover({-6.0F, 2.0F});
	EXPECT_EQ(drawing->snapshot().wallHost, pair.second);
	ASSERT_TRUE(drawing->removeLastPoint());
	hover({-6.0F, 2.0F});
	EXPECT_EQ(drawing->snapshot().wallHost, pair.first);
	clickWith(*drawing, {-6.0F, 2.0F});
	clickWith(*drawing, {-6.0F, -2.0F});
	clickWith(*drawing, {0.0F, -2.0F});
	EXPECT_EQ(drawing->status().pointCount, 0) << lastToast();
	ASSERT_EQ(drawing->world().segments().size(), 4U) << lastToast();
	for (const construction::WallSegment& wall : drawing->world().segments()) {
		EXPECT_EQ(wall.hostFoundation, pair.first);
	}
}

// The same clicks, exactly on the corners, wall the same foundation to the same points whichever of the pair
// was placed first, though an exact tie between them goes to the lower id.
TEST_F(DrawingWallNeighboursTest, ThePlacementOrderOfThePairChangesNoHostAndNoPoint) {
	std::vector<Topology> shapes;
	for (const bool secondPlacedFirst : {false, true}) {
		freshTool(96.0F);
		const Pair pair = buildPair(Meeting::WholeEdge, 28.7F, secondPlacedFirst);
		EXPECT_EQ(pair.first < pair.second, !secondPlacedFirst);
		for (const construction::FoundationId foundation : {pair.first, pair.second}) {
			const Loop loop = wallRound(foundation, 1, 1, std::nullopt);
			EXPECT_TRUE(loop.onOwnCorners) << "foundation " << foundation;
		}
		for (const construction::WallSegment& wall : drawing->world().segments()) {
			const geometry::Vec2i64			 start = construction::test::millimeters(drawing->world().getVertex(wall.v0)->point);
			const geometry::Vec2i64			 end = construction::test::millimeters(drawing->world().getVertex(wall.v1)->point);
			const construction::FoundationId west =
				onInsetCorner(pair.first, start) && onInsetCorner(pair.first, end) ? pair.first : pair.second;
			EXPECT_EQ(wall.hostFoundation, west);
		}
		shapes.push_back(topologyOf(drawing->world()));
	}
	EXPECT_FALSE(shapes.front().segments.empty());
	EXPECT_EQ(shapes.front(), shapes.back());
}

// A pointer exactly on the shared edge is on both foundations, so the tie goes to the lower id, here the
// second, placed first: the point shows on its side, and the click hosts the chain there. With the chain on
// the other foundation, the verdict the pointer shows on the shared edge is the one the click gets.
TEST_F(DrawingWallNeighboursTest, APointerExactlyOnASharedEdgeIsJudgedOnClickAsItWasShown) {
	freshTool(96.0F);
	const Pair		pair = buildPair(Meeting::WholeEdge, 0.0F, /*secondPlacedFirst=*/true);
	const glm::vec2 onSharedEdge{0.0F, 0.0F};
	drawing->activateWallTool();
	hoverFreeform(onSharedEdge);
	ASSERT_EQ(landingMeters(drawing->snapshot(), *drawing->snapshot().pointer).x, 0.0F);
	EXPECT_GT(landingMeters(drawing->snapshot(), drawing->snapshot().snap->point).x, 0.0F);
	const world_sim::DrawingSnapshot::Verdict first = drawing->snapshot().verdict;
	ASSERT_TRUE(first.valid && first.proposed) << first.reason;
	clickFreeform(onSharedEdge);
	ASSERT_EQ(drawing->status().pointCount, 1) << lastToast();
	EXPECT_EQ(drawing->snapshot().wallHost, pair.second);
	drawing->deactivate();

	drawing->activateWallTool();
	clickWith(*drawing, {-6.0F, 2.0F});
	ASSERT_EQ(drawing->snapshot().wallHost, pair.first);
	hoverFreeform(onSharedEdge);
	const world_sim::DrawingSnapshot::Verdict later = drawing->snapshot().verdict;
	toasts.clear();
	clickFreeform(onSharedEdge);
	EXPECT_LT(landingMeters(drawing->snapshot(), drawing->snapshot().snap->point).x, 0.0F);
	if (later.valid) {
		EXPECT_EQ(drawing->status().pointCount, 2) << lastToast();
	} else {
		EXPECT_EQ(drawing->status().pointCount, 1);
		EXPECT_EQ(lastToast(), "Invalid point: " + later.reason);
	}
}

// With the chain on the first foundation and the pointer over the neighbour, a guide or the angle step
// carries the point off the chain's foundation, and it stays there: it never settles onto the neighbour's
// wall end or inset corner.
TEST_F(DrawingWallNeighboursTest, AHelperOverTheNeighbourNeverSettlesOntoItsWalls) {
	freshTool(96.0F);
	const Pair pair = buildPair(Meeting::WholeEdge, 0.0F);
	ASSERT_TRUE(wallRound(pair.second, 0, 1, std::nullopt).closed);
	geometry::Vec2i64 neighbourCorner{};
	for (const construction::Vertex& vertex : drawing->world().vertices()) {
		if (construction::test::millimeters(vertex.point).x > 4000 && construction::test::millimeters(vertex.point).y > 1000) {
			neighbourCorner = construction::test::millimeters(vertex.point);
		}
	}
	ASSERT_GT(neighbourCorner.x, 4000);
	drawing->activateWallTool();
	clickWith(*drawing, {-6.0F, -2.0F});
	clickWith(*drawing, {-6.0F, 2.0F});
	ASSERT_EQ(drawing->snapshot().wallHost, pair.first);
	const cedar::Vec2 corner = geometry::dequantize(neighbourCorner);
	hover({corner.x + 0.02F, corner.y - 0.03F});
	const world_sim::DrawingSnapshot shown = drawing->snapshot();
	ASSERT_TRUE(shown.snap.has_value());
	EXPECT_NE(shown.snap->kind, construction::SnapKind::None) << "a helper took the point";
	EXPECT_NE(shown.snap->kind, construction::SnapKind::WallEndpoint);
	EXPECT_NE(geometry::quantize(landingMeters(shown, shown.snap->point)), neighbourCorner);
	EXPECT_EQ(shown.wallHost, pair.first);
	EXPECT_FALSE(shown.verdict.valid);
}

// For each pair, one foundation walled whole while its neighbour has none, then the neighbour walled one
// edge at a time with the first's walls standing; each foundation of the pair goes first in its own world.
// It covers 4 meetings, 3 rotations, 2 pairings of zoom and thickness (24 px/m with Light, 160 px/m with
// Heavy), and 2 starts (corner 0 forward, corner 1 backward): 96 worlds, each one loop and four edges. The
// aim moves round kAimPixels from click to click. A foundation walled alone takes every click and closes.
// Its neighbour is walled whole too, every wall closing against the first's across the seam (SeamClosure.h):
// where the two share an edge, whole or in part, and where they meet at a corner alone, the first wall to reach
// the shared corner waiting there for the second. The only refusal it may meet is "walls overlap" on a chain
// showing on the walled foundation the pointer names, where the click lands on that foundation's wall. A click
// refused silently fails it.
TEST_F(DrawingWallNeighboursTest, EachFoundationOfAPairIsWalledWholeAndItsNeighbourClosesAgainstItsWalls) {
	int worlds = 0;
	for (const Meeting meeting : {Meeting::WholeEdge, Meeting::PartOfAnEdge, Meeting::OffsetEdges, Meeting::Corner}) {
		for (const float degrees : {0.0F, 28.7F, 68.0F}) {
			for (const auto& [pixelsPerMeter, thickness] : {std::pair{24.0F, "Light"}, std::pair{160.0F, "Heavy"}}) {
				for (const auto& [start, step] : {std::pair{std::size_t{0}, 1}, std::pair{std::size_t{1}, -1}}) {
					for (const bool secondWalledFirst : {false, true}) {
						const std::size_t aim = static_cast<std::size_t>(worlds) % kAimCount;
						SCOPED_TRACE(
							::testing::Message()
							<< "meeting " << static_cast<int>(meeting) << ", " << degrees << " degrees, " << pixelsPerMeter << " px/m, "
							<< thickness << ", start " << start << ", step " << step << ", aim " << aim
							<< (secondWalledFirst ? ", second walled first" : ", first walled first")
						);
						++worlds;
						freshTool(pixelsPerMeter);
						drawing->setActiveThicknessPreset(thickness);
						const Pair						 pair = buildPair(meeting, degrees);
						const construction::FoundationId alone = secondWalledFirst ? pair.second : pair.first;
						const construction::FoundationId beside = secondWalledFirst ? pair.first : pair.second;

						const Loop walledAlone = wallRound(alone, start, step, aim);
						EXPECT_TRUE(walledAlone.refusals.empty()) << walledAlone.refusals.front().text;
						EXPECT_TRUE(walledAlone.closed);
						EXPECT_TRUE(walledAlone.onOwnCorners);

						const EdgeWalls walledBeside = wallEachEdge(beside, start, step, aim);
						for (std::size_t edge = 0; edge < 4; ++edge) {
							EXPECT_TRUE(walledBeside.built[edge]) << "edge " << edge;
						}
						EXPECT_TRUE(walledBeside.onOwnCorners);
						for (const Refusal& refusal : walledBeside.refusals) {
							EXPECT_TRUE(
								refusal.text == "Invalid point: walls overlap" && refusal.shownHost == alone &&
								refusal.pointerNamed == alone
							) << refusal.text;
						}
						EXPECT_TRUE(construction::wall_host_test::wallsInsideHostsAndOpeningsOnWalls(drawing->world()));
						EXPECT_TRUE(
							construction::seamState(
								drawing->world(), construction::piecesInReach(drawing->world(), landingFrame()), construction::SeamWalls::Every,
								assets::ConstructionRegistry::Get().constraints().minParallelClearanceMm
							)
								.unclosed.empty()
						) << "no two walls across the seam within the clearance with nothing closing the gap";
					}
				}
			}
		}
	}
	EXPECT_EQ(worlds, 96);
}
namespace {

	// Two 4 m square foundations sharing the edge x = 0 (the owner's case of WOR-1350), each walled through the
	// tool as a player draws it, then built, so rooms and nav read them.
	class DrawingSeamRoomTest : public DrawingWallNeighboursTest {
	  protected:
		Pair squares() {
			freshTool(96.0F);
			construction::ConstructionWorld& built = drawing->world();
			const auto						 place = [&built](std::vector<cedar::Vec2> corners) {
				  geometry::Ring ring;
				  std::ranges::transform(corners, std::back_inserter(ring), [](cedar::Vec2 corner) { return geometry::quantize(corner); });
				  const auto foundation = built.commitFoundation(construction::test::landingFrame(), ring, "Wood");
				  EXPECT_TRUE(foundation.ok());
				  built.setState(foundation.id, construction::FoundationState::Built);
				  return foundation.id;
			};
			return {
				.first = place({{-4.0F, -2.0F}, {0.0F, -2.0F}, {0.0F, 2.0F}, {-4.0F, 2.0F}}),
				.second = place({{0.0F, -2.0F}, {4.0F, -2.0F}, {4.0F, 2.0F}, {0.0F, 2.0F}}),
			};
		}

		// Clicks each corner in turn as a chain, in `thickness`, then Enter; the toasts of any click refused.
		std::vector<std::string> chain(std::initializer_list<glm::vec2> corners, const char* thickness = "Standard") {
			drawing->setActiveThicknessPreset(thickness);
			drawing->activateWallTool();
			std::vector<std::string> refused;
			for (const glm::vec2 corner : corners) {
				hover(corner);
				const bool		  proposed = drawing->snapshot().verdict.proposed;
				const std::string reason = drawing->snapshot().verdict.reason;
				const std::size_t toastsBefore = toasts.size();
				clickWith(*drawing, corner);
				if (toasts.size() == toastsBefore && !proposed) {
					refused.push_back("Silent: " + reason);
				}
				for (std::size_t index = toastsBefore; index < toasts.size(); ++index) {
					if (toasts[index].first != "Wall placed") {
						refused.push_back(toasts[index].first + ": " + toasts[index].second);
					}
				}
			}
			drawing->finishChain();
			drawing->deactivate();
			return refused;
		}

		// The west square's three walls away from the seam, and the east square's.
		std::vector<std::string> threeWallsEach(const char* westThickness = "Standard", const char* eastThickness = "Standard") {
			std::vector<std::string> refused = chain({{0.0F, -2.0F}, {-4.0F, -2.0F}, {-4.0F, 2.0F}, {0.0F, 2.0F}}, westThickness);
			for (const std::string& text : chain({{0.0F, -2.0F}, {4.0F, -2.0F}, {4.0F, 2.0F}, {0.0F, 2.0F}}, eastThickness)) {
				refused.push_back(text);
			}
			return refused;
		}

		void buildEverything() {
			construction::ConstructionWorld& built = drawing->world();
			for (const construction::WallSegment& wall : std::vector(built.segments())) {
				built.setSegmentState(wall.id, construction::FoundationState::Built);
			}
			for (const construction::Opening& opening : std::vector(built.openings())) {
				built.setOpeningState(opening.id, construction::FoundationState::Built);
			}
		}

		[[nodiscard]] geometry::nav::NavMesh mesh() const {
			geometry::nav::NavMeshInput input;
			input.polygons.push_back(
				{.ring = {{-10000, -10000}, {10000, -10000}, {10000, 10000}, {-10000, 10000}}, .blocked = false, .provenanceId = nav::kProvenanceBorder}
			);
			nav::extractWalls(drawing->world(), construction::piecesInReach(drawing->world(), landingFrame()), assets::ConstructionRegistry::Get(), input.polygons, input.doors);
			nav::appendSeamClosures(drawing->world(), construction::piecesInReach(drawing->world(), landingFrame()), input.polygons);
			return geometry::nav::buildNavMesh(input);
		}

		[[nodiscard]] static bool reachable(const geometry::nav::NavMesh& navMesh, geometry::Vec2i64 from, geometry::Vec2i64 to) {
			return geometry::nav::pathThrough(navMesh, from, to, 1).reachable;
		}

		// The wall whose centre line runs nearest `point`.
		[[nodiscard]] construction::SegmentId wallNear(glm::vec2 point) const {
			const construction::ConstructionWorld& built = drawing->world();
			construction::SegmentId				   nearest = construction::kInvalidSegment;
			double								   best = 0.0;
			for (const construction::WallSegment& wall : built.segments()) {
				const cedar::Vec2 start = geometry::dequantize(construction::test::millimeters(built.getVertex(wall.v0)->point));
				const cedar::Vec2 end = geometry::dequantize(construction::test::millimeters(built.getVertex(wall.v1)->point));
				const glm::vec2	  middle{(start.x + end.x) / 2.0F, (start.y + end.y) / 2.0F};
				const double	  distance = glm::length(middle - point);
				if (nearest == construction::kInvalidSegment || distance < best) {
					nearest = wall.id;
					best = distance;
				}
			}
			return nearest;
		}

		// Built foundations laid from rectangles (x, y, width, height in metres) turned by `degrees` about the origin.
		// A corner two rectangles share is placed once; a corner rounded into one laid before moves beside it.
		std::vector<construction::FoundationId> layOut(const std::vector<std::array<float, 4>>& rectangles, float degrees) {
			construction::ConstructionWorld&					 built = drawing->world();
			std::vector<construction::FoundationId>				 ids;
			std::map<std::pair<float, float>, geometry::Vec2i64> placed;
			for (const auto& [x, y, width, height] : rectangles) {
				geometry::Ring ring;
				for (const glm::vec2 corner : rectangle(x, y, width, height)) {
					const auto key = std::pair{corner.x, corner.y};
					if (const auto found = placed.find(key); found != placed.end()) {
						ring.push_back(found->second);
						continue;
					}
					const glm::vec2	  place = turned(corner, degrees);
					geometry::Vec2i64 point = geometry::quantize(cedar::Vec2{place.x, place.y});
					for (const construction::FoundationId earlier : ids) {
						if (geometry::pointInPolygon(point, construction::test::millimeters(built.get(earlier)->ring)) == geometry::PointInPolygon::Inside) {
							point = besideRing(place, construction::test::millimeters(built.get(earlier)->ring));
						}
					}
					placed[key] = point;
					ring.push_back(point);
				}
				const auto foundation = built.commitFoundation(construction::test::landingFrame(), ring, "Wood");
				EXPECT_TRUE(foundation.ok());
				built.setState(foundation.id, construction::FoundationState::Built);
				ids.push_back(foundation.id);
			}
			return ids;
		}

		// Walls `foundation` one edge at a time, each edge a chain of its own, every click 3 px in from its corner
		// toward the foundation's middle so no neighbour at that corner takes it. The refusals, and whether every edge
		// got one wall hosted there.
		std::pair<std::vector<Refusal>, bool> wallEdgesFromInside(construction::FoundationId foundation) {
			const geometry::Ring ring = construction::test::millimeters(drawing->world().get(foundation)->ring);
			glm::vec2			 middle{0.0F, 0.0F};
			for (const geometry::Vec2i64& corner : ring) {
				const cedar::Vec2 place = geometry::dequantize(corner);
				middle += glm::vec2{place.x, place.y} / static_cast<float>(ring.size());
			}
			const float			 inward = 3.0F / (world_sim::testing::kPixelsPerMeter * seen.camera.zoom());
			std::vector<Refusal> refusals;
			const std::size_t	 before = drawing->world().segments().size();
			drawing->activateWallTool();
			for (std::size_t edge = 0; edge < ring.size(); ++edge) {
				for (const std::size_t corner : {edge, (edge + 1) % ring.size()}) {
					const cedar::Vec2 place = geometry::dequantize(ring[corner]);
					const glm::vec2	  point{place.x, place.y};
					clickRecording(foundation, point + glm::normalize(middle - point) * inward, refusals);
				}
				drawing->finishChain();
			}
			drawing->deactivate();
			bool hostedThere = drawing->world().segments().size() == before + ring.size();
			for (std::size_t index = before; index < drawing->world().segments().size(); ++index) {
				hostedThere = hostedThere && drawing->world().segments()[index].hostFoundation == foundation;
			}
			return {refusals, hostedThere};
		}

		// Whether each point is shut off, for the thinnest agent, from `outside` and from every other point.
		[[nodiscard]] bool sealedApart(const std::vector<geometry::Vec2i64>& points, geometry::Vec2i64 outside) const {
			const geometry::nav::NavMesh navMesh = mesh();
			for (std::size_t index = 0; index < points.size(); ++index) {
				if (reachable(navMesh, points[index], outside)) {
					return false;
				}
				for (std::size_t other = index + 1; other < points.size(); ++other) {
					if (reachable(navMesh, points[index], points[other])) {
						return false;
					}
				}
			}
			return true;
		}

		// The centre of a local rectangle (x, y, width, height), turned.
		static geometry::Vec2i64 centreOf(const std::array<float, 4>& rectangle, float degrees) {
			const glm::vec2 place = turned({rectangle[0] + rectangle[2] / 2.0F, rectangle[1] + rectangle[3] / 2.0F}, degrees);
			return geometry::quantize(cedar::Vec2{place.x, place.y});
		}

		static constexpr float			   kTurns[] = {0.0F, 28.7F, 45.0F, 68.0F};
		static constexpr geometry::Vec2i64 kFarOutside{9000, 0};
		static constexpr geometry::Vec2i64 kOutside{0, 3500};
		static constexpr geometry::Vec2i64 kWest{-2000, 0};
		static constexpr geometry::Vec2i64 kEast{2000, 0};
	};

} // namespace

// Three walls on each square, drawn through the tool: every click taken, one room across the seam, and no way out
// through the two gaps where the top and bottom walls end 0.204 m apart. The closures' shapes and links are
// SeamClosureTest.ThreeWallsEachSideOfTheSeamMakeOneRoom's; this one has the clicks and the walking.
TEST_F(DrawingSeamRoomTest, ThreeWallsOnEachSquareMakeOneSealedRoom) {
	squares();
	const std::vector<std::string> refused = threeWallsEach();
	EXPECT_TRUE(refused.empty()) << refused.front();
	ASSERT_EQ(drawing->world().segments().size(), 6U) << lastToast();
	buildEverything();
	EXPECT_EQ(construction::detectRooms(drawing->world()).size(), 1U);
	const geometry::nav::NavMesh navMesh = mesh();
	EXPECT_TRUE(reachable(navMesh, kWest, kEast));
	EXPECT_FALSE(reachable(navMesh, kWest, kOutside));
	EXPECT_FALSE(reachable(navMesh, kEast, geometry::Vec2i64{0, -3500}));
}

// The west square walled whole and the east on three sides: two sealed rooms, and a door in the seam wall joins
// them. Where a door may not stand beside the east walls' ends is ADoorKeepsTheOpeningMarginFromAClosure's.
TEST_F(DrawingSeamRoomTest, OneSquareWalledOnTheSeamMakesTwoRoomsADoorJoins) {
	squares();
	std::vector<std::string> refused = chain({{0.0F, -2.0F}, {-4.0F, -2.0F}, {-4.0F, 2.0F}, {0.0F, 2.0F}, {0.0F, -2.0F}}, "Light");
	for (const std::string& text : chain({{0.0F, -2.0F}, {4.0F, -2.0F}, {4.0F, 2.0F}, {0.0F, 2.0F}}, "Heavy")) {
		refused.push_back(text);
	}
	EXPECT_TRUE(refused.empty()) << refused.front();
	buildEverything();
	EXPECT_EQ(construction::detectRooms(drawing->world()).size(), 2U);
	EXPECT_FALSE(reachable(mesh(), kWest, kEast));
	EXPECT_FALSE(reachable(mesh(), kEast, kOutside));

	const construction::SegmentId			  seamWall = wallNear({0.0F, 0.0F});
	const construction::ConstructionValidator validator(assets::ConstructionRegistry::Get().constraints(), drawing->world(), landingFrame());
	const construction::ValidationResult	  verdict = validator.validateOpening(seamWall, 0.5F, "Door", "Wood", "Regular");
	ASSERT_TRUE(verdict.ok()) << construction::validationReason(verdict.code);
	ASSERT_NE(drawing->world().addOpening(seamWall, 0.5F, "Door", "Wood", "Regular"), construction::kInvalidOpening);
	buildEverything();
	const geometry::nav::NavMesh doored = mesh();
	EXPECT_TRUE(reachable(doored, kWest, kEast));
	EXPECT_FALSE(reachable(doored, kEast, kOutside));
}

// Both squares walled whole, back to back on the seam: two sealed rooms and the slot between the seam walls solid
// to walking, and a window in one seam wall refuses the other's click with the tool's message. Openings on the
// stretch the walls share are SeamClosureTest.NoOpeningInWallsBackToBack's; the slack the two may stand apart is
// SeamBlockTest.WallsBackToBackCloseOutToTheSlack's.
TEST_F(DrawingSeamRoomTest, BothSquaresWalledOnTheSeamLeaveNoSlotAndNoOpeningBetween) {
	squares();
	std::vector<std::string> refused = chain({{0.0F, -2.0F}, {-4.0F, -2.0F}, {-4.0F, 2.0F}, {0.0F, 2.0F}, {0.0F, -2.0F}});
	ASSERT_TRUE(refused.empty()) << refused.front();
	const construction::SegmentId westSeamWall = wallNear({-0.1F, 0.0F});
	ASSERT_NE(drawing->world().addOpening(westSeamWall, 0.5F, "Window", "Wood", "Regular"), construction::kInvalidOpening);
	refused = chain({{0.0F, -2.0F}, {4.0F, -2.0F}, {4.0F, 2.0F}, {0.0F, 2.0F}, {0.0F, -2.0F}});
	EXPECT_NE(std::ranges::find(refused, "Invalid point: an opening is in the way"), refused.end())
		<< "the east seam wall faces the window";
	for (const construction::Opening& opening : std::vector(drawing->world().openings())) {
		drawing->world().removeOpening(opening.id);
	}
	refused = chain({{0.0F, 2.0F}, {0.0F, -2.0F}});
	EXPECT_TRUE(refused.empty()) << refused.front();
	buildEverything();
	EXPECT_EQ(construction::detectRooms(drawing->world()).size(), 2U);
	const geometry::nav::NavMesh navMesh = mesh();
	EXPECT_FALSE(reachable(navMesh, kWest, kEast));
	for (const geometry::Vec2i64 elsewhere : {kWest, kEast, kOutside}) {
		EXPECT_FALSE(reachable(navMesh, {0, 0}, elsewhere)) << "the slot is solid";
	}
}

// With the chain on the small foundation of a part-of-an-edge pair, beside the big one walled whole, the small
// one's other shared corner is taken from either side of the seam, a pixel inside the small one or a pixel over the
// big one, whose wall is in the way there: the chain stays on the small one, its wall along the seam standing back to
// back with the big one's (SeamClosure.h).
TEST_F(DrawingWallNeighboursTest, ASharedCornerIsTakenOnTheSmallOneFromEitherSideOfTheSeam) {
	const float pixel = 1.0F / 96.0F;
	for (const float side : {pixel, -pixel}) {
		SCOPED_TRACE(side > 0.0F ? "a pixel inside the small one" : "a pixel over the big one");
		freshTool(96.0F);
		const Pair pair = buildPair(Meeting::PartOfAnEdge, 0.0F);
		ASSERT_TRUE(wallRound(pair.first, 0, 1, std::nullopt).closed);
		drawing->activateWallTool();
		clickWith(*drawing, {pixel, -1.0F + pixel}); // the small one's shared corner, a pixel inside it
		ASSERT_EQ(drawing->status().pointCount, 1) << lastToast();
		ASSERT_EQ(drawing->snapshot().wallHost, pair.second);

		hover({side, 1.0F - pixel}); // its other shared corner
		EXPECT_EQ(drawing->snapshot().wallHost, pair.second);
		EXPECT_GT(landingMeters(drawing->snapshot(), drawing->snapshot().points.front()).x, 0.0F);
		EXPECT_TRUE(drawing->snapshot().verdict.valid) << drawing->snapshot().verdict.reason;
		clickWith(*drawing, {side, 1.0F - pixel});
		EXPECT_EQ(drawing->status().pointCount, 2) << lastToast();

		hover({4.0F, 1.0F}); // the small one's far corner, which only it takes
		EXPECT_EQ(drawing->snapshot().wallHost, pair.second);
		EXPECT_TRUE(drawing->snapshot().verdict.valid) << drawing->snapshot().verdict.reason;
	}
}
// Zoomed far out, a pointer just past a foundation's edge catch, over the end of a wall on that edge's
// inset line, snaps to the wall end, and the first click starts the chain on the foundation the end is on.
TEST_F(DrawingWallNeighboursTest, AFirstClickSnappedOntoAWallEndFromOutsideTheFoundationStartsTheChain) {
	const float pixelsPerMeter = 4.0F;
	freshTool(pixelsPerMeter);
	construction::ConstructionWorld& built = drawing->world();
	const auto						 foundation =
		construction::test::commitFoundation(built, construction::test::pointsAtMeters(std::vector<cedar::Vec2>{{-20.0F, -10.0F}, {20.0F, -10.0F}, {20.0F, 10.0F}, {-20.0F, 10.0F}}), "Wood");
	ASSERT_TRUE(foundation.ok());
	built.setState(foundation.id, construction::FoundationState::Built);
	const std::int64_t inset = assets::ConstructionRegistry::Get().getThicknessPreset("Wood", "Standard")->halfThicknessMm + 2;
	ASSERT_TRUE(
		built.commitSegment(construction::test::landingFrame(), {-5000, -10000 + inset}, {5000, -10000 + inset}, "Wood", "Standard", foundation.id, built.version()).ok()
	);
	const glm::vec2 pointer{5.0F, -10.0F - 13.0F / pixelsPerMeter}; // 13 px past the edge, outside its 12 px catch
	drawing->activateWallTool();
	hover(pointer);
	ASSERT_EQ(drawing->snapshot().snap->kind, construction::SnapKind::WallEndpoint);
	EXPECT_TRUE(drawing->snapshot().verdict.proposed);
	clickWith(*drawing, pointer);
	EXPECT_EQ(drawing->status().pointCount, 1) << lastToast();
	EXPECT_EQ(drawing->snapshot().wallHost, foundation.id);
}

// Ctrl+click exactly on a shared edge fills the edge of the foundation with the lower id, the tie every
// other wall tool click takes.
TEST_F(DrawingWallNeighboursTest, EdgeFillOnASharedEdgeFillsTheLowerIdFoundation) {
	freshTool(96.0F);
	const Pair pair = buildPair(Meeting::WholeEdge, 0.0F);
	ASSERT_LT(pair.first, pair.second);
	drawing->activateWallTool();
	const glm::vec2 onSharedEdge = seen.screenOf({0.0F, 0.0F});
	drawing->handleClick(onSharedEdge.x, onSharedEdge.y, kViewportWidth, kViewportHeight, false, /*ctrl=*/true);
	ASSERT_EQ(drawing->world().segments().size(), 1U) << lastToast();
	const construction::WallSegment& wall = drawing->world().segments().front();
	EXPECT_EQ(wall.hostFoundation, pair.first);
	EXPECT_LT(construction::test::millimeters(drawing->world().getVertex(wall.v0)->point).x, 0);
}

// Foundations that meet at corners, walled whole one after another, each in one loop, in the first and last orders
// and with each foundation walled last once, and the first and last orders again one edge at a time: every wall
// taken, a sealed room on each foundation. The pair and the three at four turns, the two by two at two.
TEST_F(DrawingSeamRoomTest, CornerMeetingsWalledInLoopsOrEdgeByEdgeInSeveralOrdersMakeASealedRoomEach) {
	struct Layout {
		const char*						  name;
		std::vector<std::array<float, 4>> rectangles;
		std::vector<float>				  turns;
	};
	const std::vector<Layout> layouts{
		{"corner to corner", {{-4.0F, -4.0F, 4.0F, 4.0F}, {0.0F, 0.0F, 4.0F, 4.0F}}, {0.0F, 28.7F, 45.0F, 68.0F}},
		{"two by two",
		 {{-4.0F, -4.0F, 4.0F, 4.0F}, {0.0F, -4.0F, 4.0F, 4.0F}, {-4.0F, 0.0F, 4.0F, 4.0F}, {0.0F, 0.0F, 4.0F, 4.0F}},
		 {0.0F, 28.7F}},
		{"three at a point",
		 {{-4.0F, -4.0F, 4.0F, 4.0F}, {0.0F, -4.0F, 4.0F, 4.0F}, {-4.0F, 0.0F, 4.0F, 4.0F}},
		 {0.0F, 28.7F, 45.0F, 68.0F}},
	};
	int worlds = 0;
	for (const Layout& layout : layouts) {
		for (const float degrees : layout.turns) {
			std::vector<std::size_t> first(layout.rectangles.size());
			std::iota(first.begin(), first.end(), std::size_t{0});
			std::vector<std::vector<std::size_t>> orders{first, std::vector(first.rbegin(), first.rend())};
			for (std::size_t last = 0; last < first.size(); ++last) {
				std::vector<std::size_t> order;
				for (const std::size_t index : first) {
					if (index != last) {
						order.push_back(index);
					}
				}
				order.push_back(last);
				if (std::ranges::find(orders, order) == orders.end()) {
					orders.push_back(order);
				}
			}
			for (std::size_t permutation = 0; permutation < orders.size(); ++permutation) {
				const bool firstOrLast = permutation < 2;
				for (const bool edgeByEdge : {false, true}) {
					if (edgeByEdge && !firstOrLast) {
						continue;
					}
					SCOPED_TRACE(
						::testing::Message() << layout.name << ", " << degrees << " degrees, order " << permutation
											 << (edgeByEdge ? ", edge by edge" : "")
					);
					++worlds;
					freshTool(48.0F);
					const std::vector<construction::FoundationId> ids = layOut(layout.rectangles, degrees);
					for (const std::size_t index : orders[permutation]) {
						if (edgeByEdge) {
							const auto [refusals, hostedThere] = wallEdgesFromInside(ids[index]);
							EXPECT_TRUE(refusals.empty()) << refusals.front().text;
							EXPECT_TRUE(hostedThere);
						} else {
							const Loop loop = wallRound(ids[index], 0, 1, std::nullopt);
							EXPECT_TRUE(loop.refusals.empty()) << loop.refusals.front().text;
							EXPECT_TRUE(loop.closed);
						}
					}
					buildEverything();
					EXPECT_EQ(construction::detectRooms(drawing->world()).size(), layout.rectangles.size());
					std::vector<geometry::Vec2i64> centres;
					for (const auto& rectangle : layout.rectangles) {
						centres.push_back(centreOf(rectangle, degrees));
					}
					EXPECT_TRUE(sealedApart(centres, kFarOutside));
				}
			}
		}
	}
	EXPECT_EQ(worlds, 4 * (2 + 2) + 2 * (5 + 2) + 4 * (4 + 2));
}

// A foundation walled on three sides beside two stacked ones walled whole (their walls back to back along the
// divide), and a wide foundation walled on three sides under two walled whole: in either order of walling, at four
// turns, every room sealed. Each slot between walls back to back is capped at its ends, so none opens a room onto
// another, and none is a room.
TEST_F(DrawingSeamRoomTest, SlotsBetweenWallsBackToBackOpenNoRoomOntoAnother) {
	struct Layout {
		const char*						  name;
		std::vector<std::array<float, 4>> rectangles;
		std::vector<glm::vec2>			  openSided; // the three-sided foundation's corners, a chain round its three walls
	};
	const std::vector<Layout> layouts{
		{"beside two stacked",
		 {{-4.0F, -2.0F, 4.0F, 4.0F}, {0.0F, -2.0F, 4.0F, 2.0F}, {0.0F, 0.0F, 4.0F, 2.0F}},
		 {{0.0F, -2.0F}, {-4.0F, -2.0F}, {-4.0F, 2.0F}, {0.0F, 2.0F}}},
		{"wide one under two",
		 {{-4.0F, -4.0F, 8.0F, 4.0F}, {-4.0F, 0.0F, 4.0F, 4.0F}, {0.0F, 0.0F, 4.0F, 4.0F}},
		 {{-4.0F, 0.0F}, {-4.0F, -4.0F}, {4.0F, -4.0F}, {4.0F, 0.0F}}},
	};
	for (const Layout& layout : layouts) {
		for (const float degrees : kTurns) {
			for (const bool openSidedFirst : {true, false}) {
				SCOPED_TRACE(
					::testing::Message() << layout.name << ", " << degrees << " degrees" << (openSidedFirst ? ", three sides first" : "")
				);
				freshTool(48.0F);
				const std::vector<construction::FoundationId> ids = layOut(layout.rectangles, degrees);
				std::vector<std::string>					  refused;
				const auto									  wallOpenSided = [&] {
					   std::vector<glm::vec2> corners;
					   for (const glm::vec2 corner : layout.openSided) {
						   corners.push_back(turned(corner, degrees));
					   }
					   drawing->setActiveThicknessPreset("Standard");
					   drawing->activateWallTool();
					   for (const glm::vec2 corner : corners) {
						   clickWith(*drawing, corner);
					   }
					   drawing->finishChain();
					   drawing->deactivate();
				};
				if (openSidedFirst) {
					wallOpenSided();
				}
				for (const std::size_t index : {std::size_t{1}, std::size_t{2}}) {
					const Loop loop = wallRound(ids[index], 0, 1, std::nullopt);
					EXPECT_TRUE(loop.refusals.empty()) << loop.refusals.front().text;
				}
				if (!openSidedFirst) {
					wallOpenSided();
				}
				EXPECT_EQ(drawing->world().segments().size(), 11U) << lastToast();
				buildEverything();
				EXPECT_EQ(construction::detectRooms(drawing->world()).size(), 3U);
				std::vector<geometry::Vec2i64> centres;
				for (const auto& rectangle : layout.rectangles) {
					centres.push_back(centreOf(rectangle, degrees));
				}
				EXPECT_TRUE(sealedApart(centres, kFarOutside));
			}
		}
	}
}

// Beside two stacked foundations walled whole, a partition across the three-sided one, from its outer wall to the
// seam, is taken at every height across the divide between the two, at four turns: it splits that room in two,
// every room sealed. The foundations are 6 m tall, so from 1.8 m below the divide to 1.8 m above it the partition
// keeps the clearance to the walls above and below it.
TEST_F(DrawingSeamRoomTest, APartitionToTheSeamIsTakenAtEveryHeightAcrossTheDivide) {
	const std::vector<std::array<float, 4>> rectangles{{-4.0F, -3.0F, 4.0F, 6.0F}, {0.0F, -3.0F, 4.0F, 3.0F}, {0.0F, 0.0F, 4.0F, 3.0F}};
	int										partitions = 0;
	for (const float degrees : kTurns) {
		for (int step = -9; step <= 9; ++step) {
			const float height = 0.2F * static_cast<float>(step);
			SCOPED_TRACE(::testing::Message() << degrees << " degrees, height " << height);
			freshTool(48.0F);
			const std::vector<construction::FoundationId> ids = layOut(rectangles, degrees);
			for (const std::size_t index : {std::size_t{1}, std::size_t{2}}) {
				ASSERT_TRUE(wallRound(ids[index], 0, 1, std::nullopt).refusals.empty());
			}
			std::vector<glm::vec2> threeSides;
			for (const glm::vec2 corner :
				 {glm::vec2{0.0F, -3.0F}, glm::vec2{-4.0F, -3.0F}, glm::vec2{-4.0F, 3.0F}, glm::vec2{0.0F, 3.0F}}) {
				threeSides.push_back(turned(corner, degrees));
			}
			drawing->setActiveThicknessPreset("Standard");
			drawing->activateWallTool();
			for (const glm::vec2 corner : threeSides) {
				clickWith(*drawing, corner);
			}
			drawing->finishChain();
			drawing->deactivate();
			ASSERT_EQ(drawing->world().segments().size(), 11U) << lastToast();
			const std::vector<std::string> refused = chain({turned({-3.898F, height}, degrees), turned({-0.102F, height}, degrees)});
			EXPECT_TRUE(refused.empty()) << refused.front();
			EXPECT_EQ(construction::detectRooms(drawing->world()).size(), 0U) << "nothing built yet";
			buildEverything();
			EXPECT_EQ(construction::detectRooms(drawing->world()).size(), 4U);
			const std::vector<geometry::Vec2i64> centres{
				centreOf({-4.0F, -3.0F, 4.0F, height + 3.0F}, degrees),
				centreOf({-4.0F, height, 4.0F, 3.0F - height}, degrees),
				centreOf(rectangles[1], degrees),
				centreOf(rectangles[2], degrees),
			};
			EXPECT_TRUE(sealedApart(centres, kFarOutside));
			++partitions;
		}
	}
	EXPECT_EQ(partitions, 76);
}

// A chain whose first wall converges on the seam below the junction angle, ending on the inset line, and whose second runs
// along the seam back to back with the neighbour's wall: once the two are one foundation the first would meet the wall
// left there in a corner too tight, so it is refused drawn either way round.
TEST_F(DrawingSeamRoomTest, AChainConvergingOnTheSeamIsRefusedDrawnEitherWayRound) {
	const glm::vec2 away{-1.0F, -1.898F};
	const glm::vec2 onTheSeam{-0.102F, 0.0F};
	const glm::vec2 alongTheSeam{-0.102F, 1.898F};
	ASSERT_LT(
		std::atan2(onTheSeam.x - away.x, onTheSeam.y - away.y),
		glm::radians(assets::ConstructionRegistry::Get().constraints().minWallJunctionAngleDegrees)
	);
	for (const bool fromTheFarEnd : {false, true}) {
		SCOPED_TRACE(fromTheFarEnd ? "drawn from along the seam" : "drawn toward the seam");
		squares();
		ASSERT_TRUE(chain({{0.0F, -2.0F}, {4.0F, -2.0F}, {4.0F, 2.0F}, {0.0F, 2.0F}, {0.0F, -2.0F}}).empty());
		const std::size_t			   before = drawing->world().segments().size();
		const std::vector<std::string> refused =
			fromTheFarEnd ? chain({alongTheSeam, onTheSeam, away}) : chain({away, onTheSeam, alongTheSeam});
		ASSERT_FALSE(refused.empty());
		EXPECT_EQ(refused.front(), "Invalid point: " + construction::validationReason(construction::ValidationCode::WallClearanceTooSmall));
		EXPECT_LE(drawing->world().segments().size(), before + 1U);
		EXPECT_TRUE(
			construction::seamState(
				drawing->world(), construction::piecesInReach(drawing->world(), landingFrame()), construction::SeamWalls::Every, assets::ConstructionRegistry::Get().constraints().minParallelClearanceMm
			)
				.unclosed.empty()
		);
	}
}

// A wall the tool would refuse is the only way a closure the built walls make could reach a built door: a wall
// whose end would close on the door's stretch, drawn either way round, is refused at the click that would place it.
TEST_F(DrawingSeamRoomTest, AWallClosingOnABuiltDoorIsRefused) {
	for (const bool fromAbove : {false, true}) {
		SCOPED_TRACE(fromAbove ? "drawn from above" : "drawn from beside");
		squares();
		ASSERT_TRUE(chain({{0.0F, -2.0F}, {-4.0F, -2.0F}, {-4.0F, 2.0F}, {0.0F, 2.0F}, {0.0F, -2.0F}}).empty());
		construction::ConstructionWorld& built = drawing->world();
		const construction::SegmentId	 seamWall = wallNear({-0.1F, 0.0F});
		const float						 startY = geometry::dequantize(construction::test::millimeters(built.getVertex(built.getSegment(seamWall)->v0)->point)).y;
		const float						 endY = geometry::dequantize(construction::test::millimeters(built.getVertex(built.getSegment(seamWall)->v1)->point)).y;
		const float						 doorAt = (-0.759F - startY) / (endY - startY);
		const construction::OpeningId	 door = built.addOpening(seamWall, doorAt, "Door", "Wood", "Regular");
		ASSERT_NE(door, construction::kInvalidOpening);
		buildEverything();
		const std::size_t			   before = built.segments().size();
		const std::vector<std::string> refused = fromAbove ? chain({{2.0F, 0.6F}, {0.102F, -0.759F}, {2.0F, -0.759F}})
														   : chain({{2.0F, -0.759F}, {0.102F, -0.759F}, {2.0F, 0.6F}});
		EXPECT_NE(std::ranges::find(refused, "Invalid point: an opening is in the way"), refused.end());
		EXPECT_TRUE(std::ranges::none_of(built.segments(), [&built](const construction::WallSegment& wall) {
			return glm::length(
					   glm::vec2{
						   geometry::dequantize(construction::test::millimeters(built.getVertex(wall.v0)->point)).x, geometry::dequantize(construction::test::millimeters(built.getVertex(wall.v0)->point)).y
					   } -
					   glm::vec2{0.102F, -0.759F}
				   ) < 0.2F ||
				   glm::length(
					   glm::vec2{
						   geometry::dequantize(construction::test::millimeters(built.getVertex(wall.v1)->point)).x, geometry::dequantize(construction::test::millimeters(built.getVertex(wall.v1)->point)).y
					   } -
					   glm::vec2{0.102F, -0.759F}
				   ) < 0.2F;
		})) << "no wall ends at the door";
		EXPECT_LE(built.segments().size(), before + 1);
	}
}

// The margin a door keeps from a closure's stretch along its wall is the door's half width and the opening margin
// either side (0.45 + 0.3 m), the stretch being the closing end's cap across the wall. A door on the west seam wall
// below where the east top wall closes against it: a door a millimetre short of that is taken, a millimetre past it
// refused, for a Standard and a Heavy east wall, whether the door or the wall comes first.
TEST_F(DrawingSeamRoomTest, ADoorKeepsTheOpeningMarginFromAClosure) {
	const float doorReach = 0.45F + assets::ConstructionRegistry::Get().constraints().openingMarginMeters;
	for (const char* thickness : {"Standard", "Heavy"}) {
		const std::int64_t half = assets::ConstructionRegistry::Get().getThicknessPreset("Wood", thickness)->halfThicknessMm;
		// The east top wall's centre line is half + 2 mm in from the edge at 2 m, its cap half either side of it: the
		// door's reach may come to the cap and no further, but for the slack of every least distance.
		const std::int64_t touchingMm = 2000 - (half + 2) - half - std::llround(doorReach * 1000.0F);
		for (const bool doorFirst : {false, true}) {
			for (const std::int64_t centreMm : {touchingMm, touchingMm + 5}) {
				SCOPED_TRACE(
					::testing::Message() << thickness << ", door at " << centreMm << " mm" << (doorFirst ? ", door first" : ", walls first")
				);
				squares();
				ASSERT_TRUE(chain({{0.0F, -2.0F}, {-4.0F, -2.0F}, {-4.0F, 2.0F}, {0.0F, 2.0F}, {0.0F, -2.0F}}).empty());
				construction::ConstructionWorld& built = drawing->world();
				const construction::SegmentId	 seamWall = wallNear({-0.1F, 0.0F});
				const std::int64_t				 startMm = construction::test::millimeters(built.getVertex(built.getSegment(seamWall)->v0)->point).y;
				const std::int64_t				 endMm = construction::test::millimeters(built.getVertex(built.getSegment(seamWall)->v1)->point).y;
				const float doorAt = static_cast<float>(static_cast<double>(centreMm - startMm) / static_cast<double>(endMm - startMm));
				const bool	taken = centreMm <= touchingMm;
				const auto	eastWalls = [&] {
					 return chain({{0.0F, -2.0F}, {4.0F, -2.0F}, {4.0F, 2.0F}, {0.0F, 2.0F}}, thickness);
				};
				if (doorFirst) {
					ASSERT_NE(built.addOpening(seamWall, doorAt, "Door", "Wood", "Regular"), construction::kInvalidOpening);
					const std::vector<std::string> refused = eastWalls();
					if (taken) {
						EXPECT_TRUE(refused.empty()) << refused.front();
					} else {
						EXPECT_EQ(
							refused,
							std::vector<std::string>{
								"Invalid point: " + construction::validationReason(construction::ValidationCode::WallEndsOnOpening)
							}
						) << "the east top wall's end would close against the door";
					}
				} else {
					ASSERT_TRUE(eastWalls().empty());
					const construction::ConstructionValidator validator(assets::ConstructionRegistry::Get().constraints(), built, landingFrame());
					const construction::ValidationResult verdict = validator.validateOpening(seamWall, doorAt, "Door", "Wood", "Regular");
					EXPECT_EQ(verdict.ok(), taken) << construction::validationReason(verdict.code);
				}
			}
		}
	}
}

// Two squares touching at a corner, each walled whole: the corner closure joins the two corners' junctions, and
// its stretch reaches every wall at them, not only the two it names. A door on the other wall of A's corner, within
// the opening margin of the closure, refuses B's loop at the click that would close on it; the same door at that
// wall's far end does not.
TEST_F(DrawingSeamRoomTest, ADoorOnAThirdWallAtACornerClosureRefusesTheNeighboursLoop) {
	const std::vector<std::array<float, 4>> rectangles{{-4.0F, -4.0F, 4.0F, 4.0F}, {0.0F, 0.0F, 4.0F, 4.0F}};
	freshTool(48.0F);
	std::vector<construction::FoundationId> ids = layOut(rectangles, 0.0F);
	ASSERT_TRUE(wallRound(ids[0], 0, 1, std::nullopt).refusals.empty());
	ASSERT_TRUE(wallRound(ids[1], 0, 1, std::nullopt).refusals.empty());
	const construction::ConstructionWorld&		 walled = drawing->world();
	const std::vector<construction::SeamClosure> closures = construction::seamClosures(walled, construction::piecesInReach(walled, landingFrame()), construction::SeamWalls::Every);
	const auto									 corner = std::ranges::find_if(closures, [](const construction::SeamClosure& closure) {
		  return closure.shape == construction::SeamClosureShape::CornerToCorner;
	  });
	ASSERT_NE(corner, closures.end());
	// A's end of the closure, and the wall there that the closure does not name.
	const bool					  aEnd = walled.getSegment(corner->wall)->hostFoundation == ids[0];
	const construction::VertexId  joint = aEnd ? corner->end : corner->partnerEnd;
	const construction::SegmentId named = aEnd ? corner->wall : corner->partner;
	construction::SegmentId		  third = construction::kInvalidSegment;
	for (const construction::SegmentId id : walled.getVertex(joint)->segments) {
		if (id != named) {
			third = id;
		}
	}
	ASSERT_NE(third, construction::kInvalidSegment);
	const std::optional<std::pair<double, double>> stretch = construction::seamClosureStretch(walled, landingFrame(), *corner, third);
	ASSERT_TRUE(stretch.has_value()) << "the closure reaches the third wall";
	const construction::WallSegment& thirdWall = *walled.getSegment(third);
	const cedar::Vec2				 first = geometry::dequantize(construction::test::millimeters(walled.getVertex(thirdWall.v0)->point));
	const cedar::Vec2				 second = geometry::dequantize(construction::test::millimeters(walled.getVertex(thirdWall.v1)->point));
	const glm::vec2					 start{first.x, first.y};
	const glm::vec2					 end{second.x, second.y};
	const double					 length = glm::distance(start, end) * 1000.0;
	const double reach = (0.45 + static_cast<double>(assets::ConstructionRegistry::Get().constraints().openingMarginMeters)) * 1000.0;
	const bool	 jointAtStart = thirdWall.v0 == joint;
	// The door's centre a centimetre inside its reach of the stretch, from the joint's end.
	const double	nearMm = jointAtStart ? stretch->second + reach - 10.0 : stretch->first - reach + 10.0;
	const float		nearT = static_cast<float>(nearMm / length);
	const float		farT = jointAtStart ? 0.8F : 0.2F;
	const glm::vec2 thirdMiddle = (start + end) * 0.5F;

	for (const bool nearTheCorner : {true, false}) {
		SCOPED_TRACE(nearTheCorner ? "the door near the corner" : "the door at the wall's far end");
		freshTool(48.0F);
		ids = layOut(rectangles, 0.0F);
		ASSERT_TRUE(wallRound(ids[0], 0, 1, std::nullopt).refusals.empty());
		const construction::SegmentId doorWall = wallNear(thirdMiddle);
		ASSERT_NE(
			drawing->world().addOpening(doorWall, nearTheCorner ? nearT : farT, "Door", "Wood", "Regular"), construction::kInvalidOpening
		);
		const Loop loop = wallRound(ids[1], 0, 1, std::nullopt);
		if (nearTheCorner) {
			ASSERT_FALSE(loop.refusals.empty()) << "B's loop is taken";
			EXPECT_EQ(
				loop.refusals.front().text,
				"Invalid point: " + construction::validationReason(construction::ValidationCode::WallEndsOnOpening)
			);
		} else {
			EXPECT_TRUE(loop.refusals.empty()) << loop.refusals.front().text;
			EXPECT_TRUE(loop.closed);
		}
	}
}

// A wall end at the corner where the neighbour's foundation touches at a point closes against the neighbour's wall
// ends there, free or junctions, and nothing else does: A beside B, D over B touching A at a corner, C over A bare or
// absent. A walled on three sides up to that corner, B on three sides with its top wall short of the seam, D walled
// whole or only along its bottom. With D walled first every wall is taken; with D last, B's top wall is refused
// where the gap between it and A's would open onto D's bare ground (and of Heavy walls, D's bottom wall alone after it,
// short of B's side wall). Every room is sealed to a colonist, and no crack
// lets a thin body through where a colonist cannot pass.
TEST_F(DrawingSeamRoomTest, AWallEndAtATouchingCornerLeavesNoCrack) {
	struct Mix {
		const char* low;  // A and B
		const char* high; // D
	};
	const std::int64_t colonistRadius = std::llround(ecs::AgentRadius{}.radiusMeters * 1000.0F);
	int				   worlds = 0;
	for (const float degrees : {0.0F, 28.7F}) {
		for (const bool withC : {false, true}) {
			for (const bool dWhole : {false, true}) {
				for (const Mix mix : {Mix{"Light", "Light"}, Mix{"Standard", "Heavy"}, Mix{"Heavy", "Heavy"}}) {
					for (const float shortOf : {0.1F, 0.3F, 0.6F}) {
						for (const bool dLast : {false, true}) {
							SCOPED_TRACE(
								::testing::Message()
								<< degrees << " degrees" << (withC ? ", C bare" : "") << (dWhole ? ", D whole" : ", D bottom") << ", "
								<< mix.low << "/" << mix.high << ", B top " << shortOf << " m short" << (dLast ? ", D last" : "")
							);
							++worlds;
							freshTool(48.0F);
							std::vector<std::array<float, 4>> rectangles{{0, 0, 3, 3}, {3, 0, 3, 3}, {3, 3, 3, 3}};
							if (withC) {
								rectangles.push_back({0, 3, 3, 3});
							}
							layOut(rectangles, degrees);
							const auto place = [degrees](float x, float y) {
								return turned({x, y}, degrees);
							};
							const float lowInset =
								static_cast<float>(
									assets::ConstructionRegistry::Get().getThicknessPreset("Wood", mix.low)->halfThicknessMm + 2
								) /
								1000.0F;
							const float highInset =
								static_cast<float>(
									assets::ConstructionRegistry::Get().getThicknessPreset("Wood", mix.high)->halfThicknessMm + 2
								) /
								1000.0F;
							// With D walled last, B's top wall is refused where its gap to A's top wall opens onto D's
							// bare ground: 0.1 m short the tool takes it on to the corner, and 0.6 m short of Standard or
							// Heavy walls the gap is wider than the clearance.
							const bool	leftOpen = dLast && (shortOf == 0.3F || (shortOf == 0.6F && std::string(mix.low) == "Light"));
							// With B's top wall refused, D's bottom wall alone stands within 0.7 m of B's side wall's free
							// end, on D across the seam or on B: a slit narrower than the clearance, so it is refused too.
							// Thinner walls leave more than the clearance there.
							const bool	dRefused = leftOpen && !dWhole && std::string(mix.low) == "Heavy";
							std::string refusals; // each refused chain's name and why
							const auto	take = [&refusals](const char* name, const std::vector<std::string>& more) {
								 for (const std::string& text : more) {
									 refusals += std::string(refusals.empty() ? "" : "; ") + name + ": " + text;
								 }
							};
							const auto wallD = [&] {
								if (dWhole) {
									take("D", chain({place(6, 6), place(3, 6), place(3, 3), place(6, 3), place(6, 6)}, mix.high));
								} else {
									take("D", chain({place(5, 3 + highInset), place(3 + highInset, 3 + highInset)}, mix.high));
								}
							};
							if (!dLast) {
								wallD();
							}
							take("A bottom", chain({place(0, 0), place(3, 0)}, mix.low));
							take("A side and top", chain({place(0, 0), place(0, 3), place(3, 3)}, mix.low));
							take("B bottom", chain({place(6, 0), place(3, 0)}, mix.low));
							take("B side and top", chain({place(6, 0), place(6, 3), place(3 + lowInset + shortOf, 3 - lowInset)}, mix.low));
							if (dLast) {
								wallD();
							}
							// Everything is built before nav is read: the wall rules count blueprints, rooms and nav only
							// built walls.
							buildEverything();
							const std::vector<construction::RoomFace> rooms = construction::detectRooms(drawing->world());
							const geometry::nav::NavMesh			  navMesh = mesh();
							int										  sealed = 0;
							for (const construction::RoomFace& room : rooms) {
								sealed += pathThrough(navMesh, room.representativePoint, kFarOutside, colonistRadius).reachable ? 0 : 1;
							}
							for (const auto& rectangle : {rectangles[0], rectangles[1]}) {
								const geometry::Vec2i64 centre = centreOf(rectangle, degrees);
								EXPECT_EQ(
									reachable(navMesh, centre, kFarOutside),
									geometry::nav::pathThrough(navMesh, centre, kFarOutside, colonistRadius).reachable
								) << "a crack only a thin body passes";
							}
							const std::string bRefusal = "B side and top: Invalid point: doesn't meet the neighbour's wall";
							EXPECT_EQ(
								refusals,
								dRefused ? bRefusal + "; D: Invalid point: doesn't meet the neighbour's wall" : (leftOpen ? bRefusal : "")
							);
							EXPECT_EQ(rooms.size(), dWhole ? 2U : (leftOpen ? 0U : 1U));
							EXPECT_EQ(sealed, static_cast<int>(rooms.size())) << "every room is sealed to a colonist";
						}
					}
				}
			}
		}
	}
	EXPECT_EQ(worlds, 144);
}

// A wall drawn so its middle passes within the clearance of a neighbour's free wall end, away from the chain's
// open end, is refused at the click that places it, drawn either way round, so no chain that showed every point
// valid builds fewer walls than it showed. The free end is 1.4 m from the open end either way, well past the
// clearance, so the open end's wait never excuses it.
TEST_F(DrawingSeamRoomTest, AGapAwayFromTheOpenEndIsRefusedAtItsClick) {
	const glm::vec2 away{-0.8F, -1.898F};
	const glm::vec2 onTheSeam{-0.102F, 0.5F};
	const glm::vec2 alongTheSeam{-0.102F, 1.898F};
	for (const bool fromTheFarEnd : {false, true}) {
		SCOPED_TRACE(fromTheFarEnd ? "drawn from along the seam" : "drawn toward the seam");
		squares();
		ASSERT_TRUE(chain({{0.0F, -2.0F}, {4.0F, -2.0F}, {4.0F, 2.0F}, {0.0F, 2.0F}}).empty());
		ASSERT_TRUE(chain({{0.102F, -0.85F}, {4.0F, -0.85F}}).empty()) << "a wall with a free end at the seam";
		const std::size_t before = drawing->world().segments().size();
		drawing->activateWallTool();
		int			taken = 0;
		std::string refusal;
		int			refusedAt = -1;
		int			click = 0;
		for (const glm::vec2 point :
			 fromTheFarEnd ? std::vector{alongTheSeam, onTheSeam, away} : std::vector{away, onTheSeam, alongTheSeam}) {
			hover(point);
			const bool		  valid = drawing->snapshot().verdict.valid;
			const std::string reason = drawing->snapshot().verdict.reason;
			const int		  pointsBefore = drawing->status().pointCount;
			clickWith(*drawing, point);
			if (drawing->status().pointCount > pointsBefore) {
				++taken;
				EXPECT_TRUE(valid) << "a point taken was shown valid";
			} else if (refusal.empty()) {
				refusal = reason;
				refusedAt = click;
			}
			++click;
		}
		drawing->finishChain();
		drawing->deactivate();
		EXPECT_EQ(refusal, "doesn't meet the neighbour's wall");
		EXPECT_EQ(refusedAt, fromTheFarEnd ? 2 : 1) << "the click that ends the wall between away and the seam";
		EXPECT_EQ(drawing->world().segments().size(), before + static_cast<std::size_t>(std::max(taken - 1, 0)))
			<< "every segment shown is built";
	}
}

// A point on the seam whose segment would leave a slot beside the neighbour's wall is refused as it is clicked, and
// costs only itself: an earlier segment that joins a wall of the same foundation part way along stays, and both
// squares are sealed rooms.
TEST_F(DrawingSeamRoomTest, APointThatLeavesASlotAtTheSeamIsRefusedAndTheRestStays) {
	squares();
	ASSERT_TRUE(chain({{0.0F, -2.0F}, {4.0F, -2.0F}, {4.0F, 2.0F}, {0.0F, 2.0F}, {0.0F, -2.0F}}).empty());
	ASSERT_TRUE(chain({{0.0F, -2.0F}, {-4.0F, -2.0F}, {-4.0F, 2.0F}, {0.0F, 2.0F}}).empty());
	const glm::vec2 onTheBottomWall{-2.5F, -1.898F};
	const glm::vec2 turn{-1.0F, -0.8F};
	const glm::vec2 onTheSeam{-0.102F, 1.0F};
	ASSERT_LT(
		std::atan2(onTheSeam.x - turn.x, onTheSeam.y - turn.y),
		glm::radians(assets::ConstructionRegistry::Get().constraints().minWallJunctionAngleDegrees)
	) << "the last segment meets the seam below the junction angle, so its end closes nothing";
	const std::vector<std::string> refused = chain({onTheBottomWall, turn, onTheSeam});
	ASSERT_EQ(refused.size(), 1U);
	EXPECT_NE(refused.front().find("walls too close"), std::string::npos) << refused.front();
	const construction::ConstructionWorld& built = drawing->world();
	// The turn is where the tool snapped it, within 0.3 m of the aim.
	const auto endsNear = [&built](glm::vec2 aim, float within) {
		return std::ranges::count_if(built.segments(), [&](const construction::WallSegment& wall) {
			const auto near = [&](construction::VertexId vertex) {
				const cedar::Vec2 point = geometry::dequantize(construction::test::millimeters(built.getVertex(vertex)->point));
				return glm::length(glm::vec2{point.x, point.y} - aim) < within;
			};
			return near(wall.v0) || near(wall.v1);
		});
	};
	EXPECT_EQ(endsNear(turn, 0.3F), 1) << "the segment joining the bottom wall stays";
	EXPECT_EQ(endsNear(onTheSeam, 0.2F), 0) << "the segment refused is not built";
	buildEverything();
	EXPECT_EQ(construction::detectRooms(built).size(), 2U);
	EXPECT_TRUE(sealedApart({kWest, kEast}, kFarOutside));
}
