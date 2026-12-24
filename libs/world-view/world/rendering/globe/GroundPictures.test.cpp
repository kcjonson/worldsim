#include "GroundPictures.h"

#include <world/globe/MadeUpGround.h>

#include <gtest/gtest.h>

#include <algorithm>
#include <chrono>
#include <map>
#include <mutex>
#include <thread>
#include <vector>

using namespace worldview::globe;
using geometry::globe::Frame;
using geometry::globe::Place;
using geometry::globe::placeAtLatitudeLongitude;
using world::globe::ChunkGround;
using world::globe::ChunkName;
using world::globe::GroundScope;
using world::globe::test_support::MadeUpGround;

namespace {

	// What a picture was last made from.
	struct Seen {
		std::size_t shores = 0;
		std::size_t neighbours = 0;
		int			times = 0;
	};

	// The equator, 60 degrees, 51 km from a pole, and a pole.
	class GroundPicturesTests : public ::testing::TestWithParam<double> {
	  protected:
		geometry::globe::Planet	  planet = geometry::globe::Planet::ofRadiusMeters(6'371'000.0);
		MadeUpGround			  land{planet, worldgen::Biome::TemperateGrassland, 4};
		std::mutex				  mutex;
		std::map<ChunkName, Seen> seen;
		GroundPictures
			pictures{{.keeper = land.keeper(), .make = [this](const ChunkGround& ground, std::span<const ChunkGround* const> neighbours) {
						  const std::lock_guard lock(mutex);
						  Seen&					now = seen[ground.name];
						  now.neighbours = neighbours.size();
						  now.shores = ground.water.shores.size();
						  for (const ChunkGround* beside : neighbours) {
							  now.shores += beside->water.shores.size();
						  }
						  ++now.times;
						  return ChunkPicture{.name = ground.name};
					  }}};
		GroundCamera camera{
			{.above = glm::dvec3(geometry::globe::directionOf(placeAtLatitudeLongitude(planet, GetParam(), 33.0))),
			 .radiusMeters = 6'371'000.0,
			 .pixelsPerMeter = 10.0,
			 .viewport = {1280.0, 720.0}}
		};

		// Until as many pictures have been made as there should be.
		void draw(int times) {
			for (int updates = 0; updates < 20'000; ++updates) {
				land.keeper().update();
				pictures.update();
				const std::lock_guard lock(mutex);
				if (pictures.of(pictures.inView(camera)).size() == pictures.inView(camera).size() &&
					std::ranges::all_of(pictures.inView(camera), [&](ChunkName name) { return seen[name].times >= times; })) {
					return;
				}
				std::this_thread::sleep_for(std::chrono::milliseconds(1));
			}
			FAIL() << "not drawn";
		}
	};

} // namespace

INSTANTIATE_TEST_SUITE_P(Places, GroundPicturesTests, ::testing::Values(0.0, 60.0, 89.5413, 90.0));

TEST_P(GroundPicturesTests, APictureIsMadeAgainWithItsGroundAndTheOldOneStaysTillThen) {
	pictures.look(camera, glm::dvec2(0.0));
	draw(1);
	const std::vector<ChunkName>			   shown = pictures.inView(camera);
	const std::vector<GroundPictures::Picture> before = pictures.of(shown);
	ASSERT_EQ(before.size(), shown.size());
	for (const ChunkName& name : shown) {
		EXPECT_EQ(seen[name].neighbours, land.chunks().neighbours(name).size());
		EXPECT_EQ(seen[name].shores, 0U);
		EXPECT_TRUE(land.keeper().loader().isHeldBy(name, world::HoldKind::View));
		EXPECT_EQ(land.keeper().ground(name, GroundScope::Simulation), nullptr);
	}

	land.addLake({.shore = geometry::globe::placeToward(planet, camera.up())});
	pictures.update();
	EXPECT_EQ(pictures.of(shown), before);
	draw(2);
	for (int updates = 0; updates < 5; ++updates) {
		land.keeper().update();
		pictures.update();
	}
	const auto after = pictures.of(shown);
	ASSERT_EQ(after.size(), shown.size());
	for (std::size_t i = 0; i < shown.size(); ++i) {
		EXPECT_NE(after[i], before[i]);
		EXPECT_EQ(seen[shown[i]].times, 2);
		EXPECT_GT(seen[shown[i]].shores, 0U);
	}
	EXPECT_TRUE(pictures.failures().empty());
}
