#include "ChunkLoader.h"

#include <globe/Frame.h>

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <mutex>
#include <numbers>
#include <stdexcept>
#include <thread>
#include <vector>

using world::HoldKind;
using namespace world::globe;
using geometry::globe::Frame;
using geometry::globe::Place;
using geometry::globe::placeAtLatitudeLongitude;
using geometry::globe::placeToward;
using geometry::globe::Planet;

namespace {

	// Beside and on the poles, longitudes 0 and 180, the equator, and an ordinary spot.
	std::vector<Place> spots(const Planet& planet) {
		std::vector<Place> out;
		for (const auto& [latitude, longitude] :
			 {std::pair{90.0, 0.0}, {-90.0, 0.0}, {60.0, 0.0}, {60.0, 180.0}, {0.0, 180.0}, {47.0, 33.0}}) {
			out.push_back(placeAtLatitudeLongitude(planet, latitude, longitude));
		}
		for (const std::size_t pole : {0U, 1U}) {
			const Frame frame(planet, out[pole]);
			out.push_back(frame.toPlace(glm::dvec2(2.0, -3.0)));
			out.push_back(frame.toPlace(glm::dvec2(-400.0, 330.0)));
		}
		return out;
	}

	GroundAsk askAt(const Place& place, double take, double keep, HoldKind kind = HoldKind::Mover) {
		return {.kind = kind, .outline = {place}, .takeMeters = take, .keepMeters = keep};
	}

	std::vector<Place> viewAt(const Frame& frame, double east) {
		return {
			frame.toPlace(glm::dvec2(east - 480.0, -270.0)),
			frame.toPlace(glm::dvec2(east + 480.0, -270.0)),
			frame.toPlace(glm::dvec2(east + 480.0, 270.0)),
			frame.toPlace(glm::dvec2(east - 480.0, 270.0)),
		};
	}

	struct Loading {
		Planet								planet;
		std::shared_ptr<const GroundChunks> chunks = std::make_shared<GroundChunks>(planet);

		std::mutex			   guard;
		std::vector<ChunkName> order; // in which they were made
		std::atomic<bool>	   isBroken = false;

		explicit Loading(std::int64_t radiusMillimeters)
			: planet(radiusMillimeters) {}

		// Grounds with nothing in them.
		ChunkLoader makeLoader(std::size_t workers = 2) {
			return {
				chunks,
				[this](ChunkName name) {
					const std::lock_guard lock(guard);
					order.push_back(name);
					if (isBroken) {
						throw std::runtime_error("no ground");
					}
					const MeshWindow points = chunks->window(name);
					return ChunkGround{.name = name, .points = points, .amounts = {}, .biomes = {points, points, {world::Biome::Ocean}}};
				},
				workers
			};
		}
	};

	class ChunkLoaderTests : public ::testing::TestWithParam<std::int64_t>, public Loading {
	  protected:
		ChunkLoaderTests()
			: Loading(GetParam()) {}
	};

	// One worker, and nothing left to chance.
	class ChunkLineTests : public ::testing::Test, public Loading {
	  protected:
		ChunkLoader loader = makeLoader(1);

		ChunkLineTests()
			: Loading(637'100'000) {}

		// Until the worker is through with all it has been given.
		void waitForWorker() {
			loader.jobs().submit<int>(world::ChunkJobPriority::Hold, [] { return 0; }).wait();
		}

		Place middleOf(std::int32_t band, std::int32_t number) const { return chunks->frame({.band = band, .number = number}).origin(); }
	};

} // namespace

INSTANTIATE_TEST_SUITE_P(Planets, ChunkLoaderTests, ::testing::Values(637'100'000, 6'371'000'000), [](const auto& info) {
	return std::to_string(info.param / 1'000'000) + "km";
});

TEST_P(ChunkLoaderTests, FindsEveryChunkWithinAFewMeters) {
	ChunkBorders borders(*chunks);
	std::size_t	 alone = 0;
	std::size_t	 several = 0;
	for (const Place& spot : spots(planet)) {
		const Frame round(planet, spot);
		for (int step = 0; step < 300; ++step) {
			const Place	 place = round.toPlace(glm::dvec2((step * 379) % 1201 - 600.0, (step * 211) % 1201 - 600.0));
			const Frame	 frame(planet, place);
			const double reach = step % 90;
			const auto	 near = chunksNear(borders, std::span(&place, 1), reach);
			for (int way = 0; way < 48; ++way) {
				const double	turn = way * std::numbers::pi / 24.0;
				const ChunkName name = chunks->chunkAt(frame.toPlace(glm::dvec2(std::cos(turn), std::sin(turn)) * reach));
				ASSERT_TRUE(std::ranges::find(near, name, &ChunkNear::name) != near.end())
					<< name.band << ", " << name.number << " from " << place.x << " " << place.y << " " << place.z << " within " << reach;
			}
			++(near.size() == 1 ? alone : several);
		}
	}
	EXPECT_GT(alone, 500U);
	EXPECT_GT(several, 500U);
}

// Every spot of ground within reach is in a held chunk, and no chunk is held that has none.
TEST_P(ChunkLoaderTests, HoldsTheGroundRoundAPlaceAndNoMore) {
	constexpr double kTake = 700.0;
	for (const Place& spot : spots(planet)) {
		ChunkLoader			   loader = makeLoader();
		const Frame			   frame(planet, spot);
		std::vector<ChunkName> needed;
		loader.hold(askAt(spot, kTake, kTake));
		for (double out = 0.0; out <= kTake; out += 28.0) {
			for (int way = 0; way < 120; ++way) {
				const double	turn = way * std::numbers::pi / 60.0;
				const ChunkName name = chunks->chunkAt(frame.toPlace(glm::dvec2(std::cos(turn), std::sin(turn)) * out));
				if (std::ranges::find(needed, name) == needed.end()) {
					needed.push_back(name);
				}
			}
		}
		for (const ChunkName& name : needed) {
			EXPECT_TRUE(loader.isHeldBy(name, HoldKind::Mover)) << name.band << ", " << name.number;
		}
		// The samples miss a corner now and then.
		for (const ChunkNear& chunk : chunksNear(*chunks, std::span(&spot, 1), kTake)) {
			if (std::ranges::find(needed, chunk.name) == needed.end()) {
				double nearest = 1e18;
				for (const MeshPoint& point : chunks->border(chunk.name)) {
					nearest = std::min(nearest, groundDistanceMeters(planet, spot, chunks->mesh().place(point)));
				}
				EXPECT_LE(nearest, kTake + 2.0 * kChunksNearSlackMeters);
			}
		}
		EXPECT_EQ(loader.heldCount(), chunksNear(*chunks, std::span(&spot, 1), kTake).size());
	}
}

TEST_P(ChunkLoaderTests, PacingABorderMakesNothingAgain) {
	for (const Place& spot : spots(planet)) {
		ChunkLoader	 loader = makeLoader();
		const Frame	 frame(planet, spot);
		const auto	 hold = loader.hold(askAt(spot, 128.0, 256.0));
		std::int64_t made = 0;
		for (int pace = 0; pace < 12; ++pace) {
			for (double along = -60.0; along <= 60.0; along += 3.0) {
				loader.move(hold, askAt(frame.toPlace(glm::dvec2(pace % 2 == 0 ? along : -along, 1.0)), 128.0, 256.0));
				loader.update();
			}
			loader.finish();
			if (pace == 1) {
				made = loader.totalMade();
			}
		}
		EXPECT_EQ(loader.totalMade(), made);
		EXPECT_EQ(static_cast<std::size_t>(made), loader.madeCount());
	}
}

// What is a quarter of the way round or more doesn't fit in the flat ground that distances are measured in.
TEST_P(ChunkLoaderTests, AHoldThatJumpsLeavesNothingBehind) {
	const std::vector<Place> places = spots(planet);
	for (const Place& from : places) {
		const Frame		   frame(planet, from);
		std::vector<Place> across = places;
		for (const double turn : {1.0, 1.5, 1.5705, 1.5707, 1.6, 3.0}) {
			across.push_back(placeToward(planet, std::cos(turn) * frame.up() + std::sin(turn) * frame.east()));
		}
		for (const Place& to : across) {
			ChunkLoader jumping = makeLoader();
			ChunkLoader fresh = makeLoader();
			jumping.move(jumping.hold(askAt(from, 900.0, 4100.0)), askAt(to, 900.0, 4100.0));
			fresh.hold(askAt(to, 900.0, 4100.0));
			if (groundDistanceMeters(planet, from, to) > 6000.0) {
				EXPECT_EQ(jumping.heldCount(), fresh.heldCount());
			}
		}
	}
}

TEST_P(ChunkLoaderTests, WhatIsInViewIsMadeFirstFromTheMiddleOut) {
	for (const Place& spot : spots(planet)) {
		ChunkLoader loader = makeLoader(1);
		order.clear();
		const Frame				 frame(planet, spot);
		const std::vector<Place> view = {
			frame.toPlace(glm::dvec2(-1200.0, -700.0)),
			frame.toPlace(glm::dvec2(1200.0, -700.0)),
			frame.toPlace(glm::dvec2(1200.0, 700.0)),
			frame.toPlace(glm::dvec2(-1200.0, 700.0)),
		};
		loader.hold({.kind = HoldKind::View, .outline = view, .takeMeters = 600.0, .keepMeters = 600.0});
		std::vector<ChunkName> inView = loader.unmadeIn(view);
		ASSERT_GT(loader.heldCount(), inView.size());
		loader.finish();
		ASSERT_EQ(order.size(), loader.heldCount());
		order.resize(inView.size());
		// A job may have to wait for the one before it, but nothing overtakes.
		EXPECT_EQ(order, inView);
		EXPECT_TRUE(loader.unmadeIn(view).empty());
	}
}

// A view that pans has the ground made where it is going, and what it shows still comes first.
TEST_P(ChunkLoaderTests, APanningViewAsksAhead) {
	constexpr double kSpeed = 800.0;
	for (const Place& spot : spots(planet)) {
		const Frame frame(planet, spot);
		ChunkLoader loader = makeLoader(1);
		order.clear();
		GroundAsk ask{.kind = HoldKind::View, .outline = viewAt(frame, 0.0), .takeMeters = 100.0, .keepMeters = 900.0};
		ask.metersPerSecond = glm::dvec2(kSpeed, 0.0);
		const auto					 view = loader.hold(ask);
		const std::vector<ChunkName> shown = loader.unmadeIn(ask.outline);
		loader.finish();
		ASSERT_GT(order.size(), shown.size());
		EXPECT_TRUE(std::equal(shown.begin(), shown.end(), order.begin()));
		for (double seconds = 0.0; seconds < GroundAsk::kSecondsAhead; seconds += 0.25) {
			EXPECT_TRUE(loader.unmadeIn(viewAt(frame, kSpeed * seconds)).empty()) << seconds;
		}
		EXPECT_FALSE(loader.unmadeIn(viewAt(frame, -1600.0)).empty() && loader.unmadeIn(viewAt(frame, 5000.0)).empty());

		// Stopped, it gives up what is far off and makes nothing.
		const std::size_t held = loader.heldCount();
		ask.metersPerSecond = glm::dvec2(0.0);
		loader.move(view, ask);
		EXPECT_LT(loader.heldCount(), held);
		EXPECT_EQ(loader.unmadeCount(), 0U);
		EXPECT_TRUE(loader.unmadeIn(ask.outline).empty());
	}
}

TEST_F(ChunkLineTests, PanningBackAndForthMakesNothingAgain) {
	constexpr double kSpeed = 800.0;
	const Frame		 frame(planet, spots(planet).back());
	double			 east = 0.0;
	GroundAsk		 ask{.kind = HoldKind::View, .outline = viewAt(frame, east), .takeMeters = 750.0, .keepMeters = 1500.0};
	const auto		 view = loader.hold(ask);
	std::int64_t	 made = 0;
	for (int turn = 0; turn < 4; ++turn) {
		ask.metersPerSecond.x = turn % 2 == 0 ? kSpeed : -kSpeed;
		for (int frames = 0; frames < 6; ++frames) {
			east += ask.metersPerSecond.x / 6.0;
			ask.outline = viewAt(frame, east);
			loader.move(view, ask);
		}
		loader.finish();
		if (turn == 1) {
			made = loader.totalMade();
		}
	}
	EXPECT_EQ(loader.totalMade(), made);
}

// Counted, as time says little on a busy machine. The room between taking and keeping is 500 m, and an eighth of it a look.
TEST_P(ChunkLoaderTests, AFastPanLooksSeldomAndWorksOutEachBorderOnce) {
	constexpr double kSpeed = 800.0;
	constexpr double kFrameSeconds = 1.0 / 60.0;
	for (const Place& spot : spots(planet)) {
		const Frame frame(planet, spot);
		ChunkLoader loader = makeLoader(1);
		GroundAsk	ask{.kind = HoldKind::View, .outline = viewAt(frame, 0.0), .takeMeters = 900.0, .keepMeters = 1400.0};
		ask.metersPerSecond = glm::dvec2(kSpeed, 0.0);
		const auto	  view = loader.hold(ask);
		constexpr int kFrames = 240;
		const auto	  goTo = [&](int number) {
			   ask.outline = viewAt(frame, kSpeed * kFrameSeconds * number);
			   loader.move(view, ask);
		};
		for (int number = 1; number <= kFrames; ++number) {
			goTo(number);
			for (const ChunkNear& chunk : number % 30 == 0 ? chunksNear(*chunks, ask.outline, 900.0) : std::vector<ChunkNear>{}) {
				EXPECT_TRUE(loader.isHeldBy(chunk.name, HoldKind::View));
			}
		}
		EXPECT_LE(loader.looksSoFar(), 1 + static_cast<std::int64_t>(kSpeed * kFrameSeconds * kFrames / 62.5));
		// All it has passed near, by as far as it keeps, and the chunks round that.
		const std::array<Place, 2> way = {viewAt(frame, 0.0).front(), viewAt(frame, kSpeed * kFrameSeconds * kFrames).front()};
		const std::int64_t		   workedOut = loader.bordersWorkedOut();
		EXPECT_LE(workedOut, static_cast<std::int64_t>(chunksNear(*chunks, way, kSpeed * GroundAsk::kSecondsBehind + 2500.0).size()));
		ask.metersPerSecond = glm::dvec2(0.0);
		for (int number = kFrames; number > 0; --number) {
			goTo(number);
		}
		EXPECT_EQ(loader.bordersWorkedOut(), workedOut);
	}
}

TEST_P(ChunkLoaderTests, ThirtyMoversLookSeldomAndWorkOutEachBorderOnce) {
	constexpr int	 kMovers = 30;
	constexpr double kStepMeters = 0.05;
	constexpr int	 kTicks = 1000;
	for (const Place& spot : spots(planet)) {
		const Frame						 frame(planet, spot);
		ChunkLoader						 loader = makeLoader(1);
		std::vector<ChunkLoader::HoldId> movers;
		const auto						 at = [&](int mover, int tick) {
			  return askAt(frame.toPlace(glm::dvec2(kStepMeters * tick, 3.0 * mover)), 128.0, 256.0);
		};
		for (int mover = 0; mover < kMovers; ++mover) {
			movers.push_back(loader.hold(at(mover, 0)));
		}
		const std::int64_t workedOut = loader.bordersWorkedOut();
		EXPECT_LE(workedOut, 40);
		for (int tick = 1; tick <= kTicks; ++tick) {
			for (int mover = 0; mover < kMovers; ++mover) {
				loader.move(movers[static_cast<std::size_t>(mover)], at(mover, tick));
			}
		}
		EXPECT_LE(loader.looksSoFar(), kMovers * (1 + static_cast<int>(kStepMeters * kTicks / 16.0)));
		EXPECT_LE(loader.bordersWorkedOut(), workedOut + 10);
	}
}

// Off the middle of a frame distances come out too long, the most at the ends of a line across the sixteenth allowed.
TEST_F(ChunkLineTests, NothingIsMissedRoundAWideOutline) {
	constexpr double		   kReach = 900.0;
	const Frame				   frame(planet, placeAtLatitudeLongitude(planet, 47.0, 33.0));
	const std::array<Place, 2> line = {frame.toPlace(glm::dvec2(-120'000.0, 0.0)), frame.toPlace(glm::dvec2(120'000.0, 0.0))};
	std::vector<ChunkName>	   near;
	for (const ChunkNear& chunk : chunksNear(*chunks, line, kReach)) {
		near.push_back(chunk.name);
	}
	std::ranges::sort(near);
	for (const Place& end : line) {
		const Frame there(planet, end);
		for (int way = 0; way < 720; ++way) {
			const double turn = way * std::numbers::pi / 360.0;
			const Place	 spot = there.toPlace(glm::dvec2(std::cos(turn), std::sin(turn)) * (kReach - 0.1));
			EXPECT_TRUE(std::ranges::binary_search(near, chunks->chunkAt(spot))) << way;
		}
	}
}

// On to new ground, where only what was taken at the last look is held.
TEST_F(ChunkLineTests, AMoverHasItsGroundBetweenLooks) {
	const Frame frame(planet, middleOf(20, 5));
	const auto	at = [&](double east) {
		 return frame.toPlace(glm::dvec2(east, 0.7 * east));
	};
	const auto hold = loader.hold(askAt(at(0.0), 128.0, 256.0));
	for (double east = 1.0; east <= 3000.0; east += 1.0) {
		const Place place = at(east);
		loader.move(hold, askAt(place, 128.0, 256.0));
		for (const ChunkNear& chunk : loader.near(std::span(&place, 1), 128.0)) {
			ASSERT_TRUE(loader.isHeldBy(chunk.name, HoldKind::Mover)) << east;
		}
	}
}

// A line has no inside, and crosses most of its chunks far from their corners.
TEST_F(ChunkLineTests, NothingIsMissedAlongAThinOutline) {
	const Frame				   frame(planet, placeAtLatitudeLongitude(planet, 47.0, 33.0));
	const std::array<Place, 2> line = {frame.toPlace(glm::dvec2(-5000.0, -3000.0)), frame.toPlace(glm::dvec2(5000.0, 3000.0))};
	std::vector<ChunkName>	   near;
	for (const ChunkNear& chunk : chunksNear(*chunks, line, 0.0)) {
		near.push_back(chunk.name);
	}
	std::ranges::sort(near);
	for (int step = -1000; step <= 1000; ++step) {
		EXPECT_TRUE(std::ranges::binary_search(near, chunks->chunkAt(frame.toPlace(glm::dvec2(5.0, 3.0) * double(step))))) << step;
	}
}

TEST_F(ChunkLineTests, ABorderNotAskedForInALongTimeIsDropped) {
	constexpr std::int32_t kOthers = 7000;
	ChunkBorders		   borders(*chunks);
	ASSERT_GT(chunks->chunksIn(20), kOthers);
	std::size_t most = 0;
	for (std::int32_t number = 0; number <= kOthers; ++number) {
		borders.frame({.band = 20, .number = number});
		borders.frame({.band = 20, .number = 1}); // asked for all along
		most = std::max(most, borders.kept());
	}
	EXPECT_EQ(borders.workedOut(), kOthers + 1);
	borders.frame({.band = 20, .number = 0});
	EXPECT_EQ(borders.workedOut(), kOthers + 2);
	EXPECT_LT(most, 2100U);
}

// Some look round places near each other and some far off, so that borders are found, made twice at once, and dropped.
TEST_F(ChunkLineTests, BordersAreForManyThreadsAtOnce) {
	constexpr std::int32_t	 kThreads = 8;
	ChunkBorders			 borders(*chunks);
	std::atomic<int>		 wrong = 0;
	std::vector<std::thread> threads;
	for (std::int32_t thread = 0; thread < kThreads; ++thread) {
		threads.emplace_back([&, thread] {
			for (std::int32_t step = 0; step < 1500; ++step) {
				const bool		isShared = step % 3 == 0;
				const ChunkName name{.band = isShared ? 20 : 30 + thread / 2, .number = isShared ? step % 100 : step};
				const Place		middle = middleOf(name.band, name.number);
				const auto		near = chunksNear(borders, std::span(&middle, 1), 100.0);
				wrong += near.size() == 1 && near.front().name == name && borders.place(name, glm::dvec2(0.0)) == middle ? 0 : 1;
			}
		});
	}
	for (std::thread& thread : threads) {
		thread.join();
	}
	EXPECT_EQ(wrong, 0);
}

// However many nearer ones keep coming.
TEST_F(ChunkLineTests, OneThatWaitsIsMadeInTheEnd) {
	loader.hold(askAt(middleOf(20, 5), 300.0, 300.0));
	const std::size_t held = loader.heldCount();
	ASSERT_GT(held, 4U);
	std::array<ChunkLoader::HoldId, 3> newcomers{};
	for (std::int32_t updates = 0; updates < 300; ++updates) {
		for (std::size_t i = 0; i < newcomers.size(); ++i) {
			const auto ask = askAt(middleOf(static_cast<std::int32_t>(40 + 3 * i), 2 * updates), 1.0, 1.0);
			if (updates == 0) {
				newcomers[i] = loader.hold(ask);
			} else {
				loader.move(newcomers[i], ask);
			}
		}
		loader.update();
		waitForWorker();
	}
	const auto isOfTheFirst = [](ChunkName name) {
		return name.band < 30;
	};
	EXPECT_EQ(static_cast<std::size_t>(std::ranges::count_if(order, isOfTheFirst)), held);
}

TEST_F(ChunkLineTests, OneLetGoWhileItIsMadeIsntMadeTwice) {
	const auto ask = askAt(middleOf(20, 5), 1.0, 1.0);
	{
		const std::lock_guard lock(guard); // the worker stands at it
		const auto			  hold = loader.hold(ask);
		loader.update();
		while (loader.jobs().queuedCount() > 0) {
			std::this_thread::yield();
		}
		loader.release(hold);
		EXPECT_EQ(loader.heldCount(), 0U);
		loader.hold(ask);
		EXPECT_EQ(loader.heldCount(), 1U);
	}
	loader.finish();
	EXPECT_EQ(loader.heldCount(), 1U);
	EXPECT_EQ(loader.madeCount(), 1U);
	EXPECT_EQ(order.size(), 1U);
}

TEST_F(ChunkLineTests, OneThatFailedWaitsForItsNextTry) {
	isBroken = true;
	loader.hold(askAt(middleOf(20, 5), 1.0, 1.0));
	std::vector<int> tries; // the updates that began one
	for (int updates = 0; updates < 200; ++updates) {
		const std::size_t before = order.size();
		loader.update();
		waitForWorker();
		if (order.size() > before) {
			tries.push_back(updates);
		}
	}
	EXPECT_EQ(tries, (std::vector<int>{0, 31, 92}));
}

TEST_P(ChunkLoaderTests, WhatNobodyHoldsIsDropped) {
	const Place	 spot = spots(planet).front();
	ChunkLoader	 loader = makeLoader();
	const auto	 mover = loader.hold(askAt(spot, 100.0, 200.0));
	const auto	 camera = loader.hold(askAt(spot, 100.0, 200.0, HoldKind::View));
	const auto	 name = chunks->chunkAt(spot);
	const size_t held = loader.heldCount();
	EXPECT_EQ(held, 3U); // as many as a pole's band has
	loader.finish();
	EXPECT_EQ(loader.update().made.size(), held);
	loader.release(mover);
	EXPECT_FALSE(loader.isHeldBy(name, HoldKind::Mover));
	EXPECT_NE(loader.ground(name), nullptr);
	loader.release(camera);
	EXPECT_EQ(loader.ground(name), nullptr);
	EXPECT_EQ(loader.heldCount(), 0U);
	EXPECT_EQ(loader.update().dropped.size(), held);
	loader.release(loader.hold(askAt(spot, 100.0, 200.0)));
	loader.finish();
	const ChunkLoader::News news = loader.update();
	EXPECT_TRUE(news.made.empty() && news.dropped.empty());
	EXPECT_EQ(loader.madeCount(), 0U);
}

TEST_P(ChunkLoaderTests, AChunkThatCantBeMadeIsToldOf) {
	const Place spot = spots(planet).back();
	const auto	name = chunks->chunkAt(spot);
	ChunkLoader loader = makeLoader();
	isBroken = true;
	auto hold = loader.hold(askAt(spot, 1.0, 1.0));
	loader.finish();
	EXPECT_EQ(order.size(), static_cast<std::size_t>(ChunkLoader::kAttempts) * loader.heldCount());
	EXPECT_EQ(loader.failures().at(name), "no ground");
	EXPECT_EQ(loader.update().failed.size(), loader.heldCount());
	EXPECT_EQ(loader.unmadeIn(std::span(&spot, 1)).front(), name);

	isBroken = false;
	loader.release(hold);
	EXPECT_TRUE(loader.failures().empty());
	hold = loader.hold(askAt(spot, 1.0, 1.0));
	loader.finish();
	EXPECT_NE(loader.ground(name), nullptr);
}
