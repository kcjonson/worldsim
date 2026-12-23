// The worlds folder: what a save adds to it, and which files it takes away.

#include "WorldSaver.h"

#include <test-support/TempFolder.h>
#include <worldgen/data/WorldData.h>
#include <worldgen/io/PlanetIO.h>

#include <gtest/gtest.h>

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <format>
#include <fstream>
#include <memory>
#include <set>
#include <string>
#include <utility>

namespace {

	using world_sim::kKeptWorldCount;
	using world_sim::saveWorld;
	using world_sim::worldFileName;

	// A planet of a few tiles with one field, so a file loads back.
	worldgen::GeneratedWorld tinyWorld(std::uint64_t seed) {
		worldgen::GeneratedWorld world;
		world.params.seed = seed;
		world.params.gridSubdivision = worldgen::kMinGridSubdivision;
		const std::size_t tileCount = 10U * world.params.gridSubdivision * world.params.gridSubdivision + 2U;
		world.data.elevation.assign(tileCount, static_cast<float>(seed));
		world.validFields = static_cast<std::uint32_t>(worldgen::WorldField::Elevation);
		world.worldHash = worldgen::computeWorldDataHash(world.validFields, world.data);
		return world;
	}

	class WorldSaverTest : public ::testing::Test {
	  protected:
		void addFile(const std::string& name, std::chrono::hours age) const {
			std::filesystem::create_directories(folder);
			std::ofstream(folder / name) << "world";
			setAge(name, age);
		}

		void setAge(const std::string& name, std::chrono::hours age) const {
			std::filesystem::last_write_time(folder / name, now - age);
		}

		std::string addWorld(std::uint64_t seed, std::chrono::hours age) const {
			std::string name = worldFileName(tinyWorld(seed));
			addFile(name, age);
			return name;
		}

		// Worlds 1 to `count`, an hour apart, world 1 the oldest.
		void fill(std::size_t count) const {
			for (std::size_t seed = 1; seed <= count; ++seed) {
				addWorld(seed, std::chrono::hours(count + 1 - seed));
			}
		}

		[[nodiscard]] bool holds(const std::string& name) const { return std::filesystem::exists(folder / name); }

		[[nodiscard]] std::set<std::string> names() const {
			std::set<std::string> found;
			for (const auto& entry : std::filesystem::directory_iterator(folder)) {
				found.insert(entry.path().filename().string());
			}
			return found;
		}

		test_support::TempFolder				temporary{"world-saver"};
		std::filesystem::path					folder = temporary.path() / "worlds";
		const std::filesystem::file_time_type now = std::filesystem::file_time_type::clock::now();
	};

	TEST_F(WorldSaverTest, TheEleventhWorldDropsTheOldest) {
		fill(kKeptWorldCount);
		const worldgen::GeneratedWorld world = tinyWorld(100);

		ASSERT_TRUE(saveWorld(world, folder));

		EXPECT_EQ(names().size(), kKeptWorldCount);
		EXPECT_FALSE(holds(worldFileName(tinyWorld(1))));
		EXPECT_TRUE(holds(worldFileName(tinyWorld(2))));
		EXPECT_NE(worldgen::loadPlanet(folder / worldFileName(world)), nullptr);
	}

	TEST_F(WorldSaverTest, OneSeedWithAnotherHashIsAnotherWorld) {
		worldgen::GeneratedWorld world = tinyWorld(5);
		ASSERT_TRUE(saveWorld(world, folder));
		world.data.elevation.front() += 1.0F;
		world.worldHash = worldgen::computeWorldDataHash(world.validFields, world.data);
		ASSERT_TRUE(saveWorld(world, folder));

		EXPECT_EQ(names().size(), 2U);
	}

	// The tilt changes no tile, so the world hash is the same.
	TEST_F(WorldSaverTest, OneSeedWithTheSameTilesAndAnotherTiltIsAnotherWorld) {
		worldgen::GeneratedWorld world = tinyWorld(5);
		ASSERT_TRUE(saveWorld(world, folder));
		ASSERT_TRUE(saveWorld(tinyWorld(5), folder));
		EXPECT_EQ(names().size(), 1U) << "the same planet";

		world.params.axialTilt += 0.1;
		ASSERT_TRUE(saveWorld(world, folder));
		EXPECT_EQ(names().size(), 2U);
	}

	// What a saved game will find its world by. Every parameter is off its default, so one the file dropped shows.
	TEST_F(WorldSaverTest, AWorldLoadedBackHasTheSameName) {
		worldgen::GeneratedWorld world = tinyWorld(0xFEDCBA9876543210ULL);
		const std::uint32_t		 subdivision = world.params.gridSubdivision;
		world.params = {
			.starMass = 1.1,
			.starRadius = 0.9,
			.starTemperature = 5700.1,
			.starAge = 4.1e9,
			.planetRadius = 1.3,
			.planetMass = 1.7,
			.rotationRate = 1.0 / 3.0,
			.axialTilt = 33.3,
			.tectonicPlateCount = 9,
			.waterAmount = 0.61,
			.atmosphereStrength = 1.2,
			.planetAge = 3.3e9,
			.semiMajorAxis = 1.07,
			.eccentricity = 0.03,
			.seed = 0xFEDCBA9876543210ULL,
			.gridSubdivision = subdivision,
		};
		ASSERT_TRUE(saveWorld(world, folder));

		const std::shared_ptr<const worldgen::GeneratedWorld> loaded = worldgen::loadPlanet(folder / worldFileName(world));

		ASSERT_NE(loaded, nullptr);
		EXPECT_EQ(loaded->params, world.params);
		EXPECT_EQ(worldFileName(*loaded), worldFileName(world));
	}

	TEST_F(WorldSaverTest, SavingAWorldAgainMakesItTheNewest) {
		fill(kKeptWorldCount);

		ASSERT_TRUE(saveWorld(tinyWorld(1), folder));
		EXPECT_EQ(names().size(), kKeptWorldCount) << "no second file, and nothing to drop";

		ASSERT_TRUE(saveWorld(tinyWorld(100), folder));
		EXPECT_TRUE(holds(worldFileName(tinyWorld(1))));
		EXPECT_FALSE(holds(worldFileName(tinyWorld(2)))) << "the oldest now";
	}

	TEST_F(WorldSaverTest, OnlyFilesNamedAsWorldsAreCountedOrDeleted) {
		constexpr std::chrono::hours kOld{1000};
		const std::set<std::string>	 strangers{
			"notes.txt",
			"planet-7.wsplanet",
			"planet-7-0123456789abcde.wsplanet",
			"planet-7-0123456789ABCDEF.wsplanet",
			"planet-07-0123456789abcdef.wsplanet",
			"planet-7-0123456789abcdef.wsplanet.bak",
			"my-planet-7-0123456789abcdef.wsplanet",
			"planet-99999999999999999999-0123456789abcdef.wsplanet",
		};
		for (const std::string& stranger : strangers) {
			addFile(stranger, kOld);
		}
		const std::string subfolder = "planet-8-0123456789abcdef.wsplanet";
		std::filesystem::create_directories(folder / subfolder);
		std::ofstream(folder / subfolder / worldFileName(tinyWorld(9))) << "world";
		std::filesystem::last_write_time(folder / subfolder, now - kOld);
		fill(kKeptWorldCount + 3);

		ASSERT_TRUE(saveWorld(tinyWorld(100), folder));

		for (const std::string& stranger : strangers) {
			EXPECT_TRUE(holds(stranger)) << stranger;
		}
		EXPECT_TRUE(holds(subfolder + "/" + worldFileName(tinyWorld(9))));
		EXPECT_EQ(names().size(), kKeptWorldCount + strangers.size() + 1U);
	}

	TEST_F(WorldSaverTest, AFailedSaveDeletesNothing) {
		fill(kKeptWorldCount + 3);
		const std::string partial = worldFileName(tinyWorld(50)) + ".tmp";
		addFile(partial, std::chrono::hours(1000));
		const std::set<std::string> before = names();
		worldgen::GeneratedWorld	 broken = tinyWorld(100);
		broken.data.elevation.pop_back();

		EXPECT_FALSE(saveWorld(broken, folder));

		EXPECT_EQ(names(), before);
	}

	// A folder at the world's name, which the finished write can't be renamed over. The worlds folder is in one whose
	// name no code page of one byte a character has, as a user's own may be.
	TEST_F(WorldSaverTest, AFailedWriteLeavesNoPartialFileAndDeletesNothing) {
		folder = temporary.path() / std::filesystem::path(u"\u4e16\u754c \u0416") / "worlds";
		fill(kKeptWorldCount + 3);
		const worldgen::GeneratedWorld world = tinyWorld(100);
		std::filesystem::create_directory(folder / worldFileName(world));
		const std::set<std::string> before = names();

		EXPECT_FALSE(saveWorld(world, folder));

		EXPECT_EQ(names(), before);
	}

	// Every other world written at one time, a little after the save by a clock's jitter: the saved one stays, and the
	// names settle the rest.
	TEST_F(WorldSaverTest, TheWorldJustSavedStaysWhateverTheTimes) {
		std::set<std::string> sameAge;
		for (std::uint64_t seed = 1; seed <= kKeptWorldCount + 2; ++seed) {
			sameAge.insert(addWorld(seed, std::chrono::hours(0)));
			std::filesystem::last_write_time(folder / worldFileName(tinyWorld(seed)), now + std::chrono::seconds(20));
		}
		const worldgen::GeneratedWorld world = tinyWorld(100);

		ASSERT_TRUE(saveWorld(world, folder));

		std::set<std::string> expected{worldFileName(world)};
		for (const std::string& name : sameAge) {
			if (expected.size() < kKeptWorldCount) {
				expected.insert(name);
			}
		}
		EXPECT_EQ(names(), expected);
	}

	// Worlds saved while the clock ran ahead would else outrank every later landing, each deleting the one before.
	TEST_F(WorldSaverTest, AWorldDatedInTheFutureCountsAsTheOldest) {
		for (std::uint64_t seed = 1; seed <= kKeptWorldCount; ++seed) {
			addWorld(seed, -std::chrono::hours(24 * seed));
		}
		ASSERT_TRUE(saveWorld(tinyWorld(100), folder));
		ASSERT_TRUE(saveWorld(tinyWorld(101), folder));

		EXPECT_TRUE(holds(worldFileName(tinyWorld(100))));
		EXPECT_TRUE(holds(worldFileName(tinyWorld(101))));
		EXPECT_EQ(names().size(), kKeptWorldCount);
	}

	TEST_F(WorldSaverTest, OnlyAnAbandonedPartialFileIsDeleted) {
		const std::string abandoned = worldFileName(tinyWorld(1)) + ".tmp";
		const std::string beingWritten = worldFileName(tinyWorld(2)) + ".tmp";
		addFile(abandoned, std::chrono::hours(2));
		addFile(beingWritten, std::chrono::hours(0));
		addFile("notes.tmp", std::chrono::hours(1000));

		ASSERT_TRUE(saveWorld(tinyWorld(100), folder));

		EXPECT_FALSE(holds(abandoned));
		EXPECT_TRUE(holds(beingWritten));
		EXPECT_TRUE(holds("notes.tmp"));
	}

	// All one name, so the file is the last write's. Only the last world's tiles match the hash they all carry, and a
	// planet file whose tiles don't is refused: it loads only if the writes ran whole and in order.
	TEST_F(WorldSaverTest, SavesRunOneAfterTheOtherInOrder) {
		worldgen::GeneratedWorld last = tinyWorld(5);
		last.params.gridSubdivision = 16;
		last.data.elevation.assign(10U * 16U * 16U + 2U, 5.0F);
		last.worldHash = worldgen::computeWorldDataHash(last.validFields, last.data);
		{
			world_sim::WorldSaver saver(folder);
			for (int earlier = 0; earlier < 5; ++earlier) {
				worldgen::GeneratedWorld world = last;
				world.data.elevation.front() = static_cast<float>(earlier) + 100.0F;
				saver.save(std::make_shared<const worldgen::GeneratedWorld>(std::move(world)));
			}
			saver.save(std::make_shared<const worldgen::GeneratedWorld>(last));
		}

		EXPECT_EQ(names(), std::set<std::string>{worldFileName(last)});
		EXPECT_NE(worldgen::loadPlanet(folder / worldFileName(last)), nullptr);
	}

	TEST_F(WorldSaverTest, ClosingTheSaverFinishesEverySave) {
		{
			world_sim::WorldSaver saver(folder);
			for (std::uint64_t seed = 1; seed <= 3; ++seed) {
				saver.save(std::make_shared<const worldgen::GeneratedWorld>(tinyWorld(seed)));
			}
		}
		for (std::uint64_t seed = 1; seed <= 3; ++seed) {
			EXPECT_NE(worldgen::loadPlanet(folder / worldFileName(tinyWorld(seed))), nullptr) << seed;
		}
		EXPECT_EQ(names().size(), 3U);
	}

} // namespace
