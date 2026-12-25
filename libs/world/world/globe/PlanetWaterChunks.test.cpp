#include "ChunkGround.h"
#include "GroundAnswers.h"
#include "GroundChunks.h"

#include <core/BoxTree.h>
#include <globe/WaterOutline.h>
#include <worldgen/globe/PlanetWater.h>
#include <worldgen/globe/PlanetWater.test.h>

#include <gtest/gtest.h>

#include <algorithm>
#include <map>
#include <set>
#include <utility>
#include <vector>

// The planet's own rivers and ponds on real chunks.

using geometry::globe::Frame;
using geometry::globe::groundDistanceMeters;
using geometry::globe::GroundLine;
using geometry::globe::GroundPatch;
using geometry::globe::Place;
using geometry::globe::placeToward;
using geometry::globe::ShoreLink;
using geometry::globe::waterOutline;
using geometry::globe::WaterOutline;
using namespace world::globe;
using namespace worldgen::globe;
using namespace worldgen::globe::testing;
using worldgen::Biome;
using worldgen::TileId;

namespace {

	using Loop = std::vector<Place>;

	Loop borderOf(const GroundChunks& chunks, ChunkName name) {
		Loop out;
		for (const MeshPoint& point : chunks.border(name)) {
			out.push_back(chunks.mesh().place(point));
		}
		return out;
	}

	GroundArea areaOf(const GroundChunks& chunks, ChunkName name) {
		return areaRound(chunks.mesh().planet(), chunks.frame(name).origin(), borderOf(chunks, name), kChunkWaterMeters);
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

	// Each chunk's rivers and ponds, outlined once.
	class Outlines {
	  public:
		explicit Outlines(const PlanetWater& planet)
			: planet(planet),
			  chunks(planet.planet()) {}

		// By both chunks on what they share, and by one given more than it asked for.
		void expectNeighboursAgree(ChunkName name) {
			const WaterOutline& own = of(name);
			ASSERT_FALSE(own.shores.empty());
			expectClosedAndUncrossed(chunks.frame(name), own);

			GroundArea wider = areaOf(chunks, name);
			wider.reachMeters += 700.0;
			const WaterOutline wide = outline(name, wider);
			EXPECT_EQ(own.shores, wide.shores);
			EXPECT_EQ(own.coveredBorder, wide.coveredBorder);

			std::set<std::pair<Place, Place>> covered;
			for (const ShoreLink& link : own.coveredBorder) {
				covered.emplace(link.from, link.to);
			}
			std::size_t shared = 0;
			for (const ChunkName other : chunks.neighbours(name)) {
				const Loop			  border = borderOf(chunks, other);
				const std::set<Place> places(border.begin(), border.end());
				if (std::ranges::none_of(own.coveredBorder, [&](const ShoreLink& link) {
						return places.contains(link.from) || places.contains(link.to);
					})) {
					continue; // no water goes over to it
				}
				for (const ShoreLink& link : of(other).coveredBorder) {
					shared += covered.count({link.to, link.from});
				}
			}
			EXPECT_GT(shared, 0U);
			EXPECT_EQ(shared, covered.size()) << "water goes over a border that the neighbour has dry";
		}

		const WaterOutline& of(ChunkName name) {
			const auto found = made.find(name);
			return found != made.end() ? found->second : made.emplace(name, outline(name, areaOf(chunks, name))).first->second;
		}

		const PlanetWater& planet;
		const GroundChunks chunks;

	  private:
		WaterOutline outline(ChunkName name, const GroundArea& area) const {
			const WaterNear			 water = planet.around(area);
			std::vector<GroundPatch> patches = water.deep;
			patches.insert(patches.end(), water.waded.begin(), water.waded.end());
			std::vector<GroundLine> neighbours;
			for (const ChunkName other : chunks.neighbours(name)) {
				const Loop border = borderOf(chunks, other);
				for (std::size_t i = 0; i < border.size(); ++i) {
					neighbours.push_back({.from = border[i], .to = border[(i + 1) % border.size()]});
				}
			}
			const GroundPatch chunk{.loops = {borderOf(chunks, name)}};
			return waterOutline({.planet = planet.planet(), .water = patches, .chunk = chunk, .neighbourBorders = neighbours});
		}

		std::map<ChunkName, WaterOutline> made;
	};

	// The middle of a pond over a stream, near a river of the planet. No pond comes up in a river's own tile.
	Place pondOnAStream(const PlanetWater& planet) {
		for (TileId tile = 0; tile < planet.world().grid->tileCount(); ++tile) {
			if (!isRiver(planet.world(), tile)) {
				continue;
			}
			const WaterNear water = planet.around({.middle = middleOf(planet.world(), tile), .reachMeters = 1'500.0});
			for (const Pond& pond : water.ponds) {
				const glm::dvec3 middle = unitToward(pond.middle);
				const double	 closest = std::cos(static_cast<double>(pond.radiusMeters) / planet.world().derived.planetRadiusMeters);
				const auto		 isIn = [&](const RiverPoint& point) {
					  return glm::dot(unitToward(point.place), middle) > closest;
				};
				for (const RiverLine& line : water.rivers) {
					if (line.kind == RiverKind::Stream && std::ranges::any_of(line.points, isIn)) {
						return pond.middle;
					}
				}
			}
		}
		ADD_FAILURE() << "no pond on a stream";
		return placeToward(planet.planet(), glm::dvec3(1.0, 0.0, 0.0));
	}

} // namespace

TEST(PlanetWaterChunks, NeighboursHaveOneOutline) {
	const auto world = makeSmallTiles();
	for (TileId tile = 0; tile < world->grid->tileCount(); ++tile) { // for more ponds
		if (world->data.biome[tile] == static_cast<std::uint8_t>(Biome::TemperateGrassland)) {
			world->data.biome[tile] = static_cast<std::uint8_t>(Biome::TropicalRainforest);
			world->data.precipitation[tile] = 2000;
		}
	}
	const PlanetWater planet(world);
	Outlines		  outlines(planet);
	TileId			  join = 0;
	while (!isRiver(*world, join) || arrivalsAt(*world, join) < 2) {
		++join;
	}
	outlines.expectNeighboursAgree(outlines.chunks.chunkAt(placeToward(planet.planet(), middleOf(*world, join))));
	outlines.expectNeighboursAgree(outlines.chunks.chunkAt(pondOnAStream(planet)));
}

TEST(PlanetWaterChunks, OneAtAPoleAndItsNeighboursHaveOneOutline) {
	const PlanetWater planet(makeCrossings(0.1 * kEarthMeters, 900.0F));
	Outlines		  outlines(planet);
	ChunkName		  name{.band = outlines.chunks.lastBand(), .number = 0};
	while (outlines.of(name).shores.empty()) {
		++name.number;
		ASSERT_LT(name.number, outlines.chunks.chunksIn(name.band)) << "no river by the pole";
	}
	outlines.expectNeighboursAgree(name);
}

// By the ground's own sea, which is made with waves this knows nothing of.
TEST(PlanetWaterChunks, ARiverRunsIntoTheSeaAndALakeWithNoLineAcross) {
	const auto		   world = makeSmallTiles();
	const PlanetWater  planet(world);
	const PlanetBiomes biomes(world);
	const GroundChunks chunks(planet.planet());
	for (const auto flag : {worldgen::kFlagOcean, worldgen::kFlagLake}) {
		SCOPED_TRACE(flag == worldgen::kFlagOcean ? "sea" : "lake");
		TileId tile = 0;
		while (!isRiver(*world, tile) || (world->data.flags[downstreamOf(*world, tile)] & flag) == 0) {
			++tile;
		}
		const TileId	 next = downstreamOf(*world, tile);
		const glm::dvec3 shore = glm::normalize(middleOf(*world, tile) + middleOf(*world, next));
		const ChunkName	 name = chunks.chunkAt(placeToward(planet.planet(), shore));
		const WaterNear	 water = planet.around(areaOf(chunks, name));
		ASSERT_FALSE(water.deep.empty());
		const ChunkGround ground =
			makeChunkGround({.chunks = chunks, .planet = biomes, .water = water.deep, .name = name, .wadedWater = water.waded});
		for (const WaterOutline* outline : {&ground.water, &ground.deepWater, &ground.wadedWater}) {
			expectClosedAndUncrossed(chunks.frame(name), *outline);
		}
		EXPECT_LE(ground.bytes() + GroundAnswers(chunks, ground, world::defaultSurfaceFieldParams(1)).bytes(), 3'300'000U);

		// A river that ends here does so under water that isn't its own.
		for (const RiverLine& line : water.rivers) {
			const Place& end = line.points.back().place;
			if (line.kind == RiverKind::River &&
				groundDistanceMeters(planet.planet(), chunks.frame(name).origin(), end) < areaOf(chunks, name).reachMeters - 20.0) {
				EXPECT_EQ(biomes.at(unitToward(end)).of(Biome::TemperateGrassland), 0.0F);
			}
		}
	}
}

// By a river, a lake, the sea, and a wetland, and on dry ground.
TEST(PlanetWaterChunks, TheWaterAloneIsWhatTheGroundHas) {
	const auto world = makeSmallTiles();
	for (TileId tile = 0; tile < world->grid->tileCount(); ++tile) {
		if (tile % 7 == 0 && world->data.biome[tile] == static_cast<std::uint8_t>(Biome::TemperateGrassland)) {
			world->data.biome[tile] = static_cast<std::uint8_t>(Biome::TemperateWetland);
		}
	}
	const PlanetWater  planet(world);
	const PlanetBiomes biomes(world);
	const GroundChunks chunks(planet.planet());
	int				   shores = 0;
	int				   dry = 0;
	for (std::int32_t band = chunks.firstBand(); band <= chunks.lastBand(); band += 41) {
		for (std::int32_t number = 0; number < chunks.chunksIn(band); number += 97) {
			const ChunkName		  name{.band = band, .number = number};
			const WaterNear		  water = planet.around(areaOf(chunks, name));
			const ChunkGroundArgs args{.chunks = chunks, .planet = biomes, .water = water.deep, .name = name, .wadedWater = water.waded};
			const ChunkGround	  ground = makeChunkGround(args);
			const ChunkWater	  alone = makeChunkWater(args);
			EXPECT_EQ(alone.outline.shores, ground.water.shores);
			EXPECT_EQ(alone.outline.coveredBorder, ground.water.coveredBorder);
			EXPECT_EQ(alone.outline.shoresBeyond, ground.water.shoresBeyond);
			for (std::int64_t row = ground.points.firstRow(); alone.biomes && row <= ground.points.lastRow(); row += 9) {
				ground.points.eachIn(row, [&](std::int64_t index, double, std::size_t) {
					const MeshPoint point{.row = row, .index = index};
					ASSERT_EQ(alone.biomes->at(point), ground.biomes.at(point));
				});
			}
			shores += ground.water.shores.empty() ? 0 : 1;
			dry += alone.biomes ? 0 : 1;
		}
	}
	EXPECT_GT(shores, 5);
	EXPECT_GT(dry, 5);
}

// Where a wide river comes over itself in a bend, and where lines are long for the planet they are on. What a chunk knows of
// the water past its own ends somewhere else than what its neighbour knows.
TEST(PlanetWaterChunks, NeighboursHaveOneGroundByWaterOverWater) {
	const auto expectOneGround = [](const std::shared_ptr<worldgen::GeneratedWorld>& world, ChunkName one, ChunkName other) {
		SCOPED_TRACE(::testing::Message() << "chunks " << one.band << " " << one.number << " and " << other.band << " " << other.number);
		const PlanetWater  planet(world);
		const PlanetBiomes biomes(world);
		const GroundChunks chunks(planet.planet());
		const auto		   make = [&](ChunkName name) {
			const WaterNear water = planet.around(areaOf(chunks, name));
			EXPECT_FALSE(water.deep.empty());
			return makeChunkGround({.chunks = chunks, .planet = biomes, .water = water.deep, .name = name, .wadedWater = water.waded});
		};
		const ChunkGround mine = make(one);
		const ChunkGround theirs = make(other);
		std::int64_t	  shared = 0;
		std::int64_t	  differ = 0;
		for (std::int64_t row = mine.points.firstRow(); row <= mine.points.lastRow(); ++row) {
			mine.points.eachIn(row, [&](std::int64_t index, double, std::size_t number) {
				if (theirs.points.has({.row = row, .index = index})) {
					const auto amounts = mine.amounts.begin() + static_cast<std::ptrdiff_t>(number * kGroundSurfaces.size());
					const auto others =
						theirs.amounts.begin() +
						static_cast<std::ptrdiff_t>(theirs.points.number({.row = row, .index = index}) * kGroundSurfaces.size());
					++shared;
					differ += std::equal(amounts, amounts + kGroundSurfaces.size(), others) ? 0 : 1;
				}
			});
		}
		EXPECT_GT(shared, 500);
		EXPECT_EQ(differ, 0);
	};
	expectOneGround(makeCrossings(kEarthMeters, 4'000.0F), {.band = 4338, .number = 38918}, {.band = 4338, .number = 38919});
	const auto tiny = makeWideOnTinyTiles();
	expectOneGround(tiny, {.band = 5, .number = 5}, {.band = 5, .number = 6});
	expectOneGround(tiny, {.band = 3, .number = 25}, {.band = 3, .number = 26});
}
