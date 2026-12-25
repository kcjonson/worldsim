#include "GroundKeeper.h"
#include "GroundSamples.test.h"
#include "MadeUpGround.h"
#include "ShorePoints.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <initializer_list>
#include <limits>
#include <mutex>
#include <set>
#include <stdexcept>
#include <thread>
#include <vector>

using world::HoldKind;
using namespace world::globe;
using geometry::globe::Frame;
using geometry::globe::Place;
using geometry::globe::placeAtLatitudeLongitude;
using geometry::globe::Planet;
using world::globe::test_support::MadeUpGround;

namespace {

	using enum GroundChangeKind;

	// The equator, 60 degrees, 51 km from a pole, and a pole.
	class GroundKeeperTests : public ::testing::TestWithParam<double> {
	  protected:
		Planet planet{geometry::globe::testing::kEarthRadiusMillimeters};

		Place place() const {
			const double degrees = GetParam() == 51.0 ? 90.0 - 51.0 / 6371.0 * 57.29577951308232 : GetParam();
			return placeAtLatitudeLongitude(planet, degrees, 33.0);
		}

		// Where three chunks or more meet, by the place.
		Place corner(const GroundChunks& chunks) const {
			const ChunkName				 name = chunks.chunkAt(place());
			const std::vector<MeshPoint> border = chunks.border(name);
			for (const MeshPoint& point : border) {
				const Place at = chunks.mesh().place(point);
				if (chunksNear(chunks, std::span(&at, 1), 0.0).size() >= 3) {
					return at;
				}
			}
			ADD_FAILURE() << "no corner";
			return place();
		}
	};

	// Grounds with nothing in them, on one worker.
	class BareKeeperTests : public GroundKeeperTests {
	  protected:
		std::shared_ptr<const GroundChunks> chunks = std::make_shared<const GroundChunks>(planet);
		std::mutex							guard; // held, no ground is made
		std::atomic<std::size_t>			tries = 0;
		bool								isBroken = false;
		GroundKeeper						keeper{
								   {.chunks = chunks,
									.make =
										[this](ChunkName name) {
						++tries;
						const std::lock_guard lock(guard);
						if (isBroken) {
							throw std::runtime_error("no ground");
						}
						const MeshWindow points = chunks->window(name);
						return ChunkGround{.name = name, .points = points, .amounts = {}, .biomes = {points, points, {world::Biome::Ocean}}};
					},
									.field = world::defaultSurfaceFieldParams(1),
									.workers = 1}
		   };

		GroundAsk ask(HoldKind kind) const { return {.kind = kind, .outline = {place()}, .takeMeters = 10.0, .keepMeters = 20.0}; }
	};

	std::vector<ChunkName> namesOf(const std::vector<GroundChange>& changes, GroundChangeKind kind) {
		std::vector<ChunkName> out;
		for (const GroundChange& change : changes) {
			if (change.kind == kind) {
				out.push_back(change.name);
			}
		}
		return out;
	}

	std::string placeName(const ::testing::TestParamInfo<double>& info) {
		return info.param == 0.0 ? "Equator" : info.param == 60.0 ? "SixtyDegrees" : info.param == 51.0 ? "NearAPole" : "Pole";
	}

} // namespace

INSTANTIATE_TEST_SUITE_P(Places, GroundKeeperTests, ::testing::Values(0.0, 60.0, 51.0, 90.0), placeName);
INSTANTIATE_TEST_SUITE_P(Places, BareKeeperTests, ::testing::Values(0.0, 60.0, 51.0, 90.0), placeName);

TEST_P(BareKeeperTests, TheSimulationDoesNotSeeWhatOnlyTheCameraHolds) {
	const ChunkName name = chunks->chunkAt(place());
	const auto		simulated = keeper.subscribe(GroundScope::Simulation);
	const auto		viewed = keeper.subscribe(GroundScope::View);
	const auto		all = keeper.subscribe(GroundScope::All);

	const auto camera = keeper.hold(ask(HoldKind::View));
	keeper.finish();
	const std::vector<GroundChange> ready = all->take();
	EXPECT_EQ(namesOf(ready, Ready), keeper.loader().madeCount() == 0 ? std::vector<ChunkName>{} : namesOf(viewed->take(), Ready));
	ASSERT_FALSE(ready.empty());
	EXPECT_TRUE(std::ranges::is_sorted(namesOf(ready, Ready)));
	EXPECT_TRUE(simulated->take().empty());
	EXPECT_NE(keeper.ground(name, GroundScope::View), nullptr);
	EXPECT_EQ(keeper.ground(name, GroundScope::Simulation), nullptr);
	EXPECT_EQ(keeper.groundAt(place(), GroundScope::Simulation), nullptr);
	EXPECT_TRUE(keeper.markPlaced(name, keeper.version(name)));
	EXPECT_TRUE(keeper.isPlaced(name, GroundScope::View));
	EXPECT_FALSE(keeper.isPlaced(name, GroundScope::Simulation));
	EXPECT_EQ(viewed->take(), (std::vector<GroundChange>{{name, Placed}}));
	EXPECT_TRUE(simulated->take().empty());

	// A mover comes: it is there with its things, at the next update.
	const auto mover = keeper.hold(ask(HoldKind::Mover));
	EXPECT_EQ(keeper.ground(name, GroundScope::Simulation), nullptr);
	keeper.update();
	const std::vector<GroundChange> come = simulated->take();
	EXPECT_EQ(namesOf(come, Ready), namesOf(ready, Ready));
	EXPECT_EQ(namesOf(come, Placed), std::vector<ChunkName>{name});
	EXPECT_NE(keeper.ground(name, GroundScope::Simulation), nullptr);

	// The camera goes and it is all the same to the simulation.
	keeper.release(camera);
	keeper.update();
	EXPECT_TRUE(simulated->take().empty());
	EXPECT_EQ(namesOf(viewed->take(), Dropped), namesOf(ready, Ready));

	// What it stands for can change too.
	keeper.move(mover, ask(HoldKind::View));
	keeper.update();
	EXPECT_EQ(keeper.ground(name, GroundScope::Simulation), nullptr);
	EXPECT_EQ(namesOf(simulated->take(), Dropped), namesOf(ready, Ready));
	EXPECT_EQ(namesOf(viewed->take(), Ready), namesOf(ready, Ready));
	keeper.move(mover, ask(HoldKind::Mover));
	keeper.update();
	EXPECT_EQ(namesOf(simulated->take(), Ready), namesOf(ready, Ready));

	keeper.release(mover);
	EXPECT_NE(keeper.ground(name, GroundScope::Simulation), nullptr); // until the update
	keeper.update();
	EXPECT_EQ(keeper.ground(name, GroundScope::All), nullptr);
	EXPECT_EQ(keeper.version(name), 0U);
	EXPECT_EQ(namesOf(simulated->take(), Dropped), namesOf(ready, Ready));
}

TEST_P(BareKeeperTests, AReaderBeginsWithWhatThereIs) {
	const ChunkName name = chunks->chunkAt(place());
	const auto		first = keeper.subscribe(GroundScope::Simulation);
	keeper.hold(ask(HoldKind::Building));
	keeper.finish();
	keeper.markPlaced(name, keeper.version(name));
	EXPECT_EQ(keeper.subscribe(GroundScope::Simulation)->take(), first->take());
	EXPECT_TRUE(keeper.subscribe(GroundScope::View)->take().empty());
}

TEST_P(BareKeeperTests, OtherGroundIsAnotherVersionAndNotPlaced) {
	const ChunkName name = chunks->chunkAt(place());
	const auto		reader = keeper.subscribe(GroundScope::Simulation);
	auto			hold = keeper.hold(ask(HoldKind::Mover));
	keeper.finish();
	const std::uint64_t first = keeper.version(name);
	EXPECT_TRUE(keeper.markPlaced(name, first));
	reader->take();

	const Place at = place();
	keeper.remake(std::span(&at, 1));
	EXPECT_TRUE(keeper.isPlaced(name, GroundScope::Simulation));
	keeper.finish();
	const std::uint64_t second = keeper.version(name);
	EXPECT_GT(second, first);
	EXPECT_FALSE(keeper.isPlaced(name, GroundScope::Simulation));
	const std::vector<GroundChange> changes = reader->take();
	EXPECT_TRUE(std::ranges::binary_search(namesOf(changes, Remade), name));
	EXPECT_EQ(namesOf(changes, Remade).size(), changes.size());
	EXPECT_FALSE(keeper.markPlaced(name, first)); // things placed by the old ground come too late
	EXPECT_FALSE(keeper.isPlaced(name, GroundScope::Simulation));
	EXPECT_TRUE(keeper.markPlaced(name, second));
	reader->take();

	// Dropped and made again within one update it is other ground as well.
	keeper.release(hold);
	hold = keeper.hold(ask(HoldKind::Mover));
	keeper.finish();
	EXPECT_GT(keeper.version(name), second);
	EXPECT_FALSE(keeper.isPlaced(name, GroundScope::Simulation));
	EXPECT_FALSE(namesOf(reader->take(), Remade).empty());
}

TEST_P(BareKeeperTests, WhatIsHalfMadeWhenItChangesIsMadeAgain) {
	const ChunkName name = chunks->chunkAt(place());
	const Place		at = place();
	{
		const std::lock_guard lock(guard); // the worker stands at the first of them
		keeper.hold(ask(HoldKind::Mover));
		keeper.update();
		while (tries == 0) {
			std::this_thread::yield();
		}
		keeper.remake(std::span(&at, 1));
	}
	keeper.finish();
	EXPECT_NE(keeper.ground(name, GroundScope::Simulation), nullptr);
	EXPECT_EQ(tries, keeper.loader().heldCount() + 1);
	EXPECT_EQ(keeper.loader().unmadeCount(), 0U);
}

TEST_P(BareKeeperTests, GroundThatCannotBeMadeAgainStaysAsItWas) {
	const ChunkName name = chunks->chunkAt(place());
	const Place		at = place();
	keeper.hold(ask(HoldKind::Mover));
	keeper.finish();
	const std::uint64_t first = keeper.version(name);
	isBroken = true;
	keeper.remake(std::span(&at, 1));
	keeper.finish();
	EXPECT_EQ(keeper.version(name), first);
	EXPECT_TRUE(keeper.failures().contains(name));
	isBroken = false;
	keeper.remake(std::span(&at, 1));
	keeper.finish();
	EXPECT_GT(keeper.version(name), first);
	EXPECT_TRUE(keeper.failures().empty());
}

// A creek comes over a corner of three chunks. None changes before all have, and then they are what a new game would make.
TEST_P(GroundKeeperTests, GroundThatChangesDoesSoInOneUpdate) {
	MadeUpGround  land(planet);
	GroundKeeper& keeper = land.keeper();
	const Place	  middle = corner(land.chunks());
	land.stand(middle, 30.0);
	const auto reader = keeper.subscribe(GroundScope::Simulation);

	std::vector<ChunkName>	   names = namesOf(reader->take(), Ready);
	std::vector<std::uint64_t> before;
	for (const ChunkName& name : names) {
		before.push_back(keeper.version(name));
		EXPECT_TRUE(keeper.ground(name, GroundScope::Simulation)->water.shores.empty());
	}
	ASSERT_GE(names.size(), 3U);

	land.addCreek({.planet = planet, .middle = middle, .lengthMeters = 120.0, .widthMeters = 3.0});
	for (std::size_t changed = 0; changed == 0;) {
		keeper.update();
		for (std::size_t i = 0; i < names.size(); ++i) {
			changed += keeper.version(names[i]) != before[i] ? 1 : 0;
		}
		EXPECT_TRUE(changed == 0 || changed == names.size()) << changed << " of " << names.size();
		std::this_thread::yield();
	}
	EXPECT_EQ(namesOf(reader->take(), Remade), names);
	for (const ChunkName& name : names) {
		const auto		  ground = keeper.ground(name, GroundScope::Simulation);
		const ChunkGround fresh = land.make(name);
		EXPECT_FALSE(ground->water.shores.empty());
		EXPECT_EQ(ground->water.shores, fresh.water.shores);
		EXPECT_EQ(ground->water.coveredBorder, fresh.water.coveredBorder);
		EXPECT_EQ(ground->amounts, fresh.amounts);
	}
}

// A pond beside a corner, in one chunk alone. The others' ground knows of it.
TEST_P(GroundKeeperTests, AllThatAChangeReachesIsMadeAgain) {
	MadeUpGround	 land(planet);
	const Place		 middle = corner(land.chunks());
	const Frame		 frame(planet, middle);
	const glm::dvec2 inward = frame.toMeters(land.chunks().frame(land.chunks().chunkAt(middle)).origin());
	const Place		 shore = frame.toPlace(inward / glm::length(inward) * 12.0);
	land.stand(middle, 30.0);
	const auto					 reader = land.keeper().subscribe(GroundScope::Simulation);
	const std::vector<ChunkName> names = namesOf(reader->take(), Ready);
	land.addLake({.shore = shore, .shoreMeters = 6.0, .acrossMeters = 4.0});
	land.keeper().finish();
	std::size_t dry = 0;
	for (const ChunkName& name : names) {
		const auto		  ground = land.keeper().ground(name, GroundScope::Simulation);
		const ChunkGround fresh = land.make(name);
		EXPECT_EQ(ground->water.shoresBeyond, fresh.water.shoresBeyond);
		EXPECT_EQ(ground->amounts, fresh.amounts);
		dry += fresh.water.shores.empty() ? 1 : 0;
	}
	EXPECT_EQ(dry + 1, names.size());
}

// From places all round a corner where a creek crosses, against every shore of every chunk there.
TEST_P(GroundKeeperTests, ShoresAndWaterAreFoundInEveryChunkInReach) {
	MadeUpGround land(planet);
	const Place	 middle = corner(land.chunks());
	land.addCreek({.planet = planet, .middle = middle, .lengthMeters = 200.0, .widthMeters = 3.0});
	GroundKeeper& keeper = land.keeper();
	land.stand(middle, 120.0);
	const auto					 reader = keeper.subscribe(GroundScope::Simulation);
	const std::vector<ChunkName> names = namesOf(reader->take(), Ready);

	constexpr double kReach = 25.0;
	const Frame		 frame(planet, middle);
	std::size_t		 past = 0; // spots that the place's own chunk doesn't have
	std::size_t		 nearerPast = 0;
	for (int step = 0; step < 60; ++step) {
		const Place at = frame.toPlace(glm::dvec2((step * 37) % 81 - 40.0, (step * 53) % 81 - 40.0));

		std::vector<Place> expected;
		double			   nearest = std::numeric_limits<double>::infinity();
		const Frame		   here(planet, at);
		for (const ChunkName& name : names) {
			const auto ground = keeper.ground(name, GroundScope::Simulation);
			const auto spots = ground->answers.shorePointsNear(at, 2.0 * kReach);
			std::ranges::copy_if(spots, std::back_inserter(expected), [&](const Place& spot) {
				return glm::length(here.toMeters(spot)) <= kReach;
			});
			for (const geometry::globe::ShoreLink& shore : ground->water.shores) {
				const glm::dvec2 from = here.toMeters(shore.from);
				const glm::dvec2 along = here.toMeters(shore.to) - from;
				const double	 share = std::clamp(-glm::dot(from, along) / glm::dot(along, along), 0.0, 1.0);
				nearest = std::min(nearest, glm::length(from + along * share));
			}
		}
		std::vector<Place> found = keeper.shorePointsNear(at, kReach, GroundScope::Simulation);
		std::ranges::sort(found);
		std::ranges::sort(expected);
		EXPECT_EQ(found, expected);

		const auto	 own = keeper.groundAt(at, GroundScope::Simulation);
		const double meters = keeper.metersToWater(at, kReach, GroundScope::Simulation);
		if (own->answers.isInsideWater(at)) {
			EXPECT_EQ(meters, 0.0);
		} else if (nearest > kReach + 0.1) {
			EXPECT_EQ(meters, std::numeric_limits<double>::infinity());
		} else {
			// The shores past a border are thinned on their own.
			EXPECT_NEAR(meters, nearest, 0.1);
		}
		past += found.size() > own->answers.shorePointsNear(at, kReach).size() ? 1 : 0;
		nearerPast += own->answers.metersToWater(at, kReach) > meters ? 1 : 0;
		EXPECT_TRUE(keeper.shorePointsNear(at, kReach, GroundScope::View).empty());
	}
	EXPECT_GT(past, 10U);
	EXPECT_GT(nearerPast, 0U);
}

TEST_P(GroundKeeperTests, MadeUpWaterIsWhereItIsPut) {
	MadeUpGround land(planet);
	const Frame	 frame(planet, place());
	land.addLake({.shore = place(), .heading = 0.3});
	land.addFord(
		{.planet = planet, .middle = frame.toPlace(glm::dvec2(0.0, 45.0)), .lengthMeters = 48.0, .widthMeters = 1.0, .heading = 0.0}
	);
	land.stand(place(), 60.0);
	const auto wetAt = [&](const glm::dvec2& meters) {
		const Place at = frame.toPlace(meters);
		return land.keeper().groundAt(at, GroundScope::Simulation)->answers.isInsideWater(at);
	};
	const glm::dvec2 ahead(std::cos(0.3), std::sin(0.3));
	const glm::dvec2 left(ahead.y, -ahead.x);
	for (const double along : {-25.0, 0.0, 25.0}) {
		EXPECT_TRUE(wetAt(ahead * along + left * 1.0)) << along;
		EXPECT_TRUE(wetAt(ahead * along + left * 28.0)) << along;
		EXPECT_FALSE(wetAt(ahead * along - left * 1.0)) << along;
		EXPECT_FALSE(wetAt(ahead * along + left * 32.0)) << along;
	}
	const auto isWaded = [&](ChunkName name) {
		const auto ground = land.keeper().ground(name, GroundScope::All);
		return ground != nullptr && !ground->wadedWater.shores.empty();
	};
	EXPECT_TRUE(isWaded(land.chunks().chunkAt(frame.toPlace(glm::dvec2(0.0, 45.0)))) || isWaded(land.chunks().chunkAt(place())));
}
