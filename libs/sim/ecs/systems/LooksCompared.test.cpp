// What colonists know after every pass of sight, against a plain search of all there is, over ground that keeps changing:
// plants felled, grown, and placed with their chunks, walls and doors, piles and crates that come and go, memories that other
// systems teach and take from, and a sight that reaches now nearer and now farther. The search asks VisionSystem for one thing
// alone, the shape of each colonist's sight.

#include "DoorSystem.h"
#include "PlacedNothing.test.h"
#include "TimeSystem.h"
#include "VisionSystem.h"

#include "../ColonyMembership.h"
#include "../MoverNames.h"
#include "../World.h"
#include "../components/AgentRadius.h"
#include "../components/Appearance.h"
#include "../components/Knowledge.h"
#include "../components/Location.h"
#include "../components/Memory.h"
#include "../components/Packaged.h"

#include <ecs/EntityPosition.h>
#include <ecs/LandingPoints.test.h>
#include <ecs/TestPlanetClock.test.h>

#include <assets/AssetRegistry.h>
#include <assets/ConstructionRegistry.h>
#include <assets/placement/PlacementExecutor.h>
#include <assets/placement/SpatialIndex.h>
#include <construction/ConstructionPoints.test.h>
#include <construction/ConstructionWorld.h>
#include <construction/OpaqueOpenings.test.h>
#include <ticks/Tick.h>
#include <vision/SeenRules.h>
#include <world/coordinates/WorldGrid.h>
#include <world/globe/GroundKeeper.h>
#include <world/globe/MadeUpGround.h>

#include <glm/geometric.hpp>
#include <glm/vec2.hpp>

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <map>
#include <memory>
#include <numbers>
#include <optional>
#include <random>
#include <set>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

using namespace ecs;
using ecs::test::kLanding;

namespace {

	constexpr float		  kFieldHalfMeters = 75.0F;
	constexpr int		  kPlantKinds = 12;
	constexpr const char* kGrass = "Test_LooksGrass"; // nothing anybody could know
	constexpr const char* kPile = "Test_LooksPile";
	constexpr const char* kChest = "Test_LooksChest";
	constexpr const char* kHuman = "Test_LooksHuman";
	constexpr const char* kShore = "Terrain_Shore";

	std::string plantKind(int kind) {
		return "Test_LooksPlant" + std::to_string(kind);
	}

	std::uint16_t bitOf(assets::CapabilityType capability) {
		return static_cast<std::uint16_t>(1U << static_cast<unsigned>(capability));
	}

	std::uint32_t idOf(const std::string& defName) {
		return assets::AssetRegistry::Get().getDefNameId(defName);
	}

	std::uint16_t capabilitiesOf(std::uint32_t defNameId) {
		return assets::AssetRegistry::Get().getCapabilityMask(defNameId);
	}

	// Round the landing, near the corner of a chunk, with a lake whose shore runs past it.
	world::globe::GroundKeeper& shoreLand() {
		struct ShoreLand {
			world::globe::test_support::MadeUpGround made{world::WorldGrid::active().planet()};

			ShoreLand() {
				made.addLake({.shore = (kLanding + glm::vec2(0.0F, 22.0F)).place(), .heading = std::numbers::pi, .shoreMeters = 80.0});
				made.stand(kLanding.place(), 150.0);
				placeEveryChunk(made.keeper());
			}
		};
		static ShoreLand land;
		return land.made.keeper();
	}

	class Comparison {
	  public:
		Comparison(std::uint64_t seed, world::globe::GroundKeeper& ground)
			: random(seed),
			  ground(ground),
			  hasDoors(seed % 2 == 0),
			  updatesPerPass(seed % 3 == 0 ? static_cast<int>(vision::kSightPassUpdates) : 1) {
			vision.setGround(&ground);
			vision.setPlacementData(&executor);
			vision.setConstructionWorld(&walls);
			vision.setUpdateInterval(static_cast<std::uint32_t>(updatesPerPass));
			doors.setConstructionWorld(&walls);
			vision.addDiscoveryObserver([this](const VisionSystem::Discovery& discovery) {
				EXPECT_EQ(discovery.kind, VisionSystem::DiscoveryKind::NewKind);
				told[discovery.colonist].push_back(discovery.definition);
			});
		}

		// --- What there is ---

		void sowField(int count) {
			for (int plant = 0; plant < count; ++plant) {
				sow(anywhere(), anyKind());
			}
			std::vector<world::ChunkCoordinate> chunks;
			world::WorldGrid::active().chunksNear(kLanding, 2.0F * kFieldHalfMeters, chunks);
			for (const world::ChunkCoordinate chunk : chunks) {
				store(chunk);
			}
		}
		// Not placed until its chunk is stored.
		void sow(glm::vec2 at, const std::string& defName) {
			const world::WorldPoint point = kLanding + at;
			assets::PlacedEntity	plant;
			plant.defName = defName;
			plant.offset = assets::ChunkOffset::of(point);
			plant.key = ++plantsSown;
			growing[point.chunk()].push_back(plant);
		}
		void store(world::ChunkCoordinate chunk) {
			assets::AsyncChunkPlacementResult result{};
			result.coord = chunk;
			for (const assets::PlacedEntity& plant : growing[chunk]) {
				result.spatialIndex.insert(plant);
			}
			executor.storeChunkResult(std::move(result));
			standing[chunk] = growing[chunk];
		}
		void unload(world::ChunkCoordinate chunk) {
			executor.unloadChunk(chunk);
			standing.erase(chunk);
		}
		void fellAt(glm::vec2 at) {
			for (const auto& [chunk, plants] : standing) {
				const auto plant = std::ranges::find_if(plants, [&, chunk = chunk](const assets::PlacedEntity& other) {
					return metersApart(other.point(chunk), kLanding + at) < 0.001F;
				});
				if (plant != plants.end()) {
					fell(chunk, static_cast<std::size_t>(plant - plants.begin()));
					return;
				}
			}
			FAIL() << "nothing stands there";
		}
		void fell(world::ChunkCoordinate chunk, std::size_t index) {
			const assets::PlacedEntity plant = standing.at(chunk).at(index);
			ASSERT_TRUE(executor.removeEntity(chunk, plant.point(chunk), plant.defName));
			const auto isIt = [&](const assets::PlacedEntity& other) { return other.key == plant.key; };
			std::erase_if(standing.at(chunk), isIt);
			std::erase_if(growing.at(chunk), isIt);
		}

		EntityID addThing(glm::vec2 at, const std::string& defName) {
			const EntityID thing = world.createEntity();
			setPosition(world, thing, kLanding + at);
			Appearance appearance;
			appearance.defName = defName;
			world.addComponent<Appearance>(thing, appearance);
			things.push_back(thing);
			return thing;
		}

		EntityID addColonist(glm::vec2 at) {
			const EntityID colonist = world.createEntity();
			setPosition(world, colonist, kLanding + at);
			world.addComponent<Memory>(colonist, Memory{});
			world.getComponent<Memory>(colonist)->owner = colonist;
			world.addComponent<Knowledge>(colonist, Knowledge{});
			Appearance appearance;
			appearance.defName = kHuman;
			world.addComponent<Appearance>(colonist, appearance);
			world.addComponent<AgentRadius>(colonist, AgentRadius{});
			joinColony(world, colonist);
			colonists.push_back({.id = colonist, .at = at});
			expected[colonist];
			return colonist;
		}

		construction::SegmentId addWall(geometry::Vec2i64 from, geometry::Vec2i64 to) {
			const auto made = walls.commitSegment(
				construction::test::landingFrame(), from, to, "Wood", "Standard", construction::kInvalidFoundation, walls.version()
			);
			EXPECT_TRUE(made.ok());
			for (const construction::SegmentId id : made.createdSegments) {
				walls.setSegmentState(id, construction::FoundationState::Built);
			}
			return made.id;
		}

		// A house by the landing with a door that stops sight, and three walls that come and go.
		void addWalls() {
			const construction::SegmentId front = addWall({3'000, -9'000}, {9'000, -9'000});
			addWall({9'000, -9'000}, {9'000, -3'000});
			addWall({9'000, -3'000}, {3'000, -3'000});
			addWall({3'000, -3'000}, {3'000, -9'000});
			if (hasDoors) {
				door = walls.addOpening(front, 0.5F, "SolidDoor", "Wood", "Regular");
				ASSERT_TRUE(walls.setOpeningState(door, construction::FoundationState::Built));
			}
			looseWalls = {
				addWall({-20'000, 5'000}, {-5'000, 6'000}),
				addWall({15'000, 0}, {16'000, 14'000}),
				addWall({-8'000, -20'000}, {-2'000, -12'000}),
			};
		}

		// --- What happens ---

		void teach(EntityID colonist, world::WorldPoint point, std::uint32_t defNameId) {
			world.getComponent<Memory>(colonist)->rememberWorldEntity(point, defNameId, capabilitiesOf(defNameId));
			expected.at(colonist).memory.rememberWorldEntity(point, defNameId, capabilitiesOf(defNameId));
		}
		void forget(EntityID colonist, world::WorldPoint point, std::uint32_t defNameId) {
			world.getComponent<Memory>(colonist)->forgetWorldEntity(point, defNameId);
			expected.at(colonist).memory.forgetWorldEntity(point, defNameId);
		}
		void forgetEverything(EntityID colonist) {
			world.getComponent<Memory>(colonist)->clear();
			expected.at(colonist).memory.clear();
		}
		void setSight(EntityID colonist, float meters) {
			world.getComponent<Memory>(colonist)->sightRadius = meters;
			expected.at(colonist).memory.sightRadius = meters;
		}
		void rememberArea(EntityID colonist, glm::vec2 at, float radiusMeters) {
			vision.rememberArea(colonist, kLanding + at, radiusMeters);
			const std::size_t learnedBefore = expected.at(colonist).learned.size();
			look(colonist, expected.at(colonist), kLanding + at, radiusMeters, nullptr);
			expected.at(colonist).learned.resize(learnedBefore); // it is silent
		}

		void changeSomething() {
			const int what = within(0, 99);
			if (what < 22) {
				fellSome(within(1, 3), 100.0F);
			} else if (what < 27) {
				fellSome(within(10, 40), 12.0F);
			} else if (what < 31) {
				unload(anyChunk());
			} else if (what < 40) {
				// The same plants again, or with some grown among them, or others altogether, as where the ground was remade.
				const world::ChunkCoordinate chunk = anyChunk();
				if (within(0, 2) == 0) {
					std::erase_if(growing[chunk], [&](const auto&) { return within(0, 3) == 0; });
				}
				if (within(0, 1) == 0) {
					for (int plant = 0; plant < 60; ++plant) {
						sow(anywhere(), anyKind());
					}
				}
				store(chunk);
			} else if (what < 48) {
				changePiles();
			} else if (what < 54) {
				changeCrates();
			} else if (what < 64) {
				forgetSomething();
			} else if (what < 72) {
				teachSomething();
			} else if (what < 79) {
				walls.setSegmentState(
					looseWalls[index(looseWalls.size())],
					within(0, 1) == 0 ? construction::FoundationState::Built : construction::FoundationState::Blueprint
				);
			} else if (what < 88) {
				if (hasDoors) {
					walls.setDoorSetting(
						door, within(0, 1) == 0 ? construction::DoorSetting::AlwaysOpen : construction::DoorSetting::LockedClosed
					);
				}
			} else if (what < 93) {
				setSight(anyColonist().id, between(6.0F, 45.0F));
			} else if (what < 95) {
				rememberArea(anyColonist().id, anywhere(), between(10.0F, 60.0F));
			} else if (what < 97) {
				addColonist(anywhere());
			} else if (colonists.size() > 4) {
				const std::size_t gone = index(colonists.size());
				world.destroyEntity(colonists[gone].id);
				expected.erase(colonists[gone].id);
				told.erase(colonists[gone].id);
				colonists.erase(colonists.begin() + static_cast<std::ptrdiff_t>(gone));
			}
		}

		void walk() {
			for (Walker& walker : colonists) {
				walker.heading += between(-0.4F, 0.4F);
				const int pace = within(0, 19);
				// Mostly at a walk or far quicker, one in five standing, and now and then somewhere else at once.
				const float step = pace < 4 ? 0.0F : pace < 11 ? 0.17F : 1.7F;
				walker.at += step * glm::vec2(std::cos(walker.heading), std::sin(walker.heading));
				if (within(0, 199) == 0 || std::abs(walker.at.x) > kFieldHalfMeters || std::abs(walker.at.y) > kFieldHalfMeters) {
					walker.at = anywhere();
				}
				setPosition(world, walker.id, kLanding + walker.at);
			}
		}

		void moveTo(EntityID colonist, glm::vec2 at) {
			std::ranges::find(colonists, colonist, &Walker::id)->at = at;
			setPosition(world, colonist, kLanding + at);
		}

		// --- The comparing ---

		// One update, and a search by whoever looked in it: each does once every updatesPerPass.
		void tick() {
			world.update(ticks::kSeconds);
			++updates;
			search();
		}
		// Everybody looks in the first update there is, and once more by the next of these.
		[[nodiscard]] bool isPassOver() const { return updates % updatesPerPass == 1 % updatesPerPass; }

		// Updates until everybody has looked.
		void pass() {
			do {
				tick();
			} while (!isPassOver());
		}
		void search() {
			for (auto [colonist, location, memory] : world.view<Location, Memory>()) {
				if (vision.lastLookAt(colonist) != time.simulationSeconds()) {
					continue;
				}
				const std::optional<VisionSystem::SightShape> shape = vision.sightShape(colonist);
				ASSERT_TRUE(shape.has_value());
				look(colonist, expected.at(colonist), location.point, memory.sightRadius, &*shape);
			}
		}

		void compare() const {
			for (const auto& [colonist, search] : expected) {
				SCOPED_TRACE("colonist " + std::to_string(colonist));
				const Memory& memory = *world.getComponent<Memory>(colonist);
				EXPECT_EQ(describe(memory), describe(search.memory));
				EXPECT_EQ(memory.worldEntityChanges.version(), search.memory.worldEntityChanges.version());
				EXPECT_EQ(memory.knownCrates, search.memory.knownCrates);
				EXPECT_EQ(sightings(memory), sightings(search.memory));
				for (std::size_t capability = 0; capability < Memory::kCapabilityTypeCount; ++capability) {
					EXPECT_EQ(memory.capabilityIndex[capability], search.memory.capabilityIndex[capability]);
				}
				if (!hasDoors) { // those a door makes wait look last, and who looks before whom says what of this he notes
					EXPECT_EQ(memory.knownGone, search.memory.knownGone);
				}
				EXPECT_EQ(world.getComponent<Knowledge>(colonist)->knownDefs, search.knowledge.knownDefs);
				const auto heard = told.find(colonist);
				EXPECT_EQ(heard != told.end() ? heard->second : std::vector<std::uint32_t>{}, search.learned);
			}
		}

		// The keys of all he could come to know by sight from where he stands.
		[[nodiscard]] std::set<PlaceKey> inSight(EntityID colonist) const {
			const world::WorldPoint eye = world.getComponent<Location>(colonist)->point;
			const auto				shape = vision.sightShape(colonist);
			std::set<PlaceKey>		keys;
			const auto				add = [&](const world::WorldPoint& point, std::uint32_t defNameId) {
				 if (capabilitiesOf(defNameId) != 0 && metersApart(eye, point) <= shape->radius && shape->holds(eye, point)) {
					 keys.insert(placeKey(point, defNameId));
				 }
			};
			for (const auto& [chunk, plants] : standing) {
				for (const assets::PlacedEntity& plant : plants) {
					add(plant.point(chunk), idOf(plant.defName));
				}
			}
			for (const EntityID thing : things) {
				add(world.getComponent<Location>(thing)->point, idOf(world.getComponent<Appearance>(thing)->defName));
			}
			for (const world::WorldPoint point : ground.shorePointsNear(kLanding.place(), 145.0, world::globe::GroundScope::Simulation)) {
				add(point, idOf(kShore));
			}
			return keys;
		}

		std::mt19937_64				random;
		world::globe::GroundKeeper& ground;
		bool						hasDoors = false;
		int							updatesPerPass = 1;

		assets::PlacementExecutor		executor{assets::AssetRegistry::Get()};
		construction::ConstructionWorld walls;
		World							world;
		TimeSystem&						time = world.registerSystem<TimeSystem>(testPlanetClock());
		DoorSystem&						doors = world.registerSystem<DoorSystem>();
		VisionSystem&					vision = world.registerSystem<VisionSystem>();

		struct Walker {
			EntityID  id = kInvalidEntity;
			glm::vec2 at{0.0F};
			float	  heading = 0.0F;
		};
		std::vector<Walker>	  colonists;
		std::vector<EntityID> things;

		// Each chunk's plants in the order they are filed: what stands there, while it is placed, and what will once it is
		// placed next.
		using Plants = std::map<world::ChunkCoordinate, std::vector<assets::PlacedEntity>>;
		Plants standing;
		Plants growing;

		// What the search says he knows, and the kinds he learned in the order he did.
		struct Search {
			Memory					   memory;
			Knowledge				   knowledge;
			std::vector<std::uint32_t> learned;
		};
		std::map<EntityID, Search>					  expected;
		std::map<EntityID, std::vector<std::uint32_t>> told;

	  private:

		// --- Drawing ---

		int			within(int low, int high) { return low + static_cast<int>(random() % static_cast<std::uint64_t>(high - low + 1)); }
		std::size_t index(std::size_t count) { return static_cast<std::size_t>(random() % count); }
		float		between(float low, float high) {
			  return low + (high - low) * static_cast<float>(random() >> 40U) / static_cast<float>(1U << 24U);
		}
		glm::vec2 anywhere() {
			const float x = between(-kFieldHalfMeters, kFieldHalfMeters);
			return {x, between(-kFieldHalfMeters, kFieldHalfMeters)};
		}
		std::string anyKind() { return within(0, 5) == 0 ? std::string(kGrass) : plantKind(within(0, kPlantKinds - 1)); }
		Walker&		anyColonist() { return colonists[index(colonists.size())]; }
		world::ChunkCoordinate anyChunk() { return std::next(growing.begin(), static_cast<std::ptrdiff_t>(index(growing.size())))->first; }

		void fellSome(int count, float aroundMeters) {
			const world::WorldPoint middle = kLanding + anyColonist().at;
			for (int felled = 0; felled < count; ++felled) {
				std::vector<std::pair<world::ChunkCoordinate, std::size_t>> around;
				for (const auto& [chunk, plants] : standing) {
					for (std::size_t plant = 0; plant < plants.size(); ++plant) {
						if (metersApart(middle, plants[plant].point(chunk)) <= aroundMeters) {
							around.emplace_back(chunk, plant);
						}
					}
				}
				if (around.empty()) {
					return;
				}
				const auto [chunk, plant] = around[index(around.size())];
				fell(chunk, plant);
			}
		}

		// By the spot of a plant as often as not, or on it, as a thing of the same kind.
		void changePiles() {
			if (things.size() > 30 || (!things.empty() && within(0, 2) == 0)) {
				const std::size_t gone = index(things.size());
				world.destroyEntity(things[gone]);
				things.erase(things.begin() + static_cast<std::ptrdiff_t>(gone));
				return;
			}
			if (!things.empty() && within(0, 3) == 0) {
				setPosition(world, things[index(things.size())], kLanding + anywhere());
				return;
			}
			const auto placed = standing.empty() ? standing.end() : std::next(standing.begin(), static_cast<std::ptrdiff_t>(index(standing.size())));
			if (placed != standing.end() && !placed->second.empty() && within(0, 1) == 0) {
				const assets::PlacedEntity& plant = placed->second[index(placed->second.size())];
				addThing(
					world::offset(kLanding, plant.point(placed->first)) + glm::vec2(within(0, 1) == 0 ? 0.0F : 0.12F, 0.0F), plant.defName
				);
				return;
			}
			addThing(anyColonist().at + glm::vec2(between(-15.0F, 15.0F), between(-15.0F, 15.0F)), within(0, 1) == 0 ? kPile : kChest);
		}

		void changeCrates() {
			if (things.empty()) {
				return;
			}
			const EntityID thing = things[index(things.size())];
			if (auto* packaged = world.getComponent<Packaged>(thing)) {
				if (within(0, 1) == 0) {
					packaged->beingCarried = !packaged->beingCarried;
				} else {
					world.removeComponent<Packaged>(thing);
				}
			} else {
				world.addComponent<Packaged>(thing, Packaged{});
			}
		}

		void forgetSomething() {
			const EntityID colonist = anyColonist().id;
			if (within(0, 9) == 0) {
				forgetEverything(colonist);
				return;
			}
			// In the order of their keys, which is the same with every standard library.
			std::map<PlaceKey, world::WorldPoint> known;
			for (const auto& [key, thing] : expected.at(colonist).memory.knownWorldEntities) {
				known.emplace(key, thing.position);
			}
			for (int forgotten = within(1, 12); forgotten > 0 && !known.empty(); --forgotten) {
				const auto thing = std::next(known.begin(), static_cast<std::ptrdiff_t>(index(known.size())));
				forget(colonist, thing->second, thing->first.defNameId);
				known.erase(thing);
			}
		}

		// Something that stands, or something that doesn't. Now and then more than a memory's log of its changes holds.
		void teachSomething() {
			const EntityID colonist = anyColonist().id;
			if (within(0, 11) == 0) {
				for (int thing = 0; thing < 1'100; ++thing) {
					teach(colonist, kLanding + anywhere(), idOf(plantKind(within(0, kPlantKinds - 1))));
				}
				return;
			}
			for (int thing = within(1, 6); thing > 0; --thing) {
				if (within(0, 1) == 0) {
					teach(colonist, kLanding + anywhere(), idOf(within(0, 1) == 0 ? std::string(kPile) : plantKind(within(0, kPlantKinds - 1))));
					continue;
				}
				for (const auto& [chunk, plants] : standing) {
					if (!plants.empty()) {
						const assets::PlacedEntity& plant = plants[index(plants.size())];
						teach(colonist, plant.point(chunk), idOf(plant.defName));
					}
				}
			}
		}

		// --- The plain search ---

		[[nodiscard]] static bool isWithin(glm::dvec2 from, const assets::PlacedEntity& plant, float meters) {
			const glm::vec2 apart(plant.offset.meters() - from);
			return apart.x * apart.x + apart.y * apart.y <= meters * meters;
		}

		void forgetGone(Search& search, const world::WorldPoint& point, std::uint32_t defNameId) {
			search.memory.forgetWorldEntity(point, defNameId);
			if (!assets::AssetRegistry::Get().hasCapability(defNameId, assets::CapabilityType::Carryable)) {
				return;
			}
			const auto isRemembered = [&](const PlaceKey& key) {
				return std::ranges::any_of(expected, [&](const auto& other) { return other.second.memory.getWorldEntity(key) != nullptr; });
			};
			for (auto& [other, held] : expected) {
				std::erase_if(held.memory.knownGone, [&](const PlaceKey& key) { return !isRemembered(key); });
			}
			if (const PlaceKey key = placeKey(point, defNameId); isRemembered(key)) {
				search.memory.noteGone(key);
			}
		}

		void look(EntityID observer, Search& search, const world::WorldPoint& center, float radius, const VisionSystem::SightShape* shape) {
			const world::WorldGrid& grid = world::WorldGrid::active();
			const auto				isSeen = [&](const world::WorldPoint& point) {
				 return metersApart(center, point) <= radius && (shape == nullptr || shape->holds(center, point));
			};
			const auto remember = [&](const world::WorldPoint& point, std::uint32_t defNameId) {
				if (search.memory.rememberWorldEntity(point, defNameId, capabilitiesOf(defNameId)) && search.knowledge.learn(defNameId)) {
					search.learned.push_back(defNameId);
				}
			};
			std::vector<world::ChunkCoordinate> placed;
			grid.chunksNear(center, radius, placed);
			std::erase_if(placed, [&](world::ChunkCoordinate chunk) {
				return !ground.isPlaced(chunk, world::globe::GroundScope::Simulation) || !standing.contains(chunk);
			});

			std::map<PlaceKey, world::WorldPoint> gone;
			for (const auto& [key, known] : search.memory.knownWorldEntities) {
				if (known.defNameId == idOf(kShore) || !isSeen(known.position)) {
					continue;
				}
				const world::ChunkCoordinate chunk = known.position.chunk();
				if (std::ranges::find(placed, chunk) == placed.end()) {
					continue;
				}
				const glm::dvec2   at = grid.metersFromMiddle(chunk, known.position);
				const std::string& defName = assets::AssetRegistry::Get().getDefName(known.defNameId);
				if (std::ranges::none_of(standing.at(chunk), [&](const assets::PlacedEntity& plant) {
						return isWithin(at, plant, 0.2F) && plant.defName == defName;
					})) {
					gone.emplace(key, known.position);
				}
			}

			for (const world::ChunkCoordinate chunk : placed) {
				const glm::dvec2						 at = grid.metersFromMiddle(chunk, center);
				std::vector<const assets::PlacedEntity*> plants;
				for (const assets::PlacedEntity& plant : standing.at(chunk)) {
					if (isWithin(at, plant, radius) && (shape == nullptr || shape->holds(center, plant.point(chunk)))) {
						plants.push_back(&plant);
					}
				}
				// An index gives them by its cells, column by column, and in one as they were filed.
				std::ranges::stable_sort(plants, {}, [](const assets::PlacedEntity* plant) {
					const glm::dvec2 cell = glm::floor(plant->offset.meters() / assets::kPlacedCellSize.meters());
					return std::pair(cell.x, cell.y);
				});
				for (const assets::PlacedEntity* plant : plants) {
					remember(plant->point(chunk), idOf(plant->defName));
				}
			}

			std::erase_if(search.memory.knownCrates, [&](const auto& crate) {
				return !world.isAlive(crate.first) || !world.hasComponent<Packaged>(crate.first);
			});
			for (auto [thing, location, appearance] : world.view<Location, Appearance>()) {
				if (thing == observer || !isSeen(location.point)) {
					continue;
				}
				const std::uint32_t defNameId = idOf(appearance.defName);
				if (world.hasComponent<AgentRadius>(thing)) {
					search.memory.rememberDynamicEntity(moverNameOf(world, thing), defNameId, location.point, simulationSeconds(world));
					continue;
				}
				const PlaceKey key = placeKey(location.point, defNameId);
				if (const auto* packaged = world.getComponent<Packaged>(thing)) {
					if (!packaged->beingCarried) {
						search.memory.rememberCrate(thing, key);
					}
					continue;
				}
				gone.erase(key);
				remember(location.point, defNameId);
			}
			for (const auto& [key, point] : gone) {
				forgetGone(search, point, key.defNameId);
			}

			for (const world::WorldPoint point : ground.shorePointsNear(center.place(), radius, world::globe::GroundScope::Simulation)) {
				if (isSeen(point)) {
					search.memory.rememberWorldEntity(point, idOf(kShore), capabilitiesOf(idOf(kShore)));
					if (search.knowledge.learn(idOf(kShore))) {
						search.learned.push_back(idOf(kShore));
					}
				}
			}
		}

		// --- Telling the two apart ---

		// By name and metres from the landing, so that a failure can be read.
		[[nodiscard]] static std::set<std::string> describe(const Memory& memory) {
			std::set<std::string> known;
			for (const auto& [key, thing] : memory.knownWorldEntities) {
				const glm::dvec2 at = world::offsetExact(kLanding, thing.position);
				known.insert(
					assets::AssetRegistry::Get().getDefName(thing.defNameId) + " at " + std::to_string(at.x) + ", " + std::to_string(at.y) +
					" with " + std::to_string(thing.capabilityMask)
				);
			}
			return known;
		}
		[[nodiscard]] static std::map<MoverName, std::pair<world::WorldPoint, double>> sightings(const Memory& memory) {
			std::map<MoverName, std::pair<world::WorldPoint, double>> seen;
			for (const auto& [who, mover] : memory.knownDynamicEntities) {
				seen.emplace(who, std::pair(mover.lastKnownPosition, mover.lastSeenAt));
			}
			return seen;
		}

		std::uint64_t plantsSown = 0;
		int			  updates = 0;

		construction::OpeningId				 door = construction::kInvalidOpening;
		std::vector<construction::SegmentId> looseWalls;
	};

	class LooksComparedTest : public ::testing::Test {
	  protected:
		void SetUp() override {
			ASSERT_TRUE(construction::test::loadWithOpaqueOpenings());
			assets::AssetRegistry& registry = assets::AssetRegistry::Get();
			registry.clearDefinitions();
			for (int kind = 0; kind < kPlantKinds; ++kind) {
				registry.registerSyntheticDefinition(
					plantKind(kind), bitOf(kind % 2 == 0 ? assets::CapabilityType::Edible : assets::CapabilityType::Harvestable)
				);
			}
			registry.registerSyntheticDefinition(kGrass, 0);
			registry.registerSyntheticDefinition(kHuman, 0);
			registry.registerSyntheticDefinition(kPile, bitOf(assets::CapabilityType::Carryable));
			registry.registerSyntheticDefinition(kChest, bitOf(assets::CapabilityType::Storage));
			registry.registerSyntheticDefinition(
				kShore, static_cast<std::uint16_t>(bitOf(assets::CapabilityType::Drinkable) | bitOf(assets::CapabilityType::Washable))
			);
		}
		void TearDown() override {
			assets::ConstructionRegistry::Get().clear();
			assets::AssetRegistry::Get().clearDefinitions();
		}
	};

	class LooksComparedBySeedTest : public LooksComparedTest, public ::testing::WithParamInterface<std::uint64_t> {};

} // namespace

TEST_P(LooksComparedBySeedTest, EverybodyKnowsWhatAPlainSearchFinds) {
	constexpr int kPasses = 80;
	SCOPED_TRACE("seed " + std::to_string(GetParam()));
	Comparison field(GetParam(), shoreLand());
	field.sowField(900);
	field.addWalls();
	for (const glm::vec2 at : {glm::vec2(0.0F), {6.0F, -6.0F}, {-10.0F, 0.0F}, {20.0F, 5.0F}, {-40.0F, -40.0F}, {5.0F, 15.0F}, {-6.0F, -15.0F}, {50.0F, 30.0F}}) {
		field.addColonist(at);
	}
	for (int pass = 0; pass < kPasses && !HasFailure(); ++pass) {
		SCOPED_TRACE("pass " + std::to_string(pass));
		do {
			field.walk();
			for (int change = pass % 4; change > 0; --change) {
				field.changeSomething();
			}
			field.tick();
		} while (!field.isPassOver());
		field.compare();
	}
}

INSTANTIATE_TEST_SUITE_P(Seeds, LooksComparedBySeedTest, ::testing::Range(std::uint64_t{1}, std::uint64_t{25}));

// Each of two plants so near one another that either stands in for the other when he looks whether it is gone: a pair in
// one chunk, with a key each, and, where a border runs through the field, a pair with one key and the border between them.
TEST_F(LooksComparedTest, PlantsThatStandInForOneAnother) {
	const std::uint32_t kind = idOf(plantKind(0));
	const auto			acrossABorder = [&]() -> std::optional<std::pair<glm::vec2, glm::vec2>> {
		 for (const glm::vec2 along : {glm::vec2(1.0F, 0.0F), glm::vec2(0.0F, 1.0F)}) {
			 for (float aside = 0.0F; aside < 3.0F; aside += 0.07F) {
				 const glm::vec2 line = aside * glm::vec2(along.y, along.x);
				 for (float meters = -kFieldHalfMeters; meters < kFieldHalfMeters; meters += 0.02F) {
					 const glm::vec2 here = line + meters * along;
					 const glm::vec2 there = here + 0.03F * along;
					 if ((kLanding + here).chunk() != (kLanding + there).chunk() && placeKey(kLanding + here, kind) == placeKey(kLanding + there, kind)) {
						 return std::pair(here, there);
					 }
				 }
			 }
		 }
		 return std::nullopt;
	}();
	ASSERT_TRUE(acrossABorder.has_value() || !world::test::isAtPlace({0}));
	const std::pair<glm::vec2, glm::vec2> inOneChunk{{5.0F, 5.0F}, {5.15F, 5.0F}};
	ASSERT_NE(placeKey(kLanding + inOneChunk.first, kind), placeKey(kLanding + inOneChunk.second, kind));

	for (const auto& [first, second] : {inOneChunk, acrossABorder.value_or(inOneChunk)}) {
		for (const bool isAway : {false, true}) {
			for (const bool isSecondFelledFirst : {false, true}) {
				SCOPED_TRACE(testing::Message() << "at " << first.x << ", " << first.y << (isAway ? ", away" : ", there") << (isSecondFelledFirst ? ", second first" : ""));
				Comparison field(1, shoreLand());
				field.sow(first, plantKind(0));
				field.sow(second, plantKind(0));
				field.sowField(0);
				const glm::vec2 near = first + glm::vec2(2.0F, 2.0F);
				const EntityID	colonist = field.addColonist(near);
				const auto		look = [&](glm::vec2 from) {
					 field.moveTo(colonist, from);
					 field.pass();
					 field.compare();
				};
				look(near);
				look(near);
				for (const glm::vec2 felled : {isSecondFelledFirst ? second : first, isSecondFelledFirst ? first : second}) {
					if (isAway) {
						look(near + glm::vec2(0.0F, 32.0F)); // out of sight, and within the reach of a list made near
						field.fellAt(felled);
						look(near + glm::vec2(0.0F, 33.0F));
					} else {
						field.fellAt(felled);
					}
					for (int pass = 0; pass < 3; ++pass) {
						look(near);
					}
				}
			}
		}
	}
}

// The ground itself is dropped, made again, and given a lake, with its chunks placed only some passes later.
TEST_F(LooksComparedTest, GroundThatComesAndGoes) {
	world::globe::test_support::MadeUpGround made(world::WorldGrid::active().planet());
	world::globe::GroundKeeper&				 keeper = made.keeper();
	auto									 hold = made.stand(kLanding.place(), 100.0);
	placeEveryChunk(keeper);

	Comparison field(1, keeper);
	field.sowField(500);
	const EntityID walker = field.addColonist({0.0F, 0.0F});
	field.addColonist({30.0F, -10.0F});
	int		   passes = 0;
	const auto lookFor = [&](int count) {
		for (int pass = 0; pass < count && !HasFailure(); ++pass) {
			SCOPED_TRACE("pass " + std::to_string(passes++));
			field.moveTo(walker, {0.3F * static_cast<float>(passes % 20), 0.0F});
			field.pass();
			field.compare();
		}
	};
	lookFor(5);
	made.addLake({.shore = (kLanding + glm::vec2(0.0F, 12.0F)).place(), .heading = std::numbers::pi, .shoreMeters = 60.0});
	lookFor(2);
	keeper.finish(); // other ground, whose plants wait to be placed
	lookFor(3);
	placeEveryChunk(keeper);
	lookFor(3);
	EXPECT_TRUE(field.world.getComponent<Knowledge>(walker)->knows(idOf(kShore)));

	const world::ChunkCoordinate chunk =
		std::ranges::find_if(field.standing, [](const auto& placed) { return placed.second.size() > 20; })->first;
	keeper.release(hold);
	keeper.update();
	lookFor(2);
	field.growing.at(chunk).erase(field.growing.at(chunk).begin(), field.growing.at(chunk).begin() + 10);
	hold = made.stand(kLanding.place(), 100.0);
	lookFor(2);
	field.store(chunk);
	placeEveryChunk(keeper);
	lookFor(5);
}

// Remembering more than he can, he forgets what he saw longest ago and far off, and nothing near him.
TEST_F(LooksComparedTest, AtTheCapWhatHeSawLongestAgoGoesFirst) {
	Comparison field(3, shoreLand());
	field.sowField(900);
	const EntityID colonist = field.addColonist({-50.0F, 0.0F});
	const Memory&  memory = *field.world.getComponent<Memory>(colonist);

	std::vector<PlaceKey> longAgo;
	const std::uint32_t	  kind = idOf(plantKind(0));
	for (std::size_t thing = 0; thing < Memory::kMaxWorldEntities - 50; ++thing) {
		const world::WorldPoint point =
			kLanding + glm::vec2(2'000.0F + 0.5F * static_cast<float>(thing % 100), 0.5F * static_cast<float>(thing / 100));
		field.teach(colonist, point, kind);
		longAgo.push_back(placeKey(point, kind));
	}
	std::set<PlaceKey> seen;
	for (int pass = 0; pass < 60 && !HasFailure(); ++pass) {
		SCOPED_TRACE("pass " + std::to_string(pass));
		field.moveTo(colonist, {-50.0F + 1.7F * static_cast<float>(pass), 0.0F});
		field.pass();
		seen.merge(field.inSight(colonist));
		EXPECT_TRUE(std::ranges::all_of(seen, [&](const PlaceKey& key) { return memory.getWorldEntity(key) != nullptr; }));
		EXPECT_LE(memory.worldEntityCount(), Memory::kMaxWorldEntities);
	}
	EXPECT_EQ(memory.worldEntityCount(), Memory::kMaxWorldEntities);
	const std::size_t forgotten = longAgo.size() + seen.size() - Memory::kMaxWorldEntities;
	ASSERT_GT(forgotten, 100U);
	for (std::size_t thing = 0; thing < longAgo.size(); ++thing) {
		ASSERT_EQ(memory.getWorldEntity(longAgo[thing]) != nullptr, thing >= forgotten) << thing;
	}
}

// With more round him than he can remember, what he sees stays, whatever else there is just past his sight.
TEST_F(LooksComparedTest, AtTheCapNothingInSightGoesBeforeSomethingOutOfSight) {
	Comparison		  field(5, shoreLand());
	const std::string kind = plantKind(0);
	std::size_t		  pastSight = 0;
	for (float y = -33.0F; y <= 33.0F; y += 0.2F) {
		for (float x = -33.0F; x <= 33.0F; x += 0.2F) {
			const float meters = glm::length(glm::vec2(x, y));
			if (meters > 30.6F && meters < 33.0F && pastSight < Memory::kMaxWorldEntities - 40) {
				field.sow({x, y}, kind);
				++pastSight;
			}
		}
	}
	for (int plant = 0; plant < 30; ++plant) {
		field.sow({-29.0F + 2.0F * static_cast<float>(plant), 0.1F}, kind);
	}
	field.sowField(0);
	const EntityID colonist = field.addColonist({0.0F, 0.0F});
	const Memory&  memory = *field.world.getComponent<Memory>(colonist);
	field.setSight(colonist, 30.0F);
	for (const auto& [chunk, plants] : field.standing) {
		for (const assets::PlacedEntity& plant : plants) {
			field.teach(colonist, plant.point(chunk), idOf(kind));
		}
	}
	const auto knowsAllInSight = [&] {
		const std::set<PlaceKey> seen = field.inSight(colonist);
		return seen.size() >= 30 && std::ranges::all_of(seen, [&](const PlaceKey& key) { return memory.getWorldEntity(key) != nullptr; });
	};
	field.pass();
	EXPECT_TRUE(knowsAllInSight());
	for (int batch = 0; batch < 5; ++batch) {
		SCOPED_TRACE("batch " + std::to_string(batch));
		for (int pile = 0; pile < 60; ++pile) {
			field.addThing({-20.0F + 0.5F * static_cast<float>(pile), 2.0F + static_cast<float>(batch)}, kPile);
		}
		field.pass();
		EXPECT_TRUE(knowsAllInSight());
	}
	EXPECT_EQ(memory.worldEntityCount(), Memory::kMaxWorldEntities);
}
