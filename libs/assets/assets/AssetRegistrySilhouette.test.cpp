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
#include <cmath>
#include <condition_variable>
#include <functional>
#include <mutex>
#include <optional>
#include <stop_token>
#include <vector>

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
		const cedar::TessellatedMesh* mesh = reg.getTemplate(name, TreeTraits{});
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

	const cedar::TessellatedMesh* mesh = reg.getTemplate(chosen, TreeTraits{});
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
		const cedar::Vec2 centroid{(a.x + b.x + c.x) / 3.0F, (a.y + b.y + c.y) / 3.0F};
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
	reg.loadDefinitionsFromFolder(folder.root.string(), assets::AssetChecks::Game);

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
		{"RedDeer_down", {}},
		{"RedDeer_up", {}},
		{"RedDeer_left", {}},
		{"RedDeer_right", {}},
	};
	for (const auto& [name, traits] : templates) {
		const cedar::TessellatedMesh* mesh = reg.getTemplate(name, traits);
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

	const cedar::TessellatedMesh* mesh = reg.getTemplate("Flora_TreeOak", AssetRegistry::matureTraits(*oak));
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
namespace assets {

	// The registry's test seam for the background silhouette builds (AssetRegistry declares it a friend).
	struct SilhouettePrewarmTestAccess {
		static void hold(AssetRegistry& registry, std::function<void(const std::stop_token&)> hold) {
			registry.setSilhouettePrewarmHold(std::move(hold));
		}
		static uint32_t filed(const AssetRegistry& registry) { return registry.m_silhouettesFiledInBackground.load(); }
		// Blocks until the running builder has filed every job. Only for a builder nothing will stop.
		static void waitDone(AssetRegistry& registry) {
			SilhouettePrewarm* running = nullptr;
			{
				std::lock_guard<std::mutex> lock(registry.m_silhouettePrewarmMutex);
				running = registry.m_silhouettePrewarm.get();
			}
			if (running != nullptr) {
				running->waitUntilDone();
			}
		}
	};

} // namespace assets

namespace {

	using Access = SilhouettePrewarmTestAccess;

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
  <capabilities><harvestable order="harvest" yield="Stick" amountMin="1" amountMax="1"/></capabilities>
</AssetDef></AssetDefinitions>)");
			folder.write("Picked/gen.lua", script);
			folder.write("Scenery/Scenery.xml", R"(<?xml version="1.0"?><AssetDefinitions><AssetDef>
  <defName>Flora_TestScenery</defName>
  <assetType>procedural</assetType>
  <generator><scriptPath>gen.lua</scriptPath></generator>
</AssetDef></AssetDefinitions>)");
			folder.write("Scenery/gen.lua", script);
		}
		void load() const { loadAssetSystem({.definitions = folder.root.string(), .sharedScripts = {}, .recipes = {}}, false, assets::AssetChecks::Game); }
	};

	// Holds each background build (after its template is built, before its silhouette) until released or stopped,
	// and says how many builds reached it and left it.
	struct Gate {
		std::mutex					mutex;
		std::condition_variable_any changed;
		int							reached = 0;
		int							left = 0;
		bool						released = false;
		bool						sawStop = false;

		std::function<void(const std::stop_token&)> hold() {
			return [this](const std::stop_token& stop) {
				std::unique_lock<std::mutex> lock(mutex);
				++reached;
				changed.notify_all();
				changed.wait(lock, stop, [this] { return released; });
				sawStop = sawStop || stop.stop_requested();
				++left;
				changed.notify_all();
			};
		}
		void release() {
			{
				std::lock_guard<std::mutex> lock(mutex);
				released = true;
			}
			changed.notify_all();
		}
		bool waitReached(int count) {
			std::unique_lock<std::mutex> lock(mutex);
			return changed.wait_for(lock, std::chrono::seconds(120), [&] { return reached >= count; });
		}
		int reachedCount() {
			std::lock_guard<std::mutex> lock(mutex);
			return reached;
		}
	};

	uint32_t pickedVariant(AssetRegistry& registry, uint16_t variant) {
		return registry.templateId("Flora_TestPicked", {.ageClass = 0, .variant = variant});
	}

	class AssetRegistryPrewarm : public testing::Test {
	  protected:
		void TearDown() override {
			// Stops a builder a failed assertion left running before its hold, which may point at a gone stack object, goes.
			AssetRegistry::Get().clear();
			Access::hold(AssetRegistry::Get(), {});
		}
		AssetRegistry& registry = AssetRegistry::Get();
		PrewarmLibrary library;
		Gate		   gate; // outlives TearDown, so a builder still holding on it is stopped first
	};

} // namespace

// A load starts nothing. Asking returns before the silhouettes exist and they land later, the selectable def's only;
// asking again while it runs leaves it running, and with nothing missing starts nothing; after a clear and a load,
// asking starts it again.
TEST_F(AssetRegistryPrewarm, ReturnsAtOnceAndRunsOnlyForWhatIsMissing) {
	library.load();
	EXPECT_TRUE(registry.silhouettePrewarmDone());
	EXPECT_FALSE(registry.hasSilhouette(pickedVariant(registry, 0)));

	Access::hold(registry, gate.hold());
	const uint32_t filedBefore = Access::filed(registry);
	registry.prewarmSilhouettes();
	ASSERT_TRUE(gate.waitReached(1));
	EXPECT_FALSE(registry.silhouettePrewarmDone()) << "it returned with the first build held";
	EXPECT_EQ(Access::filed(registry), filedBefore);
	registry.prewarmSilhouettes(); // returns, though a build is held: the running builder is left to run
	EXPECT_EQ(gate.reachedCount(), 1);

	gate.release();
	Access::waitDone(registry);
	EXPECT_EQ(Access::filed(registry), filedBefore + 3) << "one a variant, the second ask built nothing more";
	for (uint16_t variant = 0; variant < 3; ++variant) {
		EXPECT_TRUE(registry.hasSilhouette(pickedVariant(registry, variant)));
	}
	EXPECT_FALSE(registry.hasSilhouette(registry.templateId("Flora_TestScenery", {}))) << "nothing selects scenery";

	registry.prewarmSilhouettes();
	EXPECT_EQ(gate.reachedCount(), 3) << "nothing missing, so nothing started";

	registry.clear();
	library.load();
	registry.prewarmSilhouettes();
	Access::waitDone(registry);
	EXPECT_EQ(Access::filed(registry), filedBefore + 6) << "a new generation builds them again";
}

// A click while a background build is held builds the silhouette on the calling thread without waiting; the
// background skips it, so the silhouette first filed is never replaced.
TEST_F(AssetRegistryPrewarm, AClickDuringTheBuildIsNeverReplaced) {
	library.load();
	Access::hold(registry, gate.hold());
	const uint32_t filedBefore = Access::filed(registry);
	registry.prewarmSilhouettes();
	ASSERT_TRUE(gate.waitReached(1)); // variant 0 held
	const uint32_t		   clicked = pickedVariant(registry, 1);
	const AssetSilhouette* first = registry.getSilhouette(clicked);
	ASSERT_NE(first, nullptr);
	const std::vector<geometry::Ring> rings = first->rings;
	gate.release();
	Access::waitDone(registry);
	EXPECT_EQ(Access::filed(registry), filedBefore + 2) << "the background filed variants 0 and 2, not the clicked one";
	EXPECT_EQ(registry.getSilhouette(clicked), first);
	EXPECT_EQ(registry.getSilhouette(clicked)->rings, rings);
	EXPECT_EQ(silhouetteOfMesh(*registry.getTemplate(clicked)).rings, rings) << "a background build makes the same rings";
}

// A clear while a build is in flight (its template built, its silhouette not) stops it and waits for it to finish
// before freeing what it reads; it files nothing.
TEST_F(AssetRegistryPrewarm, AClearWaitsForTheBuildInFlight) {
	library.load();
	Access::hold(registry, gate.hold());
	const uint32_t filedBefore = Access::filed(registry);
	registry.prewarmSilhouettes();
	ASSERT_TRUE(gate.waitReached(1));
	registry.clear();
	std::lock_guard<std::mutex> lock(gate.mutex);
	EXPECT_TRUE(gate.sawStop) << "the build in flight saw the stop";
	EXPECT_EQ(gate.left, 1) << "and was let go before the clear returned";
	EXPECT_EQ(Access::filed(registry), filedBefore) << "it filed nothing";
}

// A writer that only adds definitions stops the builder first.
TEST_F(AssetRegistryPrewarm, AnAddingWriterStopsTheBuilderFirst) {
	library.folder.write("Extra/Extra.xml", R"(<?xml version="1.0"?><AssetDefinitions><AssetDef>
  <defName>Flora_TestExtra</defName>
  <assetType>procedural</assetType>
  <generator><scriptPath>../Picked/gen.lua</scriptPath></generator>
</AssetDef></AssetDefinitions>)");
	library.load();
	Access::hold(registry, gate.hold());
	registry.prewarmSilhouettes();
	ASSERT_TRUE(gate.waitReached(1));
	registry.loadDefinitions((library.folder.root / "Extra" / "Extra.xml").string(), assets::AssetChecks::Game);
	EXPECT_TRUE(registry.silhouettePrewarmDone());
	std::lock_guard<std::mutex> lock(gate.mutex);
	EXPECT_TRUE(gate.sawStop);
	EXPECT_EQ(gate.left, 1);
}

// Templates asked for first (the placed world's) are built first.
TEST_F(AssetRegistryPrewarm, BuildsTheTemplatesAskedForFirst) {
	library.load();
	const uint32_t	  last = pickedVariant(registry, 2);
	std::atomic<int>  builds{0};
	std::atomic<bool> askedForLandedFirst{false};
	Access::hold(registry, [&](const std::stop_token&) {
		// The second build starts once the first is filed.
		if (++builds == 2) {
			askedForLandedFirst = registry.hasSilhouette(last);
		}
	});
	registry.prewarmSilhouettes({last});
	Access::waitDone(registry);
	EXPECT_TRUE(askedForLandedFirst.load());
}

// Destroying the builder mid-build stops and joins it: the held build sees the stop and nothing is filed after.
TEST(AssetRegistrySilhouette, ABackgroundBuilderDestroyedMidBuildJoins) {
	Gate			 gate;
	std::atomic<int> filed{0};
	const auto		 hold = gate.hold();
	{
		const SilhouettePrewarm prewarm(
			8,
			[&](size_t, const std::stop_token& stop) {
				hold(stop);
				return std::optional<AssetSilhouette>(AssetSilhouette{});
			},
			[&](size_t, AssetSilhouette&&) { ++filed; }
		);
		ASSERT_TRUE(gate.waitReached(1));
	}
	std::lock_guard<std::mutex> lock(gate.mutex);
	EXPECT_TRUE(gate.sawStop);
	EXPECT_EQ(gate.left, 1);
	EXPECT_EQ(filed.load(), 0);
}
