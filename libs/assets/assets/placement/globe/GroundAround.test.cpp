#include "GroundAround.h"

#include "PlantTestWorld.h"

#include <world/globe/BiomeContest.h>
#include <world/globe/GroundAmounts.h>
#include <world/globe/GroundSamples.test.h>
#include <world/globe/GroundSpecks.h>
#include <world/globe/GroundTestWorld.h>
#include <world/globe/WaterDepth.h>
#include <world/globe/WaterIndex.h>

#include <gtest/gtest.h>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <random>
#include <vector>

namespace assets::globe {

	using geometry::globe::Frame;
	using geometry::globe::Place;
	using geometry::globe::Planet;
	using world::Surface;
	using world::globe::ChunkGround;
	using world::globe::ChunkName;
	using world::globe::GroundAnswers;
	using world::globe::GroundChunks;

	namespace {

		// Chunks of many biomes, with two rivers through each.
		class GroundAroundTests : public ::testing::Test {
		  protected:
			GroundAroundTests()
				: planet(6'371'000'000),
				  chunks(planet),
				  biomes(test_support::makeMixed(planet)),
				  field(world::defaultSurfaceFieldParams()) {
				for (const ChunkName name : names()) {
					for (const double heading : {0.6, 2.2}) {
						const auto river = world::globe::test_support::makeRiver(
							{.planet = planet, .middle = chunks.frame(name).origin(), .lengthMeters = 900.0, .heading = heading}
						);
						water.insert(water.end(), river.begin(), river.end());
					}
				}
			}

			// One with a shore of the sea or a lake, and one by a pole.
			std::vector<ChunkName> names() const {
				const std::vector<ChunkName> samples = world::globe::testing::chunkSamples(chunks);
				const auto					 shoreFrom = [&](ChunkName name) {
					  return world::globe::test_support::nextShoreChunk(chunks, biomes, name);
				};
				return {shoreFrom(samples[2]), samples[5]};
			}

			struct Ground {
				Ground(const GroundAroundTests& of, ChunkName name)
					: ground(world::globe::makeChunkGround({.chunks = of.chunks, .planet = of.biomes, .water = of.water, .name = name})),
					  answers(of.chunks, ground, of.field),
					  around(
						  {.chunks = of.chunks,
						   .planet = of.biomes,
						   .water = of.water,
						   .wadedWater = {},
						   .ground = ground,
						   .answers = answers,
						   .field = of.field,
						   .meters = 80.0}
					  ) {}
				ChunkGround	  ground;
				GroundAnswers answers;
				GroundAround  around;
			};

			// Mud is looked for only where water is known to be near. None is left out so, wherever in the chunk.
			void expectNoMudIsPassedOver(Ground& one, ChunkName name) {
				const Frame& frame = one.around.frame();
				std::size_t	 muddy = 0;
				std::size_t	 missed = 0;
				for (double x = -300.0; x < 300.0; x += 2.9) {
					for (double y = -300.0; y < 300.0; y += 2.9) {
						const Place place = frame.toPlace(glm::dvec2(x, y));
						if (chunks.chunkAt(place) != name || one.answers.surfaceAt(place) != Surface::Mud ||
							one.answers.isInsideWater(place) || one.around.isWet(place)) {
							continue;
						}
						++muddy;
						EXPECT_TRUE(one.around.isNear(place, Surface::Mud, 0.0));
						// Two metres off it is one of the spots looked at, give or take a millimetre.
						missed += one.around.isNear(frame.toPlace(glm::dvec2(x + 2.0, y)), Surface::Mud, 2.0) ? 0 : 1;
					}
				}
				EXPECT_GT(muddy, 70U);
				EXPECT_LE(missed, 1 + muddy / 100);
			}

			// The mesh points of a chunk whose ground dropSpecks changes.
			std::vector<Place> specksIn(ChunkName name) const {
				using namespace world::globe;
				const MeshWindow   window = chunks.window(name, kBiomesBeyondMeters);
				const BiomeRegions regions = biomeRegions({.mesh = chunks.mesh(), .window = window, .planet = biomes});
				std::vector<float> depth = waterDepth(chunks.mesh(), window, water);
				for (std::size_t point = 0; point < regions.sea.size(); ++point) {
					depth[point] = std::max(depth[point], regions.sea[point]);
				}
				GroundCover cover = groundCover(
					{.mesh = chunks.mesh(), .window = window, .biomes = regions, .depth = depth, .worldSeed = biomes.world().params.seed}
				);
				const std::vector<std::uint8_t> before = cover.here;
				dropSpecks(cover, chunks.mesh(), window);
				std::vector<Place> out;
				for (std::int64_t row = window.firstRow(); row <= window.lastRow(); ++row) {
					window.eachIn(row, [&](std::int64_t index, double, std::size_t number) {
						const Place place = chunks.mesh().place({.row = row, .index = index});
						if (cover.here[number] != before[number] && chunks.chunkAt(place) == name) {
							out.push_back(place);
						}
					});
				}
				return out;
			}

			Planet									  planet;
			GroundChunks							  chunks;
			worldgen::globe::PlanetBiomes			  biomes;
			world::SurfaceFieldParams				  field;
			std::vector<geometry::globe::GroundPatch> water;
		};

		// Spots in a chunk, more of them by its border.
		std::vector<Place> spotsIn(const GroundChunks& chunks, ChunkName name, const Frame& around, double meters, int count) {
			std::mt19937	   random(3);
			const auto		   border = chunks.border(name);
			std::vector<Place> out;
			while (static_cast<int>(out.size()) < count) {
				const Place corner = chunks.mesh().place(border[random() % border.size()]);
				const auto	drawn = [&] {
					 return (static_cast<double>(random() % 10'001U) / 5000.0 - 1.0) * meters;
				};
				const double east = drawn();
				const Place	 place = around.toPlace(around.toMeters(corner) + glm::dvec2(east, drawn()));
				if (chunks.chunkAt(place) == name) {
					out.push_back(place);
				}
			}
			return out;
		}

	} // namespace

	// What a chunk finds past its border is what the chunk there finds, and what that one's ground says.
	TEST_F(GroundAroundTests, NeighboursAgreeOnTheGroundOfEither) {
		std::size_t wet = 0;
		std::size_t inSea = 0;
		std::size_t muddy = 0;
		for (const ChunkName name : names()) {
			Ground one(*this, name);
			expectNoMudIsPassedOver(one, name);
			const std::vector<ChunkName> all = chunks.neighbours(name);
			std::vector<ChunkName>		 beside = {all.front()};
			if (name.band != chunks.lastBand()) {
				beside.push_back(all[all.size() / 2]);
			}
			for (const ChunkName neighbour : beside) {
				Ground						   other(*this, neighbour);
				const world::globe::WaterIndex shores(other.around.frame(), other.ground.water);
				for (const Place& place : spotsIn(chunks, neighbour, one.around.frame(), 30.0, 900)) {
					if (one.around.metersToBorder(one.around.frame().toMeters(place)) > 60.0) {
						continue;
					}
					EXPECT_EQ(one.around.biomeAt(place), other.around.biomeAt(place));
					EXPECT_EQ(one.around.biomeAt(place), other.answers.biomeAt(place));
					const bool isWet = one.around.isWet(place);
					EXPECT_EQ(isWet, other.around.isWet(place));
					if (isWet != other.answers.isInsideWater(place)) {
						EXPECT_LE(shores.metersToShore(other.around.frame().toMeters(place), 1.0), 0.03) << "only thinning moves a shore";
					}
					wet += isWet ? 1 : 0;
					inSea += isWet && world::isBiomeWater(one.around.biomeAt(place)) ? 1 : 0;
					EXPECT_EQ(isWet, one.around.isNear(place, Surface::Water, 0.0));
					for (const double meters : {0.0, 2.0}) {
						const bool isNear = one.around.isNear(place, Surface::Mud, meters);
						EXPECT_EQ(isNear, other.around.isNear(place, Surface::Mud, meters));
						if (meters == 0.0 && !isWet) {
							EXPECT_EQ(isNear, other.answers.surfaceAt(place) == Surface::Mud);
							EXPECT_TRUE(one.around.isNear(place, *other.answers.surfaceAt(place), 0.0));
						}
						muddy += isNear ? 1 : 0;
					}
				}
			}
		}
		EXPECT_GT(inSea, 100U);
		EXPECT_GT(wet - inSea, 20U);
		EXPECT_GT(muddy, 30U);
	}

	// The ground that a chunk makes for itself past its border has lost its specks, as the one kept there has.
	TEST_F(GroundAroundTests, NoSpeckIsLeftPastABorder) {
		constexpr double kAskedMeters = 60.0;
		std::size_t		 specks = 0;
		for (const ChunkName name : names()) {
			Ground one(*this, name);
			for (const ChunkName neighbour : chunks.neighbours(name)) {
				const Ground other(*this, neighbour);
				for (const Place& place : specksIn(neighbour)) {
					if (one.around.metersToBorder(one.around.frame().toMeters(place)) > kAskedMeters || one.around.isWet(place)) {
						continue;
					}
					++specks;
					EXPECT_TRUE(one.around.isNear(place, *other.answers.surfaceAt(place), 0.0));
				}
			}
		}
		EXPECT_GT(specks, 20U);
	}

} // namespace assets::globe
