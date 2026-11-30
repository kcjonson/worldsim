// Tests for AssetRegistry::getSilhouette (Story B): the per-template selection
// silhouette, plus the tessellator coverage-oracle cross-check that geometry
// can't run (it can't link the renderer). The silhouette is the union of the
// tessellated mesh triangles, so it must ENCLOSE the region the tessellator fills
// (it fills holes, so silhouette >= fill), and stroke-only assets get a real
// silhouette from their stroke bands (no bounds-rect fallback).

#include "assets/AssetBootstrap.h"
#include "assets/AssetRegistry.h"
#include "assets/AssetRegistry.test.h"

#include <core/Vec2i64.h>
#include <predicates/Predicates.h>

#include <gtest/gtest.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <functional>
#include <thread>
#include <cmath>

using namespace assets;

namespace {

	bool insideAny(const std::vector<geometry::Ring>& rings, const geometry::Vec2i64& p) {
		for (const auto& r : rings) {
			if (geometry::pointInPolygon(p, r) == geometry::PointInPolygon::Inside) {
				return true;
			}
		}
		return false;
	}

} // namespace

// The silhouette must enclose everything the tessellator fills: every filled
// triangle's centroid (strictly interior to the rendered fill) must land inside
// the silhouette, and a point well outside the mesh must not.
TEST(AssetRegistrySilhouette, EnclosesTessellatedFill) {
	auto& reg = AssetRegistry::Get();
	reg.clear();
	if (!loadShippedLibrary(reg)) {
		GTEST_SKIP() << "assets/world not found";
	}

	// Find a Simple fill asset with a non-trivial mesh and a valid silhouette.
	std::string chosen;
	for (const auto& name : reg.getDefinitionNames()) {
		const AssetDefinition* def = reg.getDefinition(name);
		if (def == nullptr || def->assetType != AssetType::Simple) {
			continue;
		}
		const renderer::TessellatedMesh* mesh = reg.getTemplate(name, TreeTraits{});
		if (mesh == nullptr || mesh->getTriangleCount() < 20) {
			continue;
		}
		const AssetSilhouette* sil = reg.getSilhouette(name, TreeTraits{});
		if (sil != nullptr && sil->valid && !sil->rings.empty()) {
			chosen = name;
			break;
		}
	}
	ASSERT_FALSE(chosen.empty()) << "no Simple fill asset with a usable mesh + silhouette";

	const renderer::TessellatedMesh* mesh = reg.getTemplate(chosen, TreeTraits{});
	const AssetSilhouette*			 sil  = reg.getSilhouette(chosen, TreeTraits{});
	ASSERT_NE(mesh, nullptr);
	ASSERT_NE(sil, nullptr);

	// Every non-degenerate opaque triangle centroid should be inside the silhouette. Allow
	// a small slack for the simplification clipping sliver triangles at the boundary.
	const auto faint = [&](uint16_t i) { return mesh->hasColors() && mesh->colors[i].a < kSilhouetteMinAlpha; };
	int		   inside = 0;
	int		   total  = 0;
	for (std::size_t t = 0; t < mesh->getTriangleCount(); ++t) {
		const uint16_t i0 = mesh->indices[3 * t + 0];
		const uint16_t i1 = mesh->indices[3 * t + 1];
		const uint16_t i2 = mesh->indices[3 * t + 2];
		if (faint(i0) && faint(i1) && faint(i2)) {
			continue; // shadows are left out of the silhouette
		}
		const auto& a = mesh->vertices[i0];
		const auto& b = mesh->vertices[i1];
		const auto& c = mesh->vertices[i2];
		const float area2 =
			std::abs((b.x - a.x) * (c.y - a.y) - (c.x - a.x) * (b.y - a.y));
		if (area2 < 1e-4F) {
			continue; // sliver/degenerate; centroid ill-defined at millimetre precision
		}
		const Foundation::Vec2 centroid{(a.x + b.x + c.x) / 3.0F, (a.y + b.y + c.y) / 3.0F};
		++total;
		if (insideAny(sil->rings, geometry::quantize(centroid))) {
			++inside;
		}
	}
	ASSERT_GT(total, 0);
	EXPECT_GE(static_cast<double>(inside) / total, 0.9) << chosen << ": " << inside << "/" << total << " centroids enclosed";

	// A point far outside the mesh bbox is outside the silhouette.
	float maxX = mesh->vertices[0].x;
	float maxY = mesh->vertices[0].y;
	for (const auto& v : mesh->vertices) {
		maxX = std::max(maxX, v.x);
		maxY = std::max(maxY, v.y);
	}
	EXPECT_FALSE(insideAny(sil->rings, geometry::quantize({maxX + 10.0F, maxY + 10.0F})));

	reg.clear();
}

// A stroke-only asset (SVG entirely fill="none", e.g. PlantFiber) still gets a real
// silhouette: unioning the tessellated STROKE BANDS captures the drawn strands, so
// no bounds-rect fallback is needed. Guards that stroke geometry reaches the silhouette.
TEST(AssetRegistrySilhouette, StrokeOnlyGetsRealSilhouette) {
	auto& reg = AssetRegistry::Get();
	reg.clear();
	if (!loadShippedLibrary(reg)) {
		GTEST_SKIP() << "assets/world not found";
	}

	if (reg.getDefinition("PlantFiber") == nullptr) {
		reg.clear();
		GTEST_SKIP() << "PlantFiber def not present";
	}

	const AssetSilhouette* sil = reg.getSilhouette("PlantFiber", TreeTraits{});
	ASSERT_NE(sil, nullptr);
	EXPECT_TRUE(sil->valid);
	EXPECT_FALSE(sil->rings.empty());
	EXPECT_FALSE(sil->hitRegion.empty());

	reg.clear();
}

// A cast shadow (under kSilhouetteMinAlpha) is drawn but is not part of the asset: it is
// neither outlined nor clickable.
TEST(AssetRegistrySilhouette, ShadowsAreLeftOut) {
	const TempAssetFolder folder;
	folder.write("Shaded/Shaded.xml", R"(<?xml version="1.0"?><AssetDefinitions><AssetDef>
  <defName>Flora_TestShaded</defName>
  <assetType>procedural</assetType>
  <generator><scriptPath>gen.lua</scriptPath></generator>
</AssetDef></AssetDefinitions>)");
	folder.write("Shaded/gen.lua", R"(
local function square(cx, alpha)
  local p = Path()
  p:addVertex(cx - 1, -1) p:addVertex(cx + 1, -1) p:addVertex(cx + 1, 1) p:addVertex(cx - 1, 1)
  p:setColor(0.2, 0.3, 0.1, alpha)
  asset:addPath(p)
end
square(5, 0.3)
square(0, 1.0)
)");
	auto& reg = AssetRegistry::Get();
	reg.clear();
	reg.loadDefinitionsFromFolder(folder.root.string());

	const AssetSilhouette* sil = reg.getSilhouette("Flora_TestShaded", TreeTraits{});
	ASSERT_NE(sil, nullptr);
	ASSERT_TRUE(sil->valid);
	EXPECT_TRUE(insideAny(sil->rings, geometry::quantize({0.0F, 0.0F})));
	EXPECT_FALSE(insideAny(sil->rings, geometry::quantize({5.0F, 0.0F})));
	EXPECT_FALSE(insideAny(sil->hitRegion, geometry::quantize({5.0F, 0.0F})));
	reg.clear();
}

// Every opaque vertex of a mature tree, both stroke-only plant fibre, and each colonist facing lies inside the
// outline or within the bound the silhouette promises, and the hit region holds the outline. Probed from the mesh:
// 5 mm inside the tree's rightmost drawn point hits, 20 mm past its hit region's rightmost point misses.
TEST(AssetRegistrySilhouette, OutlineHoldsWhatIsDrawnAndTheHitRegionHoldsTheOutline) {
	auto& reg = AssetRegistry::Get();
	reg.clear();
	if (!loadShippedLibrary(reg)) {
		GTEST_SKIP() << "assets/world not found";
	}
	const AssetDefinition* oak = reg.getDefinition("Flora_TreeOak");
	ASSERT_NE(oak, nullptr);
	const std::vector<std::pair<std::string, TreeTraits>> templates{
		{"Flora_TreeOak", AssetRegistry::matureTraits(*oak)},
		{"Flora_TreePine", {}},
		{"PlantFiber", {}},
		{"Human_down", {}},
		{"Human_up", {}},
		{"Human_left", {}},
		{"Human_right", {}},
	};
	for (const auto& [name, traits] : templates) {
		const renderer::TessellatedMesh* mesh = reg.getTemplate(name, traits);
		const AssetSilhouette*			 sil = reg.getSilhouette(name, traits);
		ASSERT_NE(mesh, nullptr) << name;
		ASSERT_NE(sil, nullptr) << name;
		ASSERT_TRUE(sil->valid) << name;
		const OutlineReach reach = outlineReach(*mesh, *sil);
		EXPECT_LE(reach.worstMm, static_cast<double>(reach.boundMm)) << name << " draws " << reach.worstMm << " mm outside its outline";
		// The formula's bound is loose for small objects (about 10 mm for a colonist facing). Measured: 1.0 mm for every
		// colonist facing, 0.7 mm for plant fibre; the mask this replaced reached 2 to 4 mm. A fixed 2 mm holds them there.
		if (name != "Flora_TreeOak" && name != "Flora_TreePine") {
			EXPECT_LE(reach.worstMm, 2.0) << name << " draws " << reach.worstMm << " mm outside its outline";
		}
		for (const auto& ring : sil->rings) {
			for (const auto& vertex : ring) {
				EXPECT_TRUE(withinMillimetreOf(sil->hitRegion, vertex)) << name << ": the outline at (" << vertex.x << ", " << vertex.y << ") is outside the hit region";
			}
		}
	}

	const renderer::TessellatedMesh* mesh = reg.getTemplate("Flora_TreeOak", AssetRegistry::matureTraits(*oak));
	const AssetSilhouette*			 sil = reg.getSilhouette("Flora_TreeOak", AssetRegistry::matureTraits(*oak));
	size_t							 triangleCount = 0;
	geometry::Vec2i64				 drawnRightmost = opaqueVertices(*mesh, triangleCount).front();
	for (const auto& vertex : opaqueVertices(*mesh, triangleCount)) {
		if (vertex.x > drawnRightmost.x) {
			drawnRightmost = vertex;
		}
	}
	geometry::Vec2i64 hitRightmost = sil->hitRegion.front().front();
	for (const auto& ring : sil->hitRegion) {
		for (const auto& vertex : ring) {
			if (vertex.x > hitRightmost.x) {
				hitRightmost = vertex;
			}
		}
	}
	EXPECT_TRUE(insideAny(sil->hitRegion, {drawnRightmost.x - 5, drawnRightmost.y}));
	EXPECT_FALSE(insideAny(sil->hitRegion, {hitRightmost.x + 20, hitRightmost.y}));
	reg.clear();
}
namespace {

	// A small library: a selectable procedural def with three variants and a procedural def nothing selects.
	struct PrewarmLibrary {
		TempAssetFolder folder;
		PrewarmLibrary() {
			const std::string script = R"(
local p = Path()
p:addVertex(-1, -1) p:addVertex(1, -1) p:addVertex(1, 1) p:addVertex(-0.5, 1.5) p:addVertex(-1, 1)
p:setColor(0.2, 0.3, 0.1, 1.0)
asset:addPath(p)
)";
			folder.write("Picked/Picked.xml", R"(<?xml version="1.0"?><AssetDefinitions><AssetDef>
  <defName>Flora_TestPicked</defName>
  <assetType>procedural</assetType>
  <variantCount>3</variantCount>
  <generator><scriptPath>gen.lua</scriptPath></generator>
  <capabilities><harvestable yield="Stick" amountMin="1" amountMax="1"/></capabilities>
</AssetDef></AssetDefinitions>)");
			folder.write("Picked/gen.lua", script);
			folder.write("Scenery/Scenery.xml", R"(<?xml version="1.0"?><AssetDefinitions><AssetDef>
  <defName>Flora_TestScenery</defName>
  <assetType>procedural</assetType>
  <generator><scriptPath>gen.lua</scriptPath></generator>
</AssetDef></AssetDefinitions>)");
			folder.write("Scenery/gen.lua", script);
		}
		void load() const { loadAssetSystem({.definitions = folder.root.string(), .sharedScripts = {}, .recipes = {}}, false); }
	};

	bool waitFor(const std::function<bool()>& condition) {
		const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(120);
		while (!condition()) {
			if (std::chrono::steady_clock::now() > deadline) {
				return false;
			}
			std::this_thread::sleep_for(std::chrono::milliseconds(5));
		}
		return true;
	}

	// Holds every background build until released or stopped, counting the builds that reached it.
	struct Hold {
		std::atomic<bool> released{false};
		std::atomic<int>  reached{0};
		std::atomic<bool> sawStop{false};
		std::function<void(const std::stop_token&)> function() {
			return [this](const std::stop_token& stop) {
				++reached;
				while (!released.load() && !stop.stop_requested()) {
					std::this_thread::sleep_for(std::chrono::milliseconds(1));
				}
				sawStop = sawStop.load() || stop.stop_requested();
			};
		}
	};

} // namespace

// A load starts nothing; asking (the game's first frame) returns before the silhouettes exist and they land later,
// the selectable def's only; asking again for the same generation starts nothing; after a clear and a load, asking
// starts it again.
TEST(AssetRegistrySilhouette, PrewarmReturnsAtOnceAndRunsOncePerGeneration) {
	const PrewarmLibrary library;
	auto&				 reg = AssetRegistry::Get();
	library.load();
	EXPECT_TRUE(reg.silhouettePrewarmDone());
	EXPECT_FALSE(reg.hasSilhouette(reg.templateId("Flora_TestPicked", {})));

	Hold hold;
	reg.setSilhouettePrewarmHold(hold.function());
	reg.prewarmSilhouettes();
	EXPECT_FALSE(reg.silhouettePrewarmDone()) << "it returned with the builds still held";
	for (uint16_t variant = 0; variant < 3; ++variant) {
		EXPECT_FALSE(reg.hasSilhouette(reg.templateId("Flora_TestPicked", {.ageClass = 0, .variant = variant})));
	}
	reg.prewarmSilhouettes();
	hold.released = true;
	ASSERT_TRUE(waitFor([&] { return reg.silhouettePrewarmDone(); }));
	EXPECT_EQ(hold.reached.load(), 3) << "one build a variant: the second ask started nothing";
	for (uint16_t variant = 0; variant < 3; ++variant) {
		EXPECT_TRUE(reg.hasSilhouette(reg.templateId("Flora_TestPicked", {.ageClass = 0, .variant = variant})));
	}
	EXPECT_FALSE(reg.hasSilhouette(reg.templateId("Flora_TestScenery", {}))) << "nothing selects scenery";
	reg.prewarmSilhouettes();
	EXPECT_EQ(hold.reached.load(), 3) << "finished for this generation, asking again starts nothing";

	reg.clear();
	library.load();
	reg.prewarmSilhouettes();
	ASSERT_TRUE(waitFor([&] { return reg.silhouettePrewarmDone(); }));
	EXPECT_EQ(hold.reached.load(), 6) << "a new generation starts it again";
	EXPECT_TRUE(reg.hasSilhouette(reg.templateId("Flora_TestPicked", {})));
	reg.setSilhouettePrewarmHold({});
	reg.clear();
}

// Templates asked for first (the placed world's) are built first.
TEST(AssetRegistrySilhouette, PrewarmBuildsTheTemplatesAskedForFirst) {
	const PrewarmLibrary library;
	auto&				 reg = AssetRegistry::Get();
	library.load();
	const uint32_t	  last = reg.templateId("Flora_TestPicked", {.ageClass = 0, .variant = 2});
	std::atomic<int>  builds{0};
	std::atomic<bool> firstLandedFirst{false};
	reg.setSilhouettePrewarmHold([&](const std::stop_token&) {
		// The second build starts once the first is filed.
		if (++builds == 2) {
			firstLandedFirst = reg.hasSilhouette(last);
		}
	});
	reg.prewarmSilhouettes({last});
	ASSERT_TRUE(waitFor([&] { return reg.silhouettePrewarmDone(); }));
	EXPECT_TRUE(firstLandedFirst.load());
	reg.setSilhouettePrewarmHold({});
	reg.clear();
}
// A click while the background build is held builds the silhouette itself, without waiting; the background one,
// landing later, loses to it and is the same.
TEST(AssetRegistrySilhouette, AClickDuringTheBackgroundBuildBuildsTheSameSilhouette) {
	const PrewarmLibrary library;
	auto&				 reg = AssetRegistry::Get();
	Hold				 hold;
	reg.setSilhouettePrewarmHold(hold.function());
	library.load();
	reg.prewarmSilhouettes();
	const uint32_t		   id = reg.templateId("Flora_TestPicked", {.ageClass = 0, .variant = 1});
	const AssetSilhouette* clicked = reg.getSilhouette(id);
	ASSERT_NE(clicked, nullptr);
	const std::vector<geometry::Ring> rings = clicked->rings;
	hold.released = true;
	ASSERT_TRUE(waitFor([&] { return reg.silhouettePrewarmDone(); }));
	EXPECT_EQ(reg.getSilhouette(id), clicked) << "the first one filed stays";
	EXPECT_EQ(reg.getSilhouette(id)->rings, rings);
	EXPECT_EQ(silhouetteOfMesh(*reg.getTemplate(id)).rings, rings) << "a background build makes the same rings";
	reg.setSilhouettePrewarmHold({});
	reg.clear();
}

// A clear during the background build stops it and waits for the builds in progress before freeing anything they
// read; nothing they made survives it.
TEST(AssetRegistrySilhouette, AClearDuringTheBackgroundBuildStopsItFirst) {
	const PrewarmLibrary library;
	auto&				 reg = AssetRegistry::Get();
	Hold				 hold;
	reg.setSilhouettePrewarmHold(hold.function());
	library.load();
	reg.prewarmSilhouettes();
	ASSERT_TRUE(waitFor([&] { return hold.reached.load() > 0; }));
	reg.clear();
	EXPECT_TRUE(hold.sawStop.load()) << "the held build was stopped, and the clear returned after it let go";
	EXPECT_TRUE(reg.silhouettePrewarmDone());
	reg.setSilhouettePrewarmHold({});
	library.load();
	EXPECT_FALSE(reg.hasSilhouette(reg.templateId("Flora_TestPicked", {}))) << "nothing from before the clear";
	reg.clear();
}

// Destroying the builder mid-build stops and joins it: the held build sees the stop and nothing is filed after.
TEST(AssetRegistrySilhouette, ABackgroundBuilderDestroyedMidBuildJoins) {
	Hold			 hold;
	std::atomic<int> filed{0};
	{
		const SilhouettePrewarm prewarm(
			8, [](size_t) { return std::optional<AssetSilhouette>(AssetSilhouette{}); }, [&](size_t, AssetSilhouette&&) { ++filed; }, hold.function()
		);
		ASSERT_TRUE(waitFor([&] { return hold.reached.load() > 0; }));
	}
	EXPECT_TRUE(hold.sawStop.load());
	EXPECT_EQ(filed.load(), 0);
}
