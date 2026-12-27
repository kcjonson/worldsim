// Pins what Quick Start generates in a few chunks, so a change meant to leave generation's output alone is held to it bit
// for bit: every placed entity's def, place, turn, scale, tint, depth key, and traits, hashed per chunk; the rivers and
// ponds the chunk's ground is made with; and the ground made from them, its surfaces, edges, and shores place by place. A
// millimetre's change in a river's line or the shore noise changes these hashes where it would seldom move a tree. The
// chunks hold a river, ponds, and dense forest.
// Skipped without the shipped planet, which CI does not have, so a local run is the proof.
// WORLDSIM_PLANET names another .wsplanet, and one named that isn't there fails.

#include "BiomeProvisions.h"
#include "PlacedGround.test.h"
#include "PlacementExecutor.h"

#include <assets/AssetBootstrap.h>
#include <assets/AssetRegistry.h>
#include <assets/AssetRegistry.test.h>
#include <test-support/RepoRoot.h>
#include <world/coordinates/WorldGrid.h>
#include <world/coordinates/WorldPoint.h>
#include <world/coordinates/WorldPointTestSupport.h>
#include <world/globe/ChunkGround.h>
#include <world/globe/GroundChunks.h>
#include <world/planet/LandingSearch.h>
#include <world/planet/PlanetGround.h>
#include <worldgen/globe/PlanetLanding.h>
#include <worldgen/io/PlanetIO.h>

#include <glm/vec2.hpp>
#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <bit>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <tuple>
#include <vector>

namespace {

	struct PinnedChunk {
		glm::ivec2	  fromLanding; // about 512 m each, east and south of the landing's chunk
		const char*	  holds;
		std::size_t	  entities;
		std::uint64_t hash;
		std::uint64_t waterHash;
		std::uint64_t groundHash;
	};

	// RENEW BEFORE MERGING (WOR-1893): Crop One grows round this landing, so each row's entity count and the hash after it
	// are out of date. Run the test with the planet and copy those two from the rows it prints. The count should rise by a
	// few hundred at most, and the last two hashes, the water's and the ground's, must not change. Then delete this comment.
	const std::vector<PinnedChunk> kPinned = {
		{{0, 0}, "the landing, by its river", 27511, 0xa5554ba854d01044ULL, 0xc6e2f83a336a1096ULL, 0x385977dbb0f4cc20ULL},
		{{2, -1}, "a river and a pond", 29192, 0xa494e9317dacb328ULL, 0xd12253bfb321e202ULL, 0xc2c273030509b3abULL},
		{{4, 1}, "two ponds", 26276, 0xb716726395429a8eULL, 0x577856d93c18ead2ULL, 0x5788a32e1553ea53ULL},
		{{-2, -1}, "dense forest", 113278, 0xed40f68a35b18ca3ULL, 0x88201fb960ff6465ULL, 0x5cb185f335d1a134ULL},
	};

	struct Hasher {
		std::uint64_t value = 0xcbf29ce484222325ULL;

		void bytes(const void* data, std::size_t size) {
			const auto* byte = static_cast<const unsigned char*>(data);
			for (std::size_t i = 0; i < size; ++i) {
				value = (value ^ byte[i]) * 0x100000001b3ULL;
			}
		}
		void add(float number) {
			const std::uint32_t bits = std::bit_cast<std::uint32_t>(number);
			bytes(&bits, sizeof bits);
		}
		void add(std::uint64_t number) { bytes(&number, sizeof number); }
		void add(std::int64_t number) { bytes(&number, sizeof number); }
		void add(const std::string& text) {
			add(static_cast<std::uint64_t>(text.size()));
			bytes(text.data(), text.size());
		}
		void add(const geometry::globe::Place& place) {
			add(place.x);
			add(place.y);
			add(place.z);
		}
		void add(const std::vector<geometry::globe::ShoreLink>& links) {
			add(static_cast<std::uint64_t>(links.size()));
			for (const geometry::globe::ShoreLink& link : links) {
				add(link.from);
				add(link.to);
			}
		}
		void add(const std::vector<geometry::globe::GroundPatch>& patches) {
			add(static_cast<std::uint64_t>(patches.size()));
			for (const geometry::globe::GroundPatch& patch : patches) {
				for (const std::vector<geometry::globe::Place>& loop : patch.loops) {
					add(static_cast<std::uint64_t>(loop.size()));
					std::ranges::for_each(loop, [&](const geometry::globe::Place& place) { add(place); });
				}
			}
		}
	};

	std::uint64_t hashOf(std::vector<assets::PlacedEntity> entities) {
		std::ranges::sort(entities, {}, [](const assets::PlacedEntity& entity) {
			return std::tuple(entity.defName, entity.offset.xMicrometers(), entity.offset.yMicrometers());
		});
		Hasher hasher;
		for (const assets::PlacedEntity& entity : entities) {
			hasher.add(entity.defName);
			hasher.add(static_cast<std::int64_t>(entity.offset.xMicrometers()));
			hasher.add(static_cast<std::int64_t>(entity.offset.yMicrometers()));
			hasher.add(entity.rotation);
			hasher.add(entity.scale);
			hasher.add(entity.colorTint.r);
			hasher.add(entity.colorTint.g);
			hasher.add(entity.colorTint.b);
			hasher.add(entity.colorTint.a);
			hasher.add(entity.anchorRise);
			hasher.add(static_cast<std::uint64_t>(entity.traits.ageClass));
			hasher.add(static_cast<std::uint64_t>(entity.traits.variant));
			hasher.add(static_cast<std::uint64_t>(entity.isTallOccluder));
		}
		return hasher.value;
	}

	std::uint64_t hashOf(const worldgen::globe::WaterNear& water) {
		Hasher hasher;
		hasher.add(water.deep);
		hasher.add(water.waded);
		return hasher.value;
	}

	std::uint64_t hashOf(const world::globe::ChunkGround& ground) {
		Hasher hasher;
		hasher.bytes(ground.amounts.data(), ground.amounts.size());
		for (const world::globe::GroundEdges::Run& run : ground.edges.runs) {
			hasher.add(static_cast<std::uint64_t>(run.left));
			hasher.add(static_cast<std::uint64_t>(run.right));
			ground.edges.eachPlace(run, [&](const geometry::globe::Place& place) { hasher.add(place); });
		}
		for (const geometry::globe::WaterOutline* water : {&ground.water, &ground.deepWater, &ground.wadedWater}) {
			hasher.add(water->shores);
			hasher.add(water->coveredBorder);
		}
		return hasher.value;
	}

	class QuickStartChunks : public ::testing::Test {
	  protected:
		static void SetUpTestSuite() {
			// As the game loads them, the view config first: parts defs are read with it, and are skipped without it.
			const std::filesystem::path repo = test_support::repoRoot();
			assets::loadAssetSystem(
				{.definitions = (repo / "assets" / "world").string(),
				 .sharedScripts = (repo / "assets" / "shared" / "scripts").string(),
				 .recipes = "",
				 .config = (repo / "assets" / "config").string()},
				false,
				assets::AssetChecks::Game
			);

			const char* planetEnv = std::getenv("WORLDSIM_PLANET");
			planetNamed = planetEnv != nullptr;
			planetPath = planetNamed ? std::filesystem::path(planetEnv) : repo / "planets" / "quickstart.wsplanet";
			if (!std::filesystem::exists(planetPath)) {
				return;
			}
			const std::shared_ptr<const worldgen::GeneratedWorld> made = worldgen::loadPlanet(planetPath);
			if (!made) {
				return;
			}
			grid = std::make_unique<world::WorldGrid::Scope>(world::WorldGrid::planet(made->derived.planetRadiusMeters).value());
			planet = std::make_shared<const world::PlanetGround>(
				made, std::make_shared<const world::globe::GroundChunks>(world::WorldGrid::active().planet())
			);
			const std::vector<worldgen::globe::Landing> landings = world::findSuggestedLandings(
				*planet, assets::biomeProvisionsFromDefinitions(assets::AssetRegistry::Get()), worldgen::quickStartSiteQuery()
			);
			if (!landings.empty()) {
				landingChunk = world::WorldPoint(landings.front().origin).chunk();
			}
		}
		static void TearDownTestSuite() {
			assets::AssetRegistry::Get().clear();
			planet.reset();
			grid.reset();
		}

		void SetUp() override {
			// Every asset the pins place from loaded, the parts defs included.
			ASSERT_TRUE(assets::loadedClean(assets::AssetRegistry::Get()));
			if (!std::filesystem::exists(planetPath)) {
				ASSERT_FALSE(planetNamed) << "WORLDSIM_PLANET names " << planetPath.string() << ", which isn't there";
				GTEST_SKIP() << "no planet (planets/quickstart.wsplanet or WORLDSIM_PLANET)";
			}
			ASSERT_TRUE(planet) << planetPath.string() << " did not load (the log says why)";
			ASSERT_TRUE(landingChunk) << "the planet has no Quick Start landing site";
		}

		[[nodiscard]] static world::ChunkCoordinate fromLanding(glm::ivec2 steps) {
			return world::test::chunkFrom(*landingChunk, steps.x, steps.y);
		}

		inline static std::filesystem::path						 planetPath;
		inline static std::shared_ptr<const world::PlanetGround> planet;
		inline static std::unique_ptr<world::WorldGrid::Scope>	 grid;
		inline static std::optional<world::ChunkCoordinate>		 landingChunk;
		inline static bool										 planetNamed = false; // by WORLDSIM_PLANET
	};

} // namespace

TEST_F(QuickStartChunks, PlaceWhatTheyPlacedBefore) {
	assets::PlacementExecutor executor(assets::AssetRegistry::Get());
	executor.initialize();
	for (const PinnedChunk& pinned : kPinned) {
		const world::ChunkCoordinate			chunk = fromLanding(pinned.fromLanding);
		const std::vector<assets::PlacedEntity> entities =
			executor.computeChunkEntities(assets::testing::contextOn(planet, executor, chunk, planet->biomes().world().params.seed)).entities;
		const std::uint64_t hash = hashOf(entities);
		const std::uint64_t waterHash = hashOf(planet->waterNear(chunk));
		const std::uint64_t groundHash = hashOf(planet->make(chunk));
		std::printf(
			"{{%d, %d}, \"%s\", %zu, 0x%016llxULL, 0x%016llxULL, 0x%016llxULL},\n",
			pinned.fromLanding.x,
			pinned.fromLanding.y,
			pinned.holds,
			entities.size(),
			static_cast<unsigned long long>(hash),
			static_cast<unsigned long long>(waterHash),
			static_cast<unsigned long long>(groundHash)
		);
		EXPECT_EQ(entities.size(), pinned.entities) << pinned.holds;
		EXPECT_EQ(hash, pinned.hash) << pinned.holds;
		EXPECT_EQ(waterHash, pinned.waterHash) << pinned.holds;
		EXPECT_EQ(groundHash, pinned.groundHash) << pinned.holds;
	}
}

// Not a test: lists the chunks near the landing with what each holds, to choose the pinned ones.
TEST_F(QuickStartChunks, DISABLED_Survey) {
	assets::PlacementExecutor executor(assets::AssetRegistry::Get());
	executor.initialize();
	for (int y = -6; y <= 6; ++y) {
		for (int x = -6; x <= 6; ++x) {
			const world::ChunkCoordinate	 chunk = fromLanding({x, y});
			const worldgen::globe::WaterNear water = planet->waterNear(chunk);
			std::printf(
				"(%d, %d): %zu rivers, %zu ponds, %s, %zu things\n",
				x,
				y,
				water.rivers.size(),
				water.ponds.size(),
				planet->make(chunk).water.shores.empty() ? "no shore" : "a shore",
				executor.computeChunkEntities(assets::testing::contextOn(planet, executor, chunk, planet->biomes().world().params.seed)).entities.size()
			);
		}
	}
}
