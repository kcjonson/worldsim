// A whole game, recorded as it is played and played again from the recording.

#include "ForestGame.test.h"
#include "HeadlessGame.h"
#include "MadeUpWork.h"

#include "scenes/game/dev/GroundRefusal.h"
#include "scenes/game/world/HeldOrders.h"
#include "scenes/game/world/MoveOrderGoal.h"
#include "scenes/game/world/recording/OrderRecorder.h"
#include "scenes/game/world/recording/PlayerState.h"

#include <assets/AssetRegistry.h>
#include <construction/ConstructionWorld.h>
#include <ecs/ChunkHolding.h>
#include <ecs/EntityPosition.h>
#include <ecs/InventoryMass.h>
#include <ecs/ItemCounts.test.h>
#include <ecs/MarkRegistry.h>
#include <ecs/StorageChanges.h>
#include <ecs/UniqueItems.h>
#include <ecs/WorkPriorities.h>
#include <ecs/components/Action.h>
#include <ecs/components/Attributes.h>
#include <ecs/components/Colonist.h>
#include <ecs/components/Inventory.h>
#include <ecs/components/Location.h>
#include <ecs/components/Movement.h>
#include <ecs/components/Needs.h>
#include <ecs/components/Packaged.h>
#include <ecs/components/ResourceStack.h>
#include <ecs/components/SourceReachMemo.h>
#include <ecs/components/StorageConfiguration.h>
#include <ecs/components/Task.h>
#include <ecs/components/WorkQueue.h>
#include <ecs/systems/AIDecisionSystem.h>
#include <ecs/systems/ConstructionSystem.h>
#include <ecs/systems/CropSystem.h>
#include <ecs/systems/MarkSystem.h>
#include <ecs/systems/NavigationSystem.h>
#include <ecs/systems/TimeSystem.h>
#include <fields/FieldEntity.h>
#include <fields/RowAxes.h>
#include <fields/WorkedGround.h>
#include <polygon/Polygon.h>
#include <polygon/Region.h>
#include <ticks/Tick.h>
#include <world/coordinates/Frame.h>
#include <worldgen/data/GeneratedWorld.h>

#include <gtest/gtest.h>
#include <test-support/TempFolder.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iterator>
#include <map>
#include <memory>
#include <numbers>
#include <optional>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

namespace {

	using namespace world_sim;

	// Two land, one with a name and a skill that are hard to write down.
	RecordedStart startOfTwo(const worldgen::GeneratedWorld& planet) {
		RecordedStart start = world_sim::testing::startOn(planet);
		start.party = {{.name = "Ann = 1%", .skills = {{"Construction", 7.1F}}}, {.name = "Bo", .skills = {}}};
		return start;
	}

	ecs::EntityID firstColonist(ecs::World& entities) {
		ecs::EntityID lowest = ecs::kInvalidEntity;
		entities.visitEach<ecs::Colonist>([&](ecs::EntityID entity, const ecs::Colonist&) {
			lowest = lowest == ecs::kInvalidEntity ? entity : std::min(lowest, entity);
			return true;
		});
		return lowest;
	}

	// One a step: the next is kept off it once an update has seen it.
	ecs::EntityID put(HeadlessGame& game, const char* defName, float rowsFrom = 4.0F) {
		for (int index = 0; index < 200; ++index) {
			const world::WorldPoint at =
				game.home() + glm::vec2(static_cast<float>(index % 15) * 2.0F - 14.0F, static_cast<float>(index / 15) * 2.0F + rowsFrom);
			if (!game.items().refusalAt(defName, at, 0, ecs::kInvalidEntity, PlacementSystem::PlacementRules::Dev)) {
				return game.items().spawnEntity(defName, at, 0);
			}
		}
		return ecs::kInvalidEntity;
	}

	// Corners off every metre: each must come back to the very millimetre.
	geometry::Ring placedByHand() { return {{0, 0}, {3333, 17}, {3401, 2999}, {-7, 3101}}; }

	// In a frame of its own.
	bool drawField(HeadlessGame& game, glm::vec2 from, const geometry::Ring& ring, bool overAPlant = false) {
		for (int index = 0; index < 60; ++index) {
			const world::Frame frame = world::Frame::at(game.home() + from + glm::vec2(0.0F, static_cast<float>(index)));
			if (overAPlant && game.entities().getSystem<ecs::ConstructionSystem>().wouldClear(frame.ring(ring)).standing.empty()) {
				continue;
			}
			if (fields::makeField(game.entities(), game.running().fields(), game.running().drawnAreas(), frame, ring, 30'500).refusal.empty()) {
				return true;
			}
		}
		return false;
	}

	construction::FoundationId drawFloor(HeadlessGame& game, const world::WorldPoint& corner) {
		construction::ConstructionWorld&	 built = game.plans().world();
		const std::vector<world::WorldPoint> corners{
			corner, corner + glm::vec2(3.0F, 0.0F), corner + glm::vec2(3.0F, 3.0F), corner + glm::vec2(0.0F, 3.0F)
		};
		if (!foundationGroundRefusal(&game.entities().getSystem<ecs::NavigationSystem>(), corners).empty()) {
			return construction::kInvalidFoundation;
		}
		const world::Frame frame = built.frameAt(corner);
		const auto		   floor = built.commitFoundation(frame, frame.millimeters(corners), "Wood");
		return floor.ok() && game.plans().foundations().spawnBlueprintEntity(floor.id) != ecs::kInvalidEntity ? floor.id
																											  : construction::kInvalidFoundation;
	}

	// What the player does at one moment of a game: the same whoever plays it, each call one order.
	class OrdersOfAMoment {
	  public:
		explicit OrdersOfAMoment(HeadlessGame& game)
			: game(game),
			  held(walks),
			  first(firstColonist(game.entities())) {}

		// What the orders are about, over the steps before them.
		void prepare(int step) {
			construction::ConstructionWorld& built = game.plans().world();
			if (step == 10) {
				ASSERT_EQ(giveWork(game, {.colonists = 2}), "");
			} else if (step == 12) {
				station = put(game, "CraftingArea");
			} else if (step == 13) {
				bed = put(game, "StrawBed");
			} else if (step == 14) {
				ASSERT_TRUE(station != ecs::kInvalidEntity && bed != ecs::kInvalidEntity);
				const world::WorldPoint				 corner = built.foundations().front().ring.front() + glm::vec2(0.5F, 0.5F);
				const std::vector<world::WorldPoint> along{corner, corner + glm::vec2(3.0F, 0.0F), corner + glm::vec2(3.0F, 3.0F)};
				ASSERT_EQ(game.plans().devCommitWalls(along, "Wood", "Standard", built.foundations().front().id, false).committed, 2);
				ASSERT_NE(
					game.plans().devCommitOpening(built.segments().front().id, 0.5F, "Door", "Regular", false), construction::kInvalidOpening
				);
			} else if (step == 15) {
				spot = put(game, "SleepingSpot", 12.0F); // clear of where the bed is sent
			} else if (step == 16) {
				shelf = put(game, "Shelf");
			} else if (step == 17) {
				ASSERT_TRUE(spot != ecs::kInvalidEntity && shelf != ecs::kInvalidEntity);
			}
		}

		void takeOver() {
			const world::WorldPoint at = game.entities().getComponent<ecs::Location>(first)->point;
			ASSERT_EQ(held.control(game.entities(), first), ecs::AIDecisionSystem::OrderRefusal::None);
			ASSERT_TRUE(held.walk(game.entities(), first, at + glm::vec2(6.0F, 0.0F)).has_value());
		}
		void giveHeld() { EXPECT_TRUE(held.give(game.entities()).empty()); }

		// The player's own lists, plans, and things.
		[[nodiscard]] std::vector<std::function<void()>> others() {
			ecs::World&						 entities = game.entities();
			construction::ConstructionWorld& built = game.plans().world();
			fields::FieldStore&				 drawnFields = game.running().fields();
			return {
				[&] {
					for (int index = 0; index < 60 && floor == construction::kInvalidFoundation; ++index) {
						corner = game.home() + glm::vec2(-24.0F, static_cast<float>(index) - 30.0F);
						floor = drawFloor(game, corner);
					}
					EXPECT_NE(floor, construction::kInvalidFoundation);
				},
				[&] {
					EXPECT_TRUE(game.plans().demolishFoundation(floor).given);
					EXPECT_EQ(built.get(floor), nullptr);
				},
				[&] { EXPECT_NE(drawFloor(game, corner), construction::kInvalidFoundation) << "where the canceled one was"; },
				[&] { EXPECT_TRUE(built.setDoorSetting(built.openings().front().id, construction::DoorSetting::LockedClosed)); },
				[&] { EXPECT_TRUE(game.plans().demolishWall(built.segments().back().id).given); },
				[&] { EXPECT_TRUE(drawField(game, {20.0F, -30.0F}, placedByHand())); },
				[&] { EXPECT_EQ(drawnFields.rename(drawnFields.all().front().id, "North"), ""); },
				[&] {
					const std::uint32_t crop = assets::AssetRegistry::Get().getDefNameId("CropOne");
					EXPECT_EQ(drawnFields.setCrop(drawnFields.all().front().id, crop), "");
				},
				[&] {
					ecs::MarkRegistry& marks = entities.getSystem<ecs::MarkSystem>().registry();
					EXPECT_TRUE(marks.unmark(marks.all().begin()->first));
				},
				[&] { entities.getComponent<ecs::WorkQueue>(station)->addJob("Recipe_AxePrimitive", 1); },
				[&] { ecs::setWorkPriority(entities, game.data().rules().entries.workRows, first, {0}, ecs::kWorkForbidden); },
				[&] { ecs::setCommunal(entities, bed); },
				[&] {
					const world::WorldPoint to = entities.getComponent<ecs::Location>(bed)->point + glm::vec2(0.5F, 0.0F);
					ecs::package(entities, bed, ecs::Packaged{.targetPosition = to, .targetRotation = 0.0F});
				},
				[&] { EXPECT_NE(put(game, "StorageBox"), ecs::kInvalidEntity); },
				[&] { EXPECT_TRUE(game.running().takeApart(shelf)); },
				[&] { EXPECT_TRUE(game.running().cancelTakeApart(shelf)); },
				[&] { EXPECT_TRUE(game.running().takeApart(shelf)); },
				[&] {
					spotAt = entities.getComponent<ecs::Location>(spot)->point;
					EXPECT_TRUE(game.running().takeApart(spot));
					EXPECT_FALSE(entities.isAlive(spot)) << "at once";
				},
				[&] {
					EXPECT_FALSE(game.items().refusalAt("SleepingSpot", spotAt, 0, ecs::kInvalidEntity, PlacementSystem::PlacementRules::Dev));
					EXPECT_NE(game.items().spawnEntity("SleepingSpot", spotAt, 0), ecs::kInvalidEntity);
				},
			};
		}

	  private:
		HeadlessGame&			   game;
		MoveOrder				   walks;
		HeldOrders				   held;
		ecs::EntityID			   first;
		ecs::EntityID			   station = ecs::kInvalidEntity;
		ecs::EntityID			   bed = ecs::kInvalidEntity;
		ecs::EntityID			   spot = ecs::kInvalidEntity;
		ecs::EntityID			   shelf = ecs::kInvalidEntity;
		world::WorldPoint		   spotAt;
		world::WorldPoint		   corner;
		construction::FoundationId floor = construction::kInvalidFoundation;
	};

	bool sameSums(const std::vector<ecs::SimulationChecksum>& played, const std::vector<ecs::SimulationChecksum>& again) {
		if (played.size() != again.size()) {
			ADD_FAILURE() << played.size() << " steps against " << again.size();
			return false;
		}
		for (std::size_t step = 0; step < played.size(); ++step) {
			const std::vector<ecs::ChecksumPart> unlike = played[step].partsUnlike(again[step]);
			for (const ecs::ChecksumPart part : unlike) {
				ADD_FAILURE() << ecs::checksumPartName(part) << " first differs at step " << step + 1;
			}
			if (!unlike.empty()) {
				return false;
			}
		}
		return true;
	}

	TEST(RecordedGameTest, ReadsBackAsItWasWritten) {
		const std::shared_ptr<const worldgen::GeneratedWorld> planet = world_sim::testing::forest();
		const RecordedStart									  start = startOfTwo(*planet);
		const RecordedOrder order{.updates = 12'345, .line = {.verb = "craft", .values = {{"thing", "A = 50% b"}, {"only", ""}}}};

		std::istringstream	text(textOf(start) + textOf(order));
		const RecordingRead read = readRecording(text);
		ASSERT_TRUE(read.game.has_value()) << read.problem;
		EXPECT_EQ(textOf(read.game->start), textOf(start));
		EXPECT_EQ(read.game->start.party[0].name, "Ann = 1%");
		EXPECT_EQ(read.game->start.clockStart.clockSecondsAtStart, start.clockStart.clockSecondsAtStart);
		ASSERT_EQ(read.game->orders.size(), 1U);
		EXPECT_EQ(read.game->orders[0].updates, order.updates);
		EXPECT_EQ(read.game->orders[0].line.values, order.line.values);

		std::istringstream noStart("1 mark kind=hunt\n");
		EXPECT_FALSE(readRecording(noStart).game.has_value());
		std::istringstream old("game sessionSeed=7 worldSeed=1\n0.5 speed to=2\n");
		EXPECT_EQ(readRecording(old).problem, "line 1: another version of the game recorded it, in a form this one can't play");
	}

	TEST(RecordedGameTest, WhoseAnItemIsHasNoOrder) {
		const PlayerState before;
		PlayerState		  after;
		after.owners[7] = {.colonist = 3, .given = true}; // 7 is no thing that stands on the ground
		const std::vector<RecordedLine> lines = ordersBetween(before, after, assets::EntryLibrary{});
		ASSERT_EQ(lines.size(), 1U);
		EXPECT_EQ(lines[0].verb, kUnrecordedVerb);
		EXPECT_EQ(lines[0].value("what"), "owner of an item");
	}

	// A mark on an animal is recorded with its key, and so is taking it off while the animal is not simulated.
	TEST(RecordedGameTest, AMarkOnAnAnimalNamesTheAnimal) {
		assets::EntryLibrary entries;
		entries.marks.push_back({.id = "hunt"});
		const ecs::AnimalKey deer({.band = -3, .number = 12}, ecs::kLooseAnimals, 5);
		const PlayerState	 unmarked;
		PlayerState			 marked;
		marked.marks.emplace(deer, PlayerState::PlayersMark{.kind = {.index = 0}, .defName = "RedDeer", .position = world::test::origin(), .creature = deer});
		for (const auto& [verb, lines] : {std::pair("mark", ordersBetween(unmarked, marked, entries)), std::pair("unmark", ordersBetween(marked, unmarked, entries))}) {
			ASSERT_EQ(lines.size(), 1U);
			EXPECT_EQ(lines[0].verb, verb);
			EXPECT_EQ(lines[0].value("on"), "creature");
			EXPECT_EQ(readAnimal(lines[0].value("animal")), deer);
		}
		EXPECT_FALSE(readAnimal("1,2,3").has_value());
		EXPECT_FALSE(readAnimal("1,2,-3,4").has_value());
	}

	// A recorded mark goes on the animal it names and not on the nearest of its kind, and comes off it when it is not
	// simulated.
	TEST(HeadlessGameTest, ARecordedMarkFindsItsAnimal) {
		const GameData										  data;
		const std::shared_ptr<const worldgen::GeneratedWorld> planet = world_sim::testing::forest();
		const RecordedStart									  start = startOfTwo(*planet);
		const ecs::AnimalKey								  farDeer(start.drop.chunk(), 0, 0);
		const ecs::AnimalKey								  nearDeer(start.drop.chunk(), 0, 1);
		const auto											  order = [&](const char* verb, std::uint64_t updates) {
			   return RecordedOrder{
				   .updates = updates,
				   .line = {
					   .verb = verb,
					   .values = {
						   {"kind", "hunt"}, {"on", "creature"}, {"thing", "RedDeer"}, {"at", pointValue(start.drop)}, {"animal", animalValue(farDeer)}
					   }
				   }
			   };
		};
		HeadlessGame game({
			.data = data,
			.planet = planet,
			.game = {.start = start, .orders = {order("mark", 0), order("unmark", 10)}},
			.workers = Workers::WaitedFor,
		});
		ecs::World&		   entities = game.entities();
		const auto&		   animals = data.rules().wildAnimals;
		const ecs::EntityID deer = animals.spawn(entities, farDeer, "RedDeer", start.drop + glm::vec2(30.0F, 0.0F));
		ASSERT_NE(deer, ecs::kInvalidEntity);
		ASSERT_NE(animals.spawn(entities, nearDeer, "RedDeer", start.drop + glm::vec2(1.0F, 0.0F)), ecs::kInvalidEntity);
		const ecs::MarkRegistry& marks = entities.getSystem<ecs::MarkSystem>().registry();
		game.step();
		game.step();
		EXPECT_TRUE(marks.marked(farDeer));
		EXPECT_FALSE(marks.marked(nearDeer));
		entities.destroyEntity(deer);
		for (int step = 0; step < 40; ++step) {
			game.step();
		}
		EXPECT_TRUE(marks.empty());
		EXPECT_EQ(game.orders().refusals(), std::vector<std::string>{});
	}

	// A carrier can stop short of the spot beside the field, so every walk off it is ended just inside its edge here.
	TEST(HeadlessGameTest, WhatIsCarriedOffAFieldLiesOffItForGood) {
		const GameData										  data;
		const std::shared_ptr<const worldgen::GeneratedWorld> planet = world_sim::testing::forest();
		HeadlessGame game({.data = data, .planet = planet, .game = {.start = startOfTwo(*planet), .orders = {}}, .workers = Workers::WaitedFor});
		ecs::World&	 entities = game.entities();
		game.step();
		// Tilling it takes them hours, and the piles are to be gone sooner.
		const assets::EntryLibrary& entries = data.rules().entries;
		ecs::setWorkPriority(entities, entries.workRows, ecs::kEveryone, entries.findWorkRow("plant"), ecs::kWorkForbidden);

		const fields::Field* field = nullptr;
		world::WorldPoint	 corner;
		for (int index = 0; field == nullptr && index < 400; ++index) {
			corner = game.home() + glm::vec2(static_cast<float>(index % 20) * 2.0F - 20.0F, static_cast<float>(index / 20) * 2.0F + 4.0F);
			const world::Frame	 frame = world::Frame::at(corner);
			const geometry::Ring ring{{0, 0}, {5000, 0}, {5000, 5000}, {0, 5000}};
			const ecs::FieldLeft left = entities.getSystem<ecs::ConstructionSystem>().wouldClear(frame.ring(ring));
			if (left.isClear() &&
				fields::makeField(entities, game.running().fields(), game.running().drawnAreas(), frame, ring, 0).refusal.empty()) {
				field = game.running().fields().get(1);
			}
		}
		ASSERT_NE(field, nullptr);
		const ecs::EntityID owner = field->entity;
		const ecs::FootprintBounds ground(field->outline);
		for (const glm::vec2 at : std::vector<glm::vec2>{{1.0F, 1.0F}, {2.5F, 1.0F}, {4.0F, 1.0F}, {4.0F, 2.5F}, {4.0F, 4.0F}, {2.5F, 4.0F}, {1.0F, 4.0F}, {1.0F, 2.5F}}) {
			game.items().dropPiles(ecs::GoodsForTest::of("Wood", 10), corner + at, corner + at);
		}
		const auto onTheField = [&] {
			int piles = 0;
			for (const auto [pile, location, stack] : entities.view<ecs::Location, ecs::ResourceStack>()) {
				piles += ground.contains(location.point) ? 1 : 0;
			}
			return piles;
		};
		ASSERT_EQ(onTheField(), 8);

		const ecs::MarkRegistry& marks = entities.getSystem<ecs::MarkSystem>().registry();
		const auto				 endWalksAtTheEdge = [&] {
			int ended = 0;
			for (auto [colonist, task, location, walk] : entities.view<ecs::Task, ecs::Location, ecs::MovementTarget>()) {
				if (task.state != ecs::TaskState::Moving || !task.chain.carriesOff || task.chain.takenQuantity == 0 || !ground.contains(location.point)) {
					continue;
				}
				const world::WorldPoint edge = ground.nearestOutside(location.point, 0.0F);
				const world::Frame		frame = world::Frame::at(edge);
				const glm::vec2			inward = frame.meters(location.point);
				if (const float depth = glm::length(inward); depth > 0.1F && depth < 1.0F) {
					ecs::setPosition(entities, colonist, frame.point(inward * (0.1F / depth)));
					task.state = ecs::TaskState::Arrived;
					walk.active = false;
					++ended;
				}
			}
			return ended;
		};
		int						 ended = 0;
		std::vector<ecs::MarkTarget> marked;
		for (int step = 0, stepsClear = 0; step < 3000 && stepsClear < 120; ++step) {
			game.step();
			ended += endWalksAtTheEdge();
			for (const auto& [thing, mark] : marks.all()) {
				if (std::ranges::find(mark.regions, owner) != mark.regions.end() && std::ranges::find(marked, thing) == marked.end()) {
					marked.push_back(thing);
				}
			}
			stepsClear = onTheField() == 0 && marks.regionMarkCount(owner) == 0 ? stepsClear + 1 : 0;
		}
		EXPECT_GE(ended, 8);
		EXPECT_EQ(marked.size(), 8U) << "a thing set down on the field again has a mark of its own";
		EXPECT_EQ(onTheField(), 0);
		EXPECT_EQ(marks.regionMarkCount(owner), 0U);
	}

	// The shipped rules and assets, and nobody's hand in it once the crop is chosen. Needs are kept full, and a crop ripens as soon
	// as all of the field is sown, or it would take a year. Without it each part may work and the next never come.
	TEST(HeadlessGameTest, AFieldGrownFromWildSeedIsSownAgainAndAgainFromItsOwnGrain) {
		const GameData										  data;
		const std::shared_ptr<const worldgen::GeneratedWorld> planet = world_sim::testing::forest(120);
		RecordedStart										  start = startOfTwo(*planet);
		start.party = {{.name = "Ann", .skills = {{"Farming", 20.0F}}}, {.name = "Bo", .skills = {{"Farming", 20.0F}}}};
		HeadlessGame game({.data = data, .planet = planet, .game = {.start = start, .orders = {}}, .workers = Workers::WaitedFor});
		ecs::World&	 entities = game.entities();
		auto&		 crops = entities.getSystem<ecs::CropSystem>();
		game.step();
		const ecs::EntityID box = put(game, "StorageBox");
		ASSERT_NE(box, ecs::kInvalidEntity);
		game.step();

		const geometry::Ring ring{{0, 0}, {3000, 0}, {3000, 2000}, {0, 2000}};
		auto&				 construction = entities.getSystem<ecs::ConstructionSystem>();
		fields::FieldStore&	 drawnFields = game.running().fields();
		world::WorldPoint	 corner;
		for (int index = 0; drawnFields.all().empty() && index < 400; ++index) {
			corner = game.home() + glm::vec2(static_cast<float>(index % 20) * 2.0F - 20.0F, static_cast<float>(index / 20) * 2.0F - 24.0F);
			const world::Frame frame = world::Frame::at(corner);
			if (construction.wouldClear(frame.ring(ring)).isClear()) {
				(void)fields::makeField(entities, drawnFields, game.running().drawnAreas(), frame, ring, 0);
			}
		}
		ASSERT_EQ(drawnFields.all().size(), 1U);
		// Off the field on every side, as one or another may stand where nobody gets to it.
		for (const glm::vec2 at : {glm::vec2{-3.0F, 1.0F}, glm::vec2{6.0F, 1.0F}, glm::vec2{1.5F, -3.0F}, glm::vec2{1.5F, 5.0F}}) {
			game.items().spawnEntity("CropOne", corner + at, 0);
		}
		ASSERT_EQ(drawnFields.setCrop(drawnFields.all().front().id, assets::AssetRegistry::Get().getDefNameId("CropOne")), "");

		const auto squareMeters = [&game](fields::GroundState state) {
			double area = 0.0;
			for (const fields::GroundPatch& patch : game.running().workedGround().patches()) {
				for (const geometry::RegionPolygon& polygon : patch.ground) {
					area += patch.use.state == state ? geometry::regionAreaSquareMeters(polygon) : 0.0;
				}
			}
			return area;
		};
		int timesSown = 0;
		for (std::uint32_t step = 0; step < ticks::updatesFor(2400.0) && timesSown < 3; ++step) {
			for (auto [colonist, needs] : entities.view<ecs::NeedsComponent>()) {
				for (ecs::Need& need : needs.all()) {
					need.value = 100.0F;
				}
			}
			game.step();
			const std::vector<fields::Planting>& plantings = crops.plantings().all();
			const bool isGreen = !plantings.empty() && std::ranges::all_of(plantings, [](const fields::Planting& planting) {
				return planting.growth.degreeDays < 1000.0;
			});
			if (isGreen && squareMeters(fields::GroundState::Sown) > 5.9) {
				++timesSown;
				std::vector<fields::PlantingId> sown;
				std::ranges::transform(plantings, std::back_inserter(sown), &fields::Planting::id);
				for (const fields::PlantingId planting : sown) {
					crops.setGrowth(planting, {.degreeDays = 3000.0});
				}
			}
		}
		EXPECT_EQ(timesSown, 3) << "Tilled " << squareMeters(fields::GroundState::Tilled) << ", Sown "
								<< squareMeters(fields::GroundState::Sown) << ", Worked " << squareMeters(fields::GroundState::Worked)
								<< " square metres, and grain in the box: "
								<< ecs::availableQuantity(*entities.getComponent<ecs::Inventory>(box), "CropOneGrain");
	}

	// Two pieces of furniture given each other's places, by the game's own rule for setting a crate down.
	TEST(HeadlessGameTest, TwoPiecesOfFurnitureTradePlaces) {
		const GameData										  data;
		const std::shared_ptr<const worldgen::GeneratedWorld> planet = world_sim::testing::forest();
		HeadlessGame game({.data = data, .planet = planet, .game = {.start = startOfTwo(*planet), .orders = {}}, .workers = Workers::WaitedFor});
		ecs::World&	 entities = game.entities();
		game.step();
		const ecs::EntityID box = put(game, "StorageBox");
		game.step();
		const ecs::EntityID shelf = put(game, "Shelf");
		game.step();
		ASSERT_TRUE(box != ecs::kInvalidEntity && shelf != ecs::kInvalidEntity);
		const world::WorldPoint boxAt = entities.getComponent<ecs::Location>(box)->point;
		const world::WorldPoint shelfAt = entities.getComponent<ecs::Location>(shelf)->point;
		ecs::package(entities, box, ecs::Packaged{.targetPosition = shelfAt, .targetRotation = 0.0F});
		ecs::package(entities, shelf, ecs::Packaged{.targetPosition = boxAt, .targetRotation = 0.0F});
		entities.getSystem<ecs::TimeSystem>().setSpeed(ecs::GameSpeed::VeryFast);

		const auto isSetUp = [&](ecs::EntityID item) { return !entities.hasComponent<ecs::Packaged>(item); };
		const auto isOnACrate = [&](ecs::EntityID item, ecs::EntityID other) {
			const auto* crate = entities.getComponent<ecs::Packaged>(other);
			return isSetUp(item) && crate != nullptr && !crate->beingCarried &&
				   world::distanceMeters(entities.getComponent<ecs::Location>(item)->point, entities.getComponent<ecs::Location>(other)->point) < 0.5;
		};
		for (std::uint32_t step = 0; step < ticks::updatesFor(300.0) && !(isSetUp(box) && isSetUp(shelf)); ++step) {
			game.step();
			ASSERT_FALSE(isOnACrate(box, shelf) || isOnACrate(shelf, box)) << "step " << step;
		}
		ASSERT_TRUE(isSetUp(box) && isSetUp(shelf));
		EXPECT_EQ(entities.getComponent<ecs::Location>(box)->point, shelfAt);
		EXPECT_EQ(entities.getComponent<ecs::Location>(shelf)->point, boxAt);
	}

	// The first is set up over the ground she stands on, which says nothing of the next: she is moved off it and goes on.
	TEST(HeadlessGameTest, TwoCratesAreSetUpOneAfterTheOther) {
		const GameData		 data;
		HeadlessGame::Args args = world_sim::testing::forestGame(data);
		// WaitedFor brings the Shelf into the mesh before the update she asks for her next route in. In the game that is an
		// update late, so she asks from where it now stands.
		args.workers = Workers::LandWhenDone;
		HeadlessGame game(std::move(args));
		ecs::World&	 entities = game.entities();
		const auto&	 navigation = entities.getSystem<ecs::NavigationSystem>();
		game.step();

		constexpr glm::vec2 kShelfGoal{5.0F, 0.0F};
		constexpr glm::vec2 kBoxCrate{6.0F, 1.8F};
		constexpr glm::vec2 kBoxGoal{0.0F, -3.0F};
		const auto			fits = [&game](const char* defName, const world::WorldPoint& at) {
			 return !game.items().refusalAt(defName, at, 0, ecs::kInvalidEntity, PlacementSystem::PlacementRules::Dev);
		};
		std::optional<world::WorldPoint> spot;
		for (int index = 0; index < 200 && !spot.has_value(); ++index) {
			const world::WorldPoint at =
				game.home() + glm::vec2(static_cast<float>(index % 15) * 2.0F - 14.0F, static_cast<float>(index / 15) * 2.0F + 4.0F);
			if (fits("Shelf", at) && fits("Shelf", at + kShelfGoal) && fits("StorageBox", at + kBoxCrate) && fits("StorageBox", at + kBoxGoal)) {
				spot = at;
			}
		}
		ASSERT_TRUE(spot.has_value());
		const ecs::EntityID shelf = game.items().spawnEntity("Shelf", *spot, 0);
		const ecs::EntityID box = game.items().spawnEntity("StorageBox", *spot + kBoxCrate, 0);
		ASSERT_TRUE(shelf != ecs::kInvalidEntity && box != ecs::kInvalidEntity);
		const auto whereIs = [&entities](ecs::EntityID entity) { return entities.getComponent<ecs::Location>(entity)->point; };
		const auto isSetUp = [&entities](ecs::EntityID item) { return !entities.hasComponent<ecs::Packaged>(item); };
		ecs::package(entities, shelf, ecs::Packaged{});
		ecs::package(entities, box, ecs::Packaged{});

		// She sees both crates before either has a spot.
		const ecs::EntityID ann = firstColonist(entities);
		for (std::uint32_t step = 0; step < ticks::updatesFor(1.0); ++step) {
			ecs::setPosition(entities, ann, *spot + glm::vec2(1.0F, 2.0F));
			game.step();
		}
		const world::WorldPoint shelfAt = *spot + kShelfGoal;
		const world::WorldPoint boxAt = *spot + kBoxGoal;
		ecs::package(entities, shelf, ecs::Packaged{.targetPosition = shelfAt, .targetRotation = 0.0F});
		ecs::package(entities, box, ecs::Packaged{.targetPosition = boxAt, .targetRotation = 0.0F});
		entities.getSystem<ecs::TimeSystem>().setSpeed(ecs::GameSpeed::Fast);

		for (std::uint32_t step = 0; step < ticks::updatesFor(30.0) && !isSetUp(shelf); ++step) {
			game.step();
		}
		ASSERT_TRUE(isSetUp(shelf));
		ASSERT_FALSE(isSetUp(box));
		// The Shelf is 1 m by 0.4 m.
		const glm::vec2 stands = world::offset(shelfAt, whereIs(ann));
		ASSERT_TRUE(std::abs(stands.x) < 0.5F && std::abs(stands.y) < 0.2F) << "test setup: she stands outside it, at " << stands.x << ", " << stands.y;
		ASSERT_FALSE(navigation.placedObstacleInNavMesh(shelf)) << "test setup: the mesh has it before she picks her next work";

		for (std::uint32_t step = 0; step < ticks::updatesFor(60.0) && !isSetUp(box); ++step) {
			game.step();
			const auto* memo = entities.getComponent<ecs::SourceReachMemo>(ann);
			ASSERT_NE(memo, nullptr);
			if (!HasFailure()) {
				EXPECT_TRUE(memo->verdictCount() == 0 && memo->waysToProve.empty())
					<< "she holds a failed route against the box, step " << step;
			}
		}
		EXPECT_TRUE(isSetUp(box));
		EXPECT_EQ(whereIs(shelf), shelfAt);
		EXPECT_EQ(whereIs(box), boxAt);
	}

	TEST(HeadlessGameTest, ARecordedGameIsPlayedAgain) {
		const GameData data;
		ASSERT_EQ(data.errors(), std::vector<std::string>{});
		const std::shared_ptr<const worldgen::GeneratedWorld> planet = world_sim::testing::forest();
		const RecordedStart									  start = startOfTwo(*planet);
		const auto											  args = [&](RecordedGame recorded) {
			   return HeadlessGame::Args{.data = data, .planet = planet, .game = std::move(recorded), .workers = Workers::WaitedFor};
		};
		constexpr int kSteps = 150;

		const test_support::TempFolder		 folder("recorded-game");
		const auto							 file = folder.path() / "orders.txt";
		OrderRecordings						 recordings(file);
		std::vector<ecs::SimulationChecksum> played;
		{
			HeadlessGame  game(args({.start = start, .orders = {}}));
			const OrderRecorder::Args recorded{
				.start = start,
				.world = game.entities(),
				.construction = game.plans().world(),
				.fields = game.running().fields(),
				.worked = game.running().workedGround(),
				.entries = data.rules().entries
			};
			const std::unique_ptr<OrderRecorder> recorder = recordings.next(recorded);
			ASSERT_NE(recorder, nullptr);
			auto&				entities = game.entities();
			auto&				decisions = entities.getSystem<ecs::AIDecisionSystem>();
			const ecs::EntityID first = firstColonist(entities);
			// The replay has to come to the same sums, so an order that shows in one was carried out there too.
			const auto shows = [&game](ecs::ChecksumPart part, const auto& order) {
				const ecs::SimulationChecksum before = game.checksum();
				order();
				EXPECT_NE(game.checksum().of(part), before.of(part)) << ecs::checksumPartName(part);
			};
			construction::ConstructionWorld& built = game.plans().world();
			ecs::EntityID					 station = ecs::kInvalidEntity;
			ecs::EntityID					 ownBed = ecs::kInvalidEntity;
			ecs::EntityID					 sharedBed = ecs::kInvalidEntity;
			fields::FieldStore&				 drawnFields = game.running().fields();
			// As many corners as a painted field may have.
			geometry::Ring painted;
			for (int corner = 0; corner < drawnFields.config().outline.maxPoints; ++corner) {
				const double angle = 2.0 * std::numbers::pi * corner / drawnFields.config().outline.maxPoints;
				painted.push_back({std::llround(2500.0 * std::cos(angle)), std::llround(2500.0 * std::sin(angle))});
			}
			for (int step = 0; step < kSteps; ++step) {
				if (step == 45) {
					shows(ecs::ChecksumPart::Fields, [&] { EXPECT_TRUE(drawField(game, {-20.0F, -30.0F}, painted)); });
				} else if (step == 46) {
					shows(ecs::ChecksumPart::Fields, [&] {
						EXPECT_TRUE(drawField(game, {20.0F, -30.0F}, placedByHand(), true));
						EXPECT_EQ(drawnFields.rename(2, "By the creek = 50%"), "");
					});
				} else if (step == 47) {
					shows(ecs::ChecksumPart::Fields, [&] { EXPECT_EQ(drawnFields.setRows(1, 90'000), ""); });
					shows(ecs::ChecksumPart::Fields, [&] {
						EXPECT_EQ(drawnFields.setCrop(1, assets::AssetRegistry::Get().getDefNameId("CropOne")), "");
					});
					shows(ecs::ChecksumPart::Fields, [&] { EXPECT_EQ(drawnFields.rename(1, "North"), ""); });
				} else if (step == 77) {
					shows(ecs::ChecksumPart::Fields, [&] { EXPECT_EQ(drawnFields.setCrop(1, 0), ""); });
				} else if (step == 78) {
					ASSERT_NE(drawnFields.get(2), nullptr);
					EXPECT_GT(entities.getSystem<ecs::MarkSystem>().registry().regionMarkCount(drawnFields.get(2)->entity), 0U);
					shows(ecs::ChecksumPart::Goals, [&] { EXPECT_EQ(fields::removeField(entities, drawnFields, 2), ""); });
				} else if (step == 10 || step == 11) {
					ASSERT_EQ(giveWork(game, {.colonists = 2}), "");
				} else if (step == 12) {
					station = put(game, "CraftingArea");
				} else if (step == 13) {
					ownBed = put(game, "StrawBed");
				} else if (step == 14) {
					sharedBed = put(game, "StrawBed");
				} else if (step == 20) {
					ASSERT_TRUE(station != ecs::kInvalidEntity && ownBed != ecs::kInvalidEntity && sharedBed != ecs::kInvalidEntity);
					using ecs::ChecksumPart;
					auto* queue = entities.getComponent<ecs::WorkQueue>(station);
					ASSERT_NE(queue, nullptr);
					shows(ChecksumPart::Goals, [&] { queue->addJob("StorageBox", 2); });
					shows(ChecksumPart::Goals, [&] { queue->addJob("Recipe_AxePrimitive", 1); });
					ecs::EntityID container = ecs::kInvalidEntity;
					entities.visitEach<ecs::StorageConfiguration>([&container](ecs::EntityID entity, const ecs::StorageConfiguration&) {
						container = entity;
						return false;
					});
					ASSERT_NE(container, ecs::kInvalidEntity);
					shows(ChecksumPart::Goals, [&] {
						auto& storage = *entities.getComponent<ecs::StorageConfiguration>(container);
						storage.clear();
						storage.takeCategory(assets::ItemCategory::Food);
						storage.refuseItem("Berry", assets::ItemCategory::Food);
						storage.takeCategory(assets::ItemCategory::RawMaterial);
						storage.setRule({.defName = "*", .category = assets::ItemCategory::RawMaterial, .minAmount = 10, .maxAmount = 20});
						storage.setRule({.defName = "Stick", .category = assets::ItemCategory::RawMaterial, .minAmount = 3, .maxAmount = 9});
						EXPECT_FALSE(storage.refusedItems.empty() || storage.untakenCategories.empty());
						ecs::storageChanged(entities);
					});
					shows(ChecksumPart::Inventories, [&] { ecs::setCommunal(entities, sharedBed); });
					shows(ChecksumPart::Inventories, [&] { ecs::giveTo(entities, ownBed, first); });
					shows(ChecksumPart::Goals, [&] {
						ecs::setWorkPriority(entities, data.rules().entries.workRows, first, {0}, ecs::kWorkForbidden);
					});
				} else if (step == 25) {
					const world::WorldPoint corner = built.foundations().front().ring.front() + glm::vec2(0.5F, 0.5F);
					shows(ecs::ChecksumPart::Construction, [&] {
						const std::vector<world::WorldPoint> along{corner, corner + glm::vec2(3.0F, 0.0F), corner + glm::vec2(3.0F, 3.0F)};
						EXPECT_EQ(game.plans().devCommitWalls(along, "Wood", "Standard", built.foundations().front().id, false).committed, 2);
					});
					shows(ecs::ChecksumPart::Construction, [&] {
						const construction::SegmentId wall = built.segments().front().id;
						EXPECT_NE(game.plans().devCommitOpening(wall, 0.5F, "Door", "Regular", false), construction::kInvalidOpening);
						EXPECT_TRUE(built.setDoorSetting(built.openings().front().id, construction::DoorSetting::AlwaysOpen));
					});
				} else if (step == 28) {
					shows(ecs::ChecksumPart::Construction, [&] {
						EXPECT_TRUE(built.setDoorSetting(built.openings().front().id, construction::DoorSetting::LockedClosed));
					});
				} else if (step == 40) {
					shows(ecs::ChecksumPart::Inventories, [&] {
						const world::WorldPoint to = entities.getComponent<ecs::Location>(ownBed)->point + glm::vec2(0.5F, 0.0F);
						ecs::package(entities, ownBed, ecs::Packaged{.targetPosition = to, .targetRotation = 0.0F});
					});
					shows(ecs::ChecksumPart::Goals, [&] {
						EXPECT_TRUE(entities.getComponent<ecs::WorkQueue>(station)->removeJob("Recipe_AxePrimitive"));
					});
				} else if (step == 70) {
					ASSERT_FALSE(built.openings().empty());
					shows(ecs::ChecksumPart::Construction, [&] {
						EXPECT_TRUE(game.plans().demolishOpening(built.openings().front().id).given);
					});
				} else if (step == 80) {
					ASSERT_EQ(built.segments().size(), 2U);
					shows(ecs::ChecksumPart::Construction, [&] {
						EXPECT_TRUE(game.plans().demolishWall(built.segments().back().id).given);
					});
				} else if (step == 90) {
					ASSERT_EQ(built.segments().size(), 1U);
					shows(ecs::ChecksumPart::Construction, [&] {
						EXPECT_TRUE(game.plans().demolishBuilding(built.segments().front().hostFoundation).given);
					});
				} else if (step == 60) {
					ecs::MarkRegistry& marks = entities.getSystem<ecs::MarkSystem>().registry();
					const auto chosen = std::ranges::find_if(marks.all(), [](const auto& each) { return each.second.byPlayer; });
					ASSERT_TRUE(chosen != marks.all().end() && marks.unmark(chosen->first));
					ASSERT_EQ(decisions.enterControl(first), ecs::AIDecisionSystem::OrderRefusal::None);
					const auto goal =
						entities.getSystem<ecs::NavigationSystem>().nearestPathablePoint(game.home() + glm::vec2(12.0F, 5.0F));
					ASSERT_TRUE(goal && decisions.issuePlayerMoveOrder(first, *goal));
				} else if (step == 100) {
					decisions.releaseControl(first);
					ASSERT_TRUE(game.plans().demolishFoundation(built.foundations().back().id).given);
				}
				recorder->beforeUpdate();
				game.step();
				recorder->afterUpdate();
				played.push_back(game.checksum());
			}

			entities.getComponent<ecs::Attributes>(first)->strength += 1.0F; // as the dev tools do
			ASSERT_NE(drawnFields.get(1), nullptr);
			game.running().workedGround().join(fields::axesOf(*drawnFields.get(1)), {{{{0, 0}, {2000, 0}, {2000, 1000}, {0, 1000}}, {}}});
			EXPECT_EQ(drawnFields.rename(1, "Worked"), ""); // an order for a field hides no change to the ground
			recorder->beforeUpdate();
			const auto left = folder.path() / "orders-2.txt";
			std::ofstream(left) << "from another run";
			EXPECT_NE(recordings.next(recorded), nullptr);
			EXPECT_EQ(std::filesystem::file_size(left), std::string_view("from another run").size());
			EXPECT_TRUE(std::filesystem::exists(folder.path() / "orders-3.txt"));
			EXPECT_EQ(OrderRecordings(folder.path()).next(recorded), nullptr); // no file can be written there
		}

		std::ifstream		written(file);
		RecordingRead		recording = readRecording(written);
		ASSERT_TRUE(recording.game.has_value()) << recording.problem;
		for (const ecs::ChecksumPart part : {ecs::ChecksumPart::Ground, ecs::ChecksumPart::People}) {
			ASSERT_FALSE(recording.game->orders.empty());
			EXPECT_EQ(recording.game->orders.back().line.verb, kUnrecordedVerb);
			EXPECT_EQ(recording.game->orders.back().line.value("what"), ecs::checksumPartName(part));
			recording.game->orders.pop_back();
		}
		ASSERT_FALSE(recording.game->orders.empty());
		EXPECT_EQ(recording.game->orders.back().line.verb, "field_name");
		recording.game->orders.pop_back();
		std::map<std::string, int> given;
		for (const RecordedOrder& order : recording.game->orders) {
			++given[order.line.verb];
			EXPECT_NE(order.line.verb, kUnrecordedVerb) << textOf(order);
		}
		for (const auto& [verb, times] : std::map<std::string, int>{
				 {"foundation", 2}, {"place", 5}, {"unmark", 1}, {"control", 1}, {"move", 1}, {"release", 1}, {"craft", 2},
				 {"uncraft", 1}, {"store", 1}, {"communal", 1}, {"owner", 1}, {"priority", 1}, {"pack", 1}, {"wall", 2}, {"opening", 1}, {"door", 2}, {"demolish", 4},
				 {"field", 2}, {"field_rows", 1}, {"field_crop", 2}, {"field_name", 2}, {"field_remove", 1}
			 }) {
			EXPECT_EQ(given[verb], times) << verb;
		}
		EXPECT_GT(given["mark"], 10);

		const Playthrough again = playThrough(args(*recording.game), kSteps);
		EXPECT_EQ(again.refusals, std::vector<std::string>{});
		EXPECT_TRUE(sameSums(played, again.sums));

		// However long the frames are and whatever the speed, each update is the one it was.
		struct Pace {
			const char*			name;
			ecs::GameSpeed		speed;
			std::vector<double> frames; // seconds, over and over
		};
		for (const Pace& pace : {
				 Pace{"1x at 144 frames a second", ecs::GameSpeed::Normal, {1.0 / 144.0}},
				 Pace{"10x in uneven frames", ecs::GameSpeed::VeryFast, {1.0 / 30.0, 1.0 / 144.0, 1.0 / 60.0, 0.09, 1.0 / 240.0}}
			 }) {
			SCOPED_TRACE(pace.name);
			HeadlessGame game(args(*recording.game));
			game.entities().getSystem<ecs::TimeSystem>().setSpeed(pace.speed);
			const std::uint64_t began = game.entities().updateNumber();
			std::size_t			most = 0;
			std::size_t			done = 0;
			for (std::size_t frame = 0; done < played.size(); ++frame) {
				const int updates = game.frame(pace.frames[frame % pace.frames.size()]);
				most = std::max(most, static_cast<std::size_t>(updates));
				done = game.entities().updateNumber() - began;
				if (updates == 0 || done > played.size()) {
					continue;
				}
				for (const ecs::ChecksumPart part : game.checksum().partsUnlike(played[done - 1])) {
					ADD_FAILURE() << ecs::checksumPartName(part) << " differs after update " << done;
				}
				ASSERT_FALSE(HasFailure());
			}
			EXPECT_EQ(most > 1, pace.speed == ecs::GameSpeed::VeryFast) << most << " updates in a frame";
		}
	}

	// Nothing moves in a pause but what the player orders, and the game after it is the one where he gave the same orders
	// with no pause at all, just before the same update. The recording of it plays out the same.
	TEST(HeadlessGameTest, APauseChangesNothingButWhatIsOrderedInIt) {
		using ecs::ChecksumPart;
		const GameData data;
		ASSERT_EQ(data.errors(), std::vector<std::string>{});
		constexpr int kStepsBefore = 40;
		constexpr int kStepsAfter = 60;

		// Two of them from the start: one who comes later is no order, and isn't recorded.
		const auto newGame = [&data] {
			HeadlessGame::Args args = world_sim::testing::forestGame(data);
			args.game.start = startOfTwo(*args.planet);
			return args;
		};
		const test_support::TempFolder		 folder("paused-game");
		const auto							 file = folder.path() / "orders.txt";
		std::vector<ecs::SimulationChecksum> paused;
		{
			const HeadlessGame::Args args = newGame();
			HeadlessGame			 game(args);
			const auto				 recorder = OrderRecorder::begin(
				file,
				{.start = args.game.start,
				 .world = game.entities(),
				 .construction = game.plans().world(),
				 .fields = game.running().fields(),
				 .worked = game.running().workedGround(),
				 .entries = data.rules().entries}
			);
			ASSERT_NE(recorder, nullptr);
			auto&	   clock = game.entities().getSystem<ecs::TimeSystem>();
			const auto frame = [&] { // as the game scene's
				const bool stands = clock.isPaused();
				recorder->beforeUpdate();
				game.step();
				recorder->afterUpdate();
				if (!stands) {
					paused.push_back(game.checksum());
				}
			};
			OrdersOfAMoment orders(game);
			for (int step = 0; step < kStepsBefore; ++step) {
				ASSERT_NO_FATAL_FAILURE(orders.prepare(step));
				frame();
			}

			clock.pause();
			const std::uint64_t updates = game.entities().updateNumber();
			const auto			standsAt = [&](const ecs::SimulationChecksum& sum, int frames) {
				 for (int count = 0; count < frames; ++count) {
					 frame();
				 }
				 for (const ChecksumPart part : game.checksum().partsUnlike(sum)) {
					 ADD_FAILURE() << ecs::checksumPartName(part) << " moved";
				 }
			};
			const ecs::SimulationChecksum atPause = game.checksum();
			standsAt(atPause, 30);
			ASSERT_NO_FATAL_FAILURE(orders.takeOver());
			standsAt(atPause, 2);
			int number = 0;
			for (const auto& order : orders.others()) {
				SCOPED_TRACE("order " + std::to_string(number++));
				const ecs::SimulationChecksum before = game.checksum();
				order();
				const ecs::SimulationChecksum after = game.checksum();
				EXPECT_FALSE(after.partsUnlike(before).empty()) << "the replay couldn't tell it was given";
				// What else each moves, the recorder knows: it writes a part no order of its kind reaches as unrecorded.
				for (const ChecksumPart part : {ChecksumPart::Clock, ChecksumPart::Random, ChecksumPart::Routes, ChecksumPart::People, ChecksumPart::Needs}) {
					EXPECT_EQ(after.of(part), before.of(part)) << ecs::checksumPartName(part);
				}
				standsAt(after, 2);
			}
			EXPECT_EQ(game.entities().updateNumber(), updates);
			clock.resume();
			orders.giveHeld();
			for (int step = 0; step < kStepsAfter; ++step) {
				frame();
			}
		}

		std::vector<ecs::SimulationChecksum> unpaused;
		{
			HeadlessGame	game(newGame());
			OrdersOfAMoment orders(game);
			for (int step = 0; step < kStepsBefore + kStepsAfter; ++step) {
				ASSERT_NO_FATAL_FAILURE(orders.prepare(step));
				if (step == kStepsBefore) {
					for (const auto& order : orders.others()) {
						order();
					}
					ASSERT_NO_FATAL_FAILURE(orders.takeOver());
				}
				game.step();
				unpaused.push_back(game.checksum());
			}
		}
		EXPECT_TRUE(sameSums(paused, unpaused)) << "with no pause";

		std::ifstream		written(file);
		const RecordingRead recording = readRecording(written);
		ASSERT_TRUE(recording.game.has_value()) << recording.problem;
		std::map<std::string, int> given;
		for (const RecordedOrder& order : recording.game->orders) {
			++given[order.line.verb];
			EXPECT_NE(order.line.verb, kUnrecordedVerb) << textOf(order);
		}
		for (const auto& [verb, times] : std::map<std::string, int>{
				 {"control", 1}, {"move", 1}, {"demolish", 2}, {"door", 1}, {"field", 1}, {"field_crop", 1}, {"take_apart", 3}, {"cancel_take_apart", 1}
			 }) {
			EXPECT_EQ(given[verb], times) << verb;
		}
		HeadlessGame::Args args = newGame();
		args.game = *recording.game;
		const Playthrough again = playThrough(std::move(args), paused.size());
		EXPECT_EQ(again.refusals, std::vector<std::string>{});
		EXPECT_TRUE(sameSums(paused, again.sums)) << "played again";
	}

} // namespace
