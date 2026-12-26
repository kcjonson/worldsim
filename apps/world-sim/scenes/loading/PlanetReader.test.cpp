#include "scenes/loading/PlanetReader.h"

#include <worldgen/sampling/RiverWorld.test.h>

#include <gtest/gtest.h>
#include <test-support/TempFolder.h>

#include <chrono>
#include <filesystem>
#include <memory>
#include <optional>
#include <thread>

namespace world_sim {
	namespace {

		std::optional<worldgen::PlanetRead> waitForRead(PlanetReader& reader) {
			const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(30);
			while (reader.reading() && std::chrono::steady_clock::now() < deadline) {
				std::this_thread::sleep_for(std::chrono::milliseconds(1));
			}
			return reader.take();
		}

		class PlanetReaderTest : public ::testing::Test {
		  protected:
			void SetUp() override {
				const auto world = worldgen::test_support::grasslandWorld(worldgen::test_support::GrasslandBlock{});
				world->worldHash = worldgen::computeWorldDataHash(world->validFields, world->data);
				ASSERT_TRUE(worldgen::savePlanet(*world, file));
			}

			test_support::TempFolder folder{"planet-reader"};
			std::filesystem::path	 file = folder.path() / "planet.wsplanet";
			PlanetReader			 reader;
		};

	} // namespace

	TEST_F(PlanetReaderTest, HandsThePlanetBackOnce) {
		reader.start(file);
		const std::optional<worldgen::PlanetRead> read = waitForRead(reader);
		ASSERT_TRUE(read.has_value());
		EXPECT_NE(read->world, nullptr) << read->problem;
		EXPECT_EQ(reader.progress(), 1.0F);
		EXPECT_FALSE(reader.take().has_value());
	}

	TEST_F(PlanetReaderTest, AFileThatIsNotThereIsAProblemThatNamesIt) {
		reader.start(folder.path() / "missing.wsplanet");
		const std::optional<worldgen::PlanetRead> read = waitForRead(reader);
		ASSERT_TRUE(read.has_value());
		EXPECT_EQ(read->world, nullptr);
		EXPECT_NE(read->problem.find("missing.wsplanet"), std::string::npos) << read->problem;
	}

	TEST_F(PlanetReaderTest, CancelLeavesNothingReadingOrToTakeAndTheNextReadIsWhole) {
		reader.start(file);
		reader.cancel();
		EXPECT_FALSE(reader.reading());
		EXPECT_FALSE(reader.take().has_value());

		reader.start(file);
		const std::optional<worldgen::PlanetRead> read = waitForRead(reader);
		ASSERT_TRUE(read.has_value());
		EXPECT_NE(read->world, nullptr) << read->problem;
	}

} // namespace world_sim
