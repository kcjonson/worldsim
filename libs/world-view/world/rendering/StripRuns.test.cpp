// The draw path for parts items (rotatable-placed-items 9.1, 9.2, 10, 15) and walls (walls-with-height 8.3): depth
// strips placed through the RunPlanner with their layout's or graph's orders reserved, merged into ranged draws at each
// close, item views released when nothing wants them, and a selected item's outline drawn in pieces at its strips. The
// stream here is what emitSorted walks: strips of real layouts and of real wall views, and colonists, which close every
// open run where they sort (flushRuns).

#include "world/rendering/ItemViewIndex.h"
#include <construction/ConstructionPoints.test.h>
#include "world/rendering/RunPlanner.h"
#include "world/rendering/SelectionOutline.h"
#include "world/rendering/StripRuns.h"
#include "world/rendering/WallView.h"

#include <assets/ConstructionRegistry.h>
#include <assets/ItemView.h>
#include <assets/PartsAsset.test.h>
#include <assets/ViewConfig.h>
#include <construction/ConstructionWorld.h>
#include <construction/WallShape.h>

#include <gtest/gtest.h>
#include <test-support/RepoRoot.h>

#include <algorithm>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <vector>
#include <construction/StructureFrame.h>
#include <world/coordinates/WorldPointTestSupport.h>

namespace {

	using namespace assets::parts_fixtures;

	constexpr float kPixelsPerMeter = 32.0F;
	constexpr int	kViewportWidth = 4000;
	constexpr int	kViewportHeight = 3000;

	// Template meshes take planner ids below this, as template slots do in emitSorted.
	constexpr uint32_t kTemplateSlots = 16;

	struct Run {
		uint32_t							view = worldview::kNotAView;
		uint32_t							layout = 0;
		uint32_t							strip = 0;
		uint32_t							wallGraph = assets::kNotAWall;
		uint16_t							wallChunk = 0;
		bool								itemsApart = false;
		std::vector<cedar::InstanceData> instances;
	};

	struct Item {
		const assets::ItemLayout* layout = nullptr;
		glm::vec2				  position{0.0F, 0.0F};
	};

	// A wall graph's view and its origin, as emitSorted has them from the wall views.
	struct Wall {
		worldview::WallView view;
		glm::vec2			origin{0.0F, 0.0F};
		uint32_t			graph = 0;
	};

	// An upright of the stream: an item's strip, a wall's strip, a template entity (a tree: its mesh id and a 1 m box
	// at `position`), or a colonist walking (none of them: an animated entity, which closes the open runs).
	struct Entry {
		float		anchorY = 0.0F;
		const Item* item = nullptr;
		uint32_t	strip = 0;
		int			templateMesh = -1;
		glm::vec2	position{0.0F, 0.0F};
		const Wall* wall = nullptr;
	};

	// One draw: `strips` consecutive strips of a view from `firstStrip`, over `instances` items; the same of a wall
	// graph (`wall` set, view kNotAView); or a template run (view kNotAView, firstStrip its mesh).
	struct ItemDraw {
		uint32_t view = 0;
		uint32_t firstStrip = 0;
		uint32_t strips = 0;
		size_t	 instances = 0;
		uint32_t planner = 0; // the planner's draw index of its first run
		uint32_t wall = assets::kNotAWall;
	};

	// The strips of a wall that draw something, as the stream brings them.
	std::vector<Entry> stripsOf(const Wall& wall) {
		std::vector<Entry> entries;
		for (uint32_t strip = 0; strip < wall.view.strips.size(); ++strip) {
			if (wall.view.strips[strip].range.indexCount > 0) {
				entries.push_back({.anchorY = wall.origin.y + wall.view.strips[strip].range.anchorLocalY, .strip = strip, .wall = &wall});
			}
		}
		return entries;
	}

	std::vector<Entry> stripsOf(const Item& item) {
		std::vector<Entry> entries;
		for (uint32_t strip = 0; strip < item.layout->layout.strips.size(); ++strip) {
			entries.push_back({.anchorY = item.position.y + item.layout->layout.strips[strip].anchorLocalY, .item = &item, .strip = strip});
		}
		return entries;
	}

	// The stretch of a wall graph's cut a stream holds, as WallViews::streamedStrips gives it, and its first strip's
	// planner mesh id once the walk has numbered it.
	struct WallStretch {
		uint32_t first = 0;
		uint32_t last = 0;
		bool	 numbered = false;
		uint32_t firstMesh = 0;

		[[nodiscard]] uint32_t count() const { return last - first + 1; }
	};

	// Walks a stream as emitSorted does and returns the draws, in the order drawn. The planner is sized from the
	// strips in the stream: an item's every strip, and of a wall graph the stretch of its cut from the first of its
	// entries to the last, since the game's stream holds every strip of a stretch and the walk drops the ones that draw
	// nothing before it places them. Each layout numbers its strips' mesh ids from kTemplateSlots on at its first
	// strip, and each wall graph its stretch's. `colonists` takes, per colonist in the order they sort, how many draws
	// came before him. The run slots start as `slotsHeld` left them (the wall chunk each held the frame before), and a
	// run that is not a wall's takes its slot as emitSorted does, leaving that chunk in it.
	std::vector<ItemDraw>
	drawStream(std::vector<Entry> entries, std::vector<size_t>* colonists = nullptr, const std::vector<uint16_t>& slotsHeld = {}) {
		std::stable_sort(entries.begin(), entries.end(), [](const Entry& left, const Entry& right) { return left.anchorY < right.anchorY; });
		std::map<uint32_t, WallStretch> wallStretches; // by graph
		uint32_t						stripsInStream = 0;
		for (const Entry& entry : entries) {
			stripsInStream += entry.item != nullptr ? 1U : 0U;
			if (entry.wall != nullptr) {
				const WallStretch start{.first = entry.strip, .last = entry.strip};
				WallStretch&	  stretch = wallStretches.try_emplace(entry.wall->graph, start).first->second;
				stretch.first = std::min(stretch.first, entry.strip);
				stretch.last = std::max(stretch.last, entry.strip);
			}
		}
		for (const auto& [graph, stretch] : wallStretches) {
			stripsInStream += stretch.count();
		}
		worldview::RunPlanner planner;
		planner.beginFrame(kViewportWidth, kViewportHeight, kTemplateSlots + stripsInStream);
		worldview::ItemViewIndex		views;
		(void)views.follow(assets::AssetRegistry::Get().generation());
		uint32_t						nextMesh = kTemplateSlots;
		std::vector<Run>				runs;
		for (const uint16_t chunk : slotsHeld) {
			runs.push_back({.wallChunk = chunk});
		}
		uint32_t						runCount = 0;
		std::vector<worldview::RunSpan> spans;
		std::vector<ItemDraw>			draws;

		const auto close = [&]() {
			const std::span<const uint32_t> closing = planner.close();
			for (const uint32_t index : closing) {
				if (runs[index].view != worldview::kNotAView) {
					runs[index].itemsApart = !views.frameOf(runs[index].layout).itemsMeet;
				}
			}
			worldview::spanRuns(planner, closing, runs, spans);
			for (const worldview::RunSpan& span : spans) {
				const Run& run = runs[closing[span.first]];
				draws.push_back({
					.view = run.view,
					.firstStrip = run.strip,
					.strips = span.count,
					.instances = run.instances.size(),
					.planner = closing[span.first],
					.wall = run.wallGraph,
				});
				for (uint32_t i = 0; i < span.count; ++i) {
					runs[closing[span.first + i]].instances.clear();
				}
			}
		};

		const auto open = [&](uint32_t runIndex, uint32_t view, uint32_t layout, uint32_t strip) {
			if (runIndex == runCount) {
				if (runCount == runs.size()) {
					runs.emplace_back();
				}
				Run& run = runs[runCount++];
				run.view = view;
				run.layout = layout;
				run.strip = strip;
				run.wallGraph = assets::kNotAWall;
				run.itemsApart = false;
			}
		};

		for (const Entry& entry : entries) {
			if (entry.templateMesh >= 0) {
				const cedar::Vec2 position{entry.position.x, entry.position.y};
				const uint32_t		   runIndex = planner.place(
					  static_cast<uint32_t>(entry.templateMesh),
					  planner.cellsOf((position - cedar::Vec2{0.5F, 1.0F}) * kPixelsPerMeter, (position + cedar::Vec2{0.5F, 0.0F}) * kPixelsPerMeter),
					  false
				  );
				open(runIndex, worldview::kNotAView, 0, static_cast<uint32_t>(entry.templateMesh));
				runs[runIndex].instances.emplace_back(position, 0.0F, 1.0F, cedar::Vec4{1.0F, 1.0F, 1.0F, 1.0F});
				continue;
			}
			if (entry.wall != nullptr) {
				const Wall&	 wall = *entry.wall;
				WallStretch& stretch = wallStretches.at(wall.graph);
				if (!stretch.numbered) {
					stretch.numbered = true;
					stretch.firstMesh = nextMesh;
					planner.reserveOrders(nextMesh, stretch.count());
					nextMesh += stretch.count();
				}
				const worldview::WallViewStrip& strip = wall.view.strips[entry.strip];
				const cedar::Vec2				position{wall.origin.x, wall.origin.y};
				const cedar::Vec2				pixelMin = (position + cedar::Vec2{strip.range.minX, strip.range.minY}) * kPixelsPerMeter;
				const cedar::Vec2				pixelMax = (position + cedar::Vec2{strip.range.maxX, strip.range.maxY}) * kPixelsPerMeter;
				const uint32_t runIndex =
					planner.place(stretch.firstMesh + (entry.strip - stretch.first), planner.cellsOf(pixelMin, pixelMax), false);
				if (runIndex == runCount) {
					if (runCount == runs.size()) {
						runs.emplace_back();
					}
					runs[runCount] = Run{.strip = entry.strip, .wallGraph = wall.graph, .wallChunk = strip.chunk};
					++runCount;
				}
				runs[runIndex].instances.emplace_back(position, 0.0F, 1.0F, cedar::Vec4{1.0F, 1.0F, 1.0F, 1.0F});
				continue;
			}
			if (entry.item == nullptr) {
				close();
				if (colonists != nullptr) {
					colonists->push_back(draws.size());
				}
				continue;
			}
			const assets::ItemLayout& layout = *entry.item->layout;
			worldview::LayoutFrame*	  settled = nullptr;
			if (views.settle(layout, 1, nextMesh, settled)) {
				settled->view = layout.id;
				// The view's strips carry the layout's boxes (ItemView.test), so the layout stands in for the view here.
				std::vector<assets::ViewStrip> viewStrips;
				for (const assets::ItemStrip& strip : layout.layout.strips) {
					viewStrips.push_back({.minX = strip.minX, .maxX = strip.maxX, .minY = strip.minY, .maxY = strip.maxY});
				}
				worldview::ItemViewIndex::measure(*settled, viewStrips);
				planner.reserveOrders(settled->firstMesh, static_cast<uint32_t>(layout.layout.strips.size()));
			}
			if (entry.strip == 0) {
				worldview::ItemViewIndex::noteItem(*settled, entry.item->position);
			}
			const assets::ItemStrip& box = layout.layout.strips[entry.strip];
			const cedar::Vec2	 position{entry.item->position.x, entry.item->position.y};
			const cedar::Vec2	 pixelMin = (position + cedar::Vec2{box.minX, box.minY}) * kPixelsPerMeter;
			const cedar::Vec2	 pixelMax = (position + cedar::Vec2{box.maxX, box.maxY}) * kPixelsPerMeter;
			const uint32_t			 runIndex = planner.place(settled->firstMesh + entry.strip, planner.cellsOf(pixelMin, pixelMax), false);
			open(runIndex, layout.id, layout.id, entry.strip);
			runs[runIndex].instances.emplace_back(position, 0.0F, 1.0F, cedar::Vec4{1.0F, 1.0F, 1.0F, 1.0F});
		}
		close();
		return draws;
	}

	class ItemStripDrawTest : public PartsTest {
	  protected:
		void SetUp() override {
			PartsTest::SetUp();
			writeDef("Bench", "<parts>" + block("bench", -1.5F, -0.5F, 1.5F, 0.5F, 0.0F, 0.8F) + "</parts><placements>" + place("bench") + "</placements>");
			ASSERT_NE(load("Bench"), nullptr);
			bench = assets::AssetRegistry::Get().templateId("Bench", {});
			ASSERT_NE(bench, 0U);
		}

		const assets::ItemLayout* layoutAt(double degrees) const {
			return assets::AssetRegistry::Get().stripLayout(bench, assets::turnQuantaFromDegrees(degrees));
		}

		uint32_t bench = 0;
	};

	// Walls beside what they sort with (walls-with-height 8.3): a built graph's view at the reference level, its strips
	// in the stream at their anchors.
	class WallStripDrawTest : public ItemStripDrawTest {
	  protected:
		void SetUp() override {
			ItemStripDrawTest::SetUp();
			assets::ConstructionRegistry::Get().clear();
			ASSERT_TRUE(assets::ConstructionRegistry::Get().load((test_support::repoRoot() / "assets" / "config" / "construction").string()));
			const assets::ViewConfigRead read = assets::readViewConfig(test_support::repoRoot() / "assets" / "config", "rendering/view.xml");
			ASSERT_TRUE(read.config.has_value());
			config = *read.config;
		}
		void TearDown() override {
			assets::ConstructionRegistry::Get().clear();
			ItemStripDrawTest::TearDown();
		}

		construction::SegmentId builtWall(geometry::Vec2i64 from, geometry::Vec2i64 to) {
			const construction::SegmentCommitResult result =
				world.commitSegment(construction::test::at(from), construction::test::at(to), "Wood", "Standard", construction::kInvalidFoundation, world.version());
			EXPECT_TRUE(result.ok());
			world.setSegmentState(result.id, construction::FoundationState::Built);
			return result.id;
		}

		/// The world's one graph, every wall of it built. Its origin is moved by `kAway`, into the planner's viewport.
		/// A wall in `halfHeight` stands half as tall as the rest, which the full-height look shows.
		Wall wallGraph(const std::set<construction::SegmentId>& halfHeight = {}) {
			const std::vector<construction::WallGraphShape> shapes = construction::wallGraphShapes(world, construction::piecesInReach(world, world::Frame::at(world::test::origin())), config.walls.taperFraction);
			EXPECT_EQ(shapes.size(), 1U);
			worldview::WallBuild build;
			build.shape = shapes.front();
			std::vector<std::uint16_t> steps;
			for (const construction::SegmentId segment : build.shape.segments) {
				steps.push_back(halfHeight.contains(segment) ? 1 : 2);
			}
			build.fullHeightSteps = 2;
			build.regions = construction::wallRegions(build.shape, steps);
			build.config = config;
			build.wallLift = worldview::wallLiftFor(halfHeight.empty() ? worldview::WallLook::ShortWalls : worldview::WallLook::FullHeight, config);
			build.pixelsPerMeter = 24.0F;
			build.wallHeightMeters = assets::ConstructionRegistry::Get().constraints().wallHeightMeters;
			build.segmentColors.assign(build.shape.segments.size(), cedar::Color{0.6F, 0.45F, 0.3F, 1.0F});
			build.openingStyle = assets::ConstructionRegistry::Get().rendering().opening;
			build.strips = std::make_shared<const assets::StripCut>(worldview::wallStripCut(build.shape, config));
			Wall wall{.view = worldview::buildWallView(build)};
			EXPECT_TRUE(wall.view.error.empty()) << wall.view.error;
			wall.origin = kAway + glm::vec2{static_cast<float>(build.shape.origin.x) * 0.001F, static_cast<float>(build.shape.origin.y) * 0.001F};
			return wall;
		}

		/// A strip's box on the ground plane of the screen, in the stream's metres.
		static bool meets(const Wall& wall, uint32_t strip, glm::vec2 boxMin, glm::vec2 boxMax) {
			const assets::ViewStrip& range = wall.view.strips[strip].range;
			return wall.origin.x + range.minX < boxMax.x && wall.origin.x + range.maxX > boxMin.x && wall.origin.y + range.minY < boxMax.y &&
				   wall.origin.y + range.maxY > boxMin.y;
		}

		/// Where a plan point of the wall's world stands in the stream.
		static constexpr glm::vec2 kAway{40.0F, 40.0F};

		construction::ConstructionWorld world;
		assets::ViewConfig				config;
	};

} // namespace

TEST_F(ItemStripDrawTest, OneItemOverlappingNothingIsOneDrawAtEveryTurn) {
	for (int degrees = 0; degrees < 360; degrees += 5) {
		const Item					item{.layout = layoutAt(degrees), .position = {40.0F, 40.0F}};
		const std::vector<ItemDraw> draws = drawStream(stripsOf(item));
		ASSERT_EQ(draws.size(), 1U) << degrees << " degrees, " << item.layout->layout.strips.size() << " strips";
		EXPECT_EQ(draws.front().firstStrip, 0U);
		EXPECT_EQ(draws.front().strips, item.layout->layout.strips.size()) << "every strip in one ranged draw";
	}
	const Item westward{.layout = layoutAt(315.0), .position = {40.0F, 40.0F}};
	EXPECT_EQ(westward.layout->layout.strips.size(), 31U);
	EXPECT_EQ(drawStream(stripsOf(westward)).size(), 1U) << "anchors falling to the right of the southern corner";
}

TEST_F(ItemStripDrawTest, AnItemOnRunSlotsThatHeldWallChunksIsStillOneDraw) {
	const Item			  item{.layout = layoutAt(30.0), .position = {40.0F, 40.0F}};
	std::vector<uint16_t> slotsHeld;
	for (size_t slot = 0; slot < item.layout->layout.strips.size(); ++slot) {
		slotsHeld.push_back(static_cast<uint16_t>(slot % 3));
	}
	ASSERT_GT(slotsHeld.size(), 3U);
	const std::vector<ItemDraw> draws = drawStream(stripsOf(item), nullptr, slotsHeld);
	ASSERT_EQ(draws.size(), 1U) << "a wall's chunk left in a slot splits no item";
	EXPECT_EQ(draws.front().strips, item.layout->layout.strips.size());
}

TEST_F(ItemStripDrawTest, TenItemsOfOneDefAtOneTurnAreOneDraw) {
	std::vector<Item> items;
	for (int i = 0; i < 10; ++i) {
		items.push_back({.layout = layoutAt(45.0), .position = {10.0F + (5.0F * static_cast<float>(i)), 40.0F + (0.3F * static_cast<float>(i % 3))}});
	}
	std::vector<Entry> entries;
	for (const Item& item : items) {
		const std::vector<Entry> strips = stripsOf(item);
		entries.insert(entries.end(), strips.begin(), strips.end());
	}
	const std::vector<ItemDraw> draws = drawStream(entries);
	ASSERT_EQ(draws.size(), 1U);
	EXPECT_EQ(draws.front().instances, 10U);
	EXPECT_EQ(draws.front().strips, 31U);
}

// A colonist closes the open runs where he sorts: the item's strips that sort before him draw in one ranged draw, the
// rest in another, wherever he stands, and nowhere else.
TEST_F(ItemStripDrawTest, AColonistAmongTheStripsSplitsTheItemWhereHeSortsAndNowhereElse) {
	const Item				 item{.layout = layoutAt(45.0), .position = {40.0F, 40.0F}};
	const std::vector<Entry> strips = stripsOf(item);
	ASSERT_EQ(strips.size(), 31U);
	for (const uint32_t before : {1U, 10U, 15U, 25U}) {
		ASSERT_LT(strips[before - 1].anchorY, strips[before].anchorY) << "room between them for him";
		const float		   between = (strips[before - 1].anchorY + strips[before].anchorY) / 2.0F;
		std::vector<Entry> entries = strips;
		entries.push_back({.anchorY = between});
		const std::vector<ItemDraw> draws = drawStream(entries);
		ASSERT_EQ(draws.size(), 2U) << "colonist after strip " << before - 1;
		EXPECT_EQ(draws[0].firstStrip, 0U);
		EXPECT_EQ(draws[0].strips, before) << "everything behind him, before him";
		EXPECT_EQ(draws[1].firstStrip, before);
		EXPECT_EQ(draws[1].strips, 31U - before);
	}
	std::vector<Entry> behind = strips;
	behind.push_back({.anchorY = strips.front().anchorY - 1.0F});
	EXPECT_EQ(drawStream(behind).size(), 1U) << "a colonist north of the whole item";
	std::vector<Entry> inFront = strips;
	inFront.push_back({.anchorY = strips.back().anchorY + 1.0F});
	EXPECT_EQ(drawStream(inFront).size(), 1U) << "a colonist south of the whole item";
}

// Two items whose drawings overlap draw in depth order: a stool-sized box in front of the bench's high end opens its own
// draw after the bench's strips behind it.
TEST_F(ItemStripDrawTest, AnItemInFrontOfAnotherDrawsAfterTheStripsBehindIt) {
	writeDef("Box", "<parts>" + block("box", -0.25F, -0.25F, 0.25F, 0.25F, 0.0F, 0.5F) + "</parts><placements>" + place("box") + "</placements>");
	ASSERT_NE(load("Box"), nullptr);
	assets::AssetRegistry& registry = assets::AssetRegistry::Get();
	bench = registry.templateId("Bench", {});
	const Item benchItem{.layout = layoutAt(45.0), .position = {40.0F, 40.0F}};
	// At 45 degrees the bench's high end is its left end, to the north-west; its front edge runs y = x + 0.707 from
	// the pivot, so at x = -1.06 it is at y = -0.35, and the box stands 0.7 m south of that.
	const Item boxItem{.layout = registry.stripLayout(registry.templateId("Box", {}), 0), .position = {38.94F, 40.35F}};
	std::vector<Entry> entries = stripsOf(benchItem);
	const std::vector<Entry> box = stripsOf(boxItem);
	entries.insert(entries.end(), box.begin(), box.end());
	const std::vector<ItemDraw> draws = drawStream(entries);
	uint32_t benchStripsBeforeBox = 0;
	bool	 sawBox = false;
	for (const ItemDraw& draw : draws) {
		if (draw.view == boxItem.layout->id) {
			sawBox = true;
		} else if (!sawBox) {
			benchStripsBeforeBox += draw.strips;
		}
	}
	ASSERT_TRUE(sawBox);
	uint32_t behindBox = 0;
	for (const Entry& strip : stripsOf(benchItem)) {
		behindBox += strip.anchorY < box.front().anchorY ? 1U : 0U;
	}
	EXPECT_GE(benchStripsBeforeBox, behindBox) << "every bench strip behind the box draws before it";
	EXPECT_LE(draws.size(), 3U) << "the bench splits at most once round the box";
}

// Two items of one view whose boxes meet on the screen are never drawn by a ranged draw over both: merged, each item's
// strips would draw together, the north item's whole drawing before any of the south one's.
TEST_F(ItemStripDrawTest, ItemsOfOneViewThatMeetOnScreenAreNotMergedAcrossEachOther) {
	// Two benches at 45 degrees, 1.1 m apart square to their long sides (their colliders 0.1 m apart) and staggered
	// 1 m along them.
	const glm::vec2 along{0.7071F, 0.7071F};
	const glm::vec2 across{-0.7071F, 0.7071F};
	const Item		north{.layout = layoutAt(45.0), .position = {40.0F, 40.0F}};
	const Item		south{.layout = layoutAt(45.0), .position = glm::vec2{40.0F, 40.0F} + (1.1F * across) + along};
	std::vector<Entry> entries = stripsOf(north);
	const std::vector<Entry> other = stripsOf(south);
	entries.insert(entries.end(), other.begin(), other.end());
	const std::vector<ItemDraw> draws = drawStream(entries);
	uint32_t					stripsDrawn = 0;
	for (const ItemDraw& draw : draws) {
		if (draw.instances > 1) {
			EXPECT_EQ(draw.instances, 2U);
			EXPECT_EQ(draw.strips, 1U) << "a run of both items is drawn alone";
		}
		stripsDrawn += draw.strips * static_cast<uint32_t>(draw.instances);
	}
	EXPECT_EQ(stripsDrawn, 62U) << "every strip of both drawn once";
	EXPECT_GT(draws.size(), 1U);
}

// With no parts item in the stream the path is the planner's alone: template runs and a colonist give one draw a
// run, in the order the planner closes them, with the same draw indices.
TEST_F(ItemStripDrawTest, AStreamWithoutItemsDrawsTheRunsThePlannerAloneGives) {
	std::vector<Entry> entries;
	for (int i = 0; i < 12; ++i) {
		entries.push_back({.anchorY = static_cast<float>(i) * 0.4F, .templateMesh = i % 3, .position = {5.0F + (static_cast<float>(i % 4) * 0.6F), static_cast<float>(i) * 0.4F}});
	}
	entries.push_back({.anchorY = 2.1F}); // a colonist walking
	const std::vector<ItemDraw> draws = drawStream(entries);

	std::vector<Entry> sorted = entries;
	std::stable_sort(sorted.begin(), sorted.end(), [](const Entry& left, const Entry& right) { return left.anchorY < right.anchorY; });
	worldview::RunPlanner planner;
	planner.beginFrame(kViewportWidth, kViewportHeight, kTemplateSlots);
	std::vector<uint32_t> expected;
	for (const Entry& entry : sorted) {
		if (entry.templateMesh < 0) {
			const std::span<const uint32_t> closing = planner.close();
			expected.insert(expected.end(), closing.begin(), closing.end());
			continue;
		}
		const cedar::Vec2 position{entry.position.x, entry.position.y};
		(void)planner.place(
			static_cast<uint32_t>(entry.templateMesh),
			planner.cellsOf((position - cedar::Vec2{0.5F, 1.0F}) * kPixelsPerMeter, (position + cedar::Vec2{0.5F, 0.0F}) * kPixelsPerMeter), false
		);
	}
	const std::span<const uint32_t> closing = planner.close();
	expected.insert(expected.end(), closing.begin(), closing.end());

	ASSERT_EQ(draws.size(), expected.size());
	for (size_t i = 0; i < draws.size(); ++i) {
		EXPECT_EQ(draws[i].view, worldview::kNotAView);
		EXPECT_EQ(draws[i].strips, 1U) << "template runs never merge";
		EXPECT_EQ(draws[i].planner, expected[i]) << "draw " << i;
	}
	EXPECT_GT(planner.splits(), 0U) << "the trees overlap, so the stream has layers to keep in order";
}

// The selection outline of a 45-degree bench (rotatable-placed-items 15): with nothing sorting among its strips it is
// one draw; each upright that sorts among them and whose box meets the outline adds one, an upright whose box is
// elsewhere on the screen adds none, and one whose box isn't known (an animated colonist) is taken to meet it.
TEST_F(ItemStripDrawTest, ATurnedItemsOutlineIsOneDrawUnlessSomethingMeetingItSortsAmongItsStrips) {
	const assets::ItemLayout*	  layout = layoutAt(45.0);
	const assets::ItemSilhouette* silhouette = assets::AssetRegistry::Get().itemSilhouette(bench, layout->turnQuanta);
	ASSERT_NE(silhouette, nullptr);
	const glm::vec2 at{40.0F, 40.0F};
	const auto		pixels = [](glm::vec2 point) { return cedar::Vec2{point.x * kPixelsPerMeter, point.y * kPixelsPerMeter}; };

	std::vector<float>				  anchors;
	std::vector<worldview::ScreenBox> boxes;
	for (size_t strip = 0; strip < layout->layout.strips.size(); ++strip) {
		worldview::ScreenBox box{.min = {1.0e9F, 1.0e9F}, .max = {-1.0e9F, -1.0e9F}};
		for (const std::vector<glm::vec2>& line : silhouette->stripLines[strip]) {
			for (const glm::vec2& point : line) {
				const cedar::Vec2 pixel = pixels(at + point);
				box.min = {std::min(box.min.x, pixel.x), std::min(box.min.y, pixel.y)};
				box.max = {std::max(box.max.x, pixel.x), std::max(box.max.y, pixel.y)};
			}
		}
		anchors.push_back(at.y + layout->layout.strips[strip].anchorLocalY);
		boxes.push_back(box);
	}
	const auto stripBox = [&](size_t strip, glm::vec2 offset) {
		const assets::ItemStrip& box = layout->layout.strips[strip];
		return worldview::ScreenBox{.min = pixels(at + offset + glm::vec2{box.minX, box.minY}), .max = pixels(at + offset + glm::vec2{box.maxX, box.maxY})};
	};
	size_t between = 0; // a gap in the anchors halfway along
	for (size_t strip = anchors.size() / 2; strip + 1 < anchors.size(); ++strip) {
		if (anchors[strip] < anchors[strip + 1]) {
			between = strip;
			break;
		}
	}
	ASSERT_GT(between, 0U);
	const float betweenAnchor = (anchors[between] + anchors[between + 1]) * 0.5F;

	struct Upright {
		float							   anchorY = 0.0F;
		std::optional<worldview::ScreenBox> box;
		bool							   own = false;
	};
	const auto drawsWith = [&](const std::vector<Upright>& others) {
		std::vector<Upright> stream;
		for (size_t strip = 0; strip < anchors.size(); ++strip) {
			stream.push_back({.anchorY = anchors[strip], .box = stripBox(strip, {0.0F, 0.0F}), .own = true});
		}
		stream.insert(stream.end(), others.begin(), others.end());
		std::stable_sort(stream.begin(), stream.end(), [](const Upright& left, const Upright& right) { return left.anchorY < right.anchorY; });
		worldview::OutlineCursor cursor;
		cursor.begin(anchors, boxes, false);
		size_t draws = 0;
		size_t pieces = 0;
		for (const Upright& upright : stream) {
			const size_t count = cursor.before(upright.anchorY, upright.box, upright.own);
			draws += count > 0 ? 1 : 0;
			pieces += count;
		}
		const size_t left = cursor.remaining();
		draws += left > 0 ? 1 : 0;
		EXPECT_EQ(pieces + left, anchors.size()) << "every piece drawn once";
		return draws;
	};

	EXPECT_EQ(drawsWith({}), 1U);
	const Upright meeting{.anchorY = betweenAnchor, .box = stripBox(between, {0.0F, 0.0F})};
	EXPECT_EQ(drawsWith({meeting}), 2U);
	EXPECT_EQ(drawsWith({{.anchorY = betweenAnchor, .box = stripBox(between, {100.0F, 0.0F})}}), 1U) << "far to the east";
	EXPECT_EQ(drawsWith({{.anchorY = betweenAnchor, .box = std::nullopt}}), 2U) << "a colonist";
	EXPECT_EQ(drawsWith({meeting, {.anchorY = anchors.back() + 1.0F, .box = stripBox(0, {0.0F, 0.0F})}}), 2U) << "one in front of every strip adds nothing";
	EXPECT_EQ(drawsWith({{.anchorY = anchors.front() - 1.0F, .box = stripBox(0, {0.0F, 0.0F})}}), 1U) << "nor one behind them all";
	const Upright earlier{.anchorY = (anchors[2] + anchors[between]) * 0.5F, .box = stripBox(2, {0.0F, 0.0F})};
	if (anchors[2] < earlier.anchorY && earlier.anchorY < anchors[between]) {
		EXPECT_EQ(drawsWith({earlier, meeting}), 3U);
	}
}

// A registry clear starts template ids and layouts over, so what was kept by them is dropped.
TEST_F(ItemStripDrawTest, ViewsAndLayoutFramesAreDroppedWhenTheRegistryClears) {
	worldview::ItemViewIndex views;
	assets::AssetRegistry&	 registry = assets::AssetRegistry::Get();
	EXPECT_FALSE(views.follow(registry.generation())) << "nothing to drop the first time";
	EXPECT_TRUE(views.viewSlot(bench, 4500, 0, true, 1).second);
	EXPECT_FALSE(views.viewSlot(bench, 4500, 0, true, 1).second) << "kept";
	uint32_t				nextMesh = 0;
	worldview::LayoutFrame* frame = nullptr;
	EXPECT_TRUE(views.settle(*layoutAt(45.0), 1, nextMesh, frame));
	EXPECT_FALSE(views.follow(registry.generation())) << "the same generation keeps them";
	EXPECT_EQ(views.viewCount(), 1U);

	ASSERT_NE(load("Bench"), nullptr);
	EXPECT_TRUE(views.follow(registry.generation())) << "a clear drops them";
	EXPECT_EQ(views.viewCount(), 0U);
	EXPECT_TRUE(views.viewSlot(registry.templateId("Bench", {}), 4500, 0, true, 1).second) << "a view is made again for the new ids";
}

// The release rule (rotatable-placed-items 10): a finer view not drawn for the eviction span goes; a reference view
// goes only when it is also stale and no installed item stands at its template and turn. A view never ready goes
// once nothing has wanted it for the span. Slots are handed out again, so placing, turning, and removing items
// doesn't grow the slots without bound.
TEST_F(ItemStripDrawTest, ViewsNothingWantsAreReleasedAndTheirSlotsHandedOutAgain) {
	using worldview::ViewState;
	constexpr uint64_t		 kEvict = 100;
	worldview::ItemViewIndex views;
	(void)views.follow(assets::AssetRegistry::Get().generation());
	bool		standing = true; // an item stands at (bench, 45 degrees)
	const auto	kept = [&](uint32_t templateId, uint32_t turnQuanta) { return standing && templateId == bench && turnQuanta == 4500; };
	const auto	inStream = [&](uint32_t slot) {
		 views.view(slot).streamWanted = true;
		 return slot;
	};
	const auto reference = inStream(views.viewSlot(bench, 4500, 1, true, 1).first);
	const auto finer = inStream(views.viewSlot(bench, 4500, 2, false, 1).first);
	const auto requested = inStream(views.viewSlot(bench, 9000, 2, false, 1).first);
	views.setState(reference, ViewState::Ready);
	views.setState(finer, ViewState::Ready);
	views.setState(requested, ViewState::Requested);
	EXPECT_EQ(views.readyMask(bench, 4500), 0b110);

	views.view(finer).drawnFrame = 50;
	views.view(requested).wantedFrame = 90;
	EXPECT_TRUE(views.releaseUnwanted(1 + kEvict, kEvict, kept).empty()) << "nothing is unwanted yet";
	EXPECT_EQ(views.releaseUnwanted(151, kEvict, kept), std::vector<uint32_t>{finer}) << "the finer view, not drawn for the span";
	EXPECT_EQ(views.readyMask(bench, 4500), 0b010);
	EXPECT_FALSE(views.findView(bench, 4500, 2).has_value());

	const std::vector<uint32_t> late = views.releaseUnwanted(1000, kEvict, kept);
	EXPECT_EQ(late, std::vector<uint32_t>{requested}) << "never ready and not wanted for the span; the reference view stays while the item stands";
	EXPECT_TRUE(views.findView(bench, 4500, 1).has_value());
	standing = false;
	EXPECT_EQ(views.releaseUnwanted(1000, kEvict, kept), std::vector<uint32_t>{reference}) << "the item is gone";
	EXPECT_EQ(views.viewCount(), 0U);
	EXPECT_EQ(views.readyMask(bench, 4500), 0);

	// A turn dragged through a thousand angles, each view released as the next comes: the slots stay few.
	for (uint32_t turn = 0; turn < 1000; ++turn) {
		const uint64_t frame = 2000 + (static_cast<uint64_t>(turn) * (kEvict + 1));
		views.setState(inStream(views.viewSlot(bench, turn, 1, true, frame).first), ViewState::Ready);
		(void)views.releaseUnwanted(frame, kEvict, kept);
	}
	EXPECT_LE(views.slotBound(), 3U);
	EXPECT_LE(views.viewCount(), 2U);

	// The placement ghost's views, which no item wanted: one goes once neither this frame nor the last wanted it, at a
	// turn of its own or not; a refused one stays the span, so a ghost dragged back to it builds and logs it no more;
	// and the reference view of a pending install's turn stays while the install is pending.
	(void)views.releaseUnwanted(1000000, kEvict, kept);
	standing = true;
	const auto ghostDrawn = views.viewSlot(bench, 777, 1, true, 5000).first;
	const auto ghostRefused = views.viewSlot(bench, 778, 1, true, 5000).first;
	const auto pendingTurn = views.viewSlot(bench, 4500, 1, true, 5000).first;
	views.setState(ghostDrawn, ViewState::Ready);
	views.setState(ghostRefused, ViewState::Failed);
	views.setState(pendingTurn, ViewState::Ready);
	EXPECT_TRUE(views.releaseUnwanted(5001, kEvict, kept).empty()) << "wanted last frame";
	EXPECT_EQ(views.releaseUnwanted(5002, kEvict, kept), std::vector<uint32_t>{ghostDrawn});
	EXPECT_TRUE(views.releaseUnwanted(5000 + kEvict, kEvict, kept).empty()) << "the refusal is remembered, the pending turn kept";
	EXPECT_EQ(views.releaseUnwanted(5001 + kEvict, kEvict, kept), std::vector<uint32_t>{ghostRefused});
	EXPECT_TRUE(views.findView(bench, 4500, 1).has_value()) << "an item is to be installed at 45 degrees";
}

// A colonist beside a wall at an angle: every strip of the wall whose drawing meets his draws after him when he
// stands 0.3 m north of it, and before him when he stands 0.3 m south, wherever along the wall he is. One anchor for
// the whole wall would put him behind its western half from the south, or in front of its eastern half from the north.
TEST_F(WallStripDrawTest, AColonistBesideAnAngledWallSortsWithTheStripsNearHim) {
	builtWall({0, 0}, {6000, 3000});
	const Wall				 wall = wallGraph();
	const std::vector<Entry> strips = stripsOf(wall);
	ASSERT_GT(strips.size(), 20U);
	// The wall's faces stand 0.112 m north and south of its centre line, measured along y.
	for (const float side : {-1.0F, 1.0F}) {
		for (float x = 1.0F; x <= 5.0F; x += 0.37F) {
			const glm::vec2	   feet = kAway + glm::vec2{x, (x * 0.5F) + (side * 0.412F)};
			std::vector<Entry> entries = strips;
			entries.push_back({.anchorY = feet.y});
			std::vector<size_t>			colonists;
			const std::vector<ItemDraw> draws = drawStream(entries, &colonists);
			ASSERT_EQ(colonists.size(), 1U);
			uint32_t near = 0;
			for (size_t draw = 0; draw < draws.size(); ++draw) {
				for (uint32_t strip = draws[draw].firstStrip; strip < draws[draw].firstStrip + draws[draw].strips; ++strip) {
					if (!meets(wall, strip, feet - glm::vec2{0.25F, 1.7F}, feet + glm::vec2{0.25F, 0.0F})) {
						continue;
					}
					++near;
					EXPECT_EQ(draw < colonists.front(), side > 0.0F) << "strip " << strip << " with him at x " << x << (side > 0.0F ? " south" : " north");
				}
			}
			EXPECT_GT(near, 0U) << "the wall is drawn where he stands";
		}
	}
}

// A room square to the screen is four strips, the north wall's and then the west, south, and east walls' at one anchor.
// A colonist inside sorts after the north wall and before the rest, which draw as one ranged draw; with nobody among
// them the room is one draw.
TEST_F(WallStripDrawTest, AColonistInARoomSortsBetweenItsNorthAndSouthWalls) {
	const geometry::Vec2i64 corners[] = {{0, 0}, {4000, 0}, {4000, 3000}, {0, 3000}};
	for (size_t corner = 0; corner < 4; ++corner) {
		builtWall(corners[corner], corners[(corner + 1) % 4]);
	}
	const Wall				 room = wallGraph();
	const std::vector<Entry> strips = stripsOf(room);
	ASSERT_EQ(strips.size(), 4U);
	EXPECT_NEAR(strips[0].anchorY - kAway.y, 0.1F, 1e-3F);
	for (size_t strip = 1; strip < 4; ++strip) {
		EXPECT_NEAR(strips[strip].anchorY - kAway.y, 3.1F, 1e-3F);
	}
	const std::vector<ItemDraw> alone = drawStream(strips);
	ASSERT_EQ(alone.size(), 1U);
	EXPECT_EQ(alone.front().strips, 4U);

	std::vector<Entry> entries = strips;
	entries.push_back({.anchorY = kAway.y + 1.5F});
	std::vector<size_t>			colonists;
	const std::vector<ItemDraw> draws = drawStream(entries, &colonists);
	ASSERT_EQ(draws.size(), 2U);
	ASSERT_EQ(colonists.size(), 1U);
	EXPECT_EQ(colonists.front(), 1U);
	EXPECT_EQ(draws[0].wall, room.graph);
	EXPECT_EQ(draws[0].firstStrip, 0U);
	EXPECT_EQ(draws[0].strips, 1U);
	EXPECT_EQ(draws[1].firstStrip, 1U);
	EXPECT_EQ(draws[1].strips, 3U);
}

// A storage container flush against the inside of a room's south wall draws before that wall's strip, which is drawn
// up the screen over the container's ground; one flush against the outside draws after it.
TEST_F(WallStripDrawTest, AContainerFlushInsideASouthWallDrawsBeforeIt) {
	const geometry::Vec2i64 corners[] = {{0, 0}, {4000, 0}, {4000, 3000}, {0, 3000}};
	for (size_t corner = 0; corner < 4; ++corner) {
		builtWall(corners[corner], corners[(corner + 1) % 4]);
	}
	writeDef("Box", "<parts>" + block("box", -0.25F, -0.25F, 0.25F, 0.25F, 0.0F, 0.5F) + "</parts><placements>" + place("box") + "</placements>");
	ASSERT_NE(load("Box"), nullptr);
	assets::AssetRegistry&	  registry = assets::AssetRegistry::Get();
	const assets::ItemLayout* layout = registry.stripLayout(registry.templateId("Box", {}), 0);
	const Wall				  room = wallGraph();
	const uint32_t			  south = 2; // the widest of the three at the southern anchor
	ASSERT_GT(room.view.strips[south].range.maxX - room.view.strips[south].range.minX, 3.0F);
	// The south wall's inner face is at y 2.9 and its outer at 3.1; the container is 0.5 m square about its position.
	for (const float y : {2.65F, 3.35F}) {
		const Item		   box{.layout = layout, .position = kAway + glm::vec2{2.0F, y}};
		std::vector<Entry> entries = stripsOf(room);
		for (const Entry& strip : stripsOf(box)) {
			entries.push_back(strip);
		}
		const std::vector<ItemDraw> draws = drawStream(entries);
		std::optional<size_t>		wallAt;
		std::optional<size_t>		firstBox;
		std::optional<size_t>		lastBox;
		for (size_t draw = 0; draw < draws.size(); ++draw) {
			if (draws[draw].wall == room.graph && draws[draw].firstStrip <= south && south < draws[draw].firstStrip + draws[draw].strips) {
				wallAt = draw;
			} else if (draws[draw].wall == assets::kNotAWall) {
				firstBox = firstBox.value_or(draw);
				lastBox = draw;
			}
		}
		ASSERT_TRUE(wallAt.has_value() && firstBox.has_value());
		if (y < 3.0F) {
			EXPECT_LT(*lastBox, *wallAt) << "inside, behind the wall";
		} else {
			EXPECT_GT(*firstBox, *wallAt) << "outside, in front of the wall";
		}
	}
}

// A low wall 0.2 m south of a tall one, in the full-height look: the low wall's cap is drawn up the screen over the
// tall wall's south face. The strips go by where the walls stand, not by how tall they are, so the tall wall's strip
// draws first and the low wall's over it, and a colonist between the two sorts between them.
TEST_F(WallStripDrawTest, ALowWallSouthOfATallOneDrawsOverIt) {
	builtWall({0, 0}, {4000, 0});
	const construction::SegmentId south = builtWall({0, 400}, {4000, 400});
	const construction::SegmentId join = builtWall({0, 0}, {0, 400});
	const Wall					  walls = wallGraph({south, join});
	const std::vector<Entry>	  strips = stripsOf(walls);
	ASSERT_EQ(strips.size(), 3U);
	const uint32_t tall = 0;
	const uint32_t low = 2;
	EXPECT_NEAR(strips[tall].anchorY - kAway.y, 0.1F, 1e-3F);
	EXPECT_NEAR(strips[low].anchorY - kAway.y, 0.5F, 1e-3F);
	const assets::ViewStrip& tallRange = walls.view.strips[tall].range;
	const assets::ViewStrip& lowRange = walls.view.strips[low].range;
	// The tall wall rises 0.875 m and the low one half of that, from 0.4 m further south.
	EXPECT_GT(lowRange.minY, tallRange.minY + 0.7F);
	EXPECT_LT(lowRange.minY, tallRange.maxY - 0.15F) << "the low wall's cap is drawn over the tall wall's face";

	std::vector<Entry> entries = strips;
	entries.push_back({.anchorY = kAway.y + 0.2F});
	std::vector<size_t>			colonists;
	const std::vector<ItemDraw> draws = drawStream(entries, &colonists);
	ASSERT_EQ(colonists.size(), 1U);
	std::optional<size_t> tallAt;
	std::optional<size_t> lowAt;
	for (size_t draw = 0; draw < draws.size(); ++draw) {
		if (draws[draw].firstStrip <= tall && tall < draws[draw].firstStrip + draws[draw].strips) {
			tallAt = draw;
		}
		if (draws[draw].firstStrip <= low && low < draws[draw].firstStrip + draws[draw].strips) {
			lowAt = draw;
		}
	}
	ASSERT_TRUE(tallAt.has_value() && lowAt.has_value());
	EXPECT_LT(*tallAt, colonists.front());
	EXPECT_GE(*lowAt, colonists.front());
}
