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
#include <map>
#include <memory>
#include <random>
#include <set>
#include <thread>

namespace assets::globe {

	using geometry::globe::groundDistanceMeters;
	using geometry::globe::Place;
	using geometry::globe::Planet;
	using test_support::plantDef;
	using test_support::PlantWorld;
	using test_support::relationTo;
	using world::globe::ChunkName;
	using world::globe::GroundChunks;
	using world::globe::PlantCells;
	using world::globe::testing::chunkSamples;

	namespace {

		using Spots = std::vector<PlantCells::Spot>;

		class PlantPlacementTests : public ::testing::Test {
		  protected:
			void SetUp() override { AssetRegistry::Get().clear(); }
			void TearDown() override { AssetRegistry::Get().clear(); }

			static void add(const test_support::PlantArgs& plant) { AssetRegistry::Get().registerTestDefinition(plantDef(plant)); }
		};

		const Planet kSmall(637'100'000);
		const Planet kEarth(6'371'000'000);

		// A chunk and all with ground within 30 m of it, which is more than its neighbours where a corner is near another.
		std::vector<ChunkName> chunksRound(const PlantWorld& on, ChunkName name) {
			const world::globe::GroundMesh& mesh = on.allChunks.mesh();
			const geometry::globe::Frame	frame = on.allChunks.frame(name);
			std::set<ChunkName>				out = {name};
			for (const world::globe::MeshPoint& point : on.allChunks.border(name)) {
				const glm::dvec2 at = frame.toMeters(mesh.place(point));
				for (const glm::dvec2 way : {glm::dvec2(1.0, 0.0), glm::dvec2(0.0, 1.0), glm::dvec2(0.7, 0.7), glm::dvec2(0.7, -0.7)}) {
					out.insert(on.allChunks.chunkAt(frame.toPlace(at + 30.0 * way)));
					out.insert(on.allChunks.chunkAt(frame.toPlace(at - 30.0 * way)));
				}
			}
			return {out.begin(), out.end()};
		}

		// At the equator, 60 degrees, 51 km from a pole, and a pole's own.
		std::vector<ChunkName> fewSamples(const GroundChunks& chunks) {
			const std::vector<ChunkName> all = chunkSamples(chunks);
			return {all[0], all[2], all[4], all[5]};
		}

		// What stands near a chunk, found by cells of ground.
		class Standing {
		  public:
			Standing(const PlantWorld& on, ChunkName name)
				: planet(on.round),
				  frame(on.allChunks.frame(name)) {}

			void add(const Place& place) { cells[cellOf(frame.toMeters(place))].push_back(place); }

			// Places other than `at` within so many metres. The cells are 20 m.
			std::vector<Place> near(const Place& at, double meters) const {
				std::vector<Place> out;
				const auto [column, row] = cellOf(frame.toMeters(at));
				for (int down = -1; down <= 1; ++down) {
					for (int right = -1; right <= 1; ++right) {
						const auto found = cells.find({column + right, row + down});
						for (const Place& place : found == cells.end() ? std::vector<Place>{} : found->second) {
							if (place != at && groundDistanceMeters(planet, at, place) <= meters) {
								out.push_back(place);
							}
						}
					}
				}
				return out;
			}

		  private:
			static std::pair<int, int> cellOf(const glm::dvec2& at) {
				return {static_cast<int>(std::floor(at.x / 20.0)), static_cast<int>(std::floor(at.y / 20.0))};
			}
			Planet											  planet;
			geometry::globe::Frame							  frame;
			std::map<std::pair<int, int>, std::vector<Place>> cells;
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

		test_support::PlantArgs loner(float meters) {
			return {.name = "Loner", .relationships = {relationTo(RelationshipKind::Avoids, "", meters, 0.0F)}};
		}

		// Spots at any density, thinned so that no two are within reach: with all of them given their chance, one is empty only
		// where another stands near. So a plant that its neighbour doesn't have, or has twice, or a strip with none, shows.
		void expectThickAndApart(const PlantWorld& on, ChunkName name, double meters) {
			const std::vector<ChunkName> round = chunksRound(on, name);
			Standing					 standing(on, name);
			std::set<Place>				 own;
			for (const ChunkName chunk : round) {
				const std::set<Place> there = placesOf(on.place(chunk), on.kindOf("Loner"));
				std::ranges::for_each(there, [&](const Place& place) { standing.add(place); });
				if (chunk == name) {
					own = there;
				}
			}
			ASSERT_GT(own.size(), 500U);
			std::size_t alone = 0;
			for (const PlantCells::Spot& spot : on.spots("Loner", name)) {
				const bool isEmpty = standing.near(spot.place, meters).empty();
				if (own.contains(spot.place)) {
					EXPECT_TRUE(isEmpty) << "two stand too near, chunk " << name.band << " " << name.number;
				} else {
					alone += isEmpty ? 1 : 0;
				}
			}
			EXPECT_EQ(alone, 0U) << "spots with room are empty, chunk " << name.band << " " << name.number;
		}

	} // namespace

	TEST_F(PlantPlacementTests, PlantsKeepApartAndLeaveNoRoomAcrossBorders) {
		add(loner(6.0F));
		for (const Planet& planet : world::globe::testing::planets()) {
			const PlantWorld on(planet, worldgen::Biome::TemperateGrassland);
			for (const ChunkName name : fewSamples(on.allChunks)) {
				expectThickAndApart(on, name, 6.0);
			}
		}
	}

	// Further than the 15 m that today's rocks have, and than any chunk knows its neighbours' biomes.
	TEST_F(PlantPlacementTests, ARuleReachesAsFarAsItsDefinitionSays) {
		constexpr float kApart = 19.0F;
		add(loner(kApart));
		const PlantWorld	on(kSmall, worldgen::Biome::TemperateGrassland);
		const std::uint32_t kind = on.kindOf("Loner");
		for (const ChunkName name : {fewSamples(on.allChunks)[1], fewSamples(on.allChunks)[3]}) {
			Standing standing(on, name);
			for (const ChunkName chunk : chunksRound(on, name)) {
				std::ranges::for_each(placesOf(on.place(chunk), kind), [&](const Place& place) { standing.add(place); });
			}
			const std::set<Place> own = placesOf(on.place(name), kind);
			for (const PlantCells::Spot& spot : on.spots("Loner", name)) {
				EXPECT_EQ(standing.near(spot.place, static_cast<double>(kApart)).empty(), own.contains(spot.place));
			}
		}
	}

	// Every clump has all its plants, each in the chunk that it stands in and in no other.
	TEST_F(PlantPlacementTests, AClumpGoesOnOverABorder) {
		constexpr int kSize = 30;
		add(
			{.name = "Clump",
			 .distribution = Distribution::Clumped,
			 .chance = 0.05F,
			 .clumping = {.clumpSizeMin = kSize, .clumpSizeMax = kSize, .clumpRadiusMin = 25.0F, .clumpRadiusMax = 25.0F}}
		);
		const PlantWorld on(kSmall, worldgen::Biome::TemperateGrassland);
		for (const ChunkName name : fewSamples(on.allChunks)) {
			std::map<std::uint64_t, Place> byKey;
			const std::vector<ChunkName>   round = chunksRound(on, name);
			for (const ChunkName chunk : round) {
				const geometry::globe::Frame frame = on.allChunks.frame(chunk);
				for (const PlacedPlant& plant : on.place(chunk)) {
					EXPECT_EQ(on.allChunks.chunkAt(plant.place), chunk);
					EXPECT_EQ(placeOf(frame, plant.micrometers), plant.place);
					EXPECT_TRUE(byKey.emplace(plant.key, plant.place).second) << "a plant is there twice";
				}
			}
			std::size_t clumps = 0;
			std::size_t over = 0;
			double		furthest = 0.0;
			for (const PlantCells::Spot& spot : on.spots("Clump", name)) {
				if (spot.chance >= 0.05) {
					continue;
				}
				++clumps;
				std::set<ChunkName> in;
				for (std::uint64_t member = 1; member <= kSize; ++member) {
					const auto found = byKey.find(draws::combine(spot.roll, member));
					ASSERT_NE(found, byKey.end()) << "a clump is cut off, chunk " << name.band << " " << name.number;
					in.insert(on.allChunks.chunkAt(found->second));
					furthest = std::max(furthest, groundDistanceMeters(on.round, spot.place, found->second));
				}
				over += in.size() > 1 ? 1 : 0;
			}
			EXPECT_GT(clumps, 100U);
			EXPECT_GT(over, 5U);
			EXPECT_LE(furthest, kClumpRound * 25.0);
			EXPECT_GT(furthest, kClumpRound * 24.0);
		}
	}

	// What a relation makes of a chance is worked out here from the spots of both kinds alone, and each chunk has to give just
	// that: where nothing is near, by its middle, and by its border.
	TEST_F(PlantPlacementTests, RelationsChangeTheChanceTheSameEverywhere) {
		constexpr double kReach = 5.0;
		add({.name = "First", .chance = 0.06F});
		add({.name = "Likes", .chance = 0.3F, .relationships = {relationTo(RelationshipKind::Affinity, "First", 5.0F, 2.0F)}});
		add({.name = "Needs", .chance = 0.7F, .relationships = {relationTo(RelationshipKind::Requires, "First", 5.0F, 1.0F)}});
		add({.name = "Shuns", .chance = 0.6F, .relationships = {relationTo(RelationshipKind::Avoids, "First", 5.0F, 0.25F)}});
		// A clump's plants count where they stand, not from its middle.
		add(
			{.name = "Clump",
			 .distribution = Distribution::Clumped,
			 .chance = 0.02F,
			 .clumping = {.clumpSizeMin = 6, .clumpSizeMax = 6, .clumpRadiusMin = 7.0F, .clumpRadiusMax = 7.0F}}
		);
		add({.name = "Wary", .chance = 0.6F, .relationships = {relationTo(RelationshipKind::Avoids, "Clump", 5.0F, 0.0F)}});
		// Of a kind that comes later it takes no notice, as today.
		add({.name = "Early", .chance = 0.4F, .relationships = {relationTo(RelationshipKind::Avoids, "First", 5.0F, 0.0F)}});
		const PlantWorld on(kSmall, worldgen::Biome::TemperateGrassland);
		for (const ChunkName name : {fewSamples(on.allChunks)[1], fewSamples(on.allChunks)[3]}) {
			const std::vector<PlacedPlant> plants = on.place(name);
			Standing					   first(on, name);
			for (const ChunkName chunk : chunksRound(on, name)) {
				for (const PlantCells::Spot& spot : on.spots("First", chunk)) {
					if (spot.chance < static_cast<double>(0.06F)) {
						first.add(spot.place);
					}
				}
			}
			Standing clumps(on, name);
			for (const ChunkName chunk : chunksRound(on, name)) {
				std::ranges::for_each(placesOf(on.place(chunk), on.kindOf("Clump")), [&](const Place& place) { clumps.add(place); });
			}
			struct Rule {
				const char* name;
				float		alone;
				float		near;
			};
			for (const Rule& rule :
				 {Rule{"Likes", 0.3F, 0.6F},
				  Rule{"Needs", 0.0F, 0.7F},
				  Rule{"Shuns", 0.6F, 0.15F},
				  Rule{"Early", 0.4F, 0.4F},
				  Rule{"Wary", 0.6F, 0.0F}}) {
				const Standing& read = rule.name == std::string("Wary") ? clumps : first;
				std::set<Place> expected;
				for (const PlantCells::Spot& spot : on.spots(rule.name, name)) {
					const float chance = read.near(spot.place, kReach).empty() ? rule.alone : rule.near;
					if (spot.chance < static_cast<double>(chance)) {
						expected.insert(spot.place);
					}
				}
				EXPECT_GT(expected.size(), 500U);
				EXPECT_EQ(placesOf(plants, on.kindOf(rule.name)), expected) << rule.name << ", chunk " << name.band << " " << name.number;
			}
		}
	}

	// A plant of a clump grows only where what it needs is near, and none stands where one that it can't bear is.
	TEST_F(PlantPlacementTests, EachPlantOfAClumpHasWhatItNeeds) {
		const ClumpingParams clumping{.clumpSizeMin = 8, .clumpSizeMax = 8, .clumpRadiusMin = 6.0F, .clumpRadiusMax = 6.0F};
		add({.name = "First", .chance = 0.05F});
		add(
			{.name = "Needs",
			 .distribution = Distribution::Clumped,
			 .chance = 1.0F,
			 .clumping = clumping,
			 .relationships = {relationTo(RelationshipKind::Requires, "First", 4.0F, 1.0F)}}
		);
		add(
			{.name = "Shuns",
			 .distribution = Distribution::Clumped,
			 .chance = 0.2F,
			 .clumping = clumping,
			 .relationships = {
				 relationTo(RelationshipKind::Avoids, "First", 4.0F, 0.0F), relationTo(RelationshipKind::Avoids, "", 3.0F, 0.0F)
			 }}
		);
		const PlantWorld on(kSmall, worldgen::Biome::TemperateGrassland);
		const ChunkName	 name = chunkSamples(on.allChunks)[2];
		Standing		 first(on, name);
		for (const ChunkName chunk : chunksRound(on, name)) {
			std::ranges::for_each(placesOf(on.place(chunk), on.kindOf("First")), [&](const Place& place) { first.add(place); });
		}
		const std::vector<PlacedPlant> plants = on.place(name);
		const std::set<Place>		   needing = placesOf(plants, on.kindOf("Needs"));
		const std::set<Place>		   shunning = placesOf(plants, on.kindOf("Shuns"));
		EXPECT_GT(needing.size(), 1000U);
		EXPECT_GT(shunning.size(), 1000U);
		for (const Place& place : needing) {
			EXPECT_FALSE(first.near(place, 4.0).empty());
		}
		for (const Place& place : shunning) {
			EXPECT_TRUE(first.near(place, 4.0).empty());
		}
	}

	namespace {

		// Lands and seas of every kind side by side, a river through each chunk that is asked for, and a brook that is waded.
		std::unique_ptr<PlantWorld> patchedWorld(const Planet& planet) {
			auto on = std::make_unique<PlantWorld>(planet, test_support::makeMixed(planet));
			for (const ChunkName name : chunkSamples(on->allChunks)) {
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
	TEST_F(PlantPlacementTests, AChunkIsTheSameInAnyOrder) {
		addMixedPlants();
		const std::unique_ptr<PlantWorld> on = patchedWorld(kEarth);
		std::vector<ChunkName>			  names = chunksRound(*on, chunkSamples(on->allChunks)[2]);
		names.push_back(chunkSamples(on->allChunks)[5]);
		std::map<ChunkName, std::vector<PlacedPlant>> expected;
		std::size_t									  count = 0;
		for (const ChunkName name : names) {
			expected[name] = on->place(name);
			count += expected[name].size();
		}
		EXPECT_GT(count, 1000U);

		std::mt19937 shuffle(7);
		std::shuffle(names.begin(), names.end(), shuffle);
		std::shuffle(on->water.begin(), on->water.end(), shuffle);
		std::shuffle(on->wadedWater.begin(), on->wadedWater.end(), shuffle);
		std::vector<std::vector<PlacedPlant>> made(names.size());
		std::vector<std::thread>			  threads;
		for (std::size_t first = 0; first < 3; ++first) {
			threads.emplace_back([&, first] {
				for (std::size_t i = first; i < names.size(); i += 3) {
					made[i] = on->place(names[i]);
				}
			});
		}
		std::ranges::for_each(threads, &std::thread::join);
		for (std::size_t i = 0; i < names.size(); ++i) {
			EXPECT_TRUE(made[i] == expected[names[i]]) << "chunk " << names[i].band << " " << names[i].number;
		}
	}

	// Along the water, over borders where rivers run into the next chunk and biomes change: each keeps to its own ground.
	TEST_F(PlantPlacementTests, PlantsStandOnTheirOwnGround) {
		addMixedPlants();
		const std::unique_ptr<PlantWorld> on = patchedWorld(kEarth);
		std::size_t						  onBanks = 0;
		for (const ChunkName middle : {chunkSamples(on->allChunks)[0], chunkSamples(on->allChunks)[4]}) {
			Standing		   banks(*on, middle);
			std::vector<Place> all;
			for (const ChunkName name : chunksRound(*on, middle)) {
				const PlantWorld::Ground	   ground(*on, name);
				const std::vector<PlacedPlant> plants = on->placement->place(on->argsOf(ground));
				std::set<std::uint64_t>		   keys;
				for (const PlacedPlant& plant : plants) {
					keys.insert(plant.key);
					EXPECT_FALSE(ground.answers.isInsideWater(plant.place));
					if (plant.kind == on->kindOf("Bank")) {
						// Mud is 4 m wide at most.
						EXPECT_LE(ground.answers.metersToWater(plant.place, 20.0), 6.5) << name.band << " " << name.number;
						banks.add(plant.place);
						all.push_back(plant.place);
					}
				}
				// None of a clump that would start in water comes ashore. The first centimetres are the shore's own.
				const geometry::globe::Frame frame = on->allChunks.frame(name);
				for (const PlantCells::Spot& spot : on->spots("Clump", name)) {
					const auto isDeepAt = [&](const glm::dvec2& off) {
						return ground.answers.isInsideWater(frame.toPlace(frame.toMeters(spot.place) + off));
					};
					if (isDeepAt({0.1, 0.0}) && isDeepAt({-0.1, 0.0}) && isDeepAt({0.0, 0.1}) && isDeepAt({0.0, -0.1})) {
						for (std::uint64_t member = 1; member <= 9; ++member) {
							EXPECT_FALSE(keys.contains(draws::combine(spot.roll, member)));
						}
					}
				}
			}
			for (const Place& place : all) {
				EXPECT_TRUE(banks.near(place, 3.0).empty());
			}
			onBanks += all.size();
		}
		EXPECT_GT(onBanks, 100U);
	}

	// The game's oaks and maples: no trunk nearer another than their crowns allow, over borders too, and closer only in
	// thickets.
	TEST_F(PlantPlacementTests, CrownsKeepApartAcrossBorders) {
		auto& registry = AssetRegistry::Get();
		ASSERT_TRUE(loadShipped(registry, "flora/OakTree"));
		ASSERT_TRUE(loadShipped(registry, "flora/MapleTree"));
		const PlantWorld on(kEarth, worldgen::Biome::TemperateDeciduousForest);
		const float		 spacing = registry.getDefinition("Flora_TreeOak")->placement.crownSpacing;
		struct Tree {
			Place place;
			float crown;
			float stand;
		};
		std::map<std::uint32_t, float> crowns;
		const auto					   crownOf = [&](std::uint32_t templateId) {
			auto [known, isNew] = crowns.try_emplace(templateId, 0.0F);
			if (isNew) {
				const auto& vertices = registry.getTemplate(templateId)->vertices;
				const auto [least, most] = std::ranges::minmax_element(vertices, {}, [](const auto& vertex) { return vertex.x; });
				known->second = 0.5F * (most->x - least->x);
			}
			return known->second;
		};
		const world::globe::Groves groves(on.allChunks.mesh().rows().radiusMeters(), on.biomes.world().params.seed);
		const ChunkName			   name = chunkSamples(on.allChunks)[4];
		const auto				   frame = on.allChunks.frame(name);
		std::vector<Tree>		   trees;
		std::size_t				   own = 0;
		for (const ChunkName chunk : chunksRound(on, name)) {
			for (const PlacedPlant& plant : on.place(chunk)) {
				// All of the chunk's, and the others' that come near it
				const glm::dvec2 at = glm::abs(frame.toMeters(plant.place));
				if (chunk == name || std::max(at.x, at.y) < 290.0) {
					trees.push_back({plant.place, crownOf(plant.templateId), groves.standAt(glm::dvec3(directionOf(plant.place)))});
					own += chunk == name ? 1 : 0;
				}
			}
		}
		EXPECT_GT(own, 10'000U);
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
		EXPECT_GT(tested, 100'000U);
		EXPECT_GT(tightened, 20U) << "no thicket stands closer";
	}

	// Those that keep a distance do so over borders, and come closer in thickets alone.
	TEST_F(PlantPlacementTests, SpacedPlantsKeepTheirDistance) {
		constexpr double kApart = 9.0;
		add({.name = "Tree", .distribution = Distribution::Spaced, .chance = 1.0F, .minDistance = static_cast<float>(kApart)});
		const PlantWorld		   on(kEarth, worldgen::Biome::TemperateGrassland);
		const world::globe::Groves groves(on.allChunks.mesh().rows().radiusMeters(), on.biomes.world().params.seed);
		std::size_t				   closer = 0;
		std::size_t				   justApart = 0;
		for (const ChunkName name : {fewSamples(on.allChunks)[1], fewSamples(on.allChunks)[3]}) {
			Standing standing(on, name);
			for (const ChunkName chunk : chunksRound(on, name)) {
				std::ranges::for_each(placesOf(on.place(chunk), 0), [&](const Place& place) { standing.add(place); });
			}
			for (const Place& place : placesOf(on.place(name), 0)) {
				const auto thicketAt = [&](const Place& at) {
					return static_cast<double>(world::grove::thicketWeight(groves.standAt(glm::dvec3(directionOf(at)))));
				};
				for (const Place& other : standing.near(place, kApart + 1.0)) {
					const double apart = groundDistanceMeters(on.round, place, other);
					const double thicket = std::max(thicketAt(place), thicketAt(other));
					EXPECT_GE(apart, kApart * (1.0 - static_cast<double>(world::grove::kThicketTighten) * thicket) - 1.0e-3);
					closer += apart < kApart ? 1 : 0;
					justApart += apart < kApart ? 0 : 1;
				}
			}
		}
		EXPECT_GT(closer, 20U);
		EXPECT_GT(justApart, 1000U);
	}

	// Trees thin out in glades, and in the small gaps of a stand.
	TEST_F(PlantPlacementTests, GladesHaveFewTrees) {
		add({.name = "Tree", .distribution = Distribution::Spaced, .chance = 0.5F, .minDistance = 2.0F});
		const PlantWorld		   on(kEarth, worldgen::Biome::TemperateGrassland);
		const world::globe::Groves groves(on.allChunks.mesh().rows().radiusMeters(), on.biomes.world().params.seed);
		std::array<double, 3>	   spots{}; // in glades, in stands, and in the gaps of stands
		std::array<double, 3>	   plants{};
		for (const ChunkName name : fewSamples(on.allChunks)) {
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
		EXPECT_GT(spots[0], 500.0);
		EXPECT_NEAR(plants[0] / spots[0], 0.5 * world::grove::kGladeSpawnMin, 0.03);
		EXPECT_GT(plants[1] / spots[1], 0.3);
		EXPECT_GT(spots[2], 500.0);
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
		for (const ChunkName name : fewSamples(on.allChunks)) {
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
