// Tests for CollisionShape parsing in AssetRegistry.

#include "assets/AssetDefinition.h"
#include "assets/AssetRegistry.h"
#include "assets/AssetRegistry.test.h"
#include "assets/DetailLevels.h"

#include <gtest/gtest.h>
#include <test-support/RepoRoot.h>
#include <test-support/TempFolder.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <initializer_list>
#include <sstream>
#include <string>
#include <vector>

using namespace assets;

namespace {

	namespace fs = std::filesystem;

	struct TempAssets {
		test_support::TempFolder temporary{"collision-shape"};
		fs::path				 root = temporary.path();

		// Write <root>/<folder>/<folder>.xml so the registry's primary-file filter accepts it.
		void writeXml(const std::string& folder, const std::string& body) {
			const fs::path dir = root / folder;
			fs::create_directories(dir);
			std::ofstream(dir / (folder + ".xml")) << body;
		}

		// Write an arbitrary file into <root>/<folder>/ (e.g. a sibling .svg).
		void writeFile(const std::string& folder, const std::string& filename, const std::string& body) {
			const fs::path dir = root / folder;
			fs::create_directories(dir);
			std::ofstream(dir / filename) << body;
		}
	};

	std::string wrapDef(const std::string& inner) {
		return "<?xml version=\"1.0\"?><AssetDefinitions><AssetDef>"
			   "<defName>TestAsset</defName>"
			   "<assetType>procedural</assetType>"
			   "<generator><name>Stub</name></generator>"
			   + inner
			   + "</AssetDef></AssetDefinitions>";
	}

	// A simple (SVG-backed) asset def with a known worldHeight and svgPath, plus
	// optional extra inner XML (e.g. a competing <collision>).
	std::string wrapSimpleDef(const std::string& svgFile, float worldHeight, const std::string& extraInner = "") {
		return "<?xml version=\"1.0\"?><AssetDefinitions><AssetDef>"
			   "<defName>TestAsset</defName>"
			   "<assetType>simple</assetType>"
			   "<svgPath>" + svgFile + "</svgPath>"
			   "<worldHeight>" + std::to_string(worldHeight) + "</worldHeight>"
			   + extraInner
			   + "</AssetDef></AssetDefinitions>";
	}

	// An SVG whose single straight-line path spans a known bbox, so the loaded
	// vertex bbox equals the declared corners exactly (no curve flattening drift).
	// Coords go from (x0,y0) to (x1,y1). Optional collision metadata is injected raw.
	std::string svgRect(float x0, float y0, float x1, float y1, const std::string& metadata = "") {
		auto n = [](float f) { return std::to_string(f); };
		return "<?xml version=\"1.0\"?>"
			   "<svg xmlns=\"http://www.w3.org/2000/svg\" viewBox=\"0 0 200 200\" width=\"200\" height=\"200\">"
			   + metadata
			   + "<path d=\"M" + n(x0) + "," + n(y0)
			   + " L" + n(x1) + "," + n(y0)
			   + " L" + n(x1) + "," + n(y1)
			   + " L" + n(x0) + "," + n(y1)
			   + " Z\" fill=\"#777777\"/>"
			   + "</svg>";
	}

} // namespace

TEST(CollisionShapeTest, AbsentCollisionIsNone) {
	auto&	   reg = AssetRegistry::Get();
	TempAssets t;
	t.writeXml("Absent", wrapDef(""));

	reg.clearDefinitions();
	reg.loadDefinitionsFromFolder(t.root.string(), assets::AssetChecks::Game);
	const AssetDefinition* def = reg.getDefinition("TestAsset");
	ASSERT_NE(def, nullptr);

	EXPECT_EQ(def->collisionFor(0).type, CollisionShapeType::None);
	EXPECT_FALSE(def->collisionFor(0).blocks());
}

TEST(CollisionShapeTest, RectParsesMinMaxToCenterAndHalfExtents) {
	auto&	   reg = AssetRegistry::Get();
	TempAssets t;
	t.writeXml("Rect", wrapDef("<collision><rect minX=\"-0.2\" minY=\"0.1\" maxX=\"0.6\" maxY=\"0.5\"/></collision>"));

	reg.clearDefinitions();
	reg.loadDefinitionsFromFolder(t.root.string(), assets::AssetChecks::Game);
	const AssetDefinition* def = reg.getDefinition("TestAsset");
	ASSERT_NE(def, nullptr);

	EXPECT_EQ(def->collisionFor(0).type, CollisionShapeType::Rect);
	// center = ((min+max)/2), halfExtents = ((max-min)/2)
	EXPECT_FLOAT_EQ(def->collisionFor(0).offsetMeters.x, 0.2F);
	EXPECT_FLOAT_EQ(def->collisionFor(0).offsetMeters.y, 0.3F);
	EXPECT_FLOAT_EQ(def->collisionFor(0).halfExtentsMeters.x, 0.4F);
	EXPECT_FLOAT_EQ(def->collisionFor(0).halfExtentsMeters.y, 0.2F);
	EXPECT_TRUE(def->collisionFor(0).blocks());
}

TEST(CollisionShapeTest, RectInvertedOrDegenerateIsNone) {
	auto&	   reg = AssetRegistry::Get();
	TempAssets t;
	// maxX <= minX (inverted) and maxY <= minY (degenerate) -> ignored.
	t.writeXml("RectBad", wrapDef("<collision><rect minX=\"1.0\" minY=\"1.0\" maxX=\"0.0\" maxY=\"1.0\"/></collision>"));

	reg.clearDefinitions();
	reg.loadDefinitionsFromFolder(t.root.string(), assets::AssetChecks::Game);
	const AssetDefinition* def = reg.getDefinition("TestAsset");
	ASSERT_NE(def, nullptr);

	EXPECT_EQ(def->collisionFor(0).type, CollisionShapeType::None);
	EXPECT_FALSE(def->collisionFor(0).blocks());
}

TEST(CollisionShapeTest, RectCornersLocalAreCcw) {
	CollisionShape shape;
	shape.type			   = CollisionShapeType::Rect;
	shape.offsetMeters	   = {1.0F, 2.0F};
	shape.halfExtentsMeters = {0.5F, 0.25F};

	const std::array<glm::vec2, 4> corners = shape.rectCornersLocal();
	// CCW from bottom-left: (-hx,-hy), (+hx,-hy), (+hx,+hy), (-hx,+hy), about center.
	EXPECT_FLOAT_EQ(corners[0].x, 0.5F);
	EXPECT_FLOAT_EQ(corners[0].y, 1.75F);
	EXPECT_FLOAT_EQ(corners[1].x, 1.5F);
	EXPECT_FLOAT_EQ(corners[1].y, 1.75F);
	EXPECT_FLOAT_EQ(corners[2].x, 1.5F);
	EXPECT_FLOAT_EQ(corners[2].y, 2.25F);
	EXPECT_FLOAT_EQ(corners[3].x, 0.5F);
	EXPECT_FLOAT_EQ(corners[3].y, 2.25F);

	// Shoelace > 0 confirms CCW winding.
	float area2 = 0.0F;
	for (int i = 0; i < 4; ++i) {
		const glm::vec2& a = corners[i];
		const glm::vec2& b = corners[(i + 1) % 4];
		area2 += a.x * b.y - b.x * a.y;
	}
	EXPECT_GT(area2, 0.0F);
}

TEST(CollisionShapeTest, PolygonParsesPoints) {
	auto&	   reg = AssetRegistry::Get();
	TempAssets t;
	t.writeXml(
		"Polygon",
		wrapDef(
			"<collision><polygon>"
			"<point x=\"0\" y=\"0\"/>"
			"<point x=\"1\" y=\"0\"/>"
			"<point x=\"0.5\" y=\"1\"/>"
			"</polygon></collision>"
		)
	);

	reg.clearDefinitions();
	reg.loadDefinitionsFromFolder(t.root.string(), assets::AssetChecks::Game);
	const AssetDefinition* def = reg.getDefinition("TestAsset");
	ASSERT_NE(def, nullptr);

	EXPECT_EQ(def->collisionFor(0).type, CollisionShapeType::Polygon);
	ASSERT_EQ(def->collisionFor(0).pointsMeters.size(), 3U);
	EXPECT_FLOAT_EQ(def->collisionFor(0).pointsMeters[0].x, 0.0F);
	EXPECT_FLOAT_EQ(def->collisionFor(0).pointsMeters[1].x, 1.0F);
	EXPECT_FLOAT_EQ(def->collisionFor(0).pointsMeters[2].x, 0.5F);
	EXPECT_FLOAT_EQ(def->collisionFor(0).pointsMeters[2].y, 1.0F);
	EXPECT_TRUE(def->collisionFor(0).blocks());
}

TEST(CollisionShapeTest, PolygonTooFewPointsIsNone) {
	auto&	   reg = AssetRegistry::Get();
	TempAssets t;
	t.writeXml(
		"TooFewPoints",
		wrapDef(
			"<collision><polygon>"
			"<point x=\"0\" y=\"0\"/>"
			"<point x=\"1\" y=\"0\"/>"
			"</polygon></collision>"
		)
	);

	reg.clearDefinitions();
	reg.loadDefinitionsFromFolder(t.root.string(), assets::AssetChecks::Game);
	const AssetDefinition* def = reg.getDefinition("TestAsset");
	ASSERT_NE(def, nullptr);

	EXPECT_EQ(def->collisionFor(0).type, CollisionShapeType::None);
	EXPECT_FALSE(def->collisionFor(0).blocks());
}

namespace {

	// Loads TestAsset with the polygon `points` ("x,y" pairs) as its <collision>.
	const AssetDefinition* loadPolygonDef(TempAssets& t, std::initializer_list<glm::vec2> points) {
		std::string inner = "<collision><polygon>";
		for (const glm::vec2 point : points) {
			inner += "<point x=\"" + std::to_string(point.x) + "\" y=\"" + std::to_string(point.y) + "\"/>";
		}
		inner += "</polygon></collision>";
		t.writeXml("PolygonDef", wrapDef(inner));
		AssetRegistry::Get().clearDefinitions();
		AssetRegistry::Get().loadDefinitionsFromFolder(t.root.string(), assets::AssetChecks::Game);
		return AssetRegistry::Get().getDefinition("TestAsset");
	}

	bool reportsCollisionError(const std::string& defName) {
		for (const ValidationIssue& issue : AssetRegistry::Get().getValidationReport().issues) {
			if (issue.severity == Severity::Error && issue.defName == defName && issue.field == "collision") {
				return true;
			}
		}
		return false;
	}

} // namespace

// A polygon the nav mesh can't take is an error naming the def, and the def blocks nothing rather
// than handing the mesh a ring it can't cut: one that crosses itself, and one that repeats its first
// point at the end (a zero-length closing edge).
TEST(CollisionShapeTest, PolygonTheNavMeshCannotTakeIsAnError) {
	for (const bool crossing : {true, false}) {
		SCOPED_TRACE(crossing ? "crossing" : "repeated closing point");
		TempAssets			   t;
		const AssetDefinition* def = crossing ? loadPolygonDef(t, {{0.0F, 0.0F}, {1.0F, 1.0F}, {1.0F, 0.0F}, {0.0F, 1.0F}})
											  : loadPolygonDef(t, {{0.0F, 0.0F}, {1.0F, 0.0F}, {0.5F, 1.0F}, {0.0F, 0.0F}});
		ASSERT_NE(def, nullptr);
		EXPECT_FALSE(def->collisionFor(0).blocks());
		EXPECT_TRUE(reportsCollisionError("TestAsset"));
	}
	AssetRegistry::Get().clearDefinitions();
}

// A def whose age classes have different bad polygons gets one error that names each class.
TEST(CollisionShapeTest, OneErrorNamesEveryFailingAgeClass) {
	AssetRegistry& registry = AssetRegistry::Get();
	registry.clearDefinitions();
	AssetDefinition def;
	def.defName	   = "Test_TwoBadClasses";
	def.ageClasses = {{.name = "young", .weight = 0.5F, .variants = 1}, {.name = "old", .weight = 0.5F, .variants = 1}};
	def.setCollision(0, {.type = CollisionShapeType::Polygon, .pointsMeters = {{0.0F, 0.0F}, {1.0F, 1.0F}, {1.0F, 0.0F}, {0.0F, 1.0F}}});
	def.setCollision(1, {.type = CollisionShapeType::Polygon, .pointsMeters = {{0.0F, 0.0F}, {1.0F, 0.0F}, {0.5F, 1.0F}, {0.0F, 0.0F}}});
	registry.registerTestDefinition(def);

	int		   errors = 0;
	std::string message;
	for (const ValidationIssue& issue : registry.getValidationReport().issues) {
		if (issue.defName == "Test_TwoBadClasses" && issue.field == "collision") {
			++errors;
			message = issue.message;
		}
	}
	EXPECT_EQ(errors, 1);
	EXPECT_NE(message.find("age class 0"), std::string::npos) << message;
	EXPECT_NE(message.find("age class 1"), std::string::npos) << message;
	EXPECT_FALSE(registry.getDefinition("Test_TwoBadClasses")->collisionFor(0).blocks());
	EXPECT_FALSE(registry.getDefinition("Test_TwoBadClasses")->collisionFor(1).blocks());
	registry.clearDefinitions();
}

// A clockwise polygon is a good one, stored counter-clockwise as CollisionShape says.
TEST(CollisionShapeTest, ClockwisePolygonIsStoredCounterClockwise) {
	TempAssets			   t;
	const AssetDefinition* def = loadPolygonDef(t, {{0.0F, 0.0F}, {0.5F, 1.0F}, {1.0F, 0.0F}});
	ASSERT_NE(def, nullptr);
	ASSERT_EQ(def->collisionFor(0).type, CollisionShapeType::Polygon);
	EXPECT_FALSE(reportsCollisionError("TestAsset"));
	const std::vector<glm::vec2>& points = def->collisionFor(0).pointsMeters;
	float						  area2	 = 0.0F;
	for (size_t i = 0; i < points.size(); ++i) {
		const glm::vec2& a = points[i];
		const glm::vec2& b = points[(i + 1) % points.size()];
		area2 += a.x * b.y - b.x * a.y;
	}
	EXPECT_GT(area2, 0.0F);
	AssetRegistry::Get().clearDefinitions();
}

TEST(CollisionShapeTest, EmptyCollisionBlockIsNone) {
	auto&	   reg = AssetRegistry::Get();
	TempAssets t;
	t.writeXml("EmptyCollision", wrapDef("<collision></collision>"));

	reg.clearDefinitions();
	reg.loadDefinitionsFromFolder(t.root.string(), assets::AssetChecks::Game);
	const AssetDefinition* def = reg.getDefinition("TestAsset");
	ASSERT_NE(def, nullptr);

	EXPECT_EQ(def->collisionFor(0).type, CollisionShapeType::None);
	EXPECT_FALSE(def->collisionFor(0).blocks());
}

// End-to-end: the tree defs carry no XML <collision>, so these exercise the
// Lua-emit (asset:setCollisionRect) + capture path. Half-extent each axis is half
// the trunk width, which deciduous.lua takes from the age alone (its trunkWidth
// curve through each class's age), so the footprint is a stable square per class.
TEST(CollisionShapeTest, OakTreeRectFollowsTrunkByAgeClass) {
	auto&	   reg = AssetRegistry::Get();
	reg.clearDefinitions();
	ASSERT_TRUE(loadShipped(reg, "flora/OakTree"));

	const AssetDefinition* def = reg.getDefinition("Flora_TreeOak");
	ASSERT_NE(def, nullptr);
	ASSERT_EQ(def->ageClasses.size(), 3U);
	const float halves[] = {0.125F, 0.225F, 0.36F}; // sapling, mature, veteran
	for (uint8_t a = 0; a < 3; ++a) {
		EXPECT_EQ(def->collisionFor(a).type, CollisionShapeType::Rect);
		EXPECT_NEAR(def->collisionFor(a).halfExtentsMeters.x, halves[a], 1e-5F);
		EXPECT_NEAR(def->collisionFor(a).halfExtentsMeters.y, halves[a], 1e-5F);
	}
}

// The oak's mesh is a pure function of (age class, variant): generated twice it is the same, and
// two variants of a class differ.
TEST(CollisionShapeTest, OakGeneratorIsDeterministicPerVariant) {
	auto&	 reg = AssetRegistry::Get();
	reg.clearDefinitions();
	ASSERT_TRUE(loadShipped(reg, "flora/OakTree"));
	const AssetDefinition* def = reg.getDefinition("Flora_TreeOak");
	ASSERT_NE(def, nullptr);

	const auto generate = [&](TreeTraits traits) {
		GeneratedAsset asset;
		EXPECT_TRUE(reg.generateAsset(def->defName, AssetRegistry::generationSeed(*def, traits), asset, traits));
		std::vector<cedar::Vec2> points;
		for (const auto& path : asset.paths) {
			points.insert(points.end(), path.vertices.begin(), path.vertices.end());
		}
		return points;
	};
	for (uint8_t a = 0; a < 3; ++a) {
		const auto first = generate({.ageClass = a, .variant = 0});
		ASSERT_FALSE(first.empty());
		EXPECT_EQ(first, generate({.ageClass = a, .variant = 0})) << "age class " << int(a);
		EXPECT_NE(first, generate({.ageClass = a, .variant = 1})) << "age class " << int(a);
	}
}

TEST(CollisionShapeTest, MapleTreeRectFollowsTrunkByAgeClass) {
	auto&	   reg = AssetRegistry::Get();
	reg.clearDefinitions();
	ASSERT_TRUE(loadShipped(reg, "flora/MapleTree"));

	const AssetDefinition* def = reg.getDefinition("Flora_TreeMaple");
	ASSERT_NE(def, nullptr);
	ASSERT_EQ(def->ageClasses.size(), 3U);
	const float halves[] = {0.095F, 0.17F, 0.25F}; // sapling, mature, veteran
	for (uint8_t a = 0; a < 3; ++a) {
		EXPECT_EQ(def->collisionFor(a).type, CollisionShapeType::Rect);
		EXPECT_NEAR(def->collisionFor(a).halfExtentsMeters.x, halves[a], 1e-5F);
	}
}

TEST(CollisionShapeTest, PalmTreeHasRectHalfExtent0_06) {
	auto&	   reg = AssetRegistry::Get();
	reg.clearDefinitions();
	ASSERT_TRUE(loadShipped(reg, "flora/PalmTree"));

	const AssetDefinition* def = reg.getDefinition("Flora_TreePalm");
	ASSERT_NE(def, nullptr);
	EXPECT_EQ(def->collisionFor(0).type, CollisionShapeType::Rect);
	EXPECT_FLOAT_EQ(def->collisionFor(0).halfExtentsMeters.x, 0.06F);
	EXPECT_FLOAT_EQ(def->collisionFor(0).halfExtentsMeters.y, 0.06F);
}

TEST(CollisionShapeTest, PineTreeHasRectHalfExtent0_09) {
	auto&	   reg = AssetRegistry::Get();
	reg.clearDefinitions();
	ASSERT_TRUE(loadShipped(reg, "flora/PineTree"));

	const AssetDefinition* def = reg.getDefinition("Flora_TreePine");
	ASSERT_NE(def, nullptr);
	EXPECT_EQ(def->collisionFor(0).type, CollisionShapeType::Rect);
	EXPECT_FLOAT_EQ(def->collisionFor(0).halfExtentsMeters.x, 0.09F);
	EXPECT_FLOAT_EQ(def->collisionFor(0).halfExtentsMeters.y, 0.09F);
}

TEST(CollisionShapeTest, RectDegenerateYIsNone) {
	auto&	   reg = AssetRegistry::Get();
	TempAssets t;
	// Valid x range but equal y (zero height) -> degenerate, should be ignored.
	t.writeXml("RectBadY", wrapDef("<collision><rect minX=\"0\" minY=\"0\" maxX=\"1\" maxY=\"0\"/></collision>"));

	reg.clearDefinitions();
	reg.loadDefinitionsFromFolder(t.root.string(), assets::AssetChecks::Game);
	const AssetDefinition* def = reg.getDefinition("TestAsset");
	ASSERT_NE(def, nullptr);

	EXPECT_EQ(def->collisionFor(0).type, CollisionShapeType::None);
	EXPECT_FALSE(def->collisionFor(0).blocks());
}

TEST(CollisionShapeTest, XmlCollisionWinsOverLuaEmit) {
	auto&	   reg = AssetRegistry::Get();
	TempAssets t;
	// Same generator as OakTree (deciduous.lua with a 0.5 m trunk -> would emit half-extents 0.25),
	// but XML <collision> supplies half-extents 0.1. XML must win.
	t.writeXml(
		"XmlWins",
		"<?xml version=\"1.0\"?>"
		"<AssetDefinitions><AssetDef>"
		"<defName>TestXmlWins</defName>"
		"<assetType>procedural</assetType>"
		"<generator>"
		"<scriptPath>@shared/deciduous.lua</scriptPath>"
		"<params><trunkWidth>0.55:0.5</trunkWidth></params>"
		"</generator>"
		"<detailLevels>24</detailLevels>"
		"<collision><rect minX=\"-0.1\" minY=\"-0.1\" maxX=\"0.1\" maxY=\"0.1\"/></collision>"
		"</AssetDef></AssetDefinitions>"
	);

	reg.clearDefinitions();
	reg.setSharedScriptsPath(test_support::repoRoot() / "assets" / "shared" / "scripts");
	ASSERT_TRUE(loadShippedViewConfig());
	reg.loadDefinitionsFromFolder(t.root.string(), assets::AssetChecks::Game);
	ASSERT_TRUE(loadedClean(reg));
	const AssetDefinition* def = reg.getDefinition("TestXmlWins");
	ASSERT_NE(def, nullptr);

	// XML half-extents are 0.1; Lua would have emitted 0.25. XML must win.
	EXPECT_EQ(def->collisionFor(0).type, CollisionShapeType::Rect);
	EXPECT_FLOAT_EQ(def->collisionFor(0).halfExtentsMeters.x, 0.1F);
	EXPECT_FLOAT_EQ(def->collisionFor(0).halfExtentsMeters.y, 0.1F);
}

TEST(CollisionShapeTest, LuaDegenerateRectIsNone) {
	namespace fs = std::filesystem;

	auto&	  reg = AssetRegistry::Get();
	TempAssets t;

	// Write a local Lua script that calls setCollisionRect with zero half-extents
	// (degenerate) and also adds one trivial path so generateAsset succeeds.
	const std::string luaBody =
		"local p = Path()\n"
		"p:addVertex(0, 0)\n"
		"p:addVertex(1, 0)\n"
		"p:addVertex(0, 1)\n"
		"p:close()\n"
		"asset:addPath(p)\n"
		"asset:setCollisionRect(0, 0, 0, 0)\n";

	// Write the .lua file into the temp asset folder so the registry resolves it
	// as a local (non-@shared) script path relative to the asset's baseFolder.
	const fs::path assetDir = t.root / "DegenerateRect";
	fs::create_directories(assetDir);
	std::ofstream(assetDir / "degenerate.lua") << luaBody;
	std::ofstream(assetDir / "DegenerateRect.xml") <<
		"<?xml version=\"1.0\"?>"
		"<AssetDefinitions><AssetDef>"
		"<defName>TestDegenerateRect</defName>"
		"<assetType>procedural</assetType>"
		"<generator><scriptPath>degenerate.lua</scriptPath></generator>"
		"</AssetDef></AssetDefinitions>";

	reg.clearDefinitions();
	reg.loadDefinitionsFromFolder(t.root.string(), assets::AssetChecks::Game);
	const AssetDefinition* def = reg.getDefinition("TestDegenerateRect");
	ASSERT_NE(def, nullptr);

	// The guard in setCollisionRect should have rejected the zero-area rect.
	assets::GeneratedAsset drawn;
	ASSERT_TRUE(reg.generateAsset("TestDegenerateRect", 0, drawn));
	EXPECT_EQ(drawn.paths.size(), 1U) << "the script ran to its end";
	EXPECT_FALSE(drawn.emittedCollision.has_value());
	EXPECT_EQ(def->collisionFor(0).type, CollisionShapeType::None);
	EXPECT_FALSE(def->collisionFor(0).blocks());
}

TEST(CollisionShapeTest, BerryBushHasNoCollision) {
	auto&	  reg = AssetRegistry::Get();
	reg.clearDefinitions();
	ASSERT_TRUE(loadShipped(reg, "flora/BerryBush"));

	// BerryBush defName - find whatever loaded
	const auto names = reg.getDefinitionNames();
	ASSERT_FALSE(names.empty());
	const AssetDefinition* def = reg.getDefinition(names[0]);
	ASSERT_NE(def, nullptr);
	EXPECT_EQ(def->collisionFor(0).type, CollisionShapeType::None);
	EXPECT_FALSE(def->collisionFor(0).blocks());
}

// SVG <metadata> collision: an aabb authored in SVG user units converts to a
// Rect in local meters via localMeters = (pt - svgCenter) * scaleFactor, where
// scaleFactor = worldHeight / bboxHeight and svgCenter is the loaded-vertex bbox
// center -- the SAME transform getTemplate + DynamicEntityRenderSystem apply.
TEST(CollisionShapeTest, SvgMetadataAabbToRect) {
	auto&	   reg = AssetRegistry::Get();
	TempAssets t;

	// Path bbox 0..100 on both axes -> center (50,50), height 100.
	// worldHeight 1.0 -> scaleFactor 0.01.
	// aabb min=(20,30) max=(80,90):
	//   localMin = (20-50, 30-50)*0.01 = (-0.3, -0.2)
	//   localMax = (80-50, 90-50)*0.01 = ( 0.3,  0.4)
	//   offset = (0.0, 0.1), halfExtents = (0.3, 0.3)
	const std::string meta = "<metadata><collision><shape type=\"aabb\" min=\"20,30\" max=\"80,90\"/></collision></metadata>";
	t.writeFile("Aabb", "shape.svg", svgRect(0, 0, 100, 100, meta));
	t.writeXml("Aabb", wrapSimpleDef("shape.svg", 1.0F));

	reg.clearDefinitions();
	reg.loadDefinitionsFromFolder(t.root.string(), assets::AssetChecks::Game);
	const AssetDefinition* def = reg.getDefinition("TestAsset");
	ASSERT_NE(def, nullptr);

	EXPECT_EQ(def->collisionFor(0).type, CollisionShapeType::Rect);
	EXPECT_FLOAT_EQ(def->collisionFor(0).offsetMeters.x, 0.0F);
	EXPECT_FLOAT_EQ(def->collisionFor(0).offsetMeters.y, 0.1F);
	EXPECT_FLOAT_EQ(def->collisionFor(0).halfExtentsMeters.x, 0.3F);
	EXPECT_FLOAT_EQ(def->collisionFor(0).halfExtentsMeters.y, 0.3F);
	EXPECT_TRUE(def->collisionFor(0).blocks());
}

// SVG metadata wins over an XML <collision> for simple assets.
TEST(CollisionShapeTest, SvgMetadataWinsOverXml) {
	auto&	   reg = AssetRegistry::Get();
	TempAssets t;

	// SVG aabb centered on bbox -> Rect offset (0,0), half-extents (0.5,0.5)
	// (bbox 0..100, worldHeight 1.0, scaleFactor 0.01, aabb 0..100).
	const std::string meta = "<metadata><collision><shape type=\"aabb\" min=\"0,0\" max=\"100,100\"/></collision></metadata>";
	t.writeFile("SvgWins", "shape.svg", svgRect(0, 0, 100, 100, meta));
	// Competing XML collision with different half-extents; SVG must win.
	t.writeXml("SvgWins", wrapSimpleDef("shape.svg", 1.0F, "<collision><rect minX=\"-0.05\" minY=\"-0.05\" maxX=\"0.05\" maxY=\"0.05\"/></collision>"));

	reg.clearDefinitions();
	reg.loadDefinitionsFromFolder(t.root.string(), assets::AssetChecks::Game);
	const AssetDefinition* def = reg.getDefinition("TestAsset");
	ASSERT_NE(def, nullptr);

	EXPECT_EQ(def->collisionFor(0).type, CollisionShapeType::Rect);
	// SVG-derived half-extents (0.5), not the XML's 0.05.
	EXPECT_FLOAT_EQ(def->collisionFor(0).halfExtentsMeters.x, 0.5F);
	EXPECT_FLOAT_EQ(def->collisionFor(0).halfExtentsMeters.y, 0.5F);
}

// Metadata that is no shape leaves the def the collider its XML gives, so it is a warning there.
TEST(CollisionShapeTest, SvgMetadataThatIsNoShapeLeavesTheXmlsCollider) {
	auto&	   reg = AssetRegistry::Get();
	TempAssets t;
	t.writeFile("Empty", "shape.svg", svgRect(0, 0, 100, 100, "<metadata><collision/></metadata>"));
	t.writeXml("Empty", wrapSimpleDef("shape.svg", 1.0F, "<collision><rect minX=\"-0.05\" minY=\"-0.05\" maxX=\"0.05\" maxY=\"0.05\"/></collision>"));
	reg.clearDefinitions();
	reg.loadDefinitionsFromFolder(t.root.string(), assets::AssetChecks::Game);
	const AssetDefinition* def = reg.getDefinition("TestAsset");
	ASSERT_NE(def, nullptr);
	EXPECT_FLOAT_EQ(def->collisionFor(0).halfExtentsMeters.x, 0.05F);
	EXPECT_EQ(reg.getValidationReport().errorCount(), 0);
	EXPECT_TRUE(std::ranges::any_of(reg.getValidationReport().issues, [](const assets::ValidationIssue& issue) {
		return issue.severity == assets::Severity::Warning && issue.message == "shape.svg has a <collision> with no <shape>; the def's own <collision> is used";
	}));
}

// An SVG aabb of zero height, or a shape that reaches past what a drawing may, yields no collider.
TEST(CollisionShapeTest, SvgMetadataThatIsNoShapeIsAnErrorOfTheLoad) {
	struct Row {
		std::string collision;
		std::string problem;
	};
	auto& reg = AssetRegistry::Get();
	for (const Row& row : std::vector<Row>{
			 {"", "with no <shape>"},
			 {"<shape type=\"aabb\" min=\"20\" max=\"80,50\"/>", "aabb whose min or max isn't"},
			 {"<shape type=\"aabb\" min=\"20,50\" max=\"80,50\"/>", "aabb with no area"},
			 {"<shape type=\"aabb\" min=\"-1e38,20\" max=\"1e38,80\"/>", "aabb reaching past 100 m"},
			 {"<shape type=\"polygon\" vertices=\"0,0 1e30,0 1e30,1e30\"/>", "polygon reaching past 100 m"},
			 {"<shape type=\"polygon\" vertices=\"0,0 100;0 100,100\"/>", "polygon with the vertex '100;0'"},
			 {"<shape type=\"polygon\" vertices=\"0,0 100,0\"/>", "polygon of fewer than 3 points"},
			 {"<shape type=\"circle\"/>", "<shape> of the type 'circle'"},
		 }) {
		SCOPED_TRACE(row.collision);
		TempAssets t;
		t.writeFile("DegAabb", "shape.svg", svgRect(0, 0, 100, 100, "<metadata><collision>" + row.collision + "</collision></metadata>"));
		t.writeXml("DegAabb", wrapSimpleDef("shape.svg", 1.0F));

		reg.clearDefinitions();
		reg.loadDefinitionsFromFolder(t.root.string(), assets::AssetChecks::Game);
		const AssetDefinition* def = reg.getDefinition("TestAsset");
		ASSERT_NE(def, nullptr);

		EXPECT_EQ(def->collisionFor(0).type, CollisionShapeType::None);
		EXPECT_FALSE(def->collisionFor(0).blocks());
		const std::vector<assets::ValidationIssue>& issues = reg.getValidationReport().issues;
		EXPECT_EQ(std::ranges::count_if(issues, [&row](const assets::ValidationIssue& issue) {
			return issue.severity == assets::Severity::Error && issue.defName == "TestAsset" && issue.field == "collision" &&
				   issue.message.starts_with("shape.svg has a <collision> " + row.problem);
		}), 1);
	}
}

// SVG polygon metadata -> Polygon collider with each vertex in local meters.
TEST(CollisionShapeTest, SvgMetadataPolygon) {
	auto&	   reg = AssetRegistry::Get();
	TempAssets t;

	// bbox 0..100, center (50,50), scaleFactor 0.01.
	// (50,0)  -> (0, -0.5)
	// (100,100) -> (0.5, 0.5)
	// (0,100) -> (-0.5, 0.5)
	const std::string meta =
		"<metadata><collision><shape type=\"polygon\" vertices=\"50,0 100,100 0,100\"/></collision></metadata>";
	t.writeFile("Poly", "shape.svg", svgRect(0, 0, 100, 100, meta));
	t.writeXml("Poly", wrapSimpleDef("shape.svg", 1.0F));

	reg.clearDefinitions();
	reg.loadDefinitionsFromFolder(t.root.string(), assets::AssetChecks::Game);
	const AssetDefinition* def = reg.getDefinition("TestAsset");
	ASSERT_NE(def, nullptr);

	EXPECT_EQ(def->collisionFor(0).type, CollisionShapeType::Polygon);
	ASSERT_EQ(def->collisionFor(0).pointsMeters.size(), 3U);
	EXPECT_FLOAT_EQ(def->collisionFor(0).pointsMeters[0].x, 0.0F);
	EXPECT_FLOAT_EQ(def->collisionFor(0).pointsMeters[0].y, -0.5F);
	EXPECT_FLOAT_EQ(def->collisionFor(0).pointsMeters[1].x, 0.5F);
	EXPECT_FLOAT_EQ(def->collisionFor(0).pointsMeters[1].y, 0.5F);
	EXPECT_FLOAT_EQ(def->collisionFor(0).pointsMeters[2].x, -0.5F);
	EXPECT_TRUE(def->collisionFor(0).blocks());
}

// Real-asset smoke: the shipped BigRock declares its collider in SVG metadata, a polygon on its
// rim's eleven points, so it loads as that polygon end-to-end, in the pivot frame (the rim's bbox
// centre, (78, 61), at 1.5 m over 90 units) and with nothing for the validation report.
TEST(CollisionShapeTest, BigRockHasRimPolygonFromSvgMetadata) {
	auto&	 reg = AssetRegistry::Get();
	reg.clearDefinitions();
	ASSERT_TRUE(loadShipped(reg, "misc/BigRock"));

	const AssetDefinition* def = reg.getDefinition("BigRock");
	ASSERT_NE(def, nullptr);
	ASSERT_EQ(def->collisionFor(0).type, CollisionShapeType::Polygon);
	EXPECT_FALSE(reportsCollisionError("BigRock"));
	const std::vector<glm::vec2>& points = def->collisionFor(0).pointsMeters;
	const std::vector<glm::vec2>  rim{{40, 26}, {72, 16}, {104, 22}, {128, 42}, {136, 70}, {122, 96}, {92, 106}, {58, 104}, {32, 90}, {20, 62}, {26, 40}};
	ASSERT_EQ(points.size(), rim.size());
	for (const glm::vec2 svg : rim) {
		const glm::vec2 expected = (svg - glm::vec2{78.0F, 61.0F}) * (1.5F / 90.0F);
		const bool		found	 = std::any_of(points.begin(), points.end(), [&](glm::vec2 point) {
			   return std::abs(point.x - expected.x) < 1e-4F && std::abs(point.y - expected.y) < 1e-4F;
		   });
		EXPECT_TRUE(found) << "rim point " << svg.x << "," << svg.y;
	}
	reg.clearDefinitions();
}

// A simple (SVG-backed) asset with no <metadata> block in its SVG but a <collision>
// in the XML must keep the XML collider. The SVG-metadata eager pass returns nullopt
// when there's no metadata node, so it must not clobber an already-parsed XML collision.
TEST(CollisionShapeTest, SvgNoMetadataKeepsXmlCollision) {
	auto&	   reg = AssetRegistry::Get();
	TempAssets t;

	// Plain SVG with no <metadata> at all.
	const std::string plainSvg =
		"<?xml version=\"1.0\"?>"
		"<svg xmlns=\"http://www.w3.org/2000/svg\" viewBox=\"0 0 100 100\" width=\"100\" height=\"100\">"
		"<rect x=\"10\" y=\"10\" width=\"80\" height=\"80\" fill=\"#888888\"/>"
		"</svg>";
	t.writeFile("NoMeta", "shape.svg", plainSvg);

	// XML supplies a known rect; this should survive unchanged.
	t.writeXml(
		"NoMeta",
		wrapSimpleDef(
			"shape.svg",
			1.0F,
			"<collision><rect minX=\"-0.3\" minY=\"-0.2\" maxX=\"0.3\" maxY=\"0.2\"/></collision>"
		)
	);

	reg.clearDefinitions();
	reg.loadDefinitionsFromFolder(t.root.string(), assets::AssetChecks::Game);
	const AssetDefinition* def = reg.getDefinition("TestAsset");
	ASSERT_NE(def, nullptr);

	// XML rect must still be present -- SVG eager pass must not have cleared it.
	EXPECT_EQ(def->collisionFor(0).type, CollisionShapeType::Rect);
	EXPECT_FLOAT_EQ(def->collisionFor(0).offsetMeters.x, 0.0F);
	EXPECT_FLOAT_EQ(def->collisionFor(0).offsetMeters.y, 0.0F);
	EXPECT_FLOAT_EQ(def->collisionFor(0).halfExtentsMeters.x, 0.3F);
	EXPECT_FLOAT_EQ(def->collisionFor(0).halfExtentsMeters.y, 0.2F);
	EXPECT_TRUE(def->collisionFor(0).blocks());
}

namespace {

	// A two-class tree (sapling, mature; two variants each) whose generator draws a triangle and
	// sets its rect from `rectLua`, a Lua statement that may read ageClass and variantIndex.
	void writeAgedTree(TempAssets& t, const std::string& defName, const std::string& rectLua, const std::string& extraXml = "") {
		const fs::path dir = t.root / defName;
		fs::create_directories(dir);
		std::ofstream(dir / "gen.lua") << "local p = Path()\n"
										  "p:addVertex(0, 0) p:addVertex(1, 0) p:addVertex(0, 1)\n"
										  "asset:addPath(p)\n"
										+ rectLua + "\n";
		std::ofstream(dir / (defName + ".xml")) << "<?xml version=\"1.0\"?><AssetDefinitions><AssetDef>"
												   "<defName>"
												+ defName
												+ "</defName><assetType>procedural</assetType>"
												  "<generator><scriptPath>gen.lua</scriptPath></generator>"
												  "<ageClasses>"
												  "<ageClass name=\"sapling\" weight=\"0.4\" variants=\"2\"/>"
												  "<ageClass name=\"mature\" weight=\"0.6\" variants=\"2\"/>"
												  "</ageClasses>"
												+ extraXml + "</AssetDef></AssetDefinitions>";
	}

	// The same, without <ageClasses>: one implicit class of two variants.
	void writeImplicitTree(TempAssets& t, const std::string& defName, const std::string& rectLua, const std::string& extraXml = "") {
		const fs::path dir = t.root / defName;
		fs::create_directories(dir);
		std::ofstream(dir / "gen.lua") << "local p = Path()\n"
										  "p:addVertex(0, 0) p:addVertex(1, 0) p:addVertex(0, 1)\n"
										  "asset:addPath(p)\n"
										+ rectLua + "\n";
		std::ofstream(dir / (defName + ".xml")) << "<?xml version=\"1.0\"?><AssetDefinitions><AssetDef>"
												   "<defName>"
												+ defName
												+ "</defName><assetType>procedural</assetType>"
												  "<generator><scriptPath>gen.lua</scriptPath></generator>"
												  "<variantCount>2</variantCount>"
												+ extraXml + "</AssetDef></AssetDefinitions>";
	}

	// A one-class tree whose triangle reaches `lowReach` meters below the reference density and 1 at
	// and above it, with levels 4 and 24.
	void writeReachTree(TempAssets& t, const std::string& defName, const std::string& lowReach) {
		const fs::path dir = t.root / defName;
		fs::create_directories(dir);
		std::ofstream(dir / "gen.lua") << "local r = detailPxPerMeter < 24 and " + lowReach + " or 1\n"
										  "local p = Path()\n"
										  "p:addVertex(0, 0) p:addVertex(r, 0) p:addVertex(0, 1)\n"
										  "asset:addPath(p)\n";
		std::ofstream(dir / (defName + ".xml")) << "<?xml version=\"1.0\"?><AssetDefinitions><AssetDef>"
												   "<defName>"
												+ defName
												+ "</defName><assetType>procedural</assetType>"
												  "<generator><scriptPath>gen.lua</scriptPath></generator>"
												  "<variantCount>1</variantCount>"
												  "<detailLevels>4, 24</detailLevels></AssetDef></AssetDefinitions>";
	}

} // namespace

// The rect is captured per age class, from each class's variant 0.
TEST(CollisionShapeTest, LuaRectIsCapturedPerAgeClass) {
	auto&	   reg = AssetRegistry::Get();
	TempAssets t;
	writeAgedTree(t, "PerClass", "asset:setCollisionRect(ageClass == 'mature' and 0.4 or 0.1, 0.2, 0, 0.05)");

	reg.clearDefinitions();
	reg.loadDefinitionsFromFolder(t.root.string(), assets::AssetChecks::Game);
	const AssetDefinition* def = reg.getDefinition("PerClass");
	ASSERT_NE(def, nullptr);

	EXPECT_EQ(def->collisionFor(0).type, CollisionShapeType::Rect);
	EXPECT_FLOAT_EQ(def->collisionFor(0).halfExtentsMeters.x, 0.1F);
	EXPECT_FLOAT_EQ(def->collisionFor(0).offsetMeters.y, 0.05F);
	EXPECT_EQ(def->collisionFor(1).type, CollisionShapeType::Rect);
	EXPECT_FLOAT_EQ(def->collisionFor(1).halfExtentsMeters.x, 0.4F);
	EXPECT_FALSE(def->collisionFor(2).blocks());
}

// A def loaded from its one file, not through a folder, still gets a rect for every age class.
TEST(CollisionShapeTest, SingleFileLoadCapturesEveryAgeClass) {
	auto&	   reg = AssetRegistry::Get();
	TempAssets t;
	writeAgedTree(t, "OneFile", "asset:setCollisionRect(ageClass == 'mature' and 0.4 or 0.1, 0.2, 0, 0.05)");

	reg.clearDefinitions();
	ASSERT_TRUE(reg.loadDefinitions((t.root / "OneFile" / "OneFile.xml").string(), assets::AssetChecks::Game));
	const AssetDefinition* def = reg.getDefinition("OneFile");
	ASSERT_NE(def, nullptr);
	EXPECT_FLOAT_EQ(def->collisionFor(0).halfExtentsMeters.x, 0.1F);
	EXPECT_FLOAT_EQ(def->collisionFor(1).halfExtentsMeters.x, 0.4F);
}

// An XML <collision> applies to every age class and wins over the generator.
TEST(CollisionShapeTest, XmlRectCoversEveryAgeClass) {
	auto&	   reg = AssetRegistry::Get();
	TempAssets t;
	writeAgedTree(t, "XmlAged", "asset:setCollisionRect(0.4, 0.4, 0, 0)");
	const fs::path xml = t.root / "XmlAged" / "XmlAged.xml";
	std::ofstream(xml) << "<?xml version=\"1.0\"?><AssetDefinitions><AssetDef>"
						  "<defName>XmlAged</defName><assetType>procedural</assetType>"
						  "<generator><scriptPath>gen.lua</scriptPath></generator>"
						  "<ageClasses><ageClass name=\"sapling\" weight=\"0.4\" variants=\"1\"/>"
						  "<ageClass name=\"mature\" weight=\"0.6\" variants=\"1\"/></ageClasses>"
						  "<collision><rect minX=\"-0.1\" minY=\"-0.1\" maxX=\"0.1\" maxY=\"0.1\"/></collision>"
						  "</AssetDef></AssetDefinitions>";

	reg.clearDefinitions();
	reg.loadDefinitionsFromFolder(t.root.string(), assets::AssetChecks::Game);
	const AssetDefinition* def = reg.getDefinition("XmlAged");
	ASSERT_NE(def, nullptr);
	EXPECT_FLOAT_EQ(def->collisionFor(0).halfExtentsMeters.x, 0.1F);
	EXPECT_FLOAT_EQ(def->collisionFor(1).halfExtentsMeters.x, 0.1F);
}

// The render smoke fails a def whose rect differs between two variants of one age class, and
// names the def and the class; a rect that differs only between classes passes.
TEST(CollisionShapeTest, VariantDependentRectFailsSmokeCheck) {
	auto&	   reg = AssetRegistry::Get();
	TempAssets t;
	writeAgedTree(t, "Steady", "asset:setCollisionRect(ageClass == 'mature' and 0.4 or 0.1, 0.2, 0, 0)");
	writeAgedTree(t, "Drifting", "asset:setCollisionRect(ageClass == 'mature' and 0.1 + 0.1 * variantIndex or 0.1, 0.2, 0, 0)");
	writeImplicitTree(t, "SteadyFlat", "asset:setCollisionRect(0.1, 0.2, 0, 0)");
	writeImplicitTree(t, "DriftingFlat", "asset:setCollisionRect(0.1 + 0.1 * variantIndex, 0.2, 0, 0)");

	reg.clearDefinitions();
	reg.loadDefinitionsFromFolder(t.root.string(), assets::AssetChecks::Game);
	ValidationReport report;
	reg.checkCollisionVariantIndependence(report);

	ASSERT_EQ(report.errorCount(), 2);
	// Sorted by def name.
	EXPECT_EQ(report.issues[0].defName, "Drifting");
	EXPECT_NE(report.issues[0].message.find("'mature'"), std::string::npos);
	EXPECT_EQ(report.issues[1].defName, "DriftingFlat");
	EXPECT_NE(report.issues[1].message.find("age class 0 "), std::string::npos);
}

// The render smoke builds every detail level of an aged def: a rect that follows the density fails
// it at each template, one that doesn't passes.
TEST(CollisionShapeTest, LevelDependentRectFailsSmokeCheck) {
	auto&	   reg = AssetRegistry::Get();
	TempAssets t;
	writeAgedTree(t, "Steady", "asset:setCollisionRect(0.1, 0.2, 0, 0)", "<detailLevels>4, 24</detailLevels>");
	writeAgedTree(t, "Drifting", "asset:setCollisionRect(0.1 + detailPxPerMeter / 1000, 0.2, 0, 0)", "<detailLevels>4, 24</detailLevels>");

	reg.clearDefinitions();
	reg.loadDefinitionsFromFolder(t.root.string(), assets::AssetChecks::Game);
	ValidationReport report;
	reg.checkDetailLevels(report);

	ASSERT_EQ(report.errorCount(), 4); // two classes of two variants, each off at level 4
	for (const auto& issue : report.issues) {
		EXPECT_EQ(issue.defName, "Drifting");
		EXPECT_NE(issue.message.find("at 4 px/m"), std::string::npos) << issue.message;
	}
}

// A def whose script fails is reported once by the render smoke, at its first failing level, whether the reference level
// drew or not; the def after it is still checked.
TEST(CollisionShapeTest, AFailingLevelIsOneSmokeErrorADef) {
	auto&			  reg = AssetRegistry::Get();
	TempAssets		  t;
	const std::string levels = "<detailLevels>4, 24</detailLevels>";
	writeAgedTree(t, "Coarse", "if detailPxPerMeter < 20 then error('too coarse') end", levels);
	writeAgedTree(t, "Every", "error('at every level')", levels);
	writeAgedTree(t, "Later", "asset:setCollisionRect(0.1 + detailPxPerMeter / 1000, 0.2, 0, 0)", levels);

	reg.clearDefinitions();
	reg.loadDefinitionsFromFolder(t.root.string(), assets::AssetChecks::Game);
	ValidationReport report;
	reg.checkDetailLevels(report);

	ASSERT_EQ(report.errorCount(), 6);
	EXPECT_NE(report.issues[0].message.find("Coarse age class 'sapling' variant 0 at 4 px/m"), std::string::npos) << report.issues[0].message;
	EXPECT_NE(report.issues[0].message.find("too coarse"), std::string::npos) << report.issues[0].message;
	EXPECT_EQ(report.issues[1].defName, "Every");
	for (size_t i = 2; i < 6; ++i) {
		EXPECT_EQ(report.issues[i].defName, "Later");
	}
}

// The render smoke runs what the load and the level check don't: an item whose collision is in its XML, variants past the
// first without <ageClasses>, marks, and groundcover. One error a def, with the script and what it raised.
TEST(CollisionShapeTest, AGeneratorTheLoadDoesNotRunFailsSmokeCheck) {
	auto&	   reg = AssetRegistry::Get();
	TempAssets t;
	writeImplicitTree(t, "Fine", "asset:setCollisionRect(0.1, 0.2, 0, 0)");
	writeImplicitTree(
		t, "OwnCollision", "error('never run')",
		"<collision><rect minX=\"-0.1\" minY=\"-0.1\" maxX=\"0.1\" maxY=\"0.1\"/></collision>"
	);
	writeImplicitTree(t, "SecondVariant", "asset:setCollisionRect(0.1, 0.2, 0, 0) if variantIndex == 1 then error('second') end");
	writeImplicitTree(t, "Tuft", "if seed == 1 then error('thin') end", "<role>groundcover</role>");
	writeAgedTree(t, "Marked", "if mark == 'chop' then error('no axe') end", "<detailLevels>4, 24</detailLevels>");
	const fs::path marked = t.root / "Marked" / "Marked.xml";
	std::stringstream xml;
	xml << std::ifstream(marked).rdbuf();
	std::string		  withMark = xml.str();
	const std::string script = "</scriptPath>";
	std::ofstream(marked) << withMark.insert(withMark.find(script) + script.size(), "<marks>chop</marks>");

	reg.clearDefinitions();
	reg.loadDefinitionsFromFolder(t.root.string(), assets::AssetChecks::Game);
	EXPECT_EQ(reg.getValidationReport().errorCount(), 0);
	ValidationReport report;
	reg.checkDetailLevels(report);
	EXPECT_EQ(report.errorCount(), 0);
	reg.checkGeneratorRuns(report);

	ASSERT_EQ(report.errorCount(), 4);
	size_t issue = 0;
	for (const auto& [defName, reason] : {
			 std::pair{"Marked", "no axe"}, std::pair{"OwnCollision", "never run"}, std::pair{"SecondVariant", "second"}, std::pair{"Tuft", "thin"}
		 }) {
		EXPECT_EQ(report.issues[issue].defName, defName);
		EXPECT_NE(report.issues[issue].message.find(reason), std::string::npos) << report.issues[issue].message;
		EXPECT_NE(report.issues[issue].message.find("gen.lua"), std::string::npos) << report.issues[issue].message;
		++issue;
	}
	reg.clearDefinitions();
}

// The render smoke fails a def with no level at the reference density, and covers defs without
// <ageClasses>: every variant of the implicit class is built at every level.
TEST(CollisionShapeTest, ReferenceDensityAndImplicitClassFailSmokeCheck) {
	auto&	   reg = AssetRegistry::Get();
	TempAssets t;
	writeImplicitTree(t, "Drifting", "asset:setCollisionRect(0.1 + detailPxPerMeter / 1000, 0.2, 0, 0)", "<detailLevels>4, 24</detailLevels>");
	writeImplicitTree(t, "NoReference", "asset:setCollisionRect(0.1, 0.2, 0, 0)", "<detailLevels>4, 40</detailLevels>");
	writeImplicitTree(t, "Steady", "asset:setCollisionRect(0.1, 0.2, 0, 0)", "<detailLevels>4, 24</detailLevels>");

	reg.clearDefinitions();
	reg.loadDefinitionsFromFolder(t.root.string(), assets::AssetChecks::Game);
	ValidationReport report;
	reg.checkDetailLevels(report);

	ASSERT_EQ(report.errorCount(), 3);
	// NoReference is caught before anything is built; then Drifting's two variants, each off at level 4.
	EXPECT_EQ(report.issues[0].defName, "NoReference");
	EXPECT_NE(report.issues[0].message.find("reference density"), std::string::npos) << report.issues[0].message;
	for (size_t i = 1; i < 3; ++i) {
		EXPECT_EQ(report.issues[i].defName, "Drifting");
		EXPECT_NE(report.issues[i].message.find("variant " + std::to_string(i - 1) + " at 4 px/m"), std::string::npos) << report.issues[i].message;
	}
}

// A level may reach up to kLevelReachMargin times the reference level's; past it fails the render
// smoke, naming the level and both reaches. The registry's reach is the reference level's times the
// margin, so a level within it is never culled early.
TEST(CollisionShapeTest, LevelReachPastTheMarginFailsSmokeCheck) {
	auto&	   reg = AssetRegistry::Get();
	TempAssets t;
	writeReachTree(t, "Within", "1.05");
	writeReachTree(t, "Past", "1.2");

	reg.clearDefinitions();
	reg.loadDefinitionsFromFolder(t.root.string(), assets::AssetChecks::Game);
	ValidationReport report;
	reg.checkDetailLevels(report);

	ASSERT_EQ(report.errorCount(), 1);
	EXPECT_EQ(report.issues[0].defName, "Past");
	EXPECT_NE(report.issues[0].message.find("at 4 px/m"), std::string::npos) << report.issues[0].message;
	EXPECT_NE(report.issues[0].message.find("reaches 1.2"), std::string::npos) << report.issues[0].message;
	EXPECT_NE(report.issues[0].message.find("reference level's 1.0"), std::string::npos) << report.issues[0].message;

	const AssetDefinition* within = reg.getDefinition("Within");
	ASSERT_NE(within, nullptr);
	ASSERT_NE(reg.getTemplate(reg.templateId("Within", AssetRegistry::matureTraits(*within))), nullptr);
	EXPECT_NEAR(reg.maxReachMeters(), 1.0F * within->placement.scale.max * kLevelReachMargin, 1e-5F);
}

// A simple def's template mesh is about its pivot, the drawing's bbox centre, and the registry
// records how far the farthest collider stands from its pivot at the def's largest scale.
TEST(CollisionShapeTest, SimpleDefMeshIsAboutItsPivotAndColliderReachIsRecorded) {
	auto&	   reg = AssetRegistry::Get();
	TempAssets t;

	// Path bbox x 20..220, y 40..140 -> height 100, worldHeight 1.0 -> scaleFactor 0.01, pivot
	// (120, 90). The aabb 180..220 x 100..140 has its far corner at (1.0, 0.5) m from the pivot.
	const std::string meta = "<metadata><collision><shape type=\"aabb\" min=\"180,100\" max=\"220,140\"/></collision></metadata>";
	t.writeFile("Pivot", "shape.svg", svgRect(20, 40, 220, 140, meta));
	t.writeXml("Pivot", wrapSimpleDef("shape.svg", 1.0F));

	reg.clearDefinitions();
	reg.loadDefinitionsFromFolder(t.root.string(), assets::AssetChecks::Game);
	const AssetDefinition* def = reg.getDefinition("TestAsset");
	ASSERT_NE(def, nullptr);
	const auto* mesh = reg.getTemplate("TestAsset", {});
	ASSERT_NE(mesh, nullptr);
	ASSERT_FALSE(mesh->vertices.empty());
	float minX = mesh->vertices.front().x;
	float maxX = minX;
	float minY = mesh->vertices.front().y;
	float maxY = minY;
	for (const auto& v : mesh->vertices) {
		minX = std::min(minX, v.x);
		maxX = std::max(maxX, v.x);
		minY = std::min(minY, v.y);
		maxY = std::max(maxY, v.y);
	}
	EXPECT_NEAR(minX, -1.0F, 1e-5F);
	EXPECT_NEAR(maxX, 1.0F, 1e-5F);
	EXPECT_NEAR(minY, -0.5F, 1e-5F);
	EXPECT_NEAR(maxY, 0.5F, 1e-5F);

	EXPECT_NEAR(reg.maxCollisionReachMeters(), std::hypot(1.0F, 0.5F) * def->placement.scale.max, 1e-5F);
	reg.clearDefinitions();
	EXPECT_EQ(reg.maxCollisionReachMeters(), 0.0F);
}
