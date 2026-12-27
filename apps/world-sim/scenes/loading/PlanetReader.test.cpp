#include "scenes/loading/PlanetReader.h"

#include <worldgen/sampling/RiverWorld.test.h>

#include <gtest/gtest.h>
#include <test-support/TempFolder.h>

#include <chrono>
#include <filesystem>
#include <memory>
#include <string>
#include <thread>

namespace world_sim {
	namespace {

		const worldgen::PlanetRead* waitForRead(PlanetReader& reader) {
			const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(30);
			while (reader.result() == nullptr && std::chrono::steady_clock::now() < deadline) {
				std::this_thread::sleep_for(std::chrono::milliseconds(1));
			}
			return reader.result();
		}

		class PlanetReaderTest : public ::testing::Test {
		  protected:
			void SetUp() override { save(worldgen::test_support::GrasslandBlock{}); }

			void save(const worldgen::test_support::GrasslandBlock& block) {
				const auto world = worldgen::test_support::grasslandWorld(block);
				world->worldHash = worldgen::computeWorldDataHash(world->validFields, world->data);
				ASSERT_TRUE(worldgen::savePlanet(*world, file));
			}

			test_support::TempFolder folder{"planet-reader"};
			std::filesystem::path	 file = folder.path() / "planet.wsplanet";
			PlanetReader			 reader;
		};

	} // namespace

	TEST_F(PlanetReaderTest, EveryoneWhoStartsTheReadGetsItsOnePlanet) {
		save({.subdivision = 128});
		reader.start(file);
		// Nothing is there to read, so a read begun over would have no planet.
		reader.start(folder.path() / "missing.wsplanet");
		const worldgen::PlanetRead* const read = waitForRead(reader);
		ASSERT_NE(read, nullptr);
		ASSERT_NE(read->world, nullptr) << read->problem;
		EXPECT_EQ(reader.progress(), 1.0F);
		const std::shared_ptr<const worldgen::GeneratedWorld> planet = read->world;

		std::filesystem::remove(file);
		reader.start(file);
		ASSERT_NE(reader.result(), nullptr);
		EXPECT_EQ(reader.result()->world, planet);
	}

	TEST_F(PlanetReaderTest, AFailedReadIsAProblemThatNamesTheFileAndIsTriedAgain) {
		const std::filesystem::path late = folder.path() / "late.wsplanet";
		reader.start(late);
		const worldgen::PlanetRead* read = waitForRead(reader);
		ASSERT_NE(read, nullptr);
		EXPECT_EQ(read->world, nullptr);
		EXPECT_NE(read->problem.find("late.wsplanet"), std::string::npos) << read->problem;

		std::filesystem::rename(file, late);
		reader.start(late);
		read = waitForRead(reader);
		ASSERT_NE(read, nullptr);
		EXPECT_NE(read->world, nullptr) << read->problem;
	}

	TEST_F(PlanetReaderTest, AStopEndsTheReadEarlyAndTheNextReadIsWhole) {
		save({.subdivision = 128});
		// A stalled test thread can let a read finish before its stop, so one cut short in the time given is enough.
		bool	   cutShort = false;
		const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
		while (!cutShort && std::chrono::steady_clock::now() < deadline) {
			PlanetReader stopped;
			stopped.start(file);
			stopped.stop();
			EXPECT_EQ(stopped.result(), nullptr);
			cutShort = stopped.progress() < 1.0F;
			if (cutShort) {
				stopped.start(file);
				const worldgen::PlanetRead* const read = waitForRead(stopped);
				ASSERT_NE(read, nullptr);
				EXPECT_NE(read->world, nullptr) << read->problem;
			}
		}
		EXPECT_TRUE(cutShort);
	}

} // namespace world_sim
