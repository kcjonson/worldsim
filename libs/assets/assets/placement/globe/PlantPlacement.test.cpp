#include "PlantPlacement.h"

#include "PlantTestWorld.h"
#include "PlantTraits.h"

#include "assets/AssetRegistry.h"
#include "assets/AssetRegistry.test.h"

#include <cedar/vector/Types.h>
#include <world/generation/GroveShape.h>
#include <world/globe/GroundSamples.test.h>

#include <glm/geometric.hpp>

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <iterator>
#include <map>
#include <memory>
#include <numbers>
#include <optional>
#include <random>
#include <set>
#include <string>
#include <thread>
#include <utility>
#include <vector>

namespace assets::globe {

	using geometry::globe::groundDistanceMeters;
	using geometry::globe::Place;
	using geometry::globe::Planet;
	using test_support::plantDef;
	using test_support::PlantWorld;
	using test_support::relationTo;
	using world::globe::ChunkName;
	using world::globe::PlantCells;
	using world::globe::testing::chunkSamples;

	namespace {

		class PlantPlacementTests : public ::testing::Test {
		  protected:
			void SetUp() override { AssetRegistry::Get().clear(); }
			void TearDown() override { AssetRegistry::Get().clear(); }

			static void add(const test_support::PlantArgs& plant) { AssetRegistry::Get().registerTestDefinition(plantDef(plant)); }
		};

		const Planet kSmall(637'100'000);
		const Planet kEarth(6'371'000'000);

		// What stands within a kilometre or so of a place, found by cells of ground.
		class Standing {
		  public:
			Standing(const PlantWorld& on, const Place& middle)
				: planet(on.round),
				  frame(on.round, middle),
				  cells(static_cast<std::size_t>(kSide * kSide)) {}

			void add(const Place& place) {
				const glm::dvec2 at = frame.toMeters(place);
				cells[cellOf(at.x, at.y)].push_back({place, at});
			}

			// Those within so many metres, itself aside. The cells are 20 m.
			std::vector<Place> near(const Place& place, double meters) const {
				std::vector<Place> out;
				visitNear(place, meters, [&](const Place& other) {
					out.push_back(other);
					return false;
				});
				return out;
			}
			bool isAnyNear(const Place& place, double meters) const {
				return visitNear(place, meters, [](const Place& /*other*/) { return true; });
			}

		  private:
			struct Entry {
				Place	   place;
				glm::dvec2 at;
			};
			static constexpr int	kSide = 160;
			static constexpr double kCellMeters = 20.0;

			static std::size_t cellOf(double x, double y) {
				const auto across = [](double meters) {
					return std::clamp(static_cast<int>(std::floor(meters / kCellMeters)) + kSide / 2, 1, kSide - 2);
				};
				return static_cast<std::size_t>(across(y) * kSide + across(x));
			}
			// Until `isEnough` answers that it is.
			template <typename Visit>
			bool visitNear(const Place& place, double meters, const Visit& isEnough) const {
				const glm::dvec2 at = frame.toMeters(place);
				const auto		 middle = static_cast<int>(cellOf(at.x, at.y));
				const double	 most = (meters + 0.1) * (meters + 0.1);
				for (int cell = 0; cell < 9; ++cell) {
					for (const Entry& entry : cells[static_cast<std::size_t>(middle + (cell / 3 - 1) * kSide + cell % 3 - 1)]) {
						const double east = entry.at.x - at.x;
						const double south = entry.at.y - at.y;
						if (east * east + south * south < most && entry.place != place &&
							groundDistanceMeters(planet, place, entry.place) <= meters && isEnough(entry.place)) {
							return true;
						}
					}
				}
				return false;
			}
			Planet							planet;
			geometry::globe::Frame			frame;
			std::vector<std::vector<Entry>> cells;
		};

		std::set<Place> placesOf(const std::vector<PlacedPlant>& plants, std::uint32_t kind) {
			std::set<Place> out;
			for (const PlacedPlant& plant : plants) {
				if (plant.kind == kind) {
					EXPECT_TRUE(out.insert(plant.place).second) << "two in one place";
				}
			}
			return out;
		}

		// Three chunks round a place where they meet, each with its plants made on its own, and what of their ground is known
		// whole: all that is within 30 m of a spot is in one of them. So the borders between them are looked at, and corners.
		class Corner {
		  public:
			Corner(const PlantWorld& world, ChunkName name)
				: on(world),
				  middle(cornerOf(world, name)),
				  frame(world.round, middle) {
				for (const ChunkName chunk : chunksAround(world, frame, glm::dvec2(0.0))) {
					chunks.push_back(chunk);
					for (const PlacedPlant& plant : world.place(chunk)) {
						EXPECT_EQ(world.allChunks.chunkAt(plant.place), chunk);
						EXPECT_EQ(placeOf(world.allChunks.frame(chunk), plant.micrometers), plant.place);
						EXPECT_TRUE(byKey.emplace(plant.key, plant).second) << "a plant is there twice";
					}
				}
				EXPECT_GE(chunks.size(), 3U);
			}

			bool isKnown(const Place& place) const {
				const glm::ivec2 cell = glm::floor(frame.toMeters(place) / kCellMeters);
				const auto [known, isNew] = knownCells.try_emplace({cell.x, cell.y}, false);
				if (isNew) {
					const std::set<ChunkName> there = chunksAround(on, frame, (glm::dvec2(cell) + 0.5) * kCellMeters);
					known->second =
						std::ranges::all_of(there, [&](ChunkName chunk) { return std::ranges::find(chunks, chunk) != chunks.end(); });
				}
				return known->second;
			}

			std::set<Place> placesOf(const std::string& kind) const {
				std::set<Place>		out;
				const std::uint32_t wanted = on.kindOf(kind);
				for (const auto& [key, plant] : byKey) {
					if (plant.kind == wanted) {
						EXPECT_TRUE(out.insert(plant.place).second) << "two in one place";
					}
				}
				return out;
			}
			Standing standing(const std::string& kind) const {
				Standing out(on, middle);
				std::ranges::for_each(placesOf(kind), [&](const Place& place) { out.add(place); });
				return out;
			}
			// Those that may grow something where the chance is `most`.
			std::vector<PlantCells::Spot> knownSpots(const std::string& kind, float most) const {
				std::vector<PlantCells::Spot> out;
				for (const ChunkName chunk : chunks) {
					std::ranges::copy_if(on.spots(kind, chunk), std::back_inserter(out), [&](const PlantCells::Spot& spot) {
						return spot.chance < static_cast<double>(most) && isKnown(spot.place);
					});
				}
				return out;
			}

			const PlantWorld&					 on;
			Place								 middle;
			geometry::globe::Frame				 frame;
			std::vector<ChunkName>				 chunks;
			std::map<std::uint64_t, PlacedPlant> byKey;

		  private:
			static constexpr double kKnownMeters = 30.0;
			static constexpr double kCellMeters = 16.0;

			static std::set<ChunkName> chunksAround(const PlantWorld& world, const geometry::globe::Frame& frame, const glm::dvec2& at) {
				std::set<ChunkName> out;
				for (int east = -1; east <= 1; ++east) {
					for (int south = -1; south <= 1; ++south) {
						const glm::dvec2 off = glm::dvec2(east, south) * (kKnownMeters + 0.5 * kCellMeters);
						out.insert(world.allChunks.chunkAt(frame.toPlace(at + off)));
					}
				}
				return out;
			}
			// Of a pole's chunks, the pole.
			static Place cornerOf(const PlantWorld& world, ChunkName name) {
				const auto& mesh = world.allChunks.mesh();
				if (name.band == world.allChunks.lastBand()) {
					return mesh.place({.row = mesh.rows().northPole(), .index = 0});
				}
				const geometry::globe::Frame frame = world.allChunks.frame(name);
				for (const world::globe::MeshPoint& point : world.allChunks.border(name)) {
					const Place place = mesh.place(point);
					if (chunksAround(world, geometry::globe::Frame(world.round, place), glm::dvec2(0.0)).size() >= 3) {
						return place;
					}
				}
				ADD_FAILURE() << "no corner";
				return frame.origin();
			}
			mutable std::map<std::pair<int, int>, bool> knownCells;
		};

		constexpr int	kClumpSize = 30;
		constexpr float kClumpRadius = 25.0F;
		constexpr float kSpacing = 9.0F;
		constexpr float kFar = 19.0F;
		constexpr float kLonerChance = 0.6F;
		constexpr float kHermitChance = 0.2F;
		constexpr float kWideChance = 0.02F;

		std::vector<test_support::PlantArgs> madeUpPlants() {
			using enum RelationshipKind;
			const ClumpingParams few{.clumpSizeMin = 6, .clumpSizeMax = 6, .clumpRadiusMin = 7.0F, .clumpRadiusMax = 7.0F};
			return {
				{.name = "Loner", .chance = kLonerChance, .relationships = {relationTo(Avoids, "", 6.0F, 0.0F)}},
				// Further than the 15 m of today's rocks.
				{.name = "Hermit", .chance = kHermitChance, .relationships = {relationTo(Avoids, "", kFar, 0.0F)}},
				{.name = "Wide",
				 .distribution = Distribution::Clumped,
				 .chance = kWideChance,
				 .clumping =
					 {.clumpSizeMin = kClumpSize,
					  .clumpSizeMax = kClumpSize,
					  .clumpRadiusMin = kClumpRadius,
					  .clumpRadiusMax = kClumpRadius}},
				{.name = "First", .chance = 0.06F},
				{.name = "Likes", .chance = 0.15F, .relationships = {relationTo(Affinity, "First", 5.0F, 2.0F)}},
				{.name = "Needs", .chance = 0.35F, .relationships = {relationTo(Requires, "First", 5.0F, 1.0F)}},
				{.name = "Shuns", .chance = 0.3F, .relationships = {relationTo(Avoids, "First", 5.0F, 0.25F)}},
				// Of a kind that comes later it takes no notice, as today.
				{.name = "Early", .chance = 0.2F, .relationships = {relationTo(Avoids, "First", 5.0F, 0.0F)}},
				// A clump's plants count where they stand, not from its middle.
				{.name = "Clump", .distribution = Distribution::Clumped, .chance = 0.02F, .clumping = few},
				{.name = "Wary", .chance = 0.3F, .relationships = {relationTo(Avoids, "Clump", 5.0F, 0.0F)}},
				{.name = "NeedingClump",
				 .distribution = Distribution::Clumped,
				 .chance = 0.2F,
				 .clumping = few,
				 .relationships = {relationTo(Requires, "First", 4.0F, 1.0F)}},
				{.name = "Tree", .distribution = Distribution::Spaced, .chance = 0.4F, .minDistance = kSpacing},
			};
		}

		// Spots at any density, thinned so that no two are within reach: with all of them given their chance, one is empty only
		// where another stands near. So a plant that its neighbour doesn't have, or has twice, or a strip with none, shows.
		void expectThickAndApart(const Corner& corner, const std::string& kind, float chance, double meters) {
			const std::set<Place> standing = corner.placesOf(kind);
			const Standing		  near = corner.standing(kind);
			std::size_t			  count = 0;
			for (const PlantCells::Spot& spot : corner.knownSpots(kind, chance)) {
				const bool stands = standing.contains(spot.place);
				count += stands ? 1 : 0;
				EXPECT_EQ(!near.isAnyNear(spot.place, meters), stands) << kind << (stands ? " stands too near" : " leaves room");
			}
			EXPECT_GT(count, 200U) << kind;
		}

		// Every clump has all its plants, whichever chunks they stand in.
		void expectWholeClumps(const Corner& corner) {
			std::size_t clumps = 0;
			std::size_t over = 0;
			double		furthest = 0.0;
			for (const PlantCells::Spot& spot : corner.knownSpots("Wide", kWideChance)) {
				++clumps;
				std::set<ChunkName> in;
				for (std::uint64_t member = 1; member <= kClumpSize; ++member) {
					const auto found = corner.byKey.find(draws::combine(spot.roll, member));
					ASSERT_TRUE(found != corner.byKey.end()) << "a clump is cut off";
					in.insert(corner.on.allChunks.chunkAt(found->second.place));
					furthest = std::max(furthest, groundDistanceMeters(corner.on.round, spot.place, found->second.place));
				}
				over += in.size() > 1 ? 1 : 0;
			}
			EXPECT_GT(clumps, 50U);
			EXPECT_GT(over, 5U);
			EXPECT_LE(furthest, kRoundOfSquare * static_cast<double>(kClumpRadius) + 0.001);
			EXPECT_GT(furthest, kRoundOfSquare * static_cast<double>(kClumpRadius) - 1.0);
		}

		// What a relation makes of a chance is worked out here from the spots alone, and the plants have to be just those.
		void expectChances(const Corner& corner) {
			struct Rule {
				std::string name;
				std::string other;
				float		alone;
				float		near;
			};
			for (const Rule& rule : {
					 Rule{"First", "First", 0.06F, 0.06F},
					 Rule{"Likes", "First", 0.15F, 0.3F},
					 Rule{"Needs", "First", 0.0F, 0.35F},
					 Rule{"Shuns", "First", 0.3F, 0.075F},
					 Rule{"Early", "First", 0.2F, 0.2F},
					 Rule{"Wary", "Clump", 0.3F, 0.0F},
				 }) {
				const Standing		  other = corner.standing(rule.other);
				const std::set<Place> standing = corner.placesOf(rule.name);
				std::size_t			  count = 0;
				for (const PlantCells::Spot& spot : corner.knownSpots(rule.name, std::max(rule.alone, rule.near))) {
					const float chance = other.isAnyNear(spot.place, 5.0) ? rule.near : rule.alone;
					const bool	stands = standing.contains(spot.place);
					EXPECT_EQ(spot.chance < static_cast<double>(chance), stands) << rule.name;
					count += stands ? 1 : 0;
				}
				EXPECT_GT(count, 150U) << rule.name;
			}
			// Each plant of a clump needs it near, not the clump's middle alone.
			const Standing first = corner.standing("First");
			std::size_t	   needing = 0;
			for (const Place& place : corner.placesOf("NeedingClump")) {
				if (corner.isKnown(place)) {
					++needing;
					EXPECT_TRUE(first.isAnyNear(place, 4.0));
				}
			}
			EXPECT_GT(needing, 200U);
		}

		struct Counts {
			std::size_t closer = 0;
			std::size_t apart = 0;
		};
		// Those that keep a distance come closer in thickets alone.
		Counts expectSpaced(const Corner& corner) {
			const world::globe::Groves groves(corner.on.allChunks.mesh().rows().radiusMeters(), corner.on.biomes.world().params.seed);
			const auto				   thicketAt = [&](const Place& at) {
				return static_cast<double>(world::grove::thicketWeight(groves.standAt(glm::dvec3(directionOf(at)))));
			};
			const Standing trees = corner.standing("Tree");
			Counts		   out;
			for (const Place& place : corner.placesOf("Tree")) {
				for (const Place& other : trees.near(place, static_cast<double>(kSpacing) + 0.5)) {
					const double meters = groundDistanceMeters(corner.on.round, place, other);
					if (meters >= static_cast<double>(kSpacing)) {
						++out.apart;
						continue;
					}
					++out.closer;
					const double tighten =
						static_cast<double>(world::grove::kThicketTighten) * std::max(thicketAt(place), thicketAt(other));
					EXPECT_GE(meters, static_cast<double>(kSpacing) * (1.0 - tighten) - 1.0e-3);
				}
			}
			return out;
		}

	} // namespace

	// All the rules on plain ground, where three chunks meet: at the equator, 60 degrees, 51 km from a pole, and a pole, on
	// planets of three sizes.
	TEST_F(PlantPlacementTests, EveryRuleHoldsOverBorders) {
		std::ranges::for_each(madeUpPlants(), add);
		struct At {
			Planet		planet;
			std::size_t sample;
		};
		const Planet kLarge = world::globe::testing::planets().back();
		Counts		 counts;
		for (const At& at : {At{kLarge, 0}, At{kSmall, 2}, At{kEarth, 4}, At{kSmall, 5}}) {
			const PlantWorld on(at.planet, worldgen::Biome::TemperateGrassland);
			const Corner	 corner(on, chunkSamples(on.allChunks)[at.sample]);
			if (at.sample == 0) {
				EXPECT_TRUE(on.place(corner.chunks[0]) == on.placeOnWhole(corner.chunks[0]));
			}
			SCOPED_TRACE("radius " + std::to_string(at.planet.radiusMillimeters()) + ", sample " + std::to_string(at.sample));
			expectThickAndApart(corner, "Loner", kLonerChance, 6.0);
			expectThickAndApart(corner, "Hermit", kHermitChance, static_cast<double>(kFar));
			expectWholeClumps(corner);
			expectChances(corner);
			const Counts here = expectSpaced(corner);
			counts.closer += here.closer;
			counts.apart += here.apart;
		}
		EXPECT_GT(counts.closer, 20U);
		EXPECT_GT(counts.apart, 1'000U);
	}

	namespace {

		// Lands and seas of every kind side by side, a river through each chunk that is asked for, and a brook that is waded.
		std::unique_ptr<PlantWorld> patchedWorld(const Planet& planet) {
			auto on = std::make_unique<PlantWorld>(planet, test_support::makeMixed(planet));
			for (const ChunkName name : {chunkSamples(on->allChunks)[2], chunkSamples(on->allChunks)[5]}) {
				const Place								  middle = on->allChunks.frame(name).origin();
				std::vector<geometry::globe::GroundPatch> river =
					world::globe::test_support::makeRiver({.planet = planet, .middle = middle, .lengthMeters = 700.0});
				std::vector<geometry::globe::GroundPatch> brook = world::globe::test_support::makeRiver(
					{.planet = planet, .middle = middle, .lengthMeters = 700.0, .widthMeters = 1.5, .heading = 2.0}
				);
				on->water.insert(on->water.end(), river.begin(), river.end());
				on->wadedWater.insert(on->wadedWater.end(), brook.begin(), brook.end());
			}
			return on;
		}

		void addMixedPlants() {
			auto& registry = AssetRegistry::Get();
			registry.registerTestDefinition(plantDef(
				{.name = "Bank",
				 .chance = 0.6F,
				 .near = "Mud",
				 .nearMeters = 1.0F,
				 .relationships = {relationTo(RelationshipKind::Avoids, "", 3.0F, 0.0F)}}
			));
			registry.registerTestDefinition(plantDef(
				{.name = "Clump",
				 .distribution = Distribution::Clumped,
				 .chance = 0.05F,
				 .clumping = {.clumpSizeMin = 3, .clumpSizeMax = 9, .clumpRadiusMin = 1.0F, .clumpRadiusMax = 4.0F},
				 .relationships = {
					 relationTo(RelationshipKind::Affinity, "", 3.0F, 1.5F), relationTo(RelationshipKind::Avoids, "Bank", 4.0F, 0.3F)
				 }}
			));
			registry.registerTestDefinition(plantDef(
				{.name = "Tree",
				 .distribution = Distribution::Spaced,
				 .chance = 0.6F,
				 .minDistance = 6.0F,
				 .relationships = {relationTo(RelationshipKind::Avoids, "Clump", 3.0F, 0.4F)}}
			));
		}

	} // namespace

	// The same bits whichever chunk is made first, by however many threads at once, with the water given in another order.
	// And along the water, over borders where rivers run into the next chunk and biomes change, each keeps to its own ground.
	TEST_F(PlantPlacementTests, AChunkIsTheSameInAnyOrderAndKeepsToItsGround) {
		addMixedPlants();
		const std::unique_ptr<PlantWorld>			  on = patchedWorld(kEarth);
		const ChunkName								  first = chunkSamples(on->allChunks)[2];
		const ChunkName								  pole = chunkSamples(on->allChunks)[5];
		std::vector<ChunkName>						  names{first, on->allChunks.neighbours(first).front(), pole};
		std::map<ChunkName, std::vector<PlacedPlant>> expected;
		std::size_t									  count = 0;
		std::size_t									  onBanks = 0;
		std::size_t									  sunk = 0;
		for (const ChunkName name : names) {
			const PlantWorld::Ground	 ground(*on, name);
			std::vector<PlacedPlant>&	 plants = expected[name];
			const geometry::globe::Frame frame = on->allChunks.frame(name);
			Standing					 banks(*on, frame.origin());
			std::set<std::uint64_t>		 keys;
			plants = on->placement->place(on->argsOf(ground));
			count += plants.size();
			for (const PlacedPlant& plant : plants) {
				keys.insert(plant.key);
				EXPECT_FALSE(ground.answers.isInsideWater(plant.place));
				if (plant.kind == on->kindOf("Bank")) {
					// Mud is 4 m wide at most.
					EXPECT_LE(ground.answers.metersToWater(plant.place, 20.0), 6.5) << name.band << " " << name.number;
					EXPECT_FALSE(banks.isAnyNear(plant.place, 3.0));
					banks.add(plant.place);
					++onBanks;
				}
			}
			// None of a clump that would start in water comes ashore. The first centimetres are the shore's own.
			for (const PlantCells::Spot& spot : on->spots("Clump", name)) {
				if (spot.chance >= 0.075) {
					continue; // none starts there even with its own near
				}
				const auto isDeepAt = [&](const glm::dvec2& off) {
					return ground.answers.isInsideWater(frame.toPlace(frame.toMeters(spot.place) + off));
				};
				if (isDeepAt({0.1, 0.0}) && isDeepAt({-0.1, 0.0}) && isDeepAt({0.0, 0.1}) && isDeepAt({0.0, -0.1})) {
					++sunk;
					for (std::uint64_t member = 1; member <= 9; ++member) {
						EXPECT_FALSE(keys.contains(draws::combine(spot.roll, member)));
					}
				}
			}
		}
		EXPECT_GT(count, 500U);
		EXPECT_GT(onBanks, 50U);
		EXPECT_GT(sunk, 20U);

		std::mt19937 shuffle(7);
		std::shuffle(on->water.begin(), on->water.end(), shuffle);
		std::shuffle(on->wadedWater.begin(), on->wadedWater.end(), shuffle);
		std::ranges::reverse(names);
		std::vector<std::vector<PlacedPlant>> made(names.size());
		std::vector<std::thread>			  threads;
		for (std::size_t i = 0; i < names.size(); ++i) {
			threads.emplace_back([&, i] { made[i] = on->place(names[i]); });
		}
		std::ranges::for_each(threads, &std::thread::join);
		for (std::size_t i = 0; i < names.size(); ++i) {
			EXPECT_TRUE(made[i] == expected[names[i]]) << "chunk " << names[i].band << " " << names[i].number;
		}
	}

	// A lake lies past what a chunk's ground needs to know of, but not past what its plants go by: where one of them can't
	// stand in the lake, another does nearer the border, and so on into the chunk. The chunks on both sides have to agree.
	TEST_F(PlantPlacementTests, ALakePastTheBorderCountsOnBothSides) {
		constexpr float	 kChance = 0.3F;
		constexpr double kApart = 40.0;
		add(
			{.name = "Recluse",
			 .chance = kChance,
			 .relationships = {relationTo(RelationshipKind::Avoids, "", static_cast<float>(kApart), 0.0F)}}
		);
		PlantWorld					 on(kEarth, worldgen::Biome::TemperateGrassland);
		const ChunkName				 name{.band = 3, .number = 4};
		const geometry::globe::Frame frame = on.allChunks.frame(name);
		double						 shore = 0.0;
		for (const world::globe::MeshPoint& point : on.allChunks.border(name)) {
			shore = std::max(shore, glm::length(frame.toMeters(on.allChunks.mesh().place(point))));
		}
		shore += world::globe::kChunkWaterMeters + 2.0;
		constexpr int kPieces = 96;
		for (int piece = 0; piece < kPieces; ++piece) {
			const auto at = [&](int side, double meters) {
				const double way = 2.0 * std::numbers::pi * side / kPieces;
				return frame.toPlace(meters * glm::dvec2(std::cos(way), std::sin(way)));
			};
			const double far = shore + 60.0;
			on.water.push_back({.loops = {{at(piece + 1, far), at(piece, far), at(piece, shore), at(piece + 1, shore)}}});
		}

		std::vector<ChunkName> chunks = on.allChunks.neighbours(name);
		chunks.push_back(name);
		std::map<ChunkName, std::vector<PlacedPlant>> made;
		std::vector<Place>							  standing;
		for (const ChunkName chunk : chunks) {
			made[chunk] = on.place(chunk);
			std::ranges::transform(made[chunk], std::back_inserter(standing), &PlacedPlant::place);
		}
		EXPECT_TRUE(on.place(chunks.front()) == made[chunks.front()]);

		const std::set<Place> own = placesOf(made[name], 0);
		EXPECT_GT(own.size(), 50U);
		for (const PlantCells::Spot& spot : on.spots("Recluse", name)) {
			if (spot.chance < static_cast<double>(kChance)) {
				const bool isTaken = std::ranges::any_of(standing, [&](const Place& place) {
					return place != spot.place && groundDistanceMeters(on.round, spot.place, place) <= kApart;
				});
				EXPECT_EQ(own.contains(spot.place), !isTaken);
			}
		}
	}

	namespace {

		GroundAround::Args aroundArgs(const PlantWorld& on, const PlantWorld::Ground& ground) {
			return {
				.chunks = on.allChunks,
				.planet = on.biomes,
				.water = on.water,
				.wadedWater = on.wadedWater,
				.ground = ground.ground,
				.answers = ground.answers,
				.field = on.field
			};
		}

		constexpr double kReachIn = 100.0;

		// The first in its band from a chunk on that is grassland all through, and for as far past the border as it knows the
		// biomes, with woods a little further. Few are, and to tell takes a chunk's ground, so the test starts from such a
		// chunk, and the search stops at once.
		std::optional<ChunkName> grassBesideWoods(const PlantWorld& on, ChunkName from) {
			constexpr auto kWoods = world::Biome::TemperateDeciduousForest;
			for (std::int32_t number = from.number; number < on.allChunks.chunksIn(from.band); ++number) {
				const ChunkName				 name{.band = from.band, .number = number};
				const geometry::globe::Frame frame = on.allChunks.frame(name);
				// Where woods hold more than about a third, some may stand.
				const auto shareRound = [&](double meters) {
					float most = 0.0F;
					for (int way = 0; way < 16; ++way) {
						const double angle = way * std::numbers::pi / 8.0;
						const Place	 at = frame.toPlace(meters * glm::dvec2(std::cos(angle), std::sin(angle)));
						most = std::max(most, on.biomes.at(glm::normalize(glm::dvec3(directionOf(at)))).of(kWoods));
					}
					return most;
				};
				if (shareRound(250.0) > 0.4F || shareRound(400.0) < 0.35F) {
					continue;
				}
				const PlantWorld::Ground ground(on, name);
				if (!ground.ground.biomes.isOne() || ground.ground.biomes.first() != world::Biome::TemperateGrassland) {
					continue;
				}
				GroundAround							   around(aroundArgs(on, ground));
				const std::vector<world::globe::MeshPoint> border = on.allChunks.border(name);
				for (std::size_t i = 0; i < border.size(); i += 32) {
					const glm::dvec2 at = frame.toMeters(on.allChunks.mesh().place(border[i]));
					if (around.biomeAt(frame.toPlace(at * (1.0 + 0.6 * kReachIn / glm::length(at)))) == kWoods) {
						return name;
					}
				}
			}
			return std::nullopt;
		}

	} // namespace

	// What grows in another biome alone, further off than a chunk of one biome knows of others, still has its clumps reach in
	// and its say.
	TEST_F(PlantPlacementTests, AnotherBiomesPlantsReachIntoAChunkOfOne) {
		constexpr auto	kWoods = world::Biome::TemperateDeciduousForest;
		constexpr int	kMembers = 40;
		constexpr float kBroadChance = 0.03F;
		constexpr float kWaryChance = 0.5F;
		add(
			{.name = "Broad",
			 .distribution = Distribution::Clumped,
			 .chance = kBroadChance,
			 .clumping =
				 {.clumpSizeMin = kMembers,
				  .clumpSizeMax = kMembers,
				  .clumpRadiusMin = static_cast<float>(kReachIn),
				  .clumpRadiusMax = static_cast<float>(kReachIn)},
			 .only = kWoods}
		);
		add({.name = "First", .chance = 0.05F, .only = kWoods});
		add(
			{.name = "Wary",
			 .chance = kWaryChance,
			 .relationships = {relationTo(RelationshipKind::Avoids, "First", static_cast<float>(kReachIn), 0.0F)}}
		);
		const PlantWorld				   on(kSmall, world::globe::test_support::makeWorld(kSmall, 64, [](worldgen::TileId tile) {
								  return (tile * 2'654'435'761U >> 8U) % 2U == 0U ? worldgen::Biome::TemperateGrassland
																								  : worldgen::Biome::TemperateDeciduousForest;
							  }));
		std::size_t reachedIn = 0;
		std::size_t keptOff = 0;
		const std::optional<ChunkName> besideWoods = grassBesideWoods(on, {.band = 60, .number = 2316});
		ASSERT_TRUE(besideWoods);
		const ChunkName name = *besideWoods;
		std::map<std::uint64_t, ChunkName> in;
		std::vector<Place>				   first;
		std::vector<ChunkName>			   chunks = on.allChunks.neighbours(name);
		chunks.push_back(name);
		for (const ChunkName chunk : chunks) {
			for (const PlacedPlant& plant : on.place(chunk)) {
				in.emplace(plant.key, chunk);
				if (plant.kind == on.kindOf("First")) {
					first.push_back(plant.place);
				}
			}
		}
		const geometry::globe::Frame frame = on.allChunks.frame(name);
		double						 furthest = 0.0;
		for (const world::globe::MeshPoint& point : on.allChunks.border(name)) {
			furthest = std::max(furthest, glm::length(frame.toMeters(on.allChunks.mesh().place(point))));
		}
		for (const ChunkName chunk : chunks) {
			for (const PlantCells::Spot& spot : on.spots("Broad", chunk)) {
				// Of a clump any further off, some can be in a chunk that isn't looked at.
				if (spot.chance >= static_cast<double>(kBroadChance) ||
					glm::length(frame.toMeters(spot.place)) > furthest + kRoundOfSquare * kReachIn) {
					continue;
				}
				int	 members = 0;
				bool isInside = false;
				for (std::uint64_t member = 1; member <= kMembers; ++member) {
					const auto found = in.find(draws::combine(spot.roll, member));
					members += found != in.end() ? 1 : 0;
					isInside = isInside || (found != in.end() && found->second == name);
				}
				reachedIn += isInside ? 1 : 0;
				EXPECT_TRUE(members == 0 || members == kMembers) << "a clump is cut off";
			}
		}
		for (const PlantCells::Spot& spot : on.spots("Wary", name)) {
			if (spot.chance < static_cast<double>(kWaryChance)) {
				const bool isKeptOff = std::ranges::any_of(first, [&](const Place& place) {
					return groundDistanceMeters(on.round, spot.place, place) <= kReachIn;
				});
				keptOff += isKeptOff ? 1 : 0;
				EXPECT_EQ(in.contains(spot.roll), !isKeptOff);
			}
		}
		EXPECT_GE(reachedIn, 3U);
		EXPECT_GT(keptOff, 20U);
	}

	// A chunk's shores are thinned, which takes some over a plant that stood by them.
	TEST_F(PlantPlacementTests, NothingStandsWhereAThinnedShoreCameOver) {
		add({.name = "Lawn", .chance = 1.0F, .spotMeters = 1});
		PlantWorld					 on(kEarth, worldgen::Biome::TemperateGrassland);
		const ChunkName				 name = chunkSamples(on.allChunks)[2];
		const geometry::globe::Frame frame = on.allChunks.frame(name);
		// Canals from west to east with winding banks, whose corners are near enough together for thinning to leave some out.
		constexpr double kStep = 0.5;
		constexpr int	 kStretch = 48;
		for (double canal = -240.0; canal <= 240.0; canal += 40.0) {
			const auto bankAt = [&](int step, double off) {
				const double east = step * kStep;
				return frame.toPlace(glm::dvec2(east, canal + off + 3.0 * std::sin(east / 12.0)));
			};
			for (int from = -14 * kStretch; from < 14 * kStretch; from += kStretch) {
				geometry::globe::GroundPatch patch{.loops = {{}}};
				for (int step = from; step <= from + kStretch; ++step) {
					patch.loops.front().push_back(bankAt(step, 5.0));
				}
				for (int step = from + kStretch; step >= from; --step) {
					patch.loops.front().push_back(bankAt(step, -5.0));
				}
				on.water.push_back(std::move(patch));
			}
		}
		const PlantWorld::Ground ground(on, name);
		GroundAround			 around(aroundArgs(on, ground));
		const std::set<Place>	 standing = placesOf(on.placement->place(on.argsOf(ground)), 0);
		std::size_t				 cameOver = 0;
		for (const PlantCells::Spot& spot : on.spots("Lawn", name)) {
			const bool isUnder = ground.answers.isInsideWater(spot.place);
			const bool isWet = around.isWet(spot.place);
			EXPECT_EQ(standing.contains(spot.place), !isUnder && !isWet);
			cameOver += isUnder && !isWet ? 1 : 0;
		}
		EXPECT_GT(cameOver, 5U);
	}

	// Each platform draws the game's trees with last bits of its own. No crown is so near the edge of a step that those take
	// it over: where one is, another number of variants, or another shape, moves it.
	TEST_F(PlantPlacementTests, NoShippedCrownLiesByTheEdgeOfAStep) {
		constexpr float kLastBits = 4.0e-6F; // some, at a few metres
		EXPECT_EQ(steppedCrown(2.0F - kLastBits), 2.0F);
		EXPECT_EQ(steppedCrown(2.0F + kLastBits), 2.0F);

		ASSERT_TRUE(test_support::loadShippedPlants());
		auto&		registry = AssetRegistry::Get();
		std::size_t crowns = 0;
		for (const std::string& defName : registry.getDefinitionNames()) {
			const AssetDefinition& def = *registry.getDefinition(defName);
			if (def.placement.crownSpacing <= 0.0F) {
				continue;
			}
			for (std::size_t ageClass = 0; ageClass < def.ageClasses.size(); ++ageClass) {
				for (std::uint32_t variant = 0; variant < def.ageClasses[ageClass].variants; ++variant) {
					const cedar::TessellatedMesh* mesh = registry.getTemplate(registry.templateId(
						defName, {.ageClass = static_cast<std::uint8_t>(ageClass), .variant = static_cast<std::uint16_t>(variant)}
					));
					ASSERT_NE(mesh, nullptr);
					const float radius = crownRadius(*mesh);
					EXPECT_EQ(steppedCrown(radius - kLastBits), steppedCrown(radius + kLastBits))
						<< defName << ", age class " << ageClass << ", variant " << variant << ": " << radius;
					++crowns;
				}
			}
		}
		EXPECT_GT(crowns, 10U);
	}

	// Trees of two kinds and two ages: none nearer another than their crowns allow, over borders too, and closer only in
	// thickets.
	TEST_F(PlantPlacementTests, CrownsKeepApartAcrossBorders) {
		auto&				  registry = AssetRegistry::Get();
		constexpr float		  spacing = 0.7F;
		const TempAssetFolder folder;
		folder.write("gen.lua", R"(
local radius = (ageClass == "mature" and 1.8 or 0.9) + 0.5 * variantIndex
local p = Path()
p:addVertex(-radius, -radius) p:addVertex(radius, -radius) p:addVertex(radius, radius) p:addVertex(-radius, radius)
asset:addPath(p)
)");
		for (const std::string name : {"Broad", "Slim"}) {
			folder.write(name + ".xml", R"(<AssetDefinitions><AssetDef>
  <defName>)" + name + R"(</defName>
  <assetType>procedural</assetType>
  <generator><scriptPath>gen.lua</scriptPath></generator>
  <ageClasses>
    <ageClass name="sapling" weight="0.25" variants="2"/>
    <ageClass name="mature" weight="0.75" variants="2"/>
  </ageClasses>
</AssetDef></AssetDefinitions>)");
			ASSERT_TRUE(registry.loadDefinitions((folder.root / (name + ".xml")).string(), AssetChecks::Game));
			AssetDefinition tree = *registry.getDefinition(name);
			ASSERT_EQ(tree.ageClasses.size(), 2U);
			tree.placement = plantDef({.name = name, .distribution = Distribution::Spaced, .chance = 0.28F, .minDistance = 1.0F}).placement;
			tree.placement.crownSpacing = spacing;
			registry.registerTestDefinition(std::move(tree));
		}
		const PlantWorld on(kEarth, worldgen::Biome::TemperateDeciduousForest);
		struct Tree {
			Place place;
			float crown;
			float stand;
		};
		std::map<std::uint32_t, float> crowns;
		const auto					   crownOf = [&](std::uint32_t templateId) {
			auto [known, isNew] = crowns.try_emplace(templateId, 0.0F);
			if (isNew) {
				known->second = steppedCrown(crownRadius(*registry.getTemplate(templateId)));
			}
			return known->second;
		};
		const world::globe::Groves groves(on.allChunks.mesh().rows().radiusMeters(), on.biomes.world().params.seed);
		const Corner			   corner(on, chunkSamples(on.allChunks)[4]);
		const auto&				   frame = corner.frame;
		std::vector<Tree>		   trees;
		for (const auto& [key, plant] : corner.byKey) {
			// Those that stand round the corner, over all three borders
			const glm::dvec2 at = glm::abs(frame.toMeters(plant.place));
			if (std::max(at.x, at.y) < 200.0) {
				trees.push_back({plant.place, crownOf(plant.templateId), groves.standAt(glm::dvec3(directionOf(plant.place)))});
			}
		}
		std::ranges::sort(trees, {}, [&](const Tree& tree) { return frame.toMeters(tree.place).y; });
		std::size_t tested = 0;
		std::size_t tightened = 0;
		for (std::size_t i = 0; i < trees.size(); ++i) {
			for (std::size_t j = i + 1; j < trees.size(); ++j) {
				const glm::dvec2 gap = frame.toMeters(trees[j].place) - frame.toMeters(trees[i].place);
				if (gap.y > 10.0) {
					break;
				}
				if (std::abs(gap.x) > 10.0) {
					continue;
				}
				const float small = std::min(trees[i].crown, trees[j].crown);
				const float large = std::max(trees[i].crown, trees[j].crown);
				const float need = spacing * (small + large) * (0.5F + 0.5F * small / large);
				// The one that came later had the say, and which that was isn't known here.
				const float	 thicket = std::max(world::grove::thicketWeight(trees[i].stand), world::grove::thicketWeight(trees[j].stand));
				const double apart = glm::length(gap);
				EXPECT_GE(apart, static_cast<double>(need * (1.0F - world::grove::kThicketTighten * thicket)) - 1.0e-3);
				++tested;
				tightened += apart < static_cast<double>(need) ? 1 : 0;
			}
		}
		EXPECT_GT(tested, 5'000U);
		EXPECT_GT(tightened, 20U) << "no thicket stands closer";
	}

	// Trees thin out in glades, and in the small gaps of a stand.
	TEST_F(PlantPlacementTests, GladesHaveFewTrees) {
		add({.name = "Tree", .distribution = Distribution::Spaced, .chance = 0.5F, .minDistance = 2.0F});
		const PlantWorld		   on(kEarth, worldgen::Biome::TemperateGrassland);
		const world::globe::Groves groves(on.allChunks.mesh().rows().radiusMeters(), on.biomes.world().params.seed);
		std::array<double, 3>	   spots{}; // in glades, in stands, and in the gaps of stands
		std::array<double, 3>	   plants{};
		for (const ChunkName name : {chunkSamples(on.allChunks)[0], chunkSamples(on.allChunks)[2]}) {
			const std::set<Place> standing = placesOf(on.place(name), 0);
			for (const PlantCells::Spot& spot : on.spots("Tree", name)) {
				const float stand = groves.standAt(glm::dvec3(directionOf(spot.place)));
				if (stand < world::grove::kGladeBandLo || stand > world::grove::kGladeBandHi) {
					const bool		  isGap = groves.gapAt(glm::dvec3(directionOf(spot.place))) < world::grove::kGapBandLo;
					const std::size_t where = stand < world::grove::kGladeBandLo ? 0 : isGap ? 2 : 1;
					spots[where] += 1.0;
					plants[where] += standing.contains(spot.place) ? 1.0 : 0.0;
				}
			}
		}
		EXPECT_GT(spots[0], 300.0);
		EXPECT_NEAR(plants[0] / spots[0], 0.5 * world::grove::kGladeSpawnMin, 0.03);
		EXPECT_GT(plants[1] / spots[1], 0.3);
		EXPECT_GT(spots[2], 300.0);
		EXPECT_NEAR(plants[2] / spots[2], 0.5 * world::grove::kGladeSpawnMin, 0.03);
	}

	// What each plant is given is drawn for it, evenly, and comes from its place.
	TEST_F(PlantPlacementTests, EachPlantHasItsOwnLook) {
		AssetDefinition def = plantDef({.name = "Tree", .chance = 0.6F});
		def.placement.scale = {.min = 0.5F, .max = 1.5F};
		def.maxRandomRotation = 2.0F;
		def.ageClasses = {
			{.name = "young", .weight = 0.25F, .variants = 4},
			{.name = "grown", .weight = 0.55F, .variants = 8},
			{.name = "old", .weight = 0.2F}
		};
		AssetRegistry::Get().registerTestDefinition(def);
		const PlantWorld		   on(kEarth, worldgen::Biome::TemperateGrassland);
		const world::globe::Groves groves(on.allChunks.mesh().rows().radiusMeters(), on.biomes.world().params.seed);
		std::array<double, 3>	   ages{};
		std::array<double, 8>	   variants{};
		double					   count = 0.0;
		double					   scales = 0.0;
		double					   turns = 0.0;
		std::set<std::uint64_t>	   keys;
		for (const ChunkName name : {chunkSamples(on.allChunks)[2]}) {
			for (const PlacedPlant& plant : on.place(name)) {
				keys.insert(plant.key);
				count += 1.0;
				ages[plant.traits.ageClass] += 1.0;
				variants[plant.traits.variant] += plant.traits.ageClass == 1 ? 1.0 : 0.0;
				scales += static_cast<double>(plant.scale);
				turns += static_cast<double>(std::abs(plant.rotation));
				EXPECT_TRUE(plant.scale >= 0.5F && plant.scale <= 1.5F && std::abs(plant.rotation) <= 2.0F);
				EXPECT_EQ(
					plant.traits,
					plantTraits({.def = def, .groves = groves, .place = plant.place, .worldSeed = on.biomes.world().params.seed})
				);
			}
		}
		EXPECT_EQ(static_cast<double>(keys.size()), count);
		// Thickets, which are rare, make them a little younger.
		EXPECT_NEAR(ages[0] / count, 0.25, 0.05);
		EXPECT_NEAR(ages[2] / count, 0.20, 0.05);
		for (const double variant : variants) {
			EXPECT_NEAR(variant / ages[1], 1.0 / 8.0, 0.01);
		}
		EXPECT_NEAR(scales / count, 1.0, 0.01);
		EXPECT_NEAR(turns / count, 1.0, 0.02);
	}

} // namespace assets::globe
