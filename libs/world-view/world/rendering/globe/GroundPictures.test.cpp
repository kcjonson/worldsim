#include "GroundPictures.h"

#include <world/globe/MadeUpGround.h>

#include <gtest/gtest.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <functional>
#include <future>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <set>
#include <stdexcept>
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

	// 60 degrees, and a pole.
	class GroundPicturesTests : public ::testing::TestWithParam<double> {
	  protected:
		geometry::globe::Planet	  planet = geometry::globe::Planet::ofRadiusMeters(6'371'000.0);
		mutable MadeUpGround	  land{planet, worldgen::Biome::TemperateGrassland, 4};
		std::mutex				  mutex;
		std::map<ChunkName, Seen> seen;
		std::set<ChunkName>		  broken;			// can't be drawn
		bool					  isUneven = false; // some take longer than others
		GroundPictures			  pictures{
					   {.keeper = land.keeper(), .make = [this](const ChunkGround& ground, std::span<const ChunkGround* const> neighbours) {
					if (isUneven) {
						std::this_thread::sleep_for(std::chrono::milliseconds(8 * (ground.name.number % 3)));
					}
					const std::lock_guard lock(mutex);
					Seen&				  now = seen[ground.name];
					now.neighbours = neighbours.size();
					now.shores = ground.water.shores.size();
					for (const ChunkGround* beside : neighbours) {
						now.shores += beside->water.shores.size();
					}
					++now.times;
					if (broken.contains(ground.name)) {
						throw std::runtime_error("no picture");
					}
					return ChunkPicture{.name = ground.name};
				}}
		   };
		GroundCamera camera{
			{.above = glm::dvec3(geometry::globe::directionOf(placeAtLatitudeLongitude(planet, GetParam(), 33.0))),
			 .radiusMeters = 6'371'000.0,
			 .pixelsPerMeter = 10.0,
			 .viewport = {1280.0, 720.0}}
		};

		// Its middle is where three chunks meet.
		GroundCamera cornerCamera() const {
			const world::globe::GroundChunks& chunks = land.chunks();
			Place							  corner = placeAtLatitudeLongitude(planet, GetParam(), 33.0);
			for (const auto& point : chunks.border(chunks.chunkAt(corner))) {
				const Place at = chunks.mesh().place(point);
				if (chunksNear(chunks, std::span(&at, 1), 0.0).size() >= 3) {
					corner = at;
					break;
				}
			}
			return GroundCamera(
				{.above = glm::dvec3(geometry::globe::directionOf(corner)),
				 .radiusMeters = 6'371'000.0,
				 .pixelsPerMeter = 10.0,
				 .viewport = {1280.0, 720.0}}
			);
		}

		// By the clock: how many updates the workers take hangs on the machine.
		bool isLate() const { return std::chrono::steady_clock::now() - start > std::chrono::minutes(2); }

		void update() {
			land.keeper().update();
			pictures.update();
			std::this_thread::sleep_for(std::chrono::milliseconds(1));
		}

		int timesOf(ChunkName name) {
			const std::lock_guard lock(mutex);
			return seen[name].times;
		}

		void setBroken(std::set<ChunkName> names) {
			const std::lock_guard lock(mutex);
			broken = std::move(names);
		}

		// Until as many pictures have been made as there should be.
		void draw(int times) {
			while (!isLate()) {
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

	  private:
		std::chrono::steady_clock::time_point start = std::chrono::steady_clock::now();
	};

} // namespace

INSTANTIATE_TEST_SUITE_P(Places, GroundPicturesTests, ::testing::Values(60.0, 90.0));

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
	// The last of them is counted before its worker hands it over.
	const auto isAnOldOneShown = [&] {
		const auto now = pictures.of(shown);
		return !std::ranges::equal(now, before, std::not_equal_to{});
	};
	while (isAnOldOneShown() && !isLate()) {
		update();
	}
	for (int updates = 0; updates < 5; ++updates) {
		update();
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

// A picture that stands by is queued, the camera goes far off so that its ground is dropped, and comes to it before the
// ground is back.
TEST_P(GroundPicturesTests, OneQueuedWhoseGroundWentIsStillDrawn) {
	const Frame here(planet, geometry::globe::placeToward(planet, camera.up()));
	const auto	lookingAt = [&](double metersSouth) {
		 return GroundCamera(
			 {.above = glm::dvec3(geometry::globe::directionOf(here.toPlace(glm::dvec2(0.0, metersSouth)))),
			  .radiusMeters = 6'371'000.0,
			  .pixelsPerMeter = 10.0,
			  .viewport = {1280.0, 720.0}}
		 );
	};
	const auto lookFrom = [&](const GroundCamera& from) {
		const std::vector<Place> somebody{here.toPlace(glm::dvec2(0.0, 0.0))};
		pictures.look(from, glm::dvec2(0.0));
		pictures.standBy(somebody);
	};
	lookFrom(lookingAt(900.0));
	land.keeper().finish();

	std::promise<void>				  release;
	const std::shared_future<void>	  gate = release.get_future().share();
	std::vector<world::ChunkJob<int>> busy;
	std::vector<std::promise<void>>	  started(land.keeper().jobs().workerCount());
	for (std::promise<void>& start : started) {
		busy.push_back(land.keeper().jobs().submit<int>(world::ChunkJobPriority::View, [gate, &start] {
			start.set_value();
			gate.wait();
			return 0;
		}));
	}
	for (std::promise<void>& start : started) {
		start.get_future().wait();
	}
	land.keeper().update();
	const std::size_t queued = land.keeper().jobs().queuedCount();
	pictures.update();
	ASSERT_GT(land.keeper().jobs().queuedCount(), queued);

	const std::vector<ChunkName> shown = pictures.inView(camera);
	lookFrom(lookingAt(8000.0));
	land.keeper().update();
	pictures.update();
	ASSERT_TRUE(std::ranges::any_of(shown, [&](ChunkName name) { return land.keeper().ground(name, GroundScope::All) == nullptr; }));
	lookFrom(camera);
	land.keeper().update();
	pictures.update();
	release.set_value();
	while (pictures.of(shown).size() < shown.size() && !isLate()) {
		update();
	}
	EXPECT_EQ(pictures.of(shown).size(), shown.size());
}

// Only one chunk can show. It is drawn from its neighbours' ground, and nothing past those is made; what can show later is
// taken by the next look, from where the camera stands.
TEST_P(GroundPicturesTests, WhatCantShowIsPassedOverAndTakenWhenItCan) {
	camera = cornerCamera();
	const std::vector<ChunkName> all = pictures.inView(camera);
	ASSERT_GE(all.size(), 3U);
	const ChunkName one = all.front();
	const Place		middle = land.chunks().frame(one).origin();
	bool			isRevealed = false;
	bool			isWalkedInto = false;
	int				asked = 0;
	CanShow			canShow{
				.version = {.epoch = 1},
				.lasting =
			[&](const geometry::globe::SpaceBox& box) {
				++asked;
				return isRevealed || box.meets(geometry::globe::boxAt(planet, geometry::globe::directionOf(middle)));
			},
				.passing = [&](const geometry::globe::SpaceBox&) { return isWalkedInto; },
	};
	pictures.look(camera, glm::dvec2(0.0), canShow);
	ASSERT_EQ(land.keeper().loader().heldCount(), 1 + land.chunks().neighbours(one).size());
	draw(1);
	ASSERT_EQ(pictures.inView(camera), std::vector<ChunkName>{one});
	EXPECT_EQ(pictures.all().size(), 1U);
	EXPECT_EQ(seen[one].neighbours, land.chunks().neighbours(one).size());

	const int askedOnce = asked;
	pictures.look(camera, glm::dvec2(0.0), canShow);
	pictures.update();
	EXPECT_EQ(asked, askedOnce) << "the same version answers the same";
	isWalkedInto = true;
	EXPECT_EQ(pictures.inView(camera), all) << "without a new version";
	isWalkedInto = false;

	const std::size_t held = land.keeper().loader().heldCount();
	isRevealed = true;
	canShow.version.epoch = 2;
	pictures.look(camera, glm::dvec2(0.0), canShow);
	ASSERT_GT(land.keeper().loader().heldCount(), held);
	draw(1);
	EXPECT_EQ(pictures.inView(camera), all);
}

// A pond in one chunk alone. Its neighbours' ground is what it was, and their pictures are made again as well.
TEST_P(GroundPicturesTests, PicturesTheViewHasLeftAreGivenBack) {
	pictures.look(camera, glm::dvec2(0.0));
	draw(1);
	const std::vector<ChunkName>				   left = pictures.inView(camera);
	std::vector<std::weak_ptr<const ChunkPicture>> kept;
	for (const GroundPictures::Picture& picture : pictures.of(left)) {
		kept.emplace_back(picture);
	}
	ASSERT_EQ(kept.size(), left.size());

	camera = GroundCamera(
		{.above = glm::dvec3(geometry::globe::directionOf(placeAtLatitudeLongitude(planet, GetParam() - 1.0, 33.0))),
		 .radiusMeters = 6'371'000.0,
		 .pixelsPerMeter = 10.0,
		 .viewport = {1280.0, 720.0}}
	);
	pictures.look(camera, glm::dvec2(0.0));
	draw(1);
	EXPECT_TRUE(pictures.of(left).empty());
	EXPECT_TRUE(std::ranges::all_of(kept, [](const auto& picture) { return picture.expired(); }));
}

// A camera that goes to somebody a few hundred metres off has the pictures there at once. From further off they hold no
// ground of their own, and nothing is looked for again while that somebody stands about.
TEST_P(GroundPicturesTests, WhereTheViewMayJumpToIsDrawnBeforeItDoes) {
	pictures.look(camera, glm::dvec2(0.0));
	draw(1);
	const std::size_t held = land.keeper().loader().heldCount();
	const Frame		  here(planet, geometry::globe::placeToward(planet, camera.up()));
	const auto		  lookingAt = [&](double metersSouth) {
		   return GroundCamera(
			   {.above = glm::dvec3(geometry::globe::directionOf(here.toPlace(glm::dvec2(0.0, metersSouth)))),
					.radiusMeters = 6'371'000.0,
					.pixelsPerMeter = 10.0,
					.viewport = {1280.0, 720.0}}
		   );
	};
	const GroundCamera			 there = lookingAt(550.0);
	const std::vector<ChunkName> away = pictures.inView(there);
	EXPECT_LT(pictures.of(away).size(), away.size());

	const auto stand = [&](double metersSouth) {
		const Place place = here.toPlace(glm::dvec2(0.0, metersSouth));
		pictures.look(camera, glm::dvec2(0.0));
		pictures.standBy(std::span(&place, 1));
		update();
	};
	do {
		stand(550.0);
	} while (pictures.of(away).size() < away.size() && !isLate());
	ASSERT_EQ(pictures.of(away).size(), away.size());
	EXPECT_GT(land.keeper().loader().heldCount(), held);

	EXPECT_EQ(pictures.standByLooks(), 1);
	for (int updates = 0; updates < 20; ++updates) {
		stand(550.0 + 0.4 * updates);
	}
	EXPECT_EQ(pictures.standByLooks(), 1);
	stand(565.0);
	EXPECT_EQ(pictures.standByLooks(), 2);
	stand(5000.0);
	EXPECT_EQ(land.keeper().loader().heldCount(), held);
	do {
		stand(550.0);
	} while (pictures.of(away).size() < away.size() && !isLate());

	std::map<ChunkName, int> times;
	for (const ChunkName& name : away) {
		times[name] = timesOf(name);
	}
	pictures.look(there, glm::dvec2(0.0));
	update();
	EXPECT_EQ(pictures.of(pictures.inView(there)).size(), away.size());
	for (const ChunkName& name : away) {
		EXPECT_EQ(timesOf(name), times[name]);
	}
}

TEST_P(GroundPicturesTests, NeighboursPicturesChangeInOneUpdate) {
	camera = cornerCamera();
	pictures.look(camera, glm::dvec2(0.0));
	draw(1);
	const std::vector<ChunkName>			   shown = pictures.inView(camera);
	const std::vector<GroundPictures::Picture> before = pictures.of(shown);
	ASSERT_GE(shown.size(), 3U);
	const auto changes = land.keeper().subscribe(GroundScope::View);
	changes->take();

	isUneven = true;
	const Place		 middle = geometry::globe::placeToward(planet, camera.up());
	const Frame		 frame(planet, middle);
	const glm::dvec2 inward = frame.toMeters(land.chunks().frame(land.chunks().chunkAt(middle)).origin());
	land.addLake({.shore = frame.toPlace(inward / glm::length(inward) * 80.0), .shoreMeters = 6.0, .acrossMeters = 4.0});
	std::size_t remade = 0;
	std::size_t changed = 0;
	while (changed == 0 && !isLate()) {
		update();
		const std::vector<world::globe::GroundChange> news = changes->take();
		remade +=
			static_cast<std::size_t>(std::ranges::count(news, world::globe::GroundChangeKind::Remade, &world::globe::GroundChange::kind));
		const auto now = pictures.of(shown);
		for (std::size_t i = 0; i < shown.size(); ++i) {
			changed += now[i] == before[i] ? 0 : 1;
		}
		ASSERT_TRUE(changed == 0 || changed == shown.size()) << changed << " of " << shown.size();
	}
	EXPECT_EQ(changed, shown.size());
	EXPECT_EQ(remade, 1U);
	for (const ChunkName& name : shown) {
		EXPECT_EQ(timesOf(name), 2);
		EXPECT_GT(seen[name].shores, 0U);
	}
}

TEST_P(GroundPicturesTests, APictureThatFailsIsTriedAgainAndThenGivenUp) {
	camera = cornerCamera();
	const std::vector<ChunkName> shown = pictures.inView(camera);
	ASSERT_GE(shown.size(), 3U);
	const ChunkName bad = shown.front();

	// The first is missing until a later try.
	setBroken({bad});
	pictures.look(camera, glm::dvec2(0.0));
	while (pictures.failures().empty()) {
		ASSERT_FALSE(isLate());
		update();
	}
	EXPECT_EQ(pictures.failures().begin()->first, bad);
	EXPECT_TRUE(pictures.of({&bad, 1}).empty());
	setBroken({});
	for (int updates = 0; updates < 20; ++updates) {
		update();
	}
	EXPECT_EQ(timesOf(bad), 1);
	draw(1);
	EXPECT_EQ(timesOf(bad), 2);
	EXPECT_TRUE(pictures.failures().empty());

	// Made again, the old one stays, and the others don't wait.
	const std::vector<GroundPictures::Picture> before = pictures.of(shown);
	setBroken({bad});
	const Place middle = geometry::globe::placeToward(planet, camera.up());
	land.addLake({.shore = middle});
	int updatesToOthers = -1;
	for (int updates = 0; timesOf(bad) < 5; ++updates) {
		ASSERT_FALSE(isLate());
		update();
		if (updatesToOthers < 0 && pictures.of(shown)[1] != before[1]) {
			EXPECT_LT(timesOf(bad), 5);
			updatesToOthers = updates;
		}
	}
	EXPECT_GE(updatesToOthers, 0);
	for (int updates = 0; updates < 200; ++updates) {
		update();
	}
	EXPECT_EQ(timesOf(bad), 5);
	EXPECT_EQ(pictures.of(shown).front(), before.front());
	EXPECT_TRUE(pictures.failures().contains(bad));

	setBroken({});
	land.addLake({.shore = middle, .heading = 1.0});
	while (pictures.of(shown).front() == before.front()) {
		ASSERT_FALSE(isLate());
		update();
	}
	EXPECT_EQ(timesOf(bad), 6);
	EXPECT_TRUE(pictures.failures().empty());
}

// What `make` reads may go right after them. A picture is held until they have gone, or for as long as it takes to say that
// they wait for it, whether the view still wants it or has left.
TEST(GroundPictures, NoneIsStillBeingMadeOnceTheyHaveGone) {
	const geometry::globe::Planet planet = geometry::globe::Planet::ofRadiusMeters(6'371'000.0);
	const auto					  cameraAt = [&](double latitude) {
		   return GroundCamera(
			   {.above = glm::dvec3(geometry::globe::directionOf(placeAtLatitudeLongitude(planet, latitude, 33.0))),
				.radiusMeters = 6'371'000.0,
				.pixelsPerMeter = 10.0,
				.viewport = {1280.0, 720.0}}
		   );
	};
	for (const bool hasLeft : {false, true}) {
		std::promise<void>			   start;
		std::once_flag				   isStarted;
		std::promise<void>			   goes;
		const std::shared_future<void> gone = goes.get_future().share();
		std::atomic<int>			   outlived = 0;
		std::optional<MadeUpGround>	   land(std::in_place, planet, worldgen::Biome::TemperateGrassland, 2);
		std::optional<GroundPictures>  pictures(
			std::in_place, GroundPicturesArgs{
							   .keeper = land->keeper(),
							   .make = [&, gone](const ChunkGround& ground, std::span<const ChunkGround* const>) {
								   std::call_once(isStarted, [&] { start.set_value(); });
								   if (gone.wait_for(std::chrono::milliseconds(300)) == std::future_status::ready) {
									   ++outlived;
								   }
								   return ChunkPicture{.name = ground.name};
							   },
						   }
		);
		pictures->look(cameraAt(60.0), glm::dvec2(0.0));
		land->keeper().finish();
		pictures->update();
		start.get_future().wait();
		if (hasLeft) {
			pictures->look(cameraAt(59.0), glm::dvec2(0.0));
			pictures->update();
		}
		pictures.reset();
		goes.set_value();
		land.reset(); // and its workers with it
		EXPECT_EQ(outlived, 0) << (hasLeft ? "the view had left" : "the view wanted it");
	}
}
