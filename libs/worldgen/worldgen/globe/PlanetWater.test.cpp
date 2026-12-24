#include "PlanetWater.test.h"

#include <core/BoxTree.h>
#include <globe/WaterOutline.h>
#include <world/globe/ChunkGround.h>
#include <world/globe/GroundChunks.h>

#include <gtest/gtest.h>

#include <map>
#include <set>
#include <utility>

using namespace worldgen;
using namespace worldgen::globe;
using namespace worldgen::globe::testing;
using geometry::globe::Frame;
using geometry::globe::GroundLine;
using geometry::globe::GroundPatch;
using geometry::globe::placeToward;
using geometry::globe::ShoreLink;
using geometry::globe::waterOutline;
using geometry::globe::WaterOutline;
using ::world::globe::ChunkName;
using ::world::globe::GroundChunks;
using ::world::globe::makeChunkGround;

namespace {

	using Loop = std::vector<Place>;

	std::vector<glm::dvec2> flat(const Frame& frame, const Loop& loop) {
		std::vector<glm::dvec2> out;
		for (const Place& place : loop) {
			out.push_back(frame.toMeters(place));
		}
		return out;
	}

	double cross(const glm::dvec2& a, const glm::dvec2& b) {
		return a.x * b.y - a.y * b.x;
	}

	// Counter-clockwise seen from above, y being south.
	double areaOf(const std::vector<glm::dvec2>& loop) {
		double sum = 0.0;
		for (std::size_t i = 0; i < loop.size(); ++i) {
			sum -= cross(loop[i], loop[(i + 1) % loop.size()]) / 2.0;
		}
		return sum;
	}

	bool isCrossed(const glm::dvec2& a, const glm::dvec2& b, const glm::dvec2& c, const glm::dvec2& d) {
		return cross(b - a, c - a) * cross(b - a, d - a) < 0.0 && cross(d - c, a - c) * cross(d - c, b - c) < 0.0;
	}

	bool isSimple(const std::vector<glm::dvec2>& loop) {
		for (std::size_t i = 0; i < loop.size(); ++i) {
			for (std::size_t j = i + 2; j < loop.size(); ++j) {
				if (isCrossed(loop[i], loop[i + 1], loop[j], loop[(j + 1) % loop.size()])) {
					return false;
				}
			}
		}
		return true;
	}

	std::vector<const GroundPatch*> allPatches(const WaterNear& water) {
		std::vector<const GroundPatch*> out;
		for (const auto* patches : {&water.deep, &water.waded}) {
			for (const GroundPatch& patch : *patches) {
				out.push_back(&patch);
			}
		}
		return out;
	}

	std::set<std::pair<bool, Loop>> loopsOf(const WaterNear& water) {
		std::set<std::pair<bool, Loop>> out;
		for (const GroundPatch& patch : water.deep) {
			out.emplace(false, patch.loops.front());
		}
		for (const GroundPatch& patch : water.waded) {
			out.emplace(true, patch.loops.front());
		}
		return out;
	}

	bool touches(const Planet& planet, const Loop& loop, const Place& middle, double meters) {
		return std::ranges::any_of(loop, [&](const Place& place) { return groundDistanceMeters(planet, middle, place) <= meters; });
	}

	// The widths of a river's stretches from cut to cut, and how far it goes.
	struct Measured {
		double		sum = 0.0;
		double		named = 0.0; // by the points of the line
		double		length = 0.0;
		double		along = 0.0;
		std::size_t cuts = 0;
	};

	Measured measureRiver(const PlanetWater& planet, const glm::dvec3& middle, double reach) {
		const WaterNear water = planet.riversAround({.middle = middle, .reachMeters = reach});
		Measured		out;
		std::set<Place> onRiver;
		for (const RiverLine& line : water.rivers) {
			if (line.kind != RiverKind::River) {
				continue;
			}
			for (std::size_t i = 0; i < line.points.size(); ++i) {
				out.named += 2.0 * static_cast<double>(line.points[i].halfWidthMeters);
				if (i > 0) {
					out.length += groundDistanceMeters(planet.planet(), line.points[i - 1].place, line.points[i].place);
					out.along += line.points[i].alongMeters - line.points[i - 1].alongMeters;
				}
			}
		}
		for (const GroundPatch& patch : water.deep) {
			const Loop&		  loop = patch.loops.front();
			const std::size_t half = loop.size() / 2;
			if (loop.size() % 2 != 0) {
				continue; // a source
			}
			double widest = 0.0;
			double sum = 0.0;
			for (std::size_t i = 0; i < half; ++i) {
				const double width = groundDistanceMeters(planet.planet(), loop[i], loop[loop.size() - 1 - i]);
				widest = std::max(widest, width);
				sum += width;
			}
			if (widest > 7.0) { // streams are narrower
				out.sum += sum;
				out.cuts += half;
			}
		}
		return out;
	}

	// The first river tile whose straight way on crosses a latitude, and where.
	glm::dvec3 spotOnRiver(const GeneratedWorld& world, double latitude, double longitudeFrom, double longitudeTo) {
		for (TileId tile = 0; tile < world.grid->tileCount(); ++tile) {
			double tileLatitude = 0.0;
			double tileLongitude = 0.0;
			world.grid->latLonOf(tile, tileLatitude, tileLongitude);
			if (isRiver(world, tile) && std::abs(tileLatitude - latitude) < 3.0 && tileLongitude > longitudeFrom &&
				tileLongitude < longitudeTo) {
				const TileId next = downstreamOf(world, tile);
				if (next != kInvalidTile && isRiver(world, next)) {
					return glm::normalize(middleOf(world, tile) + middleOf(world, next));
				}
			}
		}
		ADD_FAILURE() << "no river at " << latitude;
		return {1.0, 0.0, 0.0};
	}

	// ---- Outlines of real chunks

	struct ChunkEdge {
		Loop					border;
		std::vector<GroundLine> neighbours;
	};

	ChunkEdge edgeOf(const GroundChunks& chunks, ChunkName name) {
		const auto placesOf = [&](ChunkName chunk) {
			Loop out;
			for (const auto& point : chunks.border(chunk)) {
				out.push_back(chunks.mesh().place(point));
			}
			return out;
		};
		ChunkEdge out{.border = placesOf(name), .neighbours = {}};
		for (const ChunkName neighbour : chunks.neighbours(name)) {
			const Loop border = placesOf(neighbour);
			for (std::size_t i = 0; i < border.size(); ++i) {
				out.neighbours.push_back({.from = border[i], .to = border[(i + 1) % border.size()]});
			}
		}
		return out;
	}

	GroundArea areaOf(const GroundChunks& chunks, ChunkName name, const Loop& border) {
		return areaRound(chunks.mesh().planet(), chunks.frame(name).origin(), border, ::world::globe::kChunkWaterMeters);
	}

	WaterOutline outlineOf(const GroundChunks& chunks, const ChunkEdge& edge, const WaterNear& water) {
		std::vector<GroundPatch> patches = water.deep;
		patches.insert(patches.end(), water.waded.begin(), water.waded.end());
		const GroundPatch chunk{.loops = {edge.border}};
		return waterOutline({.planet = chunks.mesh().planet(), .water = patches, .chunk = chunk, .neighbourBorders = edge.neighbours});
	}

	void expectClosedAndUncrossed(const Frame& frame, const WaterOutline& outline) {
		std::map<Place, int>				 balance;
		std::vector<std::pair<Place, Place>> links;
		std::vector<geometry::TreeBox>		 boxes;
		for (const auto* part : {&outline.shores, &outline.coveredBorder}) {
			for (const ShoreLink& link : *part) {
				++balance[link.from];
				--balance[link.to];
				links.emplace_back(link.from, link.to);
				const glm::dvec2 from = frame.toMeters(link.from);
				const glm::dvec2 to = frame.toMeters(link.to);
				boxes.push_back({std::min(from.x, to.x), std::min(from.y, to.y), std::max(from.x, to.x), std::max(from.y, to.y)});
			}
		}
		for (const auto& [place, count] : balance) {
			ASSERT_EQ(count, 0) << "an outline ends";
		}
		const geometry::BoxTree tree(boxes);
		int						crossed = 0;
		for (std::size_t i = 0; i < links.size(); ++i) {
			tree.each(boxes[i], [&](std::size_t j) {
				const auto& [a, b] = links[i];
				const auto& [c, d] = links[j];
				if (j > i && a != c && a != d && b != c && b != d &&
					isCrossed(frame.toMeters(a), frame.toMeters(b), frame.toMeters(c), frame.toMeters(d))) {
					++crossed;
				}
			});
		}
		EXPECT_EQ(crossed, 0);
	}

	// By both chunks, on what they share, and by each given more than it asked for.
	void expectNeighboursAgree(const GroundChunks& chunks, const PlanetWater& planet, ChunkName name) {
		const ChunkEdge	   edge = edgeOf(chunks, name);
		const GroundArea   area = areaOf(chunks, name, edge.border);
		const WaterOutline own = outlineOf(chunks, edge, planet.around(area));
		ASSERT_FALSE(own.shores.empty());
		expectClosedAndUncrossed(chunks.frame(name), own);

		const WaterOutline wide = outlineOf(chunks, edge, planet.around({.middle = area.middle, .reachMeters = area.reachMeters + 700.0}));
		EXPECT_EQ(own.shores, wide.shores);
		EXPECT_EQ(own.coveredBorder, wide.coveredBorder);

		std::set<std::pair<Place, Place>> covered;
		for (const ShoreLink& link : own.coveredBorder) {
			covered.emplace(link.from, link.to);
		}
		std::size_t shared = 0;
		for (const ChunkName other : chunks.neighbours(name)) {
			const ChunkEdge	   otherEdge = edgeOf(chunks, other);
			const WaterOutline theirs = outlineOf(chunks, otherEdge, planet.around(areaOf(chunks, other, otherEdge.border)));
			for (const ShoreLink& link : theirs.coveredBorder) {
				shared += covered.count({link.to, link.from});
			}
		}
		EXPECT_EQ(shared, covered.size()) << "water goes over a border that the neighbour has dry";
	}

} // namespace

class PlanetWaterSizes : public ::testing::TestWithParam<double> {};
INSTANTIATE_TEST_SUITE_P(Earths, PlanetWaterSizes, ::testing::Values(0.1, 1.0, 10.0));

// Pools make a river 1.13 times as wide as its flow alone, and the banks of its bends a little wider than that.
TEST_P(PlanetWaterSizes, ARiverIsAsWideAtEveryLatitude) {
	constexpr float	  kFlow = 400.0F;
	const double	  radius = GetParam() * kEarthMeters;
	const auto		  world = makeCrossings(radius, kFlow);
	const PlanetWater planet(world);
	const double	  width = PlanetWater::widthMeters(kFlow);
	EXPECT_NEAR(width, 22.0, 0.01);

	// Over the pole, where the river's own line runs.
	const TileId poleTile = world->grid->northPole();
	ASSERT_TRUE(isRiver(*world, poleTile));
	const glm::dvec3 pole = middleOf(*world, poleTile);
	const double	 edge = std::cos(51'000.0 / radius);
	TileId			 last = poleTile;
	while (glm::dot(middleOf(*world, downstreamOf(*world, last)), pole) > edge) {
		last = downstreamOf(*world, last);
	}
	glm::dvec3 inside = middleOf(*world, last);
	glm::dvec3 outside = middleOf(*world, downstreamOf(*world, last));
	for (int halving = 0; halving < 40; ++halving) {
		const glm::dvec3 middle = glm::normalize(inside + outside);
		(glm::dot(middle, pole) > edge ? inside : outside) = middle;
	}

	const std::vector<std::pair<const char*, glm::dvec3>> spots = {
		{"0", spotOnRiver(*world, 0.0, 12.0, 48.0)},
		{"45", spotOnRiver(*world, 45.0, 12.0, 48.0)},
		{"60", spotOnRiver(*world, 60.0, 12.0, 48.0)},
		{"80", spotOnRiver(*world, 78.0, 80.0, 120.0)},
		{"51 km from the pole", inside},
		{"longitude 180", spotOnRiver(*world, 20.0, 176.0, 181.0)},
		{"the pole", pole},
	};
	for (const auto& [name, spot] : spots) {
		SCOPED_TRACE(name);
		const Measured measured = measureRiver(planet, spot, 5'000.0);
		ASSERT_GT(measured.cuts, 9'000U);
		EXPECT_NEAR(measured.sum / static_cast<double>(measured.cuts) / width, 1.17, 0.05);
		// It winds, by no more than it does anywhere.
		EXPECT_GT(measured.length, measured.along);
		EXPECT_LT(measured.length, measured.along * 1.5);
		RecordProperty(name, std::to_string(measured.sum / static_cast<double>(measured.cuts)));
	}
}

TEST_P(PlanetWaterSizes, PondsAreAsLargeAndAsManyAtEveryLatitude) {
	constexpr double  kReach = 12'000.0;
	const double	  radius = GetParam() * kEarthMeters;
	const PlanetWater planet(makeGrassland(radius, 16));
	const double	  polar = 90.0 - 51'000.0 / radius * 180.0 / std::numbers::pi;
	// By today's chances in grassland with 900 mm of rain: of rain's own, or else of a spring's.
	constexpr double kOfRain = 0.4 * 0.42 * (0.35 + 0.65 * 0.5);
	const double	 expected = std::numbers::pi * kReach * kReach / (380.0 * 380.0) * (kOfRain + (1.0 - kOfRain) * 0.1);
	double			 total = 0.0;
	for (const auto& [latitude, longitude] :
		 {std::pair(0.0, 0.0),
		  std::pair(45.0, 180.0),
		  std::pair(-60.0, 20.0),
		  std::pair(80.0, -90.0),
		  std::pair(polar, 33.0),
		  std::pair(-90.0, 0.0)}) {
		SCOPED_TRACE(latitude);
		const glm::dvec3 middle = toward(latitude, longitude);
		const WaterNear	 water = planet.around({.middle = middle, .reachMeters = kReach});
		ASSERT_EQ(water.ponds.size(), water.deep.size());
		std::set<Place> middles;
		double			ratio = 0.0;
		int				inside = 0;
		for (std::size_t i = 0; i < water.ponds.size(); ++i) {
			const Pond& pond = water.ponds[i];
			middles.insert(pond.middle);
			inside += groundDistanceMeters(planet.planet(), placeToward(planet.planet(), middle), pond.middle) <= kReach ? 1 : 0;
			const Frame	 frame(planet.planet(), pond.middle);
			const auto	 loop = flat(frame, water.deep[i].loops.front());
			const double area = ::areaOf(loop);
			ASSERT_TRUE(isSimple(loop));
			const double measured = std::sqrt(area / std::numbers::pi);
			EXPECT_NEAR(measured / static_cast<double>(pond.radiusMeters), 1.03, 0.04);
			ratio += measured / static_cast<double>(pond.radiusMeters);
			for (const Place& place : water.deep[i].loops.front()) {
				const double rim = groundDistanceMeters(planet.planet(), pond.middle, place);
				ASSERT_GT(rim, 0.6 * static_cast<double>(pond.radiusMeters));
				ASSERT_LT(rim, 1.4 * static_cast<double>(pond.radiusMeters));
			}
		}
		EXPECT_EQ(middles.size(), water.ponds.size()) << "one there twice";
		EXPECT_NEAR(inside / expected, 1.0, 0.12);
		total += inside / expected;
	}
	EXPECT_NEAR(total / 6.0, 1.0, 0.06);
}

// However it is asked, from whichever side, and by whichever object.
TEST_P(PlanetWaterSizes, TheSameWaterFromEverywhere) {
	const auto		  world = makeDrained(GetParam() * kEarthMeters, 40);
	const PlanetWater planet(world);
	const PlanetWater other(world);
	int				  compared = 0;
	for (TileId tile = 0; tile < world->grid->tileCount(); tile += 97) {
		if (!isRiver(*world, tile)) {
			continue;
		}
		const Place middle = placeToward(planet.planet(), middleOf(*world, tile));
		const Frame frame(planet.planet(), middle);
		const auto	here = loopsOf(planet.around({.middle = unitToward(middle), .reachMeters = 500.0}));
		for (const glm::dvec2& step : {glm::dvec2(700.0, 100.0), glm::dvec2(-300.0, 650.0), glm::dvec2(-100.0, -800.0)}) {
			const Place aside = frame.toPlace(step);
			const auto	there = loopsOf(other.around({.middle = unitToward(aside), .reachMeters = 500.0}));
			for (const auto& entry : here) {
				if (touches(planet.planet(), entry.second, aside, 500.0)) {
					ASSERT_TRUE(there.contains(entry));
					++compared;
				}
			}
			for (const auto& entry : there) {
				if (touches(planet.planet(), entry.second, middle, 500.0)) {
					ASSERT_TRUE(here.contains(entry));
				}
			}
		}
	}
	EXPECT_GT(compared, 500);
}

// None is folded, on small tiles with their sharp turns and wide rivers, and on large ones.
TEST(PlanetWater, PatchesAreSimpleAndCounterClockwise) {
	for (const auto& world : {makeSmallTiles(), makeDrained(kEarthMeters, 24)}) {
		const PlanetWater planet(world);
		int				  patches = 0;
		int				  folded = 0;
		for (TileId tile = 0; tile < world->grid->tileCount(); tile += 19) {
			if (!isRiver(*world, tile)) {
				continue;
			}
			const WaterNear water = planet.around({.middle = middleOf(*world, tile), .reachMeters = 300.0});
			for (const GroundPatch* patch : allPatches(water)) {
				const Loop& loop = patch->loops.front();
				const auto	corners = flat(Frame(planet.planet(), loop.front()), loop);
				folded += ::areaOf(corners) > 0.0 && isSimple(corners) ? 0 : 1;
				++patches;
			}
		}
		EXPECT_EQ(folded, 0) << "of " << patches;
		EXPECT_GT(patches, 1'000);
	}
}

// A river goes on through a tile's middle by one cut that both stretches have, and in one direction.
TEST(PlanetWater, ARiverRunsOnThroughATile) {
	const auto		  world = makeCrossings(kEarthMeters, 60.0F);
	const PlanetWater planet(world);
	int				  joints = 0;
	for (TileId tile = 0; tile < world->grid->tileCount(); ++tile) {
		if (!isRiver(*world, tile) || arrivalsAt(*world, tile) != 1 || !isRiver(*world, downstreamOf(*world, tile))) {
			continue;
		}
		const Place					  middle = placeToward(planet.planet(), middleOf(*world, tile));
		const Frame					  frame(planet.planet(), middle);
		const WaterNear				  water = planet.riversAround({.middle = unitToward(middle), .reachMeters = 60.0});
		std::vector<const RiverLine*> before;
		std::vector<const RiverLine*> after;
		for (const RiverLine& line : water.rivers) {
			if (line.kind != RiverKind::River) {
				continue;
			}
			if (line.points.back().place == middle) {
				before.push_back(&line);
			}
			if (line.points.front().place == middle) {
				after.push_back(&line);
			}
		}
		ASSERT_EQ(before.size(), 1U);
		ASSERT_EQ(after.size(), 1U);
		const glm::dvec2 in = -frame.toMeters(before.front()->points.end()[-2].place);
		const glm::dvec2 on = frame.toMeters(after.front()->points[1].place);
		EXPECT_GT(glm::dot(glm::normalize(in), glm::normalize(on)), 0.995);

		std::set<std::pair<Place, Place>> links;
		for (const GroundPatch* patch : allPatches(water)) {
			const Loop& loop = patch->loops.front();
			for (std::size_t i = 0; i < loop.size(); ++i) {
				links.emplace(loop[i], loop[(i + 1) % loop.size()]);
			}
		}
		int cuts = 0;
		for (const auto& [from, to] : links) {
			const glm::dvec2 a = frame.toMeters(from);
			const glm::dvec2 b = frame.toMeters(to);
			const bool		 isWide = glm::distance(a, b) > 5.0; // not a stream's
			const bool		 isThrough = isWide && std::abs(cross(b - a, a)) < 0.01 * glm::distance(a, b) && glm::length(a + b) < 6.0;
			cuts += isThrough && links.contains({to, from}) ? 1 : 0;
		}
		EXPECT_EQ(cuts, 2);
		++joints;
	}
	EXPECT_GT(joints, 20);
}

// Joins, mouths, and ponds, on chunks from the ground's own mesh, those that touch a pole among them.
TEST(PlanetWater, NeighbouringChunksHaveOneOutline) {
	const auto			world = makeSmallTiles();
	const PlanetWater	planet(world);
	const GroundChunks	chunks(planet.planet());
	std::set<ChunkName> names;
	int					joins = 0;
	for (TileId tile = 0; tile < world->grid->tileCount() && joins < 3; tile += 211) {
		for (TileId tried = tile; tried < std::min(tile + 211, world->grid->tileCount()); ++tried) {
			if (isRiver(*world, tried) && arrivalsAt(*world, tried) >= 2) {
				names.insert(chunks.chunkAt(placeToward(planet.planet(), middleOf(*world, tried))));
				++joins;
				break;
			}
		}
	}
	EXPECT_EQ(joins, 3);
	for (const ChunkName name : names) {
		SCOPED_TRACE(::testing::Message() << name.band << ", " << name.number);
		expectNeighboursAgree(chunks, planet, name);
	}
}

TEST(PlanetWater, ChunksRoundAPoleHaveOneOutline) {
	const PlanetWater  planet(makeCrossings(0.1 * kEarthMeters, 900.0F));
	const GroundChunks chunks(planet.planet());
	for (std::int32_t number = 0; number < chunks.chunksIn(chunks.lastBand()); ++number) {
		SCOPED_TRACE(number);
		expectNeighboursAgree(chunks, planet, {.band = chunks.lastBand(), .number = number});
	}
}

// A stream, as no pond comes up in a river's own tile.
TEST(PlanetWater, APondOnAStreamJoinsIt) {
	const PlanetWater	planet(makeDrained(20'000.0, 32));
	const GroundChunks	chunks(planet.planet());
	const WaterNear		water = planet.around({.middle = toward(0.0, 0.0), .reachMeters = 25'000.0});
	std::set<ChunkName> names;
	for (const RiverLine& line : water.rivers) {
		if (line.kind != RiverKind::Stream || names.size() == 2) {
			continue;
		}
		for (const Pond& pond : water.ponds) {
			const auto isIn = [&](const RiverPoint& point) {
				return groundDistanceMeters(planet.planet(), point.place, pond.middle) < static_cast<double>(pond.radiusMeters);
			};
			if (groundDistanceMeters(planet.planet(), line.points.front().place, pond.middle) < 1'500.0 &&
				std::ranges::any_of(line.points, isIn)) {
				names.insert(chunks.chunkAt(pond.middle));
			}
		}
	}
	ASSERT_GE(names.size(), 2U);
	for (const ChunkName name : names) {
		expectNeighboursAgree(chunks, planet, name);
	}
}

// By the ground's own sea, which is made with waves this knows nothing of.
TEST(PlanetWater, ARiverRunsIntoTheSeaAndALakeWithNoLineAcross) {
	const auto		   world = makeSmallTiles();
	const PlanetWater  planet(world);
	const PlanetBiomes biomes(world);
	const GroundChunks chunks(planet.planet());
	for (const auto flag : {kFlagOcean, kFlagLake}) {
		int mouths = 0;
		for (TileId tile = 0; tile < world->grid->tileCount() && mouths < 2; ++tile) {
			const TileId next = isRiver(*world, tile) ? downstreamOf(*world, tile) : kInvalidTile;
			if (next == kInvalidTile || (world->data.flags[next] & flag) == 0) {
				continue;
			}
			const glm::dvec3 shore = glm::normalize(middleOf(*world, tile) + middleOf(*world, next));
			const ChunkName	 name = chunks.chunkAt(placeToward(planet.planet(), shore));
			const ChunkEdge	 edge = edgeOf(chunks, name);
			const WaterNear	 water = planet.around(areaOf(chunks, name, edge.border));
			ASSERT_FALSE(water.deep.empty());
			std::vector<GroundPatch> patches = water.deep;
			patches.insert(patches.end(), water.waded.begin(), water.waded.end());
			const auto ground = makeChunkGround({.chunks = chunks, .planet = biomes, .water = patches, .name = name});
			const auto dry = makeChunkGround({.chunks = chunks, .planet = biomes, .water = {}, .name = name});
			ASSERT_FALSE(dry.water.shores.empty()) << "no shore in the chunk";
			expectClosedAndUncrossed(chunks.frame(name), ground.water);
			++mouths;

			// Its last cut is under water that isn't its own.
			for (const RiverLine& line : water.rivers) {
				if (line.kind == RiverKind::River &&
					line.points.back().alongMeters < groundDistanceMeters(
														 planet.planet(),
														 placeToward(planet.planet(), middleOf(*world, tile)),
														 placeToward(planet.planet(), middleOf(*world, next))
													 ) - 1.0) {
					const BiomeShares shares = biomes.at(unitToward(line.points.back().place));
					const bool		  isPastTheArea =
						groundDistanceMeters(planet.planet(), chunks.frame(name).origin(), line.points.back().place) >
						areaOf(chunks, name, edge.border).reachMeters - 20.0;
					EXPECT_TRUE(isPastTheArea || shares.of(Biome::TemperateGrassland) == 0.0F);
				}
			}
		}
		EXPECT_GE(mouths, 1);
	}
}

TEST(PlanetWater, StreamsTooNarrowToStopAWalkerAreToldApart) {
	const auto		  world = makeSmallTiles();
	const PlanetWater planet(world);
	const WaterNear	  water = planet.riversAround({.middle = toward(10.0, 10.0), .reachMeters = 6'000.0});
	ASSERT_FALSE(water.deep.empty());
	ASSERT_FALSE(water.waded.empty());
	for (const GroundPatch& patch : water.waded) {
		const Loop& loop = patch.loops.front();
		for (std::size_t i = 0; i < loop.size() / 2; ++i) {
			// What a bend and the banks add is no deeper.
			ASSERT_LT(groundDistanceMeters(planet.planet(), loop[i], loop[loop.size() - 1 - i]), 1.75 * kWadedWidthMeters);
		}
	}
	for (const RiverLine& line : water.rivers) {
		for (std::size_t i = 0; i < line.points.size(); ++i) {
			ASSERT_GE(line.points[i].slope, 0.0F);
			ASSERT_TRUE(i == 0 || line.points[i].alongMeters > line.points[i - 1].alongMeters);
		}
	}
	const auto isStream = [](const RiverLine& line) {
		return line.kind == RiverKind::Stream;
	};
	EXPECT_TRUE(std::ranges::any_of(water.rivers, isStream));
	EXPECT_FALSE(std::ranges::all_of(water.rivers, isStream));
}

TEST(PlanetWater, NeedsAPlanetWithRivers) {
	const auto world = makeGrassland(kEarthMeters, 4);
	world->validFields &= ~static_cast<std::uint32_t>(WorldField::FlowAccum);
	EXPECT_THROW(PlanetWater{world}, std::invalid_argument);
}
