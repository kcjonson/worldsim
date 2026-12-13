#include "scenes/game/world/WorldPointer.h"
#include "scenes/game/world/construction/DrawingSystem.h"
#include "scenes/game/world/construction/DrawingSystemFixture.test.h"

#include <assets/ConstructionRegistry.h>
#include <construction/ConstructionValidator.h>
#include <construction/ConstructionWorld.h>
#include <construction/RoomDetection.h>
#include <construction/SeamClosure.h>
#include <construction/SnapEngine.h>
#include <construction/WallHostInvariant.test.h>
#include <nav/NavInputBuilder.h>
#include <nav/NavMesh.h>
#include <nav/PathQuery.h>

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

using world_sim::testing::DrawingWallChainTest;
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
			toasts.clear();
			drawing = std::make_unique<world_sim::DrawingSystem>(world_sim::DrawingSystem::Args{
				.world = &seen.world,
				.camera = &seen.camera,
				.navigation = nullptr,
				.callbacks = {.onToast = [this](const std::string& title, const std::string& message) {
					toasts.emplace_back(title, message);
				}}
			});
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
					const cedar::Vec2 at = geometry::dequantize(candidate);
					const double	  distance = std::hypot(static_cast<double>(at.x - point.x), static_cast<double>(at.y - point.y));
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
				const glm::vec2 at = turned(corner, degrees);
				firstRing.push_back(geometry::quantize(cedar::Vec2{at.x, at.y}));
			}
			geometry::Ring secondRing;
			for (const glm::vec2 corner : second) {
				secondRing.push_back(besideRing(turned(corner, degrees), firstRing));
			}
			construction::ConstructionWorld& built = drawing->world();
			const auto						 place = [&](const geometry::Ring& ring) {
				  const auto foundation = built.commitFoundation(ring, "Wood");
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
			const geometry::Ring& ring = drawing->world().get(foundation)->ring;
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
				.onOwnCorner = shown.wallHost == foundation && onInsetCorner(foundation, geometry::quantize(shown.snap->point)),
				.shownHost = shown.wallHost,
				.pointerNamed = construction::pointedFoundation(drawing->world(), cedar::Vec2{aimed.x, aimed.y}, snapping, {}),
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
			const geometry::Ring ring = drawing->world().get(foundation)->ring;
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
					const cedar::Vec2 at = geometry::dequantize(ring[corner]);
					clickRecording(
						foundation, glm::vec2{at.x, at.y} + kAimPixels[(aim + click * 3) % kAimCount] * metersPerPixel, walls.refusals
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
					const geometry::Vec2i64 wallStart = drawing->world().getVertex(wall.v0)->pos;
					const geometry::Vec2i64 wallEnd = drawing->world().getVertex(wall.v1)->pos;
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
			const geometry::Ring				 ring = drawing->world().get(foundation)->ring;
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
				const cedar::Vec2 at = geometry::dequantize(ring[corner]);
				const glm::vec2	  offset = aim ? kAimPixels[(*aim + click * 3) % kAimCount] * metersPerPixel : glm::vec2{0.0F, 0.0F};
				const glm::vec2	  aimed = glm::vec2{at.x, at.y} + offset;
				clickRecording(foundation, aimed, loop.refusals);
			}
			std::size_t added = 0;
			bool		hostedThere = true;
			for (const construction::WallSegment& wall : drawing->world().segments()) {
				if (std::ranges::find(before, wall.id) == before.end()) {
					++added;
					hostedThere = hostedThere && wall.hostFoundation == foundation;
					loop.onOwnCorners = loop.onOwnCorners && onInsetCorner(foundation, drawing->world().getVertex(wall.v0)->pos) &&
										onInsetCorner(foundation, drawing->world().getVertex(wall.v1)->pos);
				}
			}
			const world_sim::DrawingSnapshot open = drawing->snapshot();
			if (!open.points.empty()) {
				loop.onOwnCorners = loop.onOwnCorners && open.wallHost == foundation;
				for (const cedar::Vec2 point : open.points) {
					loop.onOwnCorners = loop.onOwnCorners && onInsetCorner(foundation, geometry::quantize(point));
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
	EXPECT_LT(drawing->snapshot().points.front().x, 0.0F);
	hover({5.0F, -2.0F});
	EXPECT_EQ(drawing->snapshot().wallHost, pair.second);
	EXPECT_GT(drawing->snapshot().points.front().x, 0.0F);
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
			const geometry::Vec2i64			 start = drawing->world().getVertex(wall.v0)->pos;
			const geometry::Vec2i64			 end = drawing->world().getVertex(wall.v1)->pos;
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
	ASSERT_EQ(drawing->snapshot().pointer->x, 0.0F);
	EXPECT_GT(drawing->snapshot().snap->point.x, 0.0F);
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
	EXPECT_LT(drawing->snapshot().snap->point.x, 0.0F);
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
		if (vertex.pos.x > 4000 && vertex.pos.y > 1000) {
			neighbourCorner = vertex.pos;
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
	EXPECT_NE(geometry::quantize(shown.snap->point), neighbourCorner);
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
								drawing->world(),
								construction::SeamWalls::Every,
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
				  const auto foundation = built.commitFoundation(corners, "Wood");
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
			input.polygons.push_back(nav::borderRing({-10000, -10000}, {10000, 10000}));
			nav::extractWalls(drawing->world(), assets::ConstructionRegistry::Get(), input.polygons, input.doors);
			nav::appendSeamClosures(drawing->world(), input.polygons);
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
				const cedar::Vec2 start = geometry::dequantize(built.getVertex(wall.v0)->pos);
				const cedar::Vec2 end = geometry::dequantize(built.getVertex(wall.v1)->pos);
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
					const glm::vec2	  at = turned(corner, degrees);
					geometry::Vec2i64 point = geometry::quantize(cedar::Vec2{at.x, at.y});
					for (const construction::FoundationId earlier : ids) {
						if (geometry::pointInPolygon(point, built.get(earlier)->ring) == geometry::PointInPolygon::Inside) {
							point = besideRing(at, built.get(earlier)->ring);
						}
					}
					placed[key] = point;
					ring.push_back(point);
				}
				const auto foundation = built.commitFoundation(ring, "Wood");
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
			const geometry::Ring ring = drawing->world().get(foundation)->ring;
			glm::vec2			 middle{0.0F, 0.0F};
			for (const geometry::Vec2i64& corner : ring) {
				const cedar::Vec2 at = geometry::dequantize(corner);
				middle += glm::vec2{at.x, at.y} / static_cast<float>(ring.size());
			}
			const float			 inward = 3.0F / (world_sim::testing::kPixelsPerMeter * seen.camera.zoom());
			std::vector<Refusal> refusals;
			const std::size_t	 before = drawing->world().segments().size();
			drawing->activateWallTool();
			for (std::size_t edge = 0; edge < ring.size(); ++edge) {
				for (const std::size_t corner : {edge, (edge + 1) % ring.size()}) {
					const cedar::Vec2 at = geometry::dequantize(ring[corner]);
					const glm::vec2	  point{at.x, at.y};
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
			const glm::vec2 at = turned({rectangle[0] + rectangle[2] / 2.0F, rectangle[1] + rectangle[3] / 2.0F}, degrees);
			return geometry::quantize(cedar::Vec2{at.x, at.y});
		}

		static constexpr float			   kTurns[] = {0.0F, 28.7F, 45.0F, 68.0F};
		static constexpr geometry::Vec2i64 kFarOutside{9000, 0};
		static constexpr geometry::Vec2i64 kOutside{0, 3500};
		static constexpr geometry::Vec2i64 kWest{-2000, 0};
		static constexpr geometry::Vec2i64 kEast{2000, 0};
	};

} // namespace

// Three walls on each square, drawn through the tool: every click taken, one room across the seam, and no way out
// through the two gaps where the top and bottom walls end 0.204 m apart.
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

// The west square walled whole and the east on three sides: two sealed rooms, a door in the seam wall joins them,
// and no door where the east walls' ends close against it. A light west wall and heavy east walls, so those
// ends meet the seam wall clear of its corners.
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
	const construction::ConstructionValidator validator(assets::ConstructionRegistry::Get().constraints(), drawing->world());
	const auto								  verdict = [&](float t) {
		   return validator.validateOpening(seamWall, t, "Door", "Wood", "Regular");
	};
	const bool runsUp = drawing->world().getVertex(drawing->world().getSegment(seamWall)->v0)->pos.y < 0;
	EXPECT_EQ(construction::validationReason(verdict(runsUp ? 0.765F : 0.235F).code), "opens onto a wall");
	ASSERT_TRUE(verdict(0.5F).ok()) << construction::validationReason(verdict(0.5F).code);
	ASSERT_NE(drawing->world().addOpening(seamWall, 0.5F, "Door", "Wood", "Regular"), construction::kInvalidOpening);
	buildEverything();
	const geometry::nav::NavMesh doored = mesh();
	EXPECT_TRUE(reachable(doored, kWest, kEast));
	EXPECT_FALSE(reachable(doored, kEast, kOutside));
}

// Both squares walled whole, back to back on the seam: two sealed rooms, the slot between the seam walls solid,
// and no door or window on the stretch they share, whether the opening or the second wall comes first.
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

	const construction::ConstructionValidator validator(assets::ConstructionRegistry::Get().constraints(), drawing->world());
	for (const construction::SegmentId seamWall : {westSeamWall, wallNear({0.1F, 0.0F})}) {
		for (const char* type : {"Door", "Window"}) {
			EXPECT_EQ(
				construction::validationReason(validator.validateOpening(seamWall, 0.5F, type, "Wood", "Regular").code), "opens onto a wall"
			);
		}
	}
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
		EXPECT_GT(drawing->snapshot().points.front().x, 0.0F);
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
		built.commitFoundation(std::vector<cedar::Vec2>{{-20.0F, -10.0F}, {20.0F, -10.0F}, {20.0F, 10.0F}, {-20.0F, 10.0F}}, "Wood");
	ASSERT_TRUE(foundation.ok());
	built.setState(foundation.id, construction::FoundationState::Built);
	const std::int64_t inset = assets::ConstructionRegistry::Get().getThicknessPreset("Wood", "Standard")->halfThicknessMm + 2;
	ASSERT_TRUE(
		built.commitSegment({-5000, -10000 + inset}, {5000, -10000 + inset}, "Wood", "Standard", foundation.id, built.version()).ok()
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
	EXPECT_LT(drawing->world().getVertex(wall.v0)->pos.x, 0);
}

// Foundations that meet at corners, walled whole one after another in every order, each in one loop, and the first
// and last orders again one edge at a time, at four turns: every wall taken, a sealed room on each foundation.
TEST_F(DrawingSeamRoomTest, FoundationsMeetingAtCornersAreWalledWholeInEveryOrder) {
	struct Layout {
		const char*						  name;
		std::vector<std::array<float, 4>> rectangles;
	};
	const std::vector<Layout> layouts{
		{"corner to corner", {{-4.0F, -4.0F, 4.0F, 4.0F}, {0.0F, 0.0F, 4.0F, 4.0F}}},
		{"two by two", {{-4.0F, -4.0F, 4.0F, 4.0F}, {0.0F, -4.0F, 4.0F, 4.0F}, {-4.0F, 0.0F, 4.0F, 4.0F}, {0.0F, 0.0F, 4.0F, 4.0F}}},
		{"three at a point", {{-4.0F, -4.0F, 4.0F, 4.0F}, {0.0F, -4.0F, 4.0F, 4.0F}, {-4.0F, 0.0F, 4.0F, 4.0F}}},
	};
	int worlds = 0;
	for (const Layout& layout : layouts) {
		for (const float degrees : kTurns) {
			std::vector<std::size_t> order(layout.rectangles.size());
			std::iota(order.begin(), order.end(), std::size_t{0});
			std::vector<std::vector<std::size_t>> orders;
			do {
				orders.push_back(order);
			} while (std::next_permutation(order.begin(), order.end()));
			for (std::size_t permutation = 0; permutation < orders.size(); ++permutation) {
				const bool firstOrLast = permutation == 0 || permutation + 1 == orders.size();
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
	EXPECT_EQ(worlds, 4 * ((2 + 2) + (24 + 2) + (6 + 2)));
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
// keeps the parallel clearance to the walls above and below it.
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

// A chain whose first wall converges on the seam at under 30 degrees, ending on the inset line, and whose second runs
// along the seam back to back with the neighbour's wall, is judged whole: taken drawn either way round, both walls
// stand, and no gap is left open across the seam.
TEST_F(DrawingSeamRoomTest, AChainConvergingOnTheSeamIsTakenDrawnEitherWayRound) {
	const glm::vec2 away{-1.0F, -1.898F};
	const glm::vec2 onTheSeam{-0.102F, 0.0F};
	const glm::vec2 alongTheSeam{-0.102F, 1.898F};
	ASSERT_LT(std::atan2(onTheSeam.x - away.x, onTheSeam.y - away.y), glm::radians(30.0F));
	for (const bool fromTheFarEnd : {false, true}) {
		SCOPED_TRACE(fromTheFarEnd ? "drawn from along the seam" : "drawn toward the seam");
		squares();
		ASSERT_TRUE(chain({{0.0F, -2.0F}, {4.0F, -2.0F}, {4.0F, 2.0F}, {0.0F, 2.0F}, {0.0F, -2.0F}}).empty());
		const std::size_t			   before = drawing->world().segments().size();
		const std::vector<std::string> refused =
			fromTheFarEnd ? chain({alongTheSeam, onTheSeam, away}) : chain({away, onTheSeam, alongTheSeam});
		EXPECT_TRUE(refused.empty()) << refused.front();
		EXPECT_EQ(drawing->world().segments().size(), before + 2U);
		EXPECT_TRUE(
			construction::seamState(
				drawing->world(), construction::SeamWalls::Every, assets::ConstructionRegistry::Get().constraints().minParallelClearanceMm
			)
				.unclosed.empty()
		);
	}
}

// A closure that only the built walls have, its free end a junction once a blueprint beside it is counted, is never
// judged against a door: a built door it reaches wins, and nav leaves its fill out so the door stays a doorway.
TEST_F(DrawingSeamRoomTest, AFillReachingABuiltDoorIsLeftOutOfNav) {
	const Pair						 pair = squares();
	construction::ConstructionWorld& built = drawing->world();
	const auto commit = [&built](geometry::Vec2i64 from, geometry::Vec2i64 to, construction::FoundationId host, bool asBuilt) {
		const auto result = built.commitSegment(from, to, "Wood", "Standard", host, built.version());
		EXPECT_TRUE(result.ok());
		for (const construction::SegmentId id : result.createdSegments) {
			if (asBuilt) {
				built.setSegmentState(id, construction::FoundationState::Built);
			}
		}
		return result.id;
	};
	const construction::SegmentId seamWall = commit({-102, -1898}, {-102, 1898}, pair.first, true);
	commit({2000, -759}, {102, -759}, pair.second, true);
	commit({102, -759}, {2000, 600}, pair.second, false);
	const construction::ConstructionValidator validator(assets::ConstructionRegistry::Get().constraints(), built);
	ASSERT_TRUE(validator.validateOpening(seamWall, 0.3F, "Door", "Wood", "Regular").ok())
		<< "every wall counted, nothing closes on the door";
	const construction::OpeningId door = built.addOpening(seamWall, 0.3F, "Door", "Wood", "Regular");
	ASSERT_NE(door, construction::kInvalidOpening);
	built.setOpeningState(door, construction::FoundationState::Built);

	const std::vector<construction::SeamClosure> closures = construction::seamClosures(built, construction::SeamWalls::Built);
	ASSERT_EQ(closures.size(), 1U);
	EXPECT_EQ(closures.front().shape, construction::SeamClosureShape::EndToWallSide);
	std::vector<geometry::nav::NavInputPolygon> polygons;
	nav::appendSeamClosures(built, polygons);
	EXPECT_TRUE(polygons.empty()) << "the fill on the door's span is left out";
}
