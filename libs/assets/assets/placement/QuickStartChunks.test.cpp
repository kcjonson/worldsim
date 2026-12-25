// Pins what Quick Start generates in a few chunks, so a change meant to leave generation's output
// alone (docs/technical/world-coordinates.md section 13, step 13) is held to it bit for bit: every
// placed entity's def, position, turn, scale, tint, depth key, and traits, hashed per chunk, and
// the water generation feeds placement: the river segments and ponds sampled for each chunk, every
// double by its bits, and the terrain rings built from them, vertex by vertex with their shore
// profiles. A nanometre's change in a river point, a pond centre, or the shore noise changes these
// hashes where it would seldom move a tree. The chunks hold a river, ponds, and dense forest.
// Skipped without the shipped planet, which CI does not have, so a local run is the proof.
// WORLDSIM_PLANET names another .wsplanet, and one named that isn't there fails.

#include "AsyncChunkProcessor.h"
#include "BiomeProvisions.h"
#include "CanopyCover.h"
#include "PlacementExecutor.h"

#include <assets/AssetBootstrap.h>
#include <assets/AssetRegistry.h>
#include <assets/AssetRegistry.test.h>
#include <test-support/RepoRoot.h>
#include <world/chunk/Chunk.h>
#include <world/chunk/ChunkManager.h>
#include <world/chunk/GeneratedWorldSampler.h>
#include <world/chunk/TerrainPolygons.h>
#include <world/coordinates/Frame.h>
#include <world/coordinates/WorldGrid.h>
#include <world/coordinates/WorldPoint.h>
#include <world/coordinates/WorldPointTestSupport.h>
#include <world/planet/PlanetLocator.h>
#include <worldgen/io/PlanetIO.h>
#include <worldgen/sampling/LandingSite.h>

#include <glm/vec2.hpp>
#include <gtest/gtest.h>

#include <algorithm>
#include <bit>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <memory>
#include <string>
#include <vector>

namespace {

	struct PinnedChunk {
		glm::ivec2	coord; // chunks east and south of the landing's chunk
		const char*			   holds;
		std::size_t			   entities;
		std::uint64_t		   hash;
		std::uint64_t		   waterHash;	// river segments and ponds sampled for the chunk
		std::uint64_t		   terrainHash; // its terrain rings, nav rings, and thalwegs
	};

	// Every hash re-recorded when north went to the top of the screen (world coordinates 2.1), which mirrored the
	// planet's ground on the sheet: rivers and ponds fall elsewhere, so the pinned chunks were chosen again from the
	// survey for what they hold. The chunks are counted from the landing's own chunk, and every position is hashed
	// from that chunk's corner.
	const std::vector<PinnedChunk> kPinned = {
		{{0, 0}, "the landing, by its river", 23362, 0x728354cf36102c44ULL, 0x15ff57e7d658cd3dULL, 0x22adee3225ccbaa2ULL},
		{{1, 1}, "a wide reach of the river", 26955, 0x9c2ff65281a5e33bULL, 0x5f904b500991a53aULL, 0xbde0eedee81f54c9ULL},
		{{1, 4}, "forest with a river and ponds just past its edges", 30081, 0xb6b50cc00b92d027ULL, 0xfe55c79debdf8916ULL, 0x81d23fd7003c2305ULL},
		{{-6, -1}, "ponds in grassland", 146079, 0x19df994627fcf83aULL, 0x5c85426871b56752ULL, 0xfd1ce8d40cddc1d6ULL},
		{{3, 0}, "dense forest, dry", 27534, 0x7b047de8cbbbaa0cULL, 0x88201fb960ff6465ULL, 0x81d23fd7003c2305ULL},
		{{4, 1}, "forest with ponds just past its edges", 28072, 0x0acfa01813b7467cULL, 0x3c476cf9475c9663ULL, 0x81d23fd7003c2305ULL},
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
		void add(double number) {
			const std::uint64_t bits = std::bit_cast<std::uint64_t>(number);
			bytes(&bits, sizeof bits);
		}
		void add(std::uint64_t number) { bytes(&number, sizeof number); }
		void add(std::int64_t number) { bytes(&number, sizeof number); }
		void add(const std::string& text) {
			add(static_cast<std::uint64_t>(text.size()));
			bytes(text.data(), text.size());
		}
	};

	// The entities of `chunk`'s index.
	std::uint64_t hashOf(world::WorldPoint landingCorner, world::ChunkCoordinate chunk, std::vector<assets::PlacedEntity> entities) {
		const auto bitsOf = [](float number) { return std::bit_cast<std::uint32_t>(number); };
		// Hashed over the float position from the landing chunk's corner and the depth key, both rebuilt from the point.
		const auto positionOf = [&](const assets::PlacedEntity& entity) {
			return world::offset(landingCorner, entity.point(world::WorldGrid::active(), chunk));
		};
		std::sort(entities.begin(), entities.end(), [&](const assets::PlacedEntity& a, const assets::PlacedEntity& b) {
			if (a.defName != b.defName) {
				return a.defName < b.defName;
			}
			const glm::vec2 aPosition = positionOf(a);
			const glm::vec2 bPosition = positionOf(b);
			if (bitsOf(aPosition.x) != bitsOf(bPosition.x)) {
				return bitsOf(aPosition.x) < bitsOf(bPosition.x);
			}
			return bitsOf(aPosition.y) < bitsOf(bPosition.y);
		});
		Hasher hasher;
		for (const assets::PlacedEntity& entity : entities) {
			const glm::vec2 position = positionOf(entity);
			const float		anchorY = position.y + entity.anchorRise;
			hasher.add(entity.defName);
			hasher.add(position.x);
			hasher.add(position.y);
			hasher.add(entity.rotation);
			hasher.add(entity.scale);
			hasher.add(entity.colorTint.r);
			hasher.add(entity.colorTint.g);
			hasher.add(entity.colorTint.b);
			hasher.add(entity.colorTint.a);
			hasher.add(anchorY);
			hasher.add(static_cast<std::uint64_t>(entity.traits.ageClass));
			hasher.add(static_cast<std::uint64_t>(entity.traits.variant));
			hasher.add(static_cast<std::uint64_t>(entity.isTallOccluder));
		}
		return hasher.value;
	}

	std::uint64_t waterHashOf(const world::ChunkSampleResult& sample) {
		Hasher hasher;
		hasher.add(static_cast<std::uint64_t>(sample.riverSegments.size()));
		for (const worldgen::RiverNetwork2D::Segment& segment : sample.riverSegments) {
			for (const double number : {segment.x0, segment.y0, segment.x1, segment.y1, segment.s0, segment.s1}) {
				hasher.add(number);
			}
			hasher.add(segment.halfWidth0);
			hasher.add(segment.halfWidth1);
		}
		hasher.add(static_cast<std::uint64_t>(sample.pondBlobs.size()));
		for (const worldgen::PondNetwork2D::Pond& pond : sample.pondBlobs) {
			hasher.add(pond.cx);
			hasher.add(pond.cy);
			hasher.add(pond.radius);
			hasher.add(pond.phaseA);
			hasher.add(pond.phaseB);
			hasher.add(static_cast<std::uint64_t>(pond.depth));
		}
		return hasher.value;
	}

	// Points the chunk holds in its own frame, hashed in millimetres from the landing chunk's corner.
	void addPoints(Hasher& hasher, const std::vector<geometry::Vec2i64>& points, geometry::Vec2i64 corner) {
		hasher.add(static_cast<std::uint64_t>(points.size()));
		for (const geometry::Vec2i64& point : points) {
			hasher.add(static_cast<std::int64_t>(point.x + corner.x));
			hasher.add(static_cast<std::int64_t>(point.y + corner.y));
		}
	}

	void addRings(Hasher& hasher, const std::vector<world::TerrainRing>& rings, geometry::Vec2i64 corner) {
		hasher.add(static_cast<std::uint64_t>(rings.size()));
		for (const world::TerrainRing& ring : rings) {
			addPoints(hasher, ring.ring, corner);
			for (const world::ShoreProfile& profile : ring.profiles) {
				hasher.bytes(&profile, sizeof profile);
			}
			hasher.add(static_cast<std::uint64_t>(ring.kind));
			hasher.add(static_cast<std::uint64_t>(ring.water));
			hasher.add(static_cast<std::uint64_t>(ring.blocksMovement));
			hasher.add(ring.meanHalfWidthM);
		}
	}

	std::uint64_t terrainHashOf(world::WorldPoint landingCorner, const world::Chunk& chunk) {
		const world::ChunkTerrainPolygons& polygons = chunk.terrainPolygons();
		// The chunk's corner in millimetres from the landing chunk's corner.
		const geometry::Vec2i64 corner =
			world::Frame::at(landingCorner).millimeters(world::WorldPoint::fromCorner(world::WorldGrid::active(), chunk.coordinate()));
		Hasher							   hasher;
		addRings(hasher, polygons.rings, corner);
		addRings(hasher, polygons.navRings, corner);
		hasher.add(static_cast<std::uint64_t>(polygons.thalwegs.size()));
		for (const world::ThalwegPath& thalweg : polygons.thalwegs) {
			addPoints(hasher, thalweg.points, corner);
			for (const float width : thalweg.halfWidthM) {
				hasher.add(width);
			}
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
			assets::AssetRegistry& registry = assets::AssetRegistry::Get();

			const char* planetEnv = std::getenv("WORLDSIM_PLANET");
			planetNamed = planetEnv != nullptr;
			planetPath = planetNamed ? std::filesystem::path(planetEnv) : repo / "planets" / "quickstart.wsplanet";
			if (!std::filesystem::exists(planetPath)) {
				return;
			}
			planet = worldgen::loadPlanet(planetPath);
			if (planet) {
				grid = std::make_unique<world::WorldGrid::Scope>(world::WorldGrid::planet(planet->derived.planetRadiusMeters).value());
				const std::vector<worldgen::LandingSite> sites = worldgen::findSuggestedLandingSites(
					planet,
					assets::biomeProvisionsFromDefinitions(registry),
					world::WorldGrid::active().sheetMapping(planet->derived.planetRadiusMeters),
					worldgen::quickStartSiteQuery()
				);
				if (!sites.empty()) {
					landingChunk = world::pointAt(world::WorldGrid::active(), planet->derived.planetRadiusMeters, sites.front().origin).chunk();
					found = true;
				}
			}
		}
		static void TearDownTestSuite() {
			assets::AssetRegistry::Get().clear();
			grid.reset();
			planet.reset();
		}

		void SetUp() override {
			// Every asset the pins place from loaded, the parts defs included.
			ASSERT_TRUE(assets::loadedClean(assets::AssetRegistry::Get()));
			if (!std::filesystem::exists(planetPath)) {
				ASSERT_FALSE(planetNamed) << "WORLDSIM_PLANET names " << planetPath.string() << ", which isn't there";
				GTEST_SKIP() << "no planet (planets/quickstart.wsplanet or WORLDSIM_PLANET)";
			}
			ASSERT_TRUE(planet) << planetPath.string() << " did not load (the log says why)";
			ASSERT_TRUE(found) << "the planet has no Quick Start landing site";
		}

		// The chunk the given number of chunks east and south of the landing's.
		[[nodiscard]] static world::ChunkCoordinate fromLanding(glm::ivec2 steps) {
			return world::test::chunkFrom(landingChunk, steps.x, steps.y);
		}

		[[nodiscard]] std::unique_ptr<world::ChunkManager> chunkManager() const {
			auto sampler = std::make_unique<world::GeneratedWorldSampler>(planet, world::WorldGrid::active());
			auto chunks =
				std::make_unique<world::ChunkManager>(std::move(sampler), assets::canopyCoverFromDefinitions(assets::AssetRegistry::Get()));
			chunks->setLoadRadius(0);
			return chunks;
		}

		inline static std::filesystem::path							  planetPath;
		inline static std::shared_ptr<const worldgen::GeneratedWorld> planet;
		inline static std::unique_ptr<world::WorldGrid::Scope>			  grid;
		inline static world::ChunkCoordinate							  landingChunk;
		inline static bool											  found = false;
		inline static bool											  planetNamed = false; // by WORLDSIM_PLANET
	};

} // namespace

TEST_F(QuickStartChunks, PlaceWhatTheyPlacedBefore) {
	const std::unique_ptr<world::ChunkManager> chunks = chunkManager();
	assets::PlacementExecutor				   executor(assets::AssetRegistry::Get());
	executor.initialize();
	assets::AsyncChunkProcessor				   processor(*chunks, executor);
	const world::GeneratedWorldSampler		   sampler(planet, world::WorldGrid::active());
	const world::WorldPoint landingCorner = world::WorldPoint::fromCorner(world::WorldGrid::active(), landingChunk);

	for (const PinnedChunk& pinned : kPinned) {
		const world::ChunkCoordinate coord = fromLanding(pinned.coord);
		chunks->update(world::WorldPoint::fromCorner(world::WorldGrid::active(), coord, glm::dvec2(world::kChunkSize / 2.0)));
		chunks->finishPendingGeneration();
		const world::Chunk* chunk = chunks->getChunk(coord);
		ASSERT_NE(chunk, nullptr);
		processor.update();
		ASSERT_TRUE(processor.isProcessing(coord));
		processor.waitAll();
		const assets::SpatialIndex* index = executor.getChunkIndex(coord);
		ASSERT_NE(index, nullptr);
		const std::vector<assets::PlacedEntity> entities = index->allEntities();
		const std::uint64_t						hash = hashOf(landingCorner, coord, entities);
		const std::uint64_t						waterHash = waterHashOf(sampler.sampleChunk(coord));
		const std::uint64_t						terrainHash = terrainHashOf(landingCorner, *chunk);
		std::printf(
			"pinned chunk (%d, %d), %s: %zu entities, hash 0x%016llx, water 0x%016llx, terrain 0x%016llx\n", pinned.coord.x, pinned.coord.y,
			pinned.holds, entities.size(), static_cast<unsigned long long>(hash), static_cast<unsigned long long>(waterHash),
			static_cast<unsigned long long>(terrainHash)
		);
		EXPECT_EQ(entities.size(), pinned.entities) << pinned.holds;
		EXPECT_EQ(hash, pinned.hash) << pinned.holds;
		EXPECT_EQ(waterHash, pinned.waterHash) << pinned.holds;
		EXPECT_EQ(terrainHash, pinned.terrainHash) << pinned.holds;
	}
}

// Not a test: lists the chunks near the landing with what each holds, to choose the pinned ones.
TEST_F(QuickStartChunks, DISABLED_Survey) {
	const world::GeneratedWorldSampler sampler(planet, world::WorldGrid::active());
	for (int32_t y = -6; y <= 6; ++y) {
		for (int32_t x = -6; x <= 6; ++x) {
			const world::ChunkSampleResult sample = sampler.sampleChunk(fromLanding({x, y}));
			int water = 0;
			for (const float elevation : sample.cornerElevations) {
				water += elevation <= 0.0F ? 1 : 0;
			}
			std::printf(
				"(%d, %d): %zu river segments, %zu ponds, %d of 4 corners water, primary %s\n", x, y, sample.riverSegments.size(),
				sample.pondBlobs.size(), water, std::string(world::biomeToString(sample.cornerBiomes[0].primary())).c_str()
			);
		}
	}
}
