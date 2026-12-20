// Pins what Quick Start generates in a few chunks, so a change meant to leave generation's output
// alone (docs/technical/world-coordinates.md section 13, step 13) is held to it bit for bit: every
// placed entity's def, position, turn, scale, tint, depth key, and traits, hashed per chunk, and
// the water generation feeds placement: the river segments and ponds sampled for each chunk, every
// double by its bits, and the terrain rings built from them, vertex by vertex with their shore
// profiles. A nanometre's change in a river point, a pond centre, or the shore noise changes these
// hashes where it would seldom move a tree. The chunks hold a river, ponds, a pond's rim, and
// dense forest. Skipped without the shipped planet (WORLDSIM_PLANET names another .wsplanet), which
// CI does not have, so a local run is the proof.

#include "AsyncChunkProcessor.h"
#include "BiomeProvisions.h"
#include "CanopyCover.h"
#include "PlacementExecutor.h"

#include <assets/AssetRegistry.h>
#include <test-support/RepoRoot.h>
#include <world/chunk/Chunk.h>
#include <world/chunk/ChunkManager.h>
#include <world/chunk/GeneratedWorldSampler.h>
#include <world/chunk/TerrainPolygons.h>
#include <world/coordinates/Frame.h>
#include <world/coordinates/WorldPoint.h>
#include <worldgen/io/PlanetIO.h>
#include <worldgen/sampling/LandingSite.h>

#include <gtest/gtest.h>

#include <algorithm>
#include <bit>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <memory>
#include <string>
#include <unordered_set>
#include <vector>

namespace {

	struct PinnedChunk {
		world::ChunkCoordinate coord;
		const char*			   holds;
		std::size_t			   entities;
		std::uint64_t		   hash;
		std::uint64_t		   waterHash;	// river segments and ponds sampled for the chunk
		std::uint64_t		   terrainHash; // its terrain rings, nav rings, and thalwegs
	};

	// Recorded on main before generation went through WorldGrid; the water and terrain hashes, and the
	// last chunk, before rivers, ponds, and the terrain noise did. Chunks with no water in their
	// square share the empty-rings terrain hash. The hashes date from when placement read its placed
	// neighbours ((4, 1) after (3, 1) and (5, 0)); it reads only its own chunk now, and they held.
	// (5, 0) re-recorded when points came in: tufts millimetres off the x axis round to the nanometre.
	// Every count and entity hash re-recorded when the Human facing defs went and the garments came: placement's spawn
	// order follows the registry's unordered containers, so the set of defs loaded moves what is placed. Water and
	// terrain held. Record from this suite run alone in its process (ctest's assets-quickstart-chunks).
	const std::vector<PinnedChunk> kPinned = {
		{{world::Sheet::Main, 0, 0}, "the landing, by its river", 26928, 0xf158525327672a7aULL, 0xc051b1f59dc1fcd6ULL, 0xa0406dda17af4ab9ULL},
		{{world::Sheet::Main, 2, 2}, "a wide reach of the river", 42466, 0x7a83df56e8932c5aULL, 0xbf50d315b9c6c7fdULL, 0x06d1af4856ef9a2bULL},
		{{world::Sheet::Main, 3, 1}, "a river meeting a pond in forest", 73578, 0x2d5ab5a011a7521cULL, 0xc3254ecdad4662bcULL, 0x81d23fd7003c2305ULL},
		{{world::Sheet::Main, 5, 0}, "ponds in grassland", 146385, 0xb4ea84c9e0283c9cULL, 0x073cb928be2cee15ULL, 0x81d23fd7003c2305ULL},
		{{world::Sheet::Main, -2, -2}, "dense forest, dry", 23695, 0x487668f58f246157ULL, 0x88201fb960ff6465ULL, 0x81d23fd7003c2305ULL},
		{{world::Sheet::Main, 4, 1}, "a pond's rim", 145226, 0x9e2069ae1f3514f9ULL, 0x8734dd1cfba9f8daULL, 0x70ef0cce5a767f5eULL},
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

	std::uint64_t hashOf(std::vector<assets::PlacedEntity> entities) {
		const auto bitsOf = [](float number) { return std::bit_cast<std::uint32_t>(number); };
		// The hashes were recorded over the float position from the landing and the depth key; both are rebuilt from the point.
		const auto positionOf = [](const assets::PlacedEntity& entity) { return world::offset(world::WorldPoint{}, entity.point); };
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

	// Points the chunk holds in its own frame, hashed in the landing millimetres the builder computed them in.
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

	std::uint64_t terrainHashOf(const world::Chunk& chunk) {
		const world::ChunkTerrainPolygons& polygons = chunk.terrainPolygons();
		// The chunk's corner in millimetres from the landing, the place the pinned hashes were recorded from.
		const geometry::Vec2i64			   corner = world::Frame::at(world::WorldPoint{}).millimeters(world::WorldPoint(chunk.coordinate(), glm::dvec2(0.0)));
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
			const char*					planetEnv = std::getenv("WORLDSIM_PLANET");
			const std::filesystem::path planetPath =
				planetEnv != nullptr ? std::filesystem::path(planetEnv) : test_support::repoRoot() / "planets" / "quickstart.wsplanet";
			if (!std::filesystem::exists(planetPath)) {
				return;
			}
			planet = worldgen::loadPlanet(planetPath);
			assets::AssetRegistry& registry = assets::AssetRegistry::Get();
			registry.clear();
			registry.setSharedScriptsPath(test_support::repoRoot() / "assets" / "shared" / "scripts");
			registry.loadDefinitionsFromFolder((test_support::repoRoot() / "assets" / "world").string(), assets::AssetChecks::Game);
			if (planet) {
				const std::vector<worldgen::LandingSite> sites = worldgen::findSuggestedLandingSites(
					planet, assets::biomeProvisionsFromDefinitions(registry), worldgen::quickStartSiteQuery()
				);
				if (!sites.empty()) {
					landing = sites.front().origin;
					found = true;
				}
			}
		}
		static void TearDownTestSuite() {
			assets::AssetRegistry::Get().clear();
			planet.reset();
		}

		void SetUp() override {
			if (!planet) {
				GTEST_SKIP() << "no planet (planets/quickstart.wsplanet or WORLDSIM_PLANET)";
			}
			ASSERT_TRUE(found) << "the planet has no Quick Start landing site";
		}

		[[nodiscard]] std::unique_ptr<world::ChunkManager> chunkManager() const {
			auto sampler = std::make_unique<world::GeneratedWorldSampler>(planet, landing.latDeg, landing.lonDeg);
			auto chunks =
				std::make_unique<world::ChunkManager>(std::move(sampler), assets::canopyCoverFromDefinitions(assets::AssetRegistry::Get()));
			chunks->setLoadRadius(0);
			return chunks;
		}

		inline static std::shared_ptr<const worldgen::GeneratedWorld> planet;
		inline static worldgen::LatLon								  landing{};
		inline static bool											  found = false;
	};

} // namespace

TEST_F(QuickStartChunks, PlaceWhatTheyPlacedBefore) {
	const std::unique_ptr<world::ChunkManager> chunks = chunkManager();
	assets::PlacementExecutor				   executor(assets::AssetRegistry::Get());
	executor.initialize();
	std::unordered_set<world::ChunkCoordinate> processed;
	assets::AsyncChunkProcessor				   processor(executor, processed);
	const world::GeneratedWorldSampler		   sampler(planet, landing.latDeg, landing.lonDeg);

	for (const PinnedChunk& pinned : kPinned) {
		chunks->update(world::WorldPoint(pinned.coord, glm::dvec2(world::kChunkWorldSize / 2.0F)));
		chunks->finishPendingGeneration();
		const world::Chunk* chunk = chunks->getChunk(pinned.coord);
		ASSERT_NE(chunk, nullptr);
		processor.launchTask(chunk);
		processor.waitAll();
		const assets::SpatialIndex* index = executor.getChunkIndex(pinned.coord);
		ASSERT_NE(index, nullptr);
		const std::vector<assets::PlacedEntity> entities = index->allEntities();
		const std::uint64_t						hash = hashOf(entities);
		const std::uint64_t						waterHash = waterHashOf(sampler.sampleChunk(pinned.coord));
		const std::uint64_t						terrainHash = terrainHashOf(*chunk);
		std::printf(
			"pinned chunk (%d, %d), %s: %zu entities, hash 0x%016llx, water 0x%016llx, terrain 0x%016llx\n", pinned.coord.column(), pinned.coord.row(),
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
	const world::GeneratedWorldSampler sampler(planet, landing.latDeg, landing.lonDeg);
	for (int32_t y = -6; y <= 6; ++y) {
		for (int32_t x = -6; x <= 6; ++x) {
			const world::ChunkSampleResult sample = sampler.sampleChunk({world::Sheet::Main, x, y});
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
