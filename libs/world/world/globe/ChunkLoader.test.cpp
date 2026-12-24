#include "ChunkLoader.h"

#include <globe/Frame.h>

#include <gtest/gtest.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <mutex>
#include <numbers>
#include <stdexcept>
#include <vector>

using world::HoldKind;
using namespace world::globe;
using geometry::globe::Frame;
using geometry::globe::Place;
using geometry::globe::placeAtLatitudeLongitude;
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

	class ChunkLoaderTests : public ::testing::TestWithParam<std::int64_t> {
	  protected:
		Planet								planet{GetParam()};
		std::shared_ptr<const GroundChunks> chunks = std::make_shared<GroundChunks>(planet);

		std::mutex			   guard;
		std::vector<ChunkName> order; // in which they were made
		std::atomic<bool>	   isBroken = false;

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
					return ChunkGround{.name = name, .points = chunks->window(name)};
				},
				workers
			};
		}
	};

} // namespace

INSTANTIATE_TEST_SUITE_P(Planets, ChunkLoaderTests, ::testing::Values(637'100'000, 6'371'000'000), [](const auto& info) {
	return std::to_string(info.param / 1'000'000) + "km";
});

// Every spot of ground within reach is in a held chunk, and no chunk is held that has none.
TEST_P(ChunkLoaderTests, HoldsTheGroundRoundAPlaceAndNoMore) {
	constexpr double kTake = 700.0;
	for (const Place& spot : spots(planet)) {
		ChunkLoader			   loader = makeLoader();
		const Frame			   frame(planet, spot);
		std::vector<ChunkName> needed;
		loader.hold(askAt(spot, kTake, kTake));
		for (double out = 0.0; out <= kTake; out += 14.0) {
			for (int way = 0; way < 180; ++way) {
				const double	turn = way * std::numbers::pi / 90.0;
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
	const auto		 viewAt = [&](const Frame& frame, double east) {
		  return std::vector<Place>{
			  frame.toPlace(glm::dvec2(east - 480.0, -270.0)),
			  frame.toPlace(glm::dvec2(east + 480.0, -270.0)),
			  frame.toPlace(glm::dvec2(east + 480.0, 270.0)),
			  frame.toPlace(glm::dvec2(east - 480.0, 270.0)),
		  };
	};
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
