// A thing's own drawing of a mark: the template key's mark, an SVG's mark-<kind> group, a Lua generator's `mark`
// global, the placed things that swap to their marked template, and the size below which the badge takes over.

#include "assets/AssetMarks.h"
#include "assets/AssetDefinition.h"
#include "assets/AssetRegistry.h"
#include "assets/placement/PlacementExecutor.h"

#include <world/chunk/Chunk.h>

#include <gtest/gtest.h>
#include <test-support/TempFolder.h>

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <string>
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

		PlacedEntity placed(const std::string& defName, world::WorldPoint point, bool tall) const {
			PlacedEntity entity{defName, point};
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

	const world::ChunkCoordinate coord{world::Sheet::Main, 3, -2};
	const world::WorldPoint		 corner(coord, glm::dvec2(0.0));
	const world::WorldPoint		 tree = corner + glm::vec2{10.0F, 10.0F};
	std::vector<world::WorldPoint> bushes;
	for (int i = 0; i < 50; ++i) {
		bushes.push_back(corner + glm::vec2{70.0F + 0.2F * static_cast<float>(i % 10), 10.0F + 0.2F * static_cast<float>(i / 10)});
	}
	AsyncChunkPlacementResult chunk;
	chunk.coord = coord;
	chunk.spatialIndex.insert(placed("MarkedTree", tree, true));
	for (const world::WorldPoint& bush : bushes) {
		chunk.spatialIndex.insert(placed("MarkedBush", bush, false));
	}
	executor.storeChunkResult(std::move(chunk));
	const SpatialIndex* index = executor.getChunkIndex(coord);
	ASSERT_NE(index, nullptr);

	const uint64_t versionBefore = index->version();
	executor.setMark(tree, "MarkedTree", "chop");
	EXPECT_EQ(index->find(tree, "MarkedTree")->templateId, registry.templateId("MarkedTree", {}, "chop")) << "a tall thing swaps its template";
	EXPECT_NE(index->version(), versionBefore) << "what is kept against the index draws it again";
	EXPECT_EQ(executor.staticEdits(coord), nullptr) << "a tall thing is drawn live: nothing to bake";

	for (const world::WorldPoint& bush : bushes) {
		executor.setMark(bush, "MarkedBush", "harvest");
	}
	const PlacementExecutor::StaticEdits* edits = executor.staticEdits(coord);
	ASSERT_NE(edits, nullptr);
	const int region = subChunkIndexOf(coord, bushes.front());
	int		  regionsToBake = 0;
	for (int sub = 0; sub < kSubChunkCount; ++sub) {
		regionsToBake += edits->baked[static_cast<size_t>(sub)] != 0 ? 1 : 0;
	}
	EXPECT_EQ(regionsToBake, 1) << "fifty marks in one sub-region are one rebake";
	EXPECT_NE(edits->baked[static_cast<size_t>(region)], 0U);
	EXPECT_EQ(index->find(bushes.back(), "MarkedBush")->templateId, registry.templateId("MarkedBush", {}, "harvest"));

	const uint32_t countAfterMarking = edits->baked[static_cast<size_t>(region)];
	executor.setMark(bushes.front(), "MarkedBush", "harvest");
	executor.setMark(bushes.front(), "MarkedBush", "chop");
	EXPECT_EQ(edits->baked[static_cast<size_t>(region)], countAfterMarking + 1) << "the same mark again changes nothing; a kind it doesn't draw unmarks it";
	EXPECT_EQ(index->find(bushes.front(), "MarkedBush")->templateId, registry.templateId("MarkedBush", {}));
	EXPECT_EQ(executor.drawnMark(bushes.front(), "MarkedBush"), "");

	executor.setMark(tree, "MarkedTree", "");
	EXPECT_EQ(index->find(tree, "MarkedTree")->templateId, registry.templateId("MarkedTree", {}));
}

// A chunk placed again draws its marked things marked, a mark set while it was rolled included.
TEST_F(MarkedPlantsFixture, ChunkPlacedAgainDrawsItsMarks) {
	PlacementExecutor executor(registry);
	executor.initialize();

	const world::ChunkCoordinate coord{world::Sheet::Main, -4, 5};
	const world::WorldPoint		 bush = world::WorldPoint(coord, glm::dvec2(0.0)) + glm::vec2{20.0F, 30.0F};
	executor.setMark(bush, "MarkedBush", "harvest");
	EXPECT_EQ(executor.drawnMark(bush, "MarkedBush"), "harvest") << "kept while the chunk isn't placed";

	// Rolled before the mark was set: storing it brings it level and calls for its sub-region to be baked again.
	AsyncChunkPlacementResult rolled;
	rolled.coord = coord;
	rolled.spatialIndex.insert(placed("MarkedBush", bush, false));
	executor.storeChunkResult(std::move(rolled));
	EXPECT_EQ(executor.getChunkIndex(coord)->find(bush, "MarkedBush")->templateId, registry.templateId("MarkedBush", {}, "harvest"));
	ASSERT_NE(executor.staticEdits(coord), nullptr);
	EXPECT_NE(executor.staticEdits(coord)->baked[static_cast<size_t>(subChunkIndexOf(coord, bush))], 0U);

	ASSERT_TRUE(executor.removeEntity(coord, bush, "MarkedBush"));
	EXPECT_EQ(executor.drawnMark(bush, "MarkedBush"), "") << "a removed thing's mark goes with it";
}

// Unmarking draws the thing unmarked again and moves its sub-region's count, so the bake drops the mark too.
TEST_F(MarkedPlantsFixture, UnmarkingDrawsItUnmarkedAndBakesItsRegionAgain) {
	PlacementExecutor executor(registry);
	executor.initialize();
	const world::ChunkCoordinate coord{world::Sheet::Main, 2, 2};
	const world::WorldPoint		 bush = world::WorldPoint(coord, glm::dvec2(0.0)) + glm::vec2{30.0F, 40.0F};
	AsyncChunkPlacementResult	 chunk;
	chunk.coord = coord;
	chunk.spatialIndex.insert(placed("MarkedBush", bush, false));
	executor.storeChunkResult(std::move(chunk));
	const size_t region = static_cast<size_t>(subChunkIndexOf(coord, bush));

	executor.setMark(bush, "MarkedBush", "harvest");
	const uint32_t marked = executor.staticEdits(coord)->baked[region];
	executor.setMark(bush, "MarkedBush", "");
	EXPECT_EQ(executor.getChunkIndex(coord)->find(bush, "MarkedBush")->templateId, registry.templateId("MarkedBush", {}));
	EXPECT_EQ(executor.staticEdits(coord)->baked[region], marked + 1) << "its region is baked again, without the mark";
	EXPECT_EQ(executor.drawnMark(bush, "MarkedBush"), "");
}

namespace {

	// A rolled plant, every one tall, drawing a chop mark from its SVG: what the placement roll puts down, so a chunk can
	// be placed, unloaded, and placed again.
	struct RolledMarksFixture : MarkedPlantsFixture {
		const world::ChunkCoordinate coord{world::Sheet::Main, 1, -3};
		ChunkPlacementContext		 context;

		void SetUp() override {
			MarkedPlantsFixture::SetUp();
			AssetDefinition grove = *registry.getDefinition("MarkedTree");
			grove.defName = "RolledTree";
			BiomePlacement biome;
			biome.biomeName = world::biomeToString(world::Biome::TemperateGrassland);
			biome.spawnChance = 0.02F;
			grove.placement.biomes = {biome};
			registry.registerTestDefinition(std::move(grove));
			context.coord = coord;
			context.worldSeed = 2468;
			context.getBiome = [](uint16_t, uint16_t) { return world::Biome::TemperateGrassland; };
			context.isWater = [](world::WorldPoint) { return false; };
			context.landSurface = [](glm::vec2) { return world::Surface::Grass; };
		}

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
	ASSERT_GT(executor.processChunk(context).entities.size(), 1U);
	const PlacedEntity tree = executor.getChunkIndex(coord)->allEntities().front();
	const uint32_t	   marked = registry.templateId("RolledTree", tree.traits, "chop");
	executor.setMark(tree.point, "RolledTree", "chop");
	ASSERT_TRUE(anyMarked(*executor.getChunkIndex(coord), marked));

	ASSERT_TRUE(executor.removeEntity(coord, tree.point, "RolledTree"));
	EXPECT_FALSE(anyMarked(*executor.getChunkIndex(coord), marked));
	EXPECT_EQ(executor.drawnMark(tree.point, "RolledTree"), "");

	executor.unloadChunk(coord);
	executor.processChunk(context);
	EXPECT_FALSE(executor.getChunkIndex(coord)->contains(tree.point, "RolledTree")) << "felled stays felled";
	EXPECT_FALSE(anyMarked(*executor.getChunkIndex(coord), marked)) << "and no other tree took its mark";
}

// An unloaded chunk placed again draws its marked things marked, on the worker, as it rolls.
TEST_F(RolledMarksFixture, AChunkPlacedAgainAfterUnloadingDrawsItsMarks) {
	PlacementExecutor executor(registry);
	executor.initialize();
	ASSERT_GT(executor.processChunk(context).entities.size(), 1U);
	const PlacedEntity tree = executor.getChunkIndex(coord)->allEntities().front();
	executor.setMark(tree.point, "RolledTree", "chop");
	executor.unloadChunk(coord);

	AsyncChunkPlacementResult rolled = executor.computeChunkEntities(context);
	const auto				  found = std::ranges::find_if(rolled.entities, [&](const PlacedEntity& entity) { return entity.point == tree.point; });
	ASSERT_NE(found, rolled.entities.end());
	EXPECT_EQ(found->templateId, registry.templateId("RolledTree", tree.traits, "chop")) << "drawn marked as it rolls";
	executor.storeChunkResult(std::move(rolled));
	EXPECT_EQ(executor.getChunkIndex(coord)->find(tree.point, "RolledTree")->templateId, registry.templateId("RolledTree", tree.traits, "chop"));
	EXPECT_EQ(executor.drawnMark(tree.point, "RolledTree"), "chop");
}

// A mark set, or taken off, while the chunk rolls on a worker is drawn when the roll is stored.
TEST_F(RolledMarksFixture, AMarkChangedWhileTheChunkRollsIsDrawnWhenItIsStored) {
	PlacementExecutor executor(registry);
	executor.initialize();
	AsyncChunkPlacementResult first = executor.computeChunkEntities(context);
	ASSERT_GT(first.entities.size(), 1U);
	const PlacedEntity tree = first.entities.front();
	const uint32_t	   marked = registry.templateId("RolledTree", tree.traits, "chop");
	const uint32_t	   unmarked = registry.templateId("RolledTree", tree.traits);

	executor.setMark(tree.point, "RolledTree", "chop"); // while it rolled
	executor.storeChunkResult(std::move(first));
	EXPECT_EQ(executor.getChunkIndex(coord)->find(tree.point, "RolledTree")->templateId, marked);

	executor.unloadChunk(coord);
	AsyncChunkPlacementResult second = executor.computeChunkEntities(context); // rolls it marked
	executor.setMark(tree.point, "RolledTree", "");							   // taken off while it rolled
	executor.storeChunkResult(std::move(second));
	EXPECT_EQ(executor.getChunkIndex(coord)->find(tree.point, "RolledTree")->templateId, unmarked);
	EXPECT_FALSE(anyMarked(*executor.getChunkIndex(coord), marked));
}
