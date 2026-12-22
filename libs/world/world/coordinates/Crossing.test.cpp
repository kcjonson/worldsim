// Points, frames, and searches across the join lines (docs/technical/world-coordinates.md sections 2.3 to 2.5, 3, and 4).

#include "world/coordinates/Frame.h"
#include "world/coordinates/WorldGrid.h"
#include "world/coordinates/WorldPoint.h"
#include "world/coordinates/WorldPointTestSupport.h"
#include "world/planet/PlanetLocator.h"

#include <worldgen/data/PhysicalConstants.h>

#include <gtest/gtest.h>

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstdint>
#include <numbers>
#include <random>
#include <set>
#include <tuple>
#include <vector>

using namespace world;

namespace {

	constexpr std::int64_t kNanometersPerMeter = 1'000'000'000;
	constexpr std::int64_t kNanometersPerChunk = kChunkSize * kNanometersPerMeter;

	struct Nanometers {
		std::int64_t x = 0;
		std::int64_t y = 0;

		bool operator==(const Nanometers&) const = default;
	};

	void PrintTo(const Nanometers& place, std::ostream* out) {
		*out << "(" << place.x << ", " << place.y << ")";
	}

	Nanometers nanometersOf(WorldPoint point) {
		const glm::dvec2 inChunk = point.metersInChunk();
		return {
			.x = point.chunk().column() * kNanometersPerChunk + std::llround(inChunk.x * 1e9),
			.y = point.chunk().row() * kNanometersPerChunk + std::llround(inChunk.y * 1e9),
		};
	}

	WorldPoint onCap(Sheet cap, Nanometers place) {
		const std::int64_t column = place.x / kNanometersPerChunk - (place.x < 0 ? 1 : 0);
		const std::int64_t row = place.y / kNanometersPerChunk - (place.y < 0 ? 1 : 0);
		return {
			ChunkCoordinate(cap, static_cast<std::int32_t>(column), static_cast<std::int32_t>(row)),
			glm::dvec2(
				static_cast<double>(place.x - column * kNanometersPerChunk), static_cast<double>(place.y - row * kNanometersPerChunk)
			) * 1e-9
		};
	}

	// The main sheet's own numbers for the place that far past the line to `cap`, short of it when negative.
	WorldPoint pastTheLine(Sheet cap, std::int64_t x, std::int64_t pastLine) {
		const bool			  north = cap == Sheet::North;
		const std::int32_t	  rows = WorldGrid::active().rowsEachWay();
		const ChunkCoordinate chunk(Sheet::Main, static_cast<std::int32_t>(x / kNanometersPerChunk), north ? -rows : rows - 1);
		const double		  south = static_cast<double>(north ? -pastLine : kNanometersPerChunk + pastLine);
		return Frame::atHome(WorldPoint(chunk, glm::dvec2(0.0)))
			.point(glm::dvec2(static_cast<double>(x % kNanometersPerChunk), south) * 1e-9);
	}

	std::int64_t longitudeX(double degrees) {
		const std::int64_t width = WorldGrid::active().widthNanometers();
		const std::int64_t x = std::llround(static_cast<double>(width) * degrees / 360.0);
		return x < 0 ? x + width : x;
	}

	double capRadiusMeters() {
		return static_cast<double>(WorldGrid::active().widthNanometers()) * 1e-9 / (2.0 * std::numbers::pi);
	}

	constexpr double kSmallestRadius = 0.1 * worldgen::kEarthRadiusMeters;
	constexpr double kLargestRadius = 10.0 * worldgen::kEarthRadiusMeters;

	// Section 3's figures for crossing and coming back.
	std::int64_t roundTripNanometers(double planetRadius) {
		return planetRadius > worldgen::kEarthRadiusMeters ? 80 : 10;
	}

	// A place on the main sheet, x and how far past the line, and the nearest nanometre to the same place on the north cap,
	// worked out to 80 digits; the south cap's is its mirror in y. Then how far off that `across`
	// answers, on each cap. These are samples, not bounds. A double's step grows
	// with the size of the number, so the error grows with the planet: over tens of thousands of random places the worst
	// either way is about 1 nm at the smallest, 2.4 nm at Earth, and 20 nm at the largest.
	struct Known {
		std::int64_t x;
		std::int64_t pastLine;
		Nanometers	 north;
		Nanometers	 northOff;
		Nanometers	 southOff;
	};

	struct KnownPlanet {
		double			   radius;
		std::vector<Known> places;
	};

	const std::vector<KnownPlanet>& knownPlanets() {
		static const std::vector<KnownPlanet> planets{
			{.radius = kSmallestRadius,
			 .places =
				 {
					 {0, 0, {0, 458'936'647'420'700}, {0, 0}, {0, 0}},
					 {1, 1'000'000'000'000, {1, 457'937'736'104'818}, {0, 0}, {0, 0}},
					 {2'883'583'999'999'999, -1'000'000'000'000, {-1, 459'937'737'687'426}, {0, 0}, {0, 0}},
					 {296'368'355'555'555, 1, {276'194'969'092'811, 366'523'103'492'225}, {0, 0}, {0, 0}},
					 {296'368'355'555'555, 2'000'000'000'000, {274'993'957'890'575, 364'929'307'795'589}, {0, 0}, {0, 0}},
					 {720'896'000'000'000, 0, {458'936'647'420'700, 0}, {0, 0}, {0, 0}},
					 {720'896'123'456'789, -1'999'999'999'993, {460'941'011'657'975, -123'995'975}, {0, 0}, {0, 0}},
					 {1'441'792'000'000'000, 1'000'000'000'000, {0, -457'937'736'104'818}, {0, 0}, {0, 0}},
					 {1'738'160'355'555'555, 300'000'000'000'000, {-143'656'068'740'354, -190'638'042'116'233}, {0, 0}, {0, 0}},
				 }},
			{.radius = worldgen::kEarthRadiusMeters,
			 .places =
				 {
					 {0, 0, {0, 4'505'923'447'403'236}, {0, 0}, {0, 0}},
					 {1, 1'000'000'000'000, {1, 4'504'923'558'360'073}, {0, 0}, {0, 0}},
					 {28'311'551'999'999'999, -1'000'000'000'000, {-1, 4'506'923'558'376'490}, {0, 1}, {0, 1}},
					 {2'909'798'400'000'000, 1, {2'711'732'423'820'335, 3'598'590'470'650'938}, {0, 1}, {0, 1}},
					 {2'909'798'400'000'000, 2'000'000'000'000, {2'710'529'060'856'240, 3'596'993'554'060'906}, {-1, 1}, {-1, 0}},
					 {7'077'888'000'000'000, 0, {4'505'923'447'403'236, 0}, {0, 0}, {0, 0}},
					 {7'077'888'123'456'789, -1'999'999'999'993, {4'507'923'891'329'086, -123'511'599}, {1, 0}, {1, 0}},
					 {14'155'776'000'000'000, 1'000'000'000'000, {0, -4'504'923'558'360'073}, {0, 0}, {0, 0}},
					 {17'065'574'400'000'000, 300'000'000'000'000, {-2'537'066'961'341'255, -3'366'801'573'152'141}, {1, -1}, {1, -1}},
				 }},
			{.radius = kLargestRadius,
			 .places = {
				 {0, 0, {0, 45'059'234'474'032'356}, {0, 4}, {0, 4}},
				 {1, 1'000'000'000'000, {1, 45'058'234'485'128'778}, {0, 6}, {0, 6}},
				 {283'115'519'999'999'999, -1'000'000'000'000, {-1, 45'060'234'485'128'942}, {0, 2}, {0, 2}},
				 {29'097'984'000'000'000, 1, {27'117'324'238'203'354, 35'985'904'706'509'391}, {-2, 9}, {-2, 9}},
				 {29'097'984'000'000'000, 2'000'000'000'000, {27'116'120'634'868'827, 35'984'307'470'937'023}, {-3, 5}, {-3, 5}},
				 {70'778'880'000'000'000, 0, {45'059'234'474'032'356, 0}, {4, 0}, {4, 0}},
				 {70'778'880'123'456'789, -1'999'999'999'993, {45'061'234'518'419'023, -123'462'269}, {1, 0}, {1, 0}},
				 {141'557'760'000'000'000, 1'000'000'000'000, {0, -45'058'234'485'128'778}, {0, -6}, {0, -6}},
				 {170'655'744'000'000'000, 300'000'000'000'000, {-26'937'379'423'504'510, -35'747'109'871'985'847}, {2, -5}, {2, -5}},
			 }},
		};
		return planets;
	}

	class EarthCapsTest : public ::testing::Test {
	  protected:
		WorldGrid::Scope grid{test::earthSheet()};
	};

} // namespace

// Pinned to the bit: the answer is the same on every machine, and here is how near it is to the true place.
TEST(CrossingTest, AcrossIsTheTruePlaceToADoublesAccuracyAndComesBack) {
	for (const KnownPlanet& planet : knownPlanets()) {
		const WorldGrid::Scope scope{WorldGrid::planet(planet.radius).value()};
		const WorldGrid&	   grid = WorldGrid::active();
		for (const Known& known : planet.places) {
			for (const Sheet cap : {Sheet::North, Sheet::South}) {
				SCOPED_TRACE(
					::testing::Message() << "radius " << planet.radius << " x " << known.x << " past " << known.pastLine
										 << (cap == Sheet::North ? " north" : " south")
				);
				const std::int64_t mirror = cap == Sheet::North ? 1 : -1;
				const WorldPoint   place = pastTheLine(cap, known.x, known.pastLine);
				const Crossing	   there = grid.across(place);
				ASSERT_EQ(there.point.sheet(), cap);
				const Nanometers answer = nanometersOf(there.point);
				EXPECT_EQ(
					(Nanometers{answer.x - known.north.x, mirror * answer.y - known.north.y}),
					cap == Sheet::North ? known.northOff : known.southOff
				);

				const Crossing back = grid.across(there.point);
				ASSERT_EQ(back.point.sheet(), Sheet::Main);
				const glm::dvec2 slip = offsetExact(place, back.point) * 1e9;
				EXPECT_LE(std::max(std::abs(slip.x), std::abs(slip.y)), static_cast<double>(roundTripNanometers(planet.radius)));

				// From the main sheet a direction turns by less the longitude going north and by the longitude going south.
				const double longitude =
					2.0 * std::numbers::pi * static_cast<double>(known.x) / static_cast<double>(grid.widthNanometers());
				EXPECT_NEAR(there.turn.cosine, std::cos(longitude), 1e-15);
				EXPECT_NEAR(there.turn.sine, -static_cast<double>(mirror) * std::sin(longitude), 1e-15);
				EXPECT_NEAR(
					std::remainder(there.turn.radians + static_cast<double>(mirror) * longitude, 2.0 * std::numbers::pi), 0.0, 1e-14
				);
				EXPECT_LE(std::abs(there.turn.radians), std::numbers::pi * (1.0 + 1e-15));
				EXPECT_NEAR(std::remainder(back.turn.radians + there.turn.radians, 2.0 * std::numbers::pi), 0.0, 1e-14);
				EXPECT_NEAR(back.turn.sine, -there.turn.sine, 1e-14);
			}
		}
	}
}

// One hash over every bit of the answers at 6,000 places. The places above come out the same when a compiler fuses a
// product and a sum, and about one in thirteen of these don't. A change here on one compiler alone is that.
TEST(CrossingTest, AcrossIsTheSameBitsOnEveryCompiler) {
	std::uint64_t hash = 14'695'981'039'346'656'037U; // FNV-1a
	const auto	  add = [&](std::uint64_t bits) {
		   for (int byte = 0; byte < 8; ++byte) {
			   hash = (hash ^ ((bits >> (8 * byte)) & 0xFFU)) * 1'099'511'628'211U;
		   }
	};
	const auto addCrossing = [&](const Crossing& crossing) {
		const Nanometers place = nanometersOf(crossing.point);
		add(static_cast<std::uint64_t>(crossing.point.sheet()));
		add(static_cast<std::uint64_t>(place.x));
		add(static_cast<std::uint64_t>(place.y));
		add(std::bit_cast<std::uint64_t>(crossing.turn.radians));
		add(std::bit_cast<std::uint64_t>(crossing.turn.cosine));
		add(std::bit_cast<std::uint64_t>(crossing.turn.sine));
	};
	std::mt19937_64 random(809);
	for (const double radius : {kSmallestRadius, worldgen::kEarthRadiusMeters, kLargestRadius}) {
		const WorldGrid::Scope scope{WorldGrid::planet(radius).value()};
		const WorldGrid&	   grid = WorldGrid::active();
		for (int i = 0; i < 2000; ++i) {
			const auto		   x = static_cast<std::int64_t>(random() % static_cast<std::uint64_t>(grid.widthNanometers()));
			const std::int64_t span = 300'000 * kNanometersPerMeter;
			const std::int64_t pastLine = static_cast<std::int64_t>(random() % static_cast<std::uint64_t>(2 * span)) - span;
			const Crossing	   there = grid.across(pastTheLine(i % 2 == 0 ? Sheet::North : Sheet::South, x, pastLine));
			addCrossing(there);
			addCrossing(grid.across(there.point));
		}
	}
	EXPECT_EQ(hash, 15'479'923'944'763'183'459U);
}

TEST(CrossingTest, RoundTripsHoldAnywhereNearALineAndNativeFormsAreFixed) {
	std::mt19937_64 random(1526);
	for (const double radius : {kSmallestRadius, worldgen::kEarthRadiusMeters, kLargestRadius}) {
		const WorldGrid::Scope scope{WorldGrid::planet(radius).value()};
		const WorldGrid&	   grid = WorldGrid::active();
		double				   worst = 0.0;
		for (int i = 0; i < 6000; ++i) {
			const Sheet		   cap = i % 2 == 0 ? Sheet::North : Sheet::South;
			const std::int64_t x = static_cast<std::int64_t>(random() % static_cast<std::uint64_t>(grid.widthNanometers()));
			// A third right at the line, a third within 2 km of it, a third within 300 km.
			const std::int64_t span = i % 3 == 0 ? 200 : i % 3 == 1 ? 2'000 * kNanometersPerMeter : 300'000 * kNanometersPerMeter;
			const std::int64_t pastLine = static_cast<std::int64_t>(random() % static_cast<std::uint64_t>(2 * span)) - span;

			const WorldPoint main = pastTheLine(cap, x, pastLine);
			const WorldPoint there = grid.across(main).point;
			const glm::dvec2 mainSlip = offsetExact(main, grid.across(there).point) * 1e9;
			const glm::dvec2 capSlip = offsetExact(there, grid.across(grid.across(there).point).point) * 1e9;
			worst = std::max({worst, std::abs(mainSlip.x), std::abs(mainSlip.y), std::abs(capSlip.x), std::abs(capSlip.y)});

			for (const WorldPoint point : {main, there}) {
				const WorldPoint native = grid.native(point);
				ASSERT_TRUE(grid.isNative(native)) << pastLine;
				ASSERT_EQ(grid.native(native), native);
				ASSERT_TRUE(grid.contains(native.chunk()));
				if (grid.isNative(point)) {
					ASSERT_EQ(native, point);
				}
			}
			if (std::abs(pastLine) > roundTripNanometers(radius)) {
				ASSERT_EQ(grid.native(main).sheet(), pastLine > 0 ? cap : Sheet::Main) << "the main sheet's rows decide";
			}
		}
		EXPECT_LE(worst, static_cast<double>(roundTripNanometers(radius))) << radius;
	}
}

// A walk north crosses the northern line and one south the southern, and goes on the same way on the ground.
TEST_F(EarthCapsTest, NorthIsUpTheScreenOnBothSidesOfBothLines) {
	const WorldGrid&	sheets = WorldGrid::active();
	const PlanetLocator locator(sheets.sheetMapping(worldgen::kEarthRadiusMeters));
	const double		degreesPerWidth = 360.0 / (2.0 * std::numbers::pi * capRadiusMeters());
	for (const double longitude : {0.0, 37.0, 90.0, 180.0, -1e-6, -120.0}) {
		for (const Sheet cap : {Sheet::North, Sheet::South}) {
			SCOPED_TRACE(::testing::Message() << longitude << (cap == Sheet::North ? " north" : " south"));
			const bool		 north = cap == Sheet::North;
			const glm::dvec2 onward(0.0, north ? -1000.0 : 1000.0);
			const WorldPoint before = pastTheLine(cap, longitudeX(longitude), -400 * kNanometersPerMeter);
			const Crossing	 crossed = sheets.step(before, onward);
			ASSERT_EQ(crossed.point.sheet(), cap);
			if (longitude == 0.0) {
				EXPECT_EQ(crossed.turn.applied(onward), onward) << "the two sheets' axes are one there";
			}
			const WorldPoint after = sheets.step(crossed.point, crossed.turn.applied(onward)).point;
			ASSERT_EQ(after.sheet(), cap);
			const worldgen::LatLon start = locator.latLonAt(before);
			const worldgen::LatLon middle = locator.latLonAt(crossed.point);
			const worldgen::LatLon end = locator.latLonAt(after);
			// 1 km at the line's local scale, 1.41.
			const double kilometer = (north ? 1.0 : -1.0) * 1000.0 / 1.4142 * 180.0 / (std::numbers::pi * worldgen::kEarthRadiusMeters);
			EXPECT_NEAR(middle.latDeg - start.latDeg, kilometer, 2e-5);
			EXPECT_NEAR(end.latDeg - middle.latDeg, kilometer, 2e-5);
			EXPECT_NEAR(std::remainder(middle.lonDeg - start.lonDeg, 360.0), 0.0, 1e-7);
			EXPECT_NEAR(std::remainder(end.lonDeg - middle.lonDeg, 360.0), 0.0, 1e-7);

			// With north up at a place on the cap, up is north and right is east; and back over the line the turn undoes itself.
			const SheetTurn		   northUp = sheets.northUpTurn(after);
			const worldgen::LatLon up = locator.latLonAt(sheets.step(after, northUp.applied(glm::dvec2(0.0, -100.0))).point);
			const worldgen::LatLon right = locator.latLonAt(sheets.step(after, northUp.applied(glm::dvec2(100.0, 0.0))).point);
			EXPECT_GT(up.latDeg - end.latDeg, 0.0005);
			EXPECT_NEAR(std::remainder(up.lonDeg - end.lonDeg, 360.0), 0.0, 1e-7);
			EXPECT_NEAR(std::remainder(right.lonDeg - end.lonDeg, 360.0), 100.0 * degreesPerWidth, 1e-5);
			EXPECT_NEAR(right.latDeg, end.latDeg, 1e-6);

			const Crossing home = sheets.step(crossed.point, crossed.turn.applied(-onward));
			EXPECT_EQ(home.point.sheet(), Sheet::Main);
			EXPECT_NEAR(distanceMeters(home.point, before), 0.0, 0.15) << "1 km at a size out by half a km in 4,506";
			EXPECT_NEAR(home.turn.applied(crossed.turn.applied(onward)).y, onward.y, 1e-6);
		}
	}
	EXPECT_EQ(sheets.northUpTurn(pastTheLine(Sheet::North, longitudeX(37.0), -1)), SheetTurn{});
	EXPECT_EQ(sheets.northUpTurn(onCap(Sheet::North, {})).applied(glm::dvec2(3.0, 4.0)), glm::dvec2(3.0, 4.0))
		<< "a pole takes longitude 0's";
}

// Nothing degenerates at a pole: its four chunks are ordinary, signed, and a step over it is one step.
TEST_F(EarthCapsTest, APoleIsAnOrdinaryPlace) {
	const WorldGrid& sheets = WorldGrid::active();
	const WorldPoint pole = onCap(Sheet::South, {});
	EXPECT_EQ(pole.chunk(), ChunkCoordinate(Sheet::South, 0, 0));
	EXPECT_EQ(sheets.native(pole), pole);
	const Crossing over = sheets.step(pole, glm::dvec2(-3.25, -1e-9));
	EXPECT_EQ(over.turn, SheetTurn{});
	EXPECT_EQ(over.point.chunk(), ChunkCoordinate(Sheet::South, -1, -1));
	EXPECT_EQ(nanometersOf(over.point), (Nanometers{-3'250'000'000, -1}));
	EXPECT_EQ(offsetExact(pole, over.point), glm::dvec2(-3.25, -1e-9));
	EXPECT_EQ(WorldPoint(over.point.chunk(), over.point.metersInChunk()), over.point);
	EXPECT_EQ(sheets.neighbor({Sheet::South, 0, 0}, -1, -1), ChunkCoordinate(Sheet::South, -1, -1));
	std::vector<ChunkCoordinate> chunks;
	sheets.chunksNear(pole, 1.0F, chunks);
	EXPECT_EQ(chunks.size(), 4U);
	EXPECT_FALSE(Frame::at(pole).reaches(pastTheLine(Sheet::South, 0, -1))) << "the line is 4,506 km away";
}

// A step along a cap's diagonal ends farther past the line than `across` takes a point, and still has its native form.
TEST_F(EarthCapsTest, AStepFarOverTheLineAlongACapsDiagonalIsNative) {
	const WorldGrid& sheets = WorldGrid::active();
	for (const Sheet cap : {Sheet::North, Sheet::South}) {
		const WorldPoint start = sheets.across(pastTheLine(cap, longitudeX(45.0), 1'000 * kNanometersPerMeter)).point;
		const double	 fromPole = glm::length(offsetExact(onCap(cap, {}), start));
		const glm::dvec2 onward(0.0, cap == Sheet::North ? 700'000.0 : -700'000.0);
		const Crossing	 crossed = sheets.step(start, sheets.northUpTurn(start).applied(onward));
		ASSERT_EQ(crossed.point.sheet(), Sheet::Main);
		EXPECT_TRUE(sheets.isNative(crossed.point));
		const double	 shortOfLine = capRadiusMeters() * std::log((fromPole + 700'000.0) / capRadiusMeters());
		const glm::dvec2 fromLine = offsetExact(pastTheLine(cap, longitudeX(45.0), -1), crossed.point);
		EXPECT_GT(shortOfLine, static_cast<double>(sheets.homeReachNanometers()) * 1e-9);
		EXPECT_NEAR(fromLine.x, 0.0, 0.01);
		EXPECT_NEAR(std::abs(fromLine.y), shortOfLine, 0.01);
	}
}

// Until the line opens (section 13, step 19t) native ground of the main sheet ends at it; home form runs on past.
TEST_F(EarthCapsTest, HomeFormRunsPastTheLineAndNativeGroundStillStopsAtIt) {
	const WorldGrid& sheets = WorldGrid::active();
	for (const Sheet cap : {Sheet::North, Sheet::South}) {
		const glm::dvec2 onward(3.5, cap == Sheet::North ? -100.0 : 100.0);
		const WorldPoint wall = pastTheLine(cap, longitudeX(37.0), -40 * kNanometersPerMeter);
		EXPECT_TRUE(sheets.isNative(wall + onward));
		EXPECT_TRUE(sheets.isNative(Frame::at(wall).point(Frame::at(wall).metersExact(wall) + onward)));

		const Frame		 home = Frame::atHome(wall);
		const WorldPoint corner = home.point(home.metersExact(wall) + onward);
		EXPECT_EQ(corner.sheet(), Sheet::Main);
		EXPECT_FALSE(sheets.isNative(corner));
		EXPECT_EQ(offsetExact(wall, corner), onward);
		EXPECT_EQ(corner + glm::dvec2(0.0, onward.y), home.point(home.metersExact(wall) + onward + glm::dvec2(0.0, onward.y)))
			<< "once past, adding goes on";
		EXPECT_EQ(lerp(wall, corner, 0.9), home.point(home.metersExact(wall) + 0.9 * onward));

		const Crossing stepped = sheets.step(wall, onward);
		EXPECT_EQ(stepped.point.sheet(), cap);
		EXPECT_EQ(sheets.native(corner), stepped.point);
		EXPECT_EQ(sheets.across(corner).turn, stepped.turn);

		// A frame anchored past the line, on a corner no chunk of the sheet has, reads both ends and the cap.
		const Frame beyond = Frame::atHome(corner + onward * 6.0);
		EXPECT_EQ(beyond.metersExact(corner) - beyond.metersExact(wall), onward);
		EXPECT_EQ(beyond.point(beyond.metersExact(corner)), corner);
		EXPECT_NEAR(glm::distance(beyond.metersExact(stepped.point), beyond.metersExact(corner)), 0.0, 1e-8);

		// Home form ends a frame's reach out.
		const WorldPoint farthest = corner + onward * 1e4;
		EXPECT_EQ(farthest + onward, farthest + onward + glm::dvec2(0.0, onward.y));
	}
}

TEST_F(EarthCapsTest, OffsetsAndFramesReadAcrossALineInTheAskersAxes) {
	const WorldGrid& sheets = WorldGrid::active();
	for (const double longitude : {0.0, 37.0, 90.0, 180.0, -1e-6}) {
		for (const Sheet cap : {Sheet::North, Sheet::South}) {
			SCOPED_TRACE(::testing::Message() << longitude << (cap == Sheet::North ? " north" : " south"));
			const double	 way = cap == Sheet::North ? -1.0 : 1.0;
			const WorldPoint here = pastTheLine(cap, longitudeX(longitude), -30 * kNanometersPerMeter);
			const Crossing	 there = sheets.step(here, glm::dvec2(12.0, way * 80.0));
			ASSERT_EQ(there.point.sheet(), cap);
			const glm::dvec2 out = offsetExact(here, there.point);
			EXPECT_NEAR(out.x, 12.0, 1e-8);
			EXPECT_NEAR(out.y, way * 80.0, 1e-8);
			// The other way round differs by d / rho in length, and by the turn.
			const glm::dvec2 back = there.turn.applied(-out);
			const double	 drift = 80.0 * 80.0 / capRadiusMeters();
			EXPECT_NEAR(offsetExact(there.point, here).x, back.x, drift);
			EXPECT_NEAR(offsetExact(there.point, here).y, back.y, drift);
			EXPECT_NEAR(distanceMeters(there.point, here), distanceMeters(here, there.point), drift);

			const Frame mainFrame = Frame::at(here);
			const Frame capFrame = Frame::at(there.point);
			EXPECT_NEAR(glm::distance(mainFrame.metersExact(there.point) - mainFrame.metersExact(here), out), 0.0, 1e-9);
			EXPECT_NEAR(
				glm::distance(capFrame.metersExact(here) - capFrame.metersExact(there.point), offsetExact(there.point, here)), 0.0, 1e-9
			);
			const glm::dvec2 exactMillimeters = mainFrame.metersExact(there.point) * 1e3;
			EXPECT_LE(std::abs(static_cast<double>(mainFrame.millimeters(there.point).x) - exactMillimeters.x), 0.5 + 1e-6);
			EXPECT_LE(std::abs(static_cast<double>(mainFrame.millimeters(there.point).y) - exactMillimeters.y), 0.5 + 1e-6);
		}
	}
}

// Past 16 km the distance is the globe's times the local scale halfway, and the two meet there.
TEST_F(EarthCapsTest, DistancesAcrossSheetsAreNeverRefused) {
	const WorldPoint line = pastTheLine(Sheet::North, longitudeX(37.0), -1);
	const WorldPoint justNear = WorldGrid::active().step(line, glm::dvec2(0.0, -15'999.0)).point;
	const WorldPoint justFar = WorldGrid::active().step(line, glm::dvec2(0.0, -16'001.0)).point;
	EXPECT_NEAR(distanceMeters(line, justNear), 15'999.0, 1e-6);
	EXPECT_NEAR(distanceMeters(line, justFar), 16'001.0, 30.0) << "0.18% apart: half of 16 km in 4,506";

	const WorldPoint northPole = onCap(Sheet::North, {});
	const WorldPoint southPole = onCap(Sheet::South, {});
	// 30.0003 degrees at the scale of 75 degrees north.
	EXPECT_NEAR(distanceMeters(northPole, line), 4'478'811.8, 1.0);
	EXPECT_NEAR(distanceMeters(line, northPole), distanceMeters(northPole, line), 1e-6);
	EXPECT_NEAR(distanceMeters(northPole, southPole), static_cast<double>(WorldGrid::active().widthNanometers()) * 0.5e-9, 0.1);
}

namespace {

	using ChunkKey = std::tuple<Sheet, std::int32_t, std::int32_t>;
	using CellKey = std::tuple<Sheet, std::int64_t, std::int64_t>;

	ChunkKey keyOf(ChunkCoordinate chunk) {
		return {chunk.sheet(), chunk.column(), chunk.row()};
	}
	CellKey keyOf(const WorldCell& cell) {
		return {cell.sheet, cell.column, cell.row};
	}

	// The nearest the square comes to the centre, over its corners, its edges, and a lattice inside it.
	double nearestMeters(Sheet sheet, glm::dvec2 corner, double size, const Frame& frame, glm::dvec2 center) {
		constexpr int kSteps = 64;
		double		  nearest = 1e30;
		for (int column = 0; column <= kSteps; ++column) {
			for (int row = 0; row <= kSteps; ++row) {
				const glm::dvec2 place = corner + glm::dvec2(column, row) * (size / kSteps);
				const glm::dvec2 chunk = glm::floor(place / static_cast<double>(kChunkSize));
				const WorldPoint point(
					ChunkCoordinate(sheet, static_cast<std::int32_t>(chunk.x), static_cast<std::int32_t>(chunk.y)),
					place - chunk * static_cast<double>(kChunkSize)
				);
				nearest = std::min(nearest, glm::distance(frame.metersExact(point), center));
			}
		}
		return nearest;
	}

} // namespace

// What a search near a line answers, against the ground itself: every place in the circle, made native, is in a chunk and
// a cell it names, and it names none the circle stays clear of.
TEST(CrossingTest, SearchesNearALineNameTheGroundOfBothSheets) {
	const CellSize sixteenMeters = *CellSize::fromMillimeters(16'000);
	for (const double radius : {kSmallestRadius, worldgen::kEarthRadiusMeters}) {
		const WorldGrid::Scope scope{WorldGrid::planet(radius).value()};
		const WorldGrid&	   grid = WorldGrid::active();
		for (const double longitude : {0.0, 37.0, 90.0, 180.0, -1e-5}) {
			for (const Sheet cap : {Sheet::North, Sheet::South}) {
				for (const std::int64_t pastLine : {-150 * kNanometersPerMeter, -std::int64_t{1}, 20 * kNanometersPerMeter}) {
					SCOPED_TRACE(
						::testing::Message() << radius << " at " << longitude << (cap == Sheet::North ? " north " : " south ") << pastLine
					);
					constexpr float	 kReach = 200.0F;
					const WorldPoint center = grid.native(pastTheLine(cap, longitudeX(longitude), pastLine));

					std::vector<ChunkCoordinate> chunks;
					std::vector<WorldCell>		 cells;
					grid.chunksNear(center, kReach, chunks);
					grid.cellsNear(center, kReach, sixteenMeters, cells);
					std::set<ChunkKey> namedChunks;
					std::set<CellKey>  namedCells;
					for (const ChunkCoordinate chunk : chunks) {
						EXPECT_TRUE(grid.contains(chunk));
						EXPECT_TRUE(namedChunks.insert(keyOf(chunk)).second) << "named twice";
					}
					for (const WorldCell& cell : cells) {
						EXPECT_TRUE(namedCells.insert(keyOf(cell)).second) << "named twice";
					}
					EXPECT_EQ(chunks.front().sheet(), center.sheet()) << "the point's own sheet comes first";
					EXPECT_TRUE(std::ranges::any_of(chunks, [&](ChunkCoordinate chunk) { return chunk.sheet() != center.sheet(); }));

					// The ring just inside the circle's rim, and the ground inside it.
					PointRing square;
					for (int turn = 0; turn < 360; turn += 3) {
						for (const double share : {0.05, 0.3, 0.55, 0.8, 0.9999}) {
							const double	 angle = static_cast<double>(turn) * std::numbers::pi / 180.0;
							const WorldPoint place = grid.step(center, share * kReach * glm::dvec2(std::cos(angle), std::sin(angle))).point;
							EXPECT_TRUE(namedChunks.contains(keyOf(place.chunk())));
							EXPECT_TRUE(namedCells.contains(keyOf(grid.cell(place, sixteenMeters))));
						}
					}
					const Frame		 frame = Frame::at(center);
					const glm::dvec2 middle = frame.metersExact(center);
					for (const ChunkCoordinate chunk : chunks) {
						const glm::dvec2 corner(
							static_cast<double>(chunk.column()) * kChunkSize, static_cast<double>(chunk.row()) * kChunkSize
						);
						EXPECT_LT(nearestMeters(chunk.sheet(), corner, kChunkSize, frame, middle), kReach + 6.0);
					}
					for (std::size_t i = 0; i < cells.size(); i += 37) {
						const glm::dvec2 corner(static_cast<double>(cells[i].column) * 16.0, static_cast<double>(cells[i].row) * 16.0);
						EXPECT_LT(nearestMeters(cells[i].sheet, corner, 16.0, frame, middle), kReach + 0.4);
					}

					// A square outline astride the line, in the centre's numbers.
					const Frame		 home = Frame::atHome(center);
					const glm::dvec2 at = home.metersExact(center);
					const PointRing	 outline = {
						 home.point(at + glm::dvec2(-180.0, -180.0)),
						 home.point(at + glm::dvec2(180.0, -180.0)),
						 home.point(at + glm::dvec2(180.0, 180.0)),
						 home.point(at + glm::dvec2(-180.0, 180.0))
					 };
					std::set<ChunkKey> covered;
					for (const ChunkCoordinate chunk : grid.chunksCovering(outline)) {
						EXPECT_TRUE(grid.contains(chunk));
						EXPECT_TRUE(covered.insert(keyOf(chunk)).second) << "named twice";
					}
					for (double east = -179.9; east < 180.0; east += 19.0) {
						for (double south = -179.9; south < 180.0; south += 19.0) {
							EXPECT_TRUE(covered.contains(keyOf(grid.step(center, glm::dvec2(east, south)).point.chunk())));
						}
					}
				}
			}
		}
	}
}

// A circle over a pole that reaches the line names the main sheet's ground at every longitude, as deep as it goes, once.
TEST(CrossingTest, ACircleOverAPoleReachesTheLineAtEveryLongitude) {
	const WorldGrid::Scope scope{test::smallWrappingSheet()};
	const WorldGrid&	   grid = WorldGrid::active();
	const CellSize		   cellSize = *CellSize::fromMillimeters(256'000);
	for (const Sheet cap : {Sheet::North, Sheet::South}) {
		for (const glm::dvec2 aside : {glm::dvec2(0.0), glm::dvec2(-3'000.0, 4'000.0)}) {
			for (const float radius : {22'500.0F, 32'000.0F}) {
				SCOPED_TRACE(::testing::Message() << (cap == Sheet::North ? "north " : "south ") << aside.x << " radius " << radius);
				const WorldPoint			 center = grid.step(onCap(cap, {}), aside).point;
				std::vector<ChunkCoordinate> chunks;
				std::vector<WorldCell>		 cells;
				grid.chunksNear(center, radius, chunks);
				grid.cellsNear(center, radius, cellSize, cells);
				std::set<ChunkKey> namedChunks;
				std::set<CellKey>  namedCells;
				for (const ChunkCoordinate chunk : chunks) {
					EXPECT_TRUE(namedChunks.insert(keyOf(chunk)).second);
				}
				for (const WorldCell& cell : cells) {
					EXPECT_TRUE(namedCells.insert(keyOf(cell)).second);
				}
				int missed = 0;
				for (int turn = 0; turn < 3600; ++turn) {
					const double	 angle = static_cast<double>(turn) * std::numbers::pi / 1800.0;
					const WorldPoint rim = grid.step(center, 0.99999 * radius * glm::dvec2(std::cos(angle), std::sin(angle))).point;
					missed += namedChunks.contains(keyOf(rim.chunk())) && namedCells.contains(keyOf(grid.cell(rim, cellSize))) ? 0 : 1;
				}
				EXPECT_EQ(missed, 0);
			}
		}
	}
}

// A cap has the chunks with ground within its radius plus 8 m, 8,801 out from the pole at Earth radius.
TEST_F(EarthCapsTest, ACapsChunksEndEightMetersPastItsRadius) {
	const WorldGrid& sheets = WorldGrid::active();
	const auto		 last = static_cast<std::int32_t>(std::floor((capRadiusMeters() + 8.0) / kChunkSize));
	EXPECT_EQ(last, 8800);
	for (const Sheet cap : {Sheet::North, Sheet::South}) {
		EXPECT_TRUE(sheets.contains({cap, last, 0}));
		EXPECT_TRUE(sheets.contains({cap, -last - 1, -1}));
		EXPECT_FALSE(sheets.contains({cap, last + 1, 0}));
		EXPECT_FALSE(sheets.contains({cap, last, last})) << "a disc, not its box";
		EXPECT_FALSE(sheets.neighbor({cap, 0, -last - 1}, 0, -1).has_value());
		EXPECT_EQ(sheets.marginNeighbor({cap, -last - 1, 0}, -1, 0), ChunkCoordinate(cap, -last - 2, 0));
		const WorldPoint edge = onCap(cap, {.x = -std::llround((capRadiusMeters() - 1.0) * 1e9), .y = 0});
		EXPECT_FALSE(sheets.leaves(edge, glm::dvec2(-0.5, 0.0)));
		EXPECT_TRUE(sheets.leaves(edge, glm::dvec2(-1.5, 0.0)));
	}
}
