// A thing's own drawing of a mark: the template key's mark, an SVG's mark-<kind> group, a Lua generator's `mark`
// global, the placed things that swap to their marked template, and the size below which the badge takes over.

#include "assets/AssetMarks.h"
#include "assets/AssetDefinition.h"
#include "assets/AssetRegistry.h"
#include "assets/AssetRegistry.test.h"
#include "assets/placement/PlacementExecutor.h"

#include "assets/placement/PlacedGround.test.h"
#include <world/coordinates/WorldGrid.h>
#include <world/coordinates/WorldPointTestSupport.h>

#include <gtest/gtest.h>
#include <test-support/RepoRoot.h>
#include <test-support/TempFolder.h>

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <optional>
#include <string>
#include <memory>
#include <tuple>
#include <utility>
#include <vector>

using namespace assets;
namespace fs = std::filesystem;

namespace {

	// A tree whose generator draws one triangle, and a second where `mark` names a kind, with <marks>chop</marks>.
	void writeMarkedTree(const fs::path& root) {
		const fs::path dir = root / "SignTree";
		fs::create_directories(dir);
		std::ofstream(dir / "gen.lua") << "local p = Path()\n"
										  "p:addVertex(0, 0) p:addVertex(1, 0) p:addVertex(0, -1)\n"
										  "asset:addPath(p)\n"
										  "if mark ~= nil then\n"
										  "  local s = Path()\n"
										  "  s:addVertex(2, 0) s:addVertex(3, 0) s:addVertex(2, -1)\n"
										  "  asset:addPath(s)\n"
										  "end\n";
		std::ofstream(dir / "SignTree.xml") << "<?xml version=\"1.0\"?><AssetDefinitions><AssetDef>"
											   "<defName>SignTree</defName><assetType>procedural</assetType>"
											   "<generator><scriptPath>gen.lua</scriptPath><marks>chop</marks></generator>"
											   "</AssetDef></AssetDefinitions>";
	}

	// A tree of two age classes and five variants, drawn by `script`, with <marks>chop</marks>.
	void writeAgedTree(const fs::path& root, const std::string& script) {
		const fs::path folder = root / "AgedSignTree";
		fs::create_directories(folder);
		std::ofstream(folder / "gen.lua") << script;
		std::ofstream(folder / "AgedSignTree.xml") << "<?xml version=\"1.0\"?><AssetDefinitions><AssetDef>"
													  "<defName>AgedSignTree</defName><assetType>procedural</assetType>"
													  "<generator><scriptPath>gen.lua</scriptPath><marks>chop</marks></generator>"
													  "<ageClasses><ageClass name=\"sapling\" weight=\"0.5\" variants=\"2\"/>"
													  "<ageClass name=\"mature\" weight=\"0.5\" variants=\"3\"/></ageClasses>"
													  "</AssetDef></AssetDefinitions>";
	}
	constexpr uint32_t	  kAgedVariants = 5;
	constexpr const char* kTriangle = "local p = Path() p:addVertex(0, 0) p:addVertex(1, 0) p:addVertex(0, -1) asset:addPath(p)\n";

	// A rock drawn green, with a red chalk cross in its mark-mine group.
	constexpr const char* kMarkedSvg = R"(<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 10 10" width="10" height="10">
  <rect x="0" y="0" width="10" height="10" fill="#3a6b2a"/>
  <g id="mark-mine">
    <rect x="3" y="3" width="4" height="1" fill="#c4452c"/>
    <rect x="4.5" y="1.5" width="1" height="4" fill="#c4452c"/>
  </g>
</svg>)";

	void writeMarkedRock(const fs::path& root) {
		const fs::path dir = root / "ChalkRock";
		fs::create_directories(dir);
		std::ofstream(dir / "rock.svg") << kMarkedSvg;
		std::ofstream(dir / "ChalkRock.xml") << "<?xml version=\"1.0\"?><AssetDefinitions><AssetDef>"
												"<defName>ChalkRock</defName><assetType>simple</assetType>"
												"<svgPath>rock.svg</svgPath><worldHeight>1</worldHeight>"
												"</AssetDef></AssetDefinitions>";
	}

	bool hasPart(const cedar::TessellatedMesh& mesh, const std::string& name) {
		return std::ranges::any_of(mesh.parts, [&](const cedar::MeshPart& part) { return part.name == name; });
	}

} // namespace

// The template key has the mark in it: a def that draws a kind has a template of its own for it, built from its
// generator with `mark` set, and any kind it doesn't draw is its unmarked template.
TEST(AssetMarksTest, TemplateKeyCarriesTheMarkAndLuaSeesIt) {
	auto&					 registry = AssetRegistry::Get();
	test_support::TempFolder temporary{"asset-marks-lua"};
	writeMarkedTree(temporary.path());
	registry.clearDefinitions();
	ASSERT_GT(registry.loadDefinitionsFromFolder(temporary.path().string(), AssetChecks::Game), 0U);

	const AssetDefinition* def = registry.getDefinition("SignTree");
	ASSERT_NE(def, nullptr);
	EXPECT_EQ(def->marks, std::vector<std::string>{"chop"});

	const uint32_t unmarked = registry.templateId("SignTree", {});
	const uint32_t marked = registry.templateId("SignTree", {}, "chop");
	EXPECT_NE(unmarked, 0U);
	EXPECT_NE(marked, 0U);
	EXPECT_NE(marked, unmarked) << "the mark is part of the key";
	EXPECT_EQ(registry.templateId("SignTree", {}, "chop"), marked) << "a marked template is cached like any other";
	EXPECT_EQ(registry.templateId("SignTree", {}, "mine"), unmarked) << "a kind it doesn't draw is drawn unmarked";
	EXPECT_EQ(registry.templateMark(marked), "chop");
	EXPECT_EQ(registry.templateMark(unmarked), "");

	const cedar::TessellatedMesh* plain = registry.getTemplate(unmarked);
	const cedar::TessellatedMesh* sign = registry.getTemplate(marked);
	ASSERT_NE(plain, nullptr);
	ASSERT_NE(sign, nullptr);
	EXPECT_EQ(plain->vertices.size(), 3U) << "mark is nil when unmarked";
	EXPECT_EQ(sign->vertices.size(), 6U) << "the generator drew its sign for the mark";

	const AssetRegistry::BuiltTemplate level = registry.buildTemplateLevel(marked, 0);
	ASSERT_TRUE(level.mesh.has_value());
	EXPECT_EQ(level.mesh->vertices.size(), 6U) << "every level of a marked template is drawn marked";
	registry.clearDefinitions();
}

// The load builds a tree's marked templates with its unmarked ones: built on first ask, the first field drawn over a stand
// of oaks ran each one's Lua on the game thread, about 75 ms a template (WOR-1995). The unmarked ones come first, and a
// class's collision is theirs.
TEST(AssetMarksTest, TheLoadBuildsATreesMarkedTemplates) {
	auto&					 registry = AssetRegistry::Get();
	test_support::TempFolder temporary{"asset-marks-aged"};
	writeAgedTree(temporary.path(), std::string(kTriangle) + "if mark ~= nil then asset:setCollisionRect(0.3, 0.3, 0, 0) end\n");
	registry.clear();
	ASSERT_GT(registry.loadDefinitionsFromFolder(temporary.path().string(), AssetChecks::Game), 0U);
	const AssetDefinition* def = registry.getDefinition("AgedSignTree");
	ASSERT_NE(def, nullptr);
	ASSERT_EQ(def->ageClasses.size(), 2U);

	EXPECT_EQ(registry.templateCount(), 2 * kAgedVariants);
	for (uint8_t ageClass = 0; ageClass < 2; ++ageClass) {
		for (uint16_t variant = 0; variant < def->ageClasses[ageClass].variants; ++variant) {
			const TreeTraits traits{.ageClass = ageClass, .variant = variant};
			EXPECT_LE(registry.templateId("AgedSignTree", traits), kAgedVariants) << "an unmarked id doesn't follow the marks";
			const uint32_t marked = registry.templateId("AgedSignTree", traits, "chop");
			EXPECT_EQ(registry.templateMark(marked), "chop");
			EXPECT_NE(registry.getTemplate(marked), nullptr);
		}
		EXPECT_FALSE(def->collisionFor(ageClass).blocks()) << "only an unmarked build gives the class its collision";
	}
	EXPECT_EQ(registry.templateCount(), 2 * kAgedVariants) << "asking for a marked one built it";
	registry.clear();
}

// A mark whose script fails costs the tree none of its unmarked templates: a def's builds stop at its first failure, so a
// marked one ahead of them would leave the rest to be built on the game thread, as the world first draws them.
TEST(AssetMarksTest, AMarkThatFailsLeavesTheUnmarkedTemplatesBuilt) {
	auto&					 registry = AssetRegistry::Get();
	test_support::TempFolder temporary{"asset-marks-failing"};
	writeAgedTree(temporary.path(), std::string(kTriangle) + "if mark ~= nil then error('no axe') end\n");
	registry.clear();
	ASSERT_GT(registry.loadDefinitionsFromFolder(temporary.path().string(), AssetChecks::Game), 0U);
	const AssetDefinition* def = registry.getDefinition("AgedSignTree");
	ASSERT_NE(def, nullptr);

	EXPECT_EQ(registry.templateCount(), kAgedVariants + 1) << "every unmarked one, and the first marked one, which failed";
	for (uint8_t ageClass = 0; ageClass < def->ageClasses.size(); ++ageClass) {
		for (uint16_t variant = 0; variant < def->ageClasses[ageClass].variants; ++variant) {
			const uint32_t unmarked = registry.templateId("AgedSignTree", {.ageClass = ageClass, .variant = variant});
			EXPECT_LE(unmarked, kAgedVariants);
			EXPECT_NE(registry.getTemplate(unmarked), nullptr);
		}
	}
	registry.clear();
}

// An SVG's mark-<kind> group is cut out of its normal template and drawn only in the template of that kind.
TEST(AssetMarksTest, SvgMarkGroupIsHiddenUnlessMarkedWithItsKind) {
	auto&					 registry = AssetRegistry::Get();
	test_support::TempFolder temporary{"asset-marks-svg"};
	writeMarkedRock(temporary.path());
	registry.clearDefinitions();
	ASSERT_GT(registry.loadDefinitionsFromFolder(temporary.path().string(), AssetChecks::Game), 0U);

	const AssetDefinition* def = registry.getDefinition("ChalkRock");
	ASSERT_NE(def, nullptr);
	EXPECT_EQ(def->marks, std::vector<std::string>{"mine"}) << "the parser records the kinds its SVG draws";

	const cedar::TessellatedMesh* plain = registry.getTemplate(registry.templateId("ChalkRock", {}));
	const cedar::TessellatedMesh* chalked = registry.getTemplate(registry.templateId("ChalkRock", {}, "mine"));
	ASSERT_NE(plain, nullptr);
	ASSERT_NE(chalked, nullptr);
	EXPECT_FALSE(hasPart(*plain, "mark-mine")) << "hidden while unmarked";
	EXPECT_TRUE(hasPart(*chalked, "mark-mine")) << "drawn while marked";
	EXPECT_GT(chalked->vertices.size(), plain->vertices.size());
	EXPECT_EQ(registry.getTemplate(registry.templateId("ChalkRock", {}, "chop")), plain) << "another kind leaves it hidden";
	registry.clearDefinitions();
}

// A shape inside a mark group with an id of its own would be drawn unmarked too; the load warns of it.
TEST(AssetMarksTest, StrayIdInsideAMarkGroupIsReported) {
	test_support::TempFolder temporary{"asset-marks-stray"};
	const fs::path			 svg = temporary.path() / "stray.svg";
	std::ofstream(svg) << R"(<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 10 10">
  <g id="mark-chop"><rect id="board" x="0" y="0" width="1" height="1"/><rect x="2" y="2" width="1" height="1"/></g>
  <g id="mark-harvest"/><g id="mark-chop"/>
</svg>)";
	const SvgMarks marks = svgMarks(svg);
	EXPECT_EQ(marks.kinds, (std::vector<std::string>{"chop", "harvest"}));
	EXPECT_EQ(marks.strayIds, std::vector<std::string>{"board"});
	EXPECT_EQ(markKindOfId("mark-chop"), "chop");
	EXPECT_EQ(markKindOfId("trunk"), "");
}

// The load checks the marks: a kind marks.xml lacks is warned of, by name, and <marks> on groundcover, which draws no
// marks, is refused.
TEST(AssetMarksTest, TheLoadChecksTheMarksAgainstMarksXml) {
	auto&					 registry = AssetRegistry::Get();
	test_support::TempFolder temporary{"asset-marks-checked"};
	writeMarkedTree(temporary.path());
	const fs::path grass = temporary.path() / "SignGrass";
	fs::create_directories(grass);
	std::ofstream(grass / "gen.lua") << "local p = Path() p:addVertex(0, 0) p:addVertex(1, 0) p:addVertex(0, -1) asset:addPath(p)\n";
	std::ofstream(grass / "SignGrass.xml") << "<?xml version=\"1.0\"?><AssetDefinitions><AssetDef>"
											  "<defName>SignGrass</defName><assetType>procedural</assetType><role>groundcover</role>"
											  "<generator><scriptPath>gen.lua</scriptPath><marks>chop</marks></generator>"
											  "</AssetDef></AssetDefinitions>";
	registry.clearDefinitions();
	registry.setMarkKinds(std::vector<std::string>{"harvest", "mine"});
	registry.loadDefinitionsFromFolder(temporary.path().string(), AssetChecks::Game);
	registry.setMarkKinds(std::nullopt);

	const auto issueOf = [&](const std::string& defName) -> const ValidationIssue* {
		for (const ValidationIssue& issue : registry.getValidationReport().issues) {
			if (issue.defName == defName && issue.message.find("mark") != std::string::npos) {
				return &issue;
			}
		}
		return nullptr;
	};
	const ValidationIssue* unknown = issueOf("SignTree");
	ASSERT_NE(unknown, nullptr);
	EXPECT_EQ(unknown->severity, Severity::Warning);
	EXPECT_NE(unknown->message.find("marks.xml"), std::string::npos) << unknown->message;
	const ValidationIssue* groundcover = issueOf("SignGrass");
	ASSERT_NE(groundcover, nullptr);
	EXPECT_EQ(groundcover->severity, Severity::Error);
	ASSERT_NE(registry.getDefinition("SignGrass"), nullptr);
	EXPECT_TRUE(registry.getDefinition("SignGrass")->marks.empty()) << "groundcover draws no marks";
	registry.clearDefinitions();
}

// The badge comes back below 24 logical px on screen, and for a kind the thing doesn't draw.
TEST(AssetMarksTest, OwnMarkStandsInForTheBadgeOnlyAtReadableSizes) {
	AssetDefinition oak;
	oak.marks = {"chop"};
	EXPECT_TRUE(ownMarkReads(oak, "chop", kOwnMarkMinScreenHeight));
	EXPECT_TRUE(ownMarkReads(oak, "chop", 200.0F));
	EXPECT_FALSE(ownMarkReads(oak, "chop", kOwnMarkMinScreenHeight - 0.5F)) << "too small to read: the badge draws";
	EXPECT_FALSE(ownMarkReads(oak, "harvest", 200.0F)) << "a kind it doesn't draw always has the badge";
	EXPECT_FALSE(ownMarkReads(oak, "", 200.0F));
}

namespace {

	// The registry's defs for the placement tests: a tall tree and a short bush that draw chop and harvest marks from
	// an SVG group, loaded from a temp folder so their templates have meshes.
	void writeMarkedPlants(const fs::path& root) {
		for (const auto& [name, kind] : {std::pair{"MarkedTree", "chop"}, std::pair{"MarkedBush", "harvest"}}) {
			const fs::path dir = root / name;
			fs::create_directories(dir);
			std::ofstream(dir / "art.svg") << "<svg xmlns=\"http://www.w3.org/2000/svg\" viewBox=\"0 0 10 10\">"
											  "<rect width=\"10\" height=\"10\" fill=\"#3a6b2a\"/>"
											  "<g id=\"mark-"
										   << kind
										   << "\"><rect x=\"3\" y=\"3\" width=\"4\" height=\"2\" fill=\"#c4452c\"/></g></svg>";
			std::ofstream(dir / (std::string(name) + ".xml"))
				<< "<?xml version=\"1.0\"?><AssetDefinitions><AssetDef><defName>" << name
				<< "</defName><assetType>simple</assetType><svgPath>art.svg</svgPath><worldHeight>1</worldHeight>"
				   "</AssetDef></AssetDefinitions>";
		}
	}

	struct MarkedPlantsFixture : ::testing::Test {
		test_support::TempFolder temporary{"asset-marks-placed"};
		AssetRegistry&			 registry = AssetRegistry::Get();

		void SetUp() override {
			writeMarkedPlants(temporary.path());
			registry.clearDefinitions();
			ASSERT_GT(registry.loadDefinitionsFromFolder(temporary.path().string(), AssetChecks::Game), 0U);
		}
		void TearDown() override { registry.clearDefinitions(); }

		// Where `point` stands in its own chunk, as that chunk's index is asked.
		[[nodiscard]] static glm::dvec2 inChunk(world::WorldPoint point) { return ChunkOffset::of(point).meters(); }

		PlacedEntity placed(const std::string& defName, world::WorldPoint point, bool tall) const {
			PlacedEntity entity{.defName = defName, .offset = ChunkOffset::of(point)};
			entity.templateId = registry.templateId(defName, {});
			entity.isTallOccluder = tall;
			return entity;
		}
	};

} // namespace

// Marking fifty bushes in one sub-region in one frame moves that sub-region's count and no other, so the baked renderer
// bakes it once (rebakeEditedSubChunks bakes a sub-region whose count moved, once a frame). A tall tree swaps its
// template in the index, which the depth gather reads live, and moves no count.
TEST_F(MarkedPlantsFixture, MarkingSwapsTemplatesAndBatchesTheRebake) {
	PlacementExecutor executor(registry);
	executor.initialize();

	const world::ChunkCoordinate coord = world::test::chunkAt(3, 2);
	const world::WorldPoint		 middle = world::WorldPoint::fromMiddle(coord);
	const world::WorldPoint		 tree = middle + glm::vec2{10.0F, 10.0F};
	std::vector<world::WorldPoint> bushes;
	for (int i = 0; i < 50; ++i) {
		bushes.push_back(middle + glm::vec2{70.0F + 0.2F * static_cast<float>(i % 10), 10.0F + 0.2F * static_cast<float>(i / 10)});
	}
	AsyncChunkPlacementResult chunk{};
	chunk.coord = coord;
	chunk.spatialIndex.insert(placed("MarkedTree", tree, true));
	for (const world::WorldPoint& bush : bushes) {
		chunk.spatialIndex.insert(placed("MarkedBush", bush, false));
	}
	executor.storeChunkResult(std::move(chunk));
	const SpatialIndex* index = executor.getChunkIndex(coord);
	ASSERT_NE(index, nullptr);

	const uint64_t versionBefore = index->tallVersion();
	executor.setMark(tree, "MarkedTree", "chop");
	EXPECT_EQ(index->find(inChunk(tree), "MarkedTree")->templateId, registry.templateId("MarkedTree", {}, "chop")) << "a tall thing swaps its template";
	EXPECT_NE(index->tallVersion(), versionBefore) << "what is kept against the index draws it again";
	EXPECT_EQ(executor.staticEdits(coord), nullptr) << "a tall thing is drawn live: nothing to bake";

	for (const world::WorldPoint& bush : bushes) {
		executor.setMark(bush, "MarkedBush", "harvest");
	}
	const PlacementExecutor::StaticEdits* edits = executor.staticEdits(coord);
	ASSERT_NE(edits, nullptr);
	const int region = subChunkIndexOf(inChunk(bushes.front()));
	int		  regionsToBake = 0;
	for (int sub = 0; sub < kSubChunkCount; ++sub) {
		regionsToBake += edits->baked[static_cast<size_t>(sub)] != 0 ? 1 : 0;
	}
	EXPECT_EQ(regionsToBake, 1) << "fifty marks in one sub-region are one rebake";
	EXPECT_NE(edits->baked[static_cast<size_t>(region)], 0U);
	EXPECT_EQ(index->find(inChunk(bushes.back()), "MarkedBush")->templateId, registry.templateId("MarkedBush", {}, "harvest"));

	const uint32_t countAfterMarking = edits->baked[static_cast<size_t>(region)];
	executor.setMark(bushes.front(), "MarkedBush", "harvest");
	executor.setMark(bushes.front(), "MarkedBush", "chop");
	EXPECT_EQ(edits->baked[static_cast<size_t>(region)], countAfterMarking + 1) << "the same mark again changes nothing; a kind it doesn't draw unmarks it";
	EXPECT_EQ(index->find(inChunk(bushes.front()), "MarkedBush")->templateId, registry.templateId("MarkedBush", {}));
	EXPECT_EQ(executor.drawnMark(bushes.front(), "MarkedBush"), "");

	executor.setMark(tree, "MarkedTree", "");
	EXPECT_EQ(index->find(inChunk(tree), "MarkedTree")->templateId, registry.templateId("MarkedTree", {}));
}

// A chunk placed again draws its marked things marked, a mark set while it was rolled included.
TEST_F(MarkedPlantsFixture, ChunkPlacedAgainDrawsItsMarks) {
	PlacementExecutor executor(registry);
	executor.initialize();

	const world::ChunkCoordinate coord = world::test::chunkAt(4, 5);
	const world::WorldPoint		 bush = world::WorldPoint::fromMiddle(coord) + glm::vec2{20.0F, 30.0F};
	executor.setMark(bush, "MarkedBush", "harvest");
	EXPECT_EQ(executor.drawnMark(bush, "MarkedBush"), "harvest") << "kept while the chunk isn't placed";

	// Rolled before the mark was set: storing it brings it level and calls for its sub-region to be baked again.
	AsyncChunkPlacementResult rolled{};
	rolled.coord = coord;
	rolled.spatialIndex.insert(placed("MarkedBush", bush, false));
	executor.storeChunkResult(std::move(rolled));
	EXPECT_EQ(executor.getChunkIndex(coord)->find(inChunk(bush), "MarkedBush")->templateId, registry.templateId("MarkedBush", {}, "harvest"));
	ASSERT_NE(executor.staticEdits(coord), nullptr);
	EXPECT_NE(executor.staticEdits(coord)->baked[static_cast<size_t>(subChunkIndexOf(inChunk(bush)))], 0U);

	ASSERT_TRUE(executor.removeEntity(coord, bush, "MarkedBush"));
	EXPECT_EQ(executor.drawnMark(bush, "MarkedBush"), "") << "a removed thing's mark goes with it";
}

// A mark is drawn on the thing at exactly its offset: one set a millimetre away, while the chunk isn't placed, marks
// nothing when the chunk is, and the index finds nothing there.
TEST_F(MarkedPlantsFixture, AMarkAMillimetreOffMarksNothing) {
	PlacementExecutor executor(registry);
	executor.initialize();

	const world::ChunkCoordinate coord = world::test::chunkAt(6, 4);
	const world::WorldPoint		 bush = world::WorldPoint::fromMiddle(coord) + glm::dvec2{20.0, 30.0};
	const world::WorldPoint		 beside = bush + glm::dvec2{0.0015, 0.0};
	ASSERT_NE(ChunkOffset::of(beside), ChunkOffset::of(bush));
	executor.setMark(beside, "MarkedBush", "harvest");

	AsyncChunkPlacementResult rolled{};
	rolled.coord = coord;
	rolled.spatialIndex.insert(placed("MarkedBush", bush, false));
	executor.storeChunkResult(std::move(rolled));
	const SpatialIndex* index = executor.getChunkIndex(coord);
	EXPECT_EQ(index->at(ChunkOffset::of(bush), "MarkedBush")->templateId, registry.templateId("MarkedBush", {}));
	EXPECT_EQ(index->at(ChunkOffset::of(beside), "MarkedBush"), nullptr);
	EXPECT_EQ(executor.staticEdits(coord), nullptr) << "nothing was drawn again";
}

// Unmarking draws the thing unmarked again and moves its sub-region's count, so the bake drops the mark too.
TEST_F(MarkedPlantsFixture, UnmarkingDrawsItUnmarkedAndBakesItsRegionAgain) {
	PlacementExecutor executor(registry);
	executor.initialize();
	const world::ChunkCoordinate coord = world::test::chunkAt(2, 2);
	const world::WorldPoint		 bush = world::WorldPoint::fromMiddle(coord) + glm::vec2{30.0F, 40.0F};
	AsyncChunkPlacementResult	 chunk{};
	chunk.coord = coord;
	chunk.spatialIndex.insert(placed("MarkedBush", bush, false));
	executor.storeChunkResult(std::move(chunk));
	const size_t region = static_cast<size_t>(subChunkIndexOf(inChunk(bush)));

	executor.setMark(bush, "MarkedBush", "harvest");
	const uint32_t marked = executor.staticEdits(coord)->baked[region];
	executor.setMark(bush, "MarkedBush", "");
	EXPECT_EQ(executor.getChunkIndex(coord)->find(inChunk(bush), "MarkedBush")->templateId, registry.templateId("MarkedBush", {}));
	EXPECT_EQ(executor.staticEdits(coord)->baked[region], marked + 1) << "its region is baked again, without the mark";
	EXPECT_EQ(executor.drawnMark(bush, "MarkedBush"), "");
}

TEST_F(MarkedPlantsFixture, MarkingAndUnmarkingMoveTheIndexRevision) {
	PlacementExecutor executor(registry);
	executor.initialize();
	const world::ChunkCoordinate coord = world::test::chunkAt(5, 1);
	const world::WorldPoint		 middle = world::WorldPoint::fromMiddle(coord);
	const world::WorldPoint		 tree = middle + glm::vec2{12.0F, 12.0F};
	const world::WorldPoint		 bush = middle + glm::vec2{40.0F, 40.0F};
	AsyncChunkPlacementResult	 chunk{};
	chunk.coord = coord;
	chunk.spatialIndex.insert(placed("MarkedTree", tree, true));
	chunk.spatialIndex.insert(placed("MarkedBush", bush, false));
	executor.storeChunkResult(std::move(chunk));

	// The badge keeps each marked thing's top against the revision, so a swapped template must move it.
	for (const auto& [point, defName, kind] : {std::tuple{tree, "MarkedTree", "chop"}, std::tuple{bush, "MarkedBush", "harvest"}}) {
		uint64_t revision = executor.indexRevision();
		executor.setMark(point, defName, kind);
		EXPECT_NE(executor.indexRevision(), revision) << defName << ": marking moves it";
		revision = executor.indexRevision();
		executor.setMark(point, defName, kind);
		EXPECT_EQ(executor.indexRevision(), revision) << defName << ": the same mark again changes nothing";
		executor.setMark(point, defName, "");
		EXPECT_NE(executor.indexRevision(), revision) << defName << ": unmarking moves it";
	}
}

namespace {

	// A rolled plant, every one tall, drawing a chop mark from its SVG: what the placement roll puts down, so a chunk can
	// be placed, unloaded, and placed again.
	struct RolledMarksFixture : MarkedPlantsFixture {
		const world::ChunkCoordinate coord = world::test::chunkAt(1, 3);
		std::shared_ptr<const world::PlanetGround> grassland = assets::testing::dryPlanet(worldgen::Biome::TemperateGrassland);

		void SetUp() override {
			MarkedPlantsFixture::SetUp();
			AssetDefinition grove = *registry.getDefinition("MarkedTree");
			grove.defName = "RolledTree";
			BiomePlacement biome;
			biome.biomeName = world::biomeToString(world::Biome::TemperateGrassland);
			biome.spawnChance = 0.02F;
			grove.placement.biomes = {biome};
			registry.registerTestDefinition(std::move(grove));
		}

		[[nodiscard]] AsyncChunkPlacementResult roll(const PlacementExecutor& executor) const {
			return executor.computeChunkEntities(assets::testing::contextOn(grassland, executor, coord, 2468));
		}

		// Where the placed `entity` stands, its chunk this fixture's.
		[[nodiscard]] world::WorldPoint pointOf(const PlacedEntity& entity) const { return entity.point(coord); }

		[[nodiscard]] static bool anyMarked(const SpatialIndex& index, uint32_t markedTemplate) {
			return std::ranges::any_of(index.allEntities(), [&](const PlacedEntity& entity) { return entity.templateId == markedTemplate; });
		}
	};

} // namespace

// A felled marked tree takes its mark with it: nothing is drawn marked, and placing its chunk again brings back neither the
// tree nor its mark.
TEST_F(RolledMarksFixture, AFelledMarkedTreeLeavesNoGhost) {
	PlacementExecutor executor(registry);
	executor.initialize();
	executor.storeChunkResult(roll(executor));
	ASSERT_GT(executor.getChunkIndex(coord)->size(), 1U);
	const PlacedEntity		tree = executor.getChunkIndex(coord)->allEntities().front();
	const world::WorldPoint treeAt = pointOf(tree);
	const uint32_t			marked = registry.templateId("RolledTree", tree.traits, "chop");
	executor.setMark(treeAt, "RolledTree", "chop");
	ASSERT_TRUE(anyMarked(*executor.getChunkIndex(coord), marked));

	ASSERT_TRUE(executor.removeEntity(coord, treeAt, "RolledTree"));
	EXPECT_FALSE(anyMarked(*executor.getChunkIndex(coord), marked));
	EXPECT_EQ(executor.drawnMark(treeAt, "RolledTree"), "");

	executor.unloadChunk(coord);
	executor.storeChunkResult(roll(executor));
	EXPECT_FALSE(executor.getChunkIndex(coord)->contains(tree.offset.meters(), "RolledTree")) << "felled stays felled";
	EXPECT_FALSE(anyMarked(*executor.getChunkIndex(coord), marked)) << "and no other tree took its mark";
}

// An unloaded chunk placed again draws its marked things marked, on the worker, as it rolls.
TEST_F(RolledMarksFixture, AChunkPlacedAgainAfterUnloadingDrawsItsMarks) {
	PlacementExecutor executor(registry);
	executor.initialize();
	executor.storeChunkResult(roll(executor));
	ASSERT_GT(executor.getChunkIndex(coord)->size(), 1U);
	const PlacedEntity		tree = executor.getChunkIndex(coord)->allEntities().front();
	const world::WorldPoint treeAt = pointOf(tree);
	executor.setMark(treeAt, "RolledTree", "chop");
	executor.unloadChunk(coord);

	AsyncChunkPlacementResult rolled = roll(executor);
	const auto				  found = std::ranges::find_if(rolled.entities, [&](const PlacedEntity& entity) { return entity.offset == tree.offset; });
	ASSERT_NE(found, rolled.entities.end());
	EXPECT_EQ(found->templateId, registry.templateId("RolledTree", tree.traits, "chop")) << "drawn marked as it rolls";
	executor.storeChunkResult(std::move(rolled));
	EXPECT_EQ(executor.getChunkIndex(coord)->find(tree.offset.meters(), "RolledTree")->templateId, registry.templateId("RolledTree", tree.traits, "chop"));
	EXPECT_EQ(executor.drawnMark(treeAt, "RolledTree"), "chop");
}

// A mark set while the chunk rolls on a worker is drawn when the roll is stored.
TEST_F(RolledMarksFixture, AMarkSetWhileTheChunkRollsIsDrawnWhenItIsStored) {
	PlacementExecutor executor(registry);
	executor.initialize();
	AsyncChunkPlacementResult rolled = roll(executor);
	ASSERT_GT(rolled.entities.size(), 1U);
	const PlacedEntity tree = rolled.entities.front();

	executor.setMark(pointOf(tree), "RolledTree", "chop");
	executor.storeChunkResult(std::move(rolled));
	EXPECT_EQ(executor.getChunkIndex(coord)->find(tree.offset.meters(), "RolledTree")->templateId, registry.templateId("RolledTree", tree.traits, "chop"));
}

// A mark taken off while the chunk rolls marked is drawn unmarked when the roll is stored.
TEST_F(RolledMarksFixture, AMarkTakenOffWhileTheChunkRollsIsUndrawnWhenItIsStored) {
	PlacementExecutor executor(registry);
	executor.initialize();
	executor.storeChunkResult(roll(executor));
	ASSERT_GT(executor.getChunkIndex(coord)->size(), 1U);
	const PlacedEntity		tree = executor.getChunkIndex(coord)->allEntities().front();
	const world::WorldPoint treeAt = pointOf(tree);
	const uint32_t			marked = registry.templateId("RolledTree", tree.traits, "chop");
	executor.setMark(treeAt, "RolledTree", "chop");
	executor.unloadChunk(coord);

	AsyncChunkPlacementResult rolled = roll(executor);
	ASSERT_EQ(rolled.markedEntities.size(), 1U) << "it rolls marked";
	executor.setMark(treeAt, "RolledTree", "");
	executor.storeChunkResult(std::move(rolled));
	EXPECT_EQ(executor.getChunkIndex(coord)->find(tree.offset.meters(), "RolledTree")->templateId, registry.templateId("RolledTree", tree.traits));
	EXPECT_FALSE(anyMarked(*executor.getChunkIndex(coord), marked));
}

// The mark kinds come from the shipped config: a moved folder or a parse that reads nothing fails here.
TEST(AssetMarksTest, MarkKindsAreReadFromTheShippedConfig) {
	const std::optional<std::vector<std::string>> kinds = readMarkKindIds(test_support::repoRoot() / "assets" / "config");
	ASSERT_TRUE(kinds.has_value()) << "assets/config/orders not found";
	for (const char* kind : {"chop", "harvest", "mine"}) {
		EXPECT_NE(std::ranges::find(*kinds, kind), kinds->end()) << kind;
	}
	EXPECT_FALSE(readMarkKindIds(test_support::repoRoot() / "no-such-config").has_value());
}

// The Oak, built from its Lua with the chop mark, draws its sign on its trunk, every age class and variant: above the
// ground, and centred across the bark drawn at its height. Unmarked it draws none.
TEST(AssetMarksTest, TheOaksSignIsNailedToItsTrunk) {
	auto& registry = AssetRegistry::Get();
	registry.clearDefinitions();
	ASSERT_TRUE(loadShipped(registry, "flora/OakTree"));
	const AssetDefinition* oak = registry.getDefinition("Flora_TreeOak");
	ASSERT_NE(oak, nullptr);
	ASSERT_TRUE(oak->drawsMark("chop"));

	const auto near = [](const cedar::Color& color, float r, float g, float b) {
		return std::abs(color.r - r) < 0.01F && std::abs(color.g - g) < 0.01F && std::abs(color.b - b) < 0.01F;
	};
	const auto plank = [&](const cedar::Color& color) { return near(color, 180.0F / 255, 140.0F / 255, 92.0F / 255); };
	// The colour of the last triangle drawn over a point; none when none covers it.
	const auto colourAt = [](const cedar::TessellatedMesh& mesh, glm::vec2 point) -> std::optional<cedar::Color> {
		std::optional<cedar::Color> found;
		for (size_t t = 0; t + 2 < mesh.indices.size(); t += 3) {
			const auto corner = [&](size_t k) { return glm::vec2{mesh.vertices[mesh.indices[t + k]].x, mesh.vertices[mesh.indices[t + k]].y}; };
			const auto side = [](glm::vec2 a, glm::vec2 b, glm::vec2 p) { return (b.x - a.x) * (p.y - a.y) - (b.y - a.y) * (p.x - a.x); };
			const float s0 = side(corner(0), corner(1), point);
			const float s1 = side(corner(1), corner(2), point);
			const float s2 = side(corner(2), corner(0), point);
			if ((s0 >= 0 && s1 >= 0 && s2 >= 0) || (s0 <= 0 && s1 <= 0 && s2 <= 0)) {
				found = mesh.colors[mesh.indices[t]];
			}
		}
		return found;
	};
	for (uint8_t ageClass = 0; ageClass < oak->ageClasses.size(); ++ageClass) {
		for (uint16_t variant = 0; variant < oak->ageClasses[ageClass].variants; ++variant) {
			const TreeTraits traits{.ageClass = ageClass, .variant = variant};
			SCOPED_TRACE(::testing::Message() << "age class " << int(ageClass) << ", variant " << variant);
			const cedar::TessellatedMesh* unmarked = registry.getTemplate(registry.templateId("Flora_TreeOak", traits));
			const cedar::TessellatedMesh* marked = registry.getTemplate(registry.templateId("Flora_TreeOak", traits, "chop"));
			ASSERT_NE(unmarked, nullptr);
			ASSERT_NE(marked, nullptr) << "the marked build ran";
			ASSERT_TRUE(marked->hasColors());
			EXPECT_TRUE(std::ranges::none_of(unmarked->colors, plank));

			glm::vec2 low{1e9F}, high{-1e9F};
			for (size_t i = 0; i < marked->vertices.size(); ++i) {
				if (plank(marked->colors[i])) {
					low = glm::min(low, glm::vec2{marked->vertices[i].x, marked->vertices[i].y});
					high = glm::max(high, glm::vec2{marked->vertices[i].x, marked->vertices[i].y});
				}
			}
			ASSERT_LT(low.x, high.x) << "it drew a sign";
			const glm::vec2 centre = (low + high) * 0.5F;
			EXPECT_LT(high.y, 0.0F) << "clear of the ground";
			// Unmarked, the sign's centre is bark: the colour drawn just above the trunk's foot (each tree tones its bark).
			const std::optional<cedar::Color> bark = colourAt(*unmarked, {0.0F, -0.02F});
			const std::optional<cedar::Color> behind = colourAt(*unmarked, centre);
			ASSERT_TRUE(bark.has_value());
			ASSERT_TRUE(behind.has_value()) << "something is drawn behind the sign";
			EXPECT_TRUE(near(*behind, bark->r, bark->g, bark->b)) << "on the trunk, not the crown or the ground";
		}
	}
	registry.clearDefinitions();
}
