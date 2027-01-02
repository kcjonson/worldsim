// A wall 8 m long lies along y = 0 with a door in the middle of it, at x = 4: a doorway 0.9 m wide and 0.2 m deep.

#include "DoorSystem.h"

#include "Doorway.h"
#include "MovementSystem.h"
#include "NavigationSystem.h"
#include "OpenLand.test.h"
#include "PhysicsSystem.h"
#include "PlacedNothing.test.h"
#include "TimeSystem.h"
#include "VisionSystem.h"
#include "WallCollisionSystem.h"

#include "../EntityPosition.h"
#include "../LandingPoints.test.h"
#include "../TestPlanetClock.test.h"
#include "../World.h"
#include "../components/Action.h"
#include "../components/AgentRadius.h"
#include "../components/Location.h"
#include "../components/Memory.h"
#include "../components/Movement.h"
#include "../components/NavPath.h"
#include "../components/Packaged.h"
#include "../components/ResourceStack.h"
#include "../AnimalKeys.test.h"
#include "../components/WildAnimal.h"

#include <assets/ConstructionRegistry.h>
#include <construction/ConstructionPoints.test.h>
#include <construction/ConstructionWorld.h>
#include <world/coordinates/WorldPoint.h>

#include <glm/geometric.hpp>
#include <glm/vec2.hpp>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <memory>
#include <optional>
#include <random>
#include <utility>
#include <vector>

#include <gtest/gtest.h>
#include <test-support/RepoRoot.h>
#include <ticks/Tick.h>

namespace ecs {
	namespace {

		using construction::ConstructionWorld;
		using construction::DoorSetting;
		using construction::FoundationState;
		using construction::OpeningId;
		using construction::SegmentId;
		using test::kLanding;

		constexpr float		kTick = ticks::kSeconds;
		constexpr float		kRadius = 0.3F;
		constexpr float		kNearFace = 0.1F;
		constexpr float		kBesideWall = kNearFace + kRadius - 0.01F; // off the centreline, less what rounding a place can take
		constexpr float		kOpenAhead = 0.5F;
		constexpr double	kHoldOpen = 1.0;
		constexpr glm::vec2 kDoorway{4.0F, 0.0F};
		constexpr glm::vec2 kOutside{4.0F, -3.0F};
		constexpr glm::vec2 kInside{4.0F, 3.0F};

		class DoorSystemTest : public ::testing::Test {
		  protected:
			void SetUp() override {
				assets::ConstructionRegistry::Get().clear();
				ASSERT_TRUE(assets::ConstructionRegistry::Get().load((test_support::repoRoot() / "assets" / "config" / "construction").string()));
				wall = buildWall({0, 0}, {8000, 0});
				door = buildDoor(wall, 0.5F);
				world.registerSystem<TimeSystem>(testPlanetClock());
				doors = &world.registerSystem<DoorSystem>();
				world.registerSystem<MovementSystem>();
				world.registerSystem<PhysicsSystem>();
				world.registerSystem<WallCollisionSystem>().setConstructionWorld(&walls);
				doors->setConstructionWorld(&walls);
			}
			void TearDown() override { assets::ConstructionRegistry::Get().clear(); }

			SegmentId buildWall(geometry::Vec2i64 from, geometry::Vec2i64 to) {
				const construction::SegmentCommitResult built = walls.commitSegment(
					construction::test::landingFrame(), from, to, "Wood", "Standard", construction::kInvalidFoundation, walls.version()
				);
				EXPECT_TRUE(built.ok());
				for (const SegmentId id : built.createdSegments) {
					walls.setSegmentState(id, FoundationState::Built);
				}
				return built.id;
			}

			OpeningId buildDoor(SegmentId in, float along) {
				const OpeningId id = walls.addOpening(in, along, "Door", "Wood", "Regular");
				EXPECT_TRUE(walls.setOpeningState(id, FoundationState::Built));
				return id;
			}

			EntityID stand(glm::vec2 at) {
				const EntityID body = world.createEntity();
				setPosition(world, body, kLanding + at);
				world.addComponent<AgentRadius>(body, AgentRadius{kRadius});
				return body;
			}

			EntityID walk(glm::vec2 from, const std::vector<glm::vec2>& way) {
				const EntityID walker = stand(from);
				world.addComponent<Velocity>(walker, Velocity{});
				world.addComponent<MovementTarget>(walker, MovementTarget{kLanding + way.back(), 2.0F, true});
				world.addComponent<NavPath>(walker, NavPath{});
				send(walker, way);
				return walker;
			}

			void send(EntityID walker, const std::vector<glm::vec2>& way) {
				NavPath route;
				route.waypoints = test::pointsFromLanding(way);
				route.valid = true;
				route.routeNumber = ++routesSent;
				*world.getComponent<NavPath>(walker) = route;
				world.getComponent<MovementTarget>(walker)->target = kLanding + way.back();
				world.getComponent<MovementTarget>(walker)->active = true;
			}

			[[nodiscard]] glm::vec2 placeOf(EntityID body) const {
				return test::metersFromLanding(world.getComponent<Location>(body)->point);
			}
			[[nodiscard]] bool isOpen() const { return doors->stateOf(door).value().isOpen; }
			[[nodiscard]] std::uint64_t revision() const { return doors->stateOf(door).value().revision; }

			// Seconds of play until the door is shut, or none within `limit`.
			std::optional<double> secondsUntilShut(double limit) {
				for (int tick = 1; tick * static_cast<double>(kTick) <= limit; ++tick) {
					world.update(kTick);
					if (!isOpen()) {
						return tick * static_cast<double>(kTick);
					}
				}
				return std::nullopt;
			}

			ConstructionWorld walls;
			World			  world;
			DoorSystem*		  doors = nullptr;
			SegmentId		  wall = construction::kInvalidSegment;
			OpeningId		  door = construction::kInvalidOpening;
			std::uint64_t	  routesSent = 0;
		};

		// It opens as he comes within reach of it along his route, before any of him is in the doorway, and shuts
		// the hold after he is out of it.
		TEST_F(DoorSystemTest, OpensForAWalkThroughItAndShutsBehind) {
			struct Walk {
				const char*			   name;
				glm::vec2			   from;
				std::vector<glm::vec2> way;
				std::size_t			   turns = 0; // how many of them come before the doorway
				float				   metersPerSecond = 2.0F;
				float				   radius = kRadius;
			};
			const std::vector<Walk> walks{
				{.name = "straight", .from = kOutside, .way = {kInside}},
				{.name = "round a corner", .from = {1.75F, -0.42F}, .way = {{4.0F, -0.42F}, {4.0F, 1.0F}, kInside}, .turns = 1},
				{.name = "round two corners", .from = {1.2F, -0.42F}, .way = {{3.7F, -0.42F}, {4.0F, -0.42F}, kInside}, .turns = 2, .metersPerSecond = 6.0F},
				// With no width and slow, so that his route alone holds the door.
				{.name = "a corner in the doorway", .from = {4.0F, -0.9F}, .way = {kDoorway, kInside}, .metersPerSecond = 0.1F, .radius = 0.0F},
			};
			constexpr float kSlack = 0.01F;
			for (const Walk& walked : walks) {
				SCOPED_TRACE(::testing::Message() << walked.name);
				const float			reach = std::max(kOpenAhead, walked.radius + (walked.metersPerSecond * kTick));
				const float			clear = kNearFace + walked.radius;
				const std::uint64_t before = doors->stateOf(door).value_or(DoorSystem::DoorState{}).revision;
				const EntityID		walker = walk(walked.from, walked.way);
				world.getComponent<MovementTarget>(walker)->speed = walked.metersPerSecond;
				world.getComponent<AgentRadius>(walker)->radiusMeters = walked.radius;
				bool  wasOpen = false;
				float sinceOut = 0.0F;
				bool  shut = false;
				for (int tick = 0; tick < 1500 && !shut; ++tick) {
					// Where the door finds him this tick, and how far his route has him from its near face.
					glm::vec2		from = placeOf(walker);
					const float		y = from.y;
					float			ahead = 0.0F;
					for (std::size_t turn = world.getComponent<NavPath>(walker)->current; turn < walked.turns; ++turn) {
						ahead += glm::distance(from, walked.way[turn]);
						from = walked.way[turn];
					}
					ahead += -kNearFace - from.y;
					world.update(kTick);
					if (ahead > reach + kSlack) {
						EXPECT_FALSE(isOpen()) << ahead << " m off";
					} else if (ahead < reach - kSlack && y < clear - kSlack) {
						EXPECT_TRUE(isOpen()) << ahead << " m off";
						wasOpen = true;
					} else if (y > clear + kSlack) {
						sinceOut += kTick;
						shut = !isOpen();
					}
					if (std::abs(placeOf(walker).y) < clear - kSlack) {
						EXPECT_TRUE(isOpen()) << "he walked into a shut door at " << placeOf(walker).y;
					}
				}
				EXPECT_TRUE(wasOpen);
				EXPECT_TRUE(shut);
				EXPECT_NEAR(sinceOut, kHoldOpen, (2.0F * kTick) + (2.0F * kSlack / walked.metersPerSecond));
				EXPECT_EQ(revision(), before + 2) << "once open, once shut";
				world.destroyEntity(walker);
			}
		}

		// An animal opens a door neither by its route nor by touching it, which only puts it back out. It goes into one kept open,
		// and that never shuts on it, nor squeezes it out, once it is an ordinary one again.
		TEST_F(DoorSystemTest, AnAnimalOpensNoDoorButHoldsAnOpenOne) {
			const EntityID animal = walk({4.0F, -0.45F}, {kInside});
			world.addComponent<WildAnimal>(animal, ecs::test::testAnimal());
			world.getComponent<MovementTarget>(animal)->speed = 0.0F;
			world.update(kTick);
			EXPECT_FALSE(isOpen());
			ASSERT_EQ(doors->doorsOnRoute(animal).size(), 1U);
			EXPECT_EQ(doors->doorsOnRoute(animal).front().door, door);

			setPosition(world, animal, kLanding + kDoorway);
			for (int tick = 0; tick < 10; ++tick) {
				world.update(kTick);
				ASSERT_FALSE(isOpen());
			}
			EXPECT_GT(std::abs(placeOf(animal).y), kBesideWall);

			ASSERT_TRUE(walls.setDoorSetting(door, DoorSetting::AlwaysOpen));
			world.update(kTick);
			setPosition(world, animal, kLanding + kDoorway);
			world.update(kTick);
			ASSERT_TRUE(walls.setDoorSetting(door, DoorSetting::Ordinary));
			EXPECT_EQ(secondsUntilShut(5.0), std::nullopt) << "the animal is in it";
			EXPECT_LT(glm::distance(placeOf(animal), kDoorway), 0.01F);

			setPosition(world, animal, kLanding + glm::vec2{4.0F, -0.45F});
			const std::optional<double> shut = secondsUntilShut(5.0);
			ASSERT_TRUE(shut.has_value());
			EXPECT_NEAR(*shut, kHoldOpen, 2.0 * static_cast<double>(kTick));
		}

		// Nobody opens a door by walking along its wall, by standing at it, by a route that ends before it, or by one through
		// it he has stopped walking.
		TEST_F(DoorSystemTest, StaysShutForAWalkPastIt) {
			const EntityID past = walk({0.5F, -0.45F}, {{7.5F, -0.45F}});
			stand({4.0F, 0.45F});
			walk({3.5F, -2.0F}, {{3.8F, -0.45F}});
			const EntityID stopped = walk({4.2F, -0.45F}, {kInside});
			world.getComponent<MovementTarget>(stopped)->active = false;
			const EntityID invalid = walk({4.2F, 0.45F}, {kOutside});
			world.getComponent<NavPath>(invalid)->valid = false;
			world.getComponent<MovementTarget>(invalid)->speed = 0.0F;
			for (int tick = 0; tick < 300; ++tick) {
				world.update(kTick);
				ASSERT_FALSE(isOpen()) << "tick " << tick;
			}
			EXPECT_FALSE(world.getComponent<MovementTarget>(past)->active) << "he never got past";
			EXPECT_EQ(revision(), 0U);
			EXPECT_TRUE(doors->doorsOnRoute(past).empty());
		}

		// A body pushed into the doorway, with no route at all, opens it and holds it open.
		TEST_F(DoorSystemTest, StaysOpenWhileABodyIsInIt) {
			const EntityID stray = stand(kOutside);
			world.update(kTick);
			EXPECT_FALSE(isOpen());

			setPosition(world, stray, kLanding + kDoorway);
			world.update(kTick);
			EXPECT_TRUE(isOpen());
			EXPECT_EQ(secondsUntilShut(5.0), std::nullopt);

			setPosition(world, stray, kLanding + kOutside);
			const std::optional<double> shut = secondsUntilShut(5.0);
			ASSERT_TRUE(shut.has_value());
			EXPECT_NEAR(*shut, kHoldOpen, 2.0 * static_cast<double>(kTick));
		}

		// A pile or a crate that reaches into the doorway opens its door and keeps it open whatever the setting, until it is gone,
		// lifted, or too small to reach in. One that touches the wall's line and no more doesn't.
		TEST_F(DoorSystemTest, AThingInItKeepsItOpenWhateverItsSetting) {
			if (construction::tooCloseToPole(ecs::test::kLanding)) {
				GTEST_SKIP() << "nobody builds this near a pole";
			}
			doors->setThingGround([this](EntityID thing) {
				const auto* stack = world.getComponent<ResourceStack>(thing);
				const float half = stack != nullptr ? 0.05F * static_cast<float>(stack->quantity) : 0.4F;
				return GroundBox{.half = {half, half}};
			});
			for (const DoorSetting setting : {DoorSetting::Ordinary, DoorSetting::LockedClosed}) {
				SCOPED_TRACE(static_cast<int>(setting));
				walls.setDoorSetting(door, setting);
				ASSERT_TRUE(secondsUntilShut(3.0).has_value());
				const EntityID pile = world.createEntity();
				setPosition(world, pile, kLanding + kDoorway + glm::vec2{0.0F, 0.5F});
				world.addComponent<ResourceStack>(pile, ResourceStack{.quantity = 8});
				world.update(kTick);
				EXPECT_FALSE(isOpen()) << "up to its face";
				world.getComponent<ResourceStack>(pile)->quantity = 9;
				world.update(kTick);
				EXPECT_TRUE(isOpen());
				EXPECT_EQ(doors->doorwayReachedBy(pile), door);
				EXPECT_EQ(doors->heldByThings(), std::vector{door});
				EXPECT_EQ(secondsUntilShut(3.0), std::nullopt);
				EXPECT_TRUE(doors->passageOf(door)->people);
				EXPECT_TRUE(doors->passageOf(door)->animals) << "as through one always open";
				world.getComponent<ResourceStack>(pile)->quantity = 5;
				EXPECT_TRUE(secondsUntilShut(3.0).has_value());
				EXPECT_TRUE(doors->heldByThings().empty());
				world.getComponent<ResourceStack>(pile)->quantity = 9;
				world.update(kTick);
				EXPECT_TRUE(isOpen());
				world.destroyEntity(pile);
				EXPECT_TRUE(secondsUntilShut(3.0).has_value());

				const EntityID crate = world.createEntity();
				setPosition(world, crate, kLanding + kDoorway);
				world.addComponent<Packaged>(crate, Packaged{});
				world.update(kTick);
				EXPECT_TRUE(isOpen());
				world.getComponent<Packaged>(crate)->beingCarried = true;
				EXPECT_TRUE(secondsUntilShut(3.0).has_value());
				EXPECT_EQ(doors->doorwayReachedBy(crate), door) << "where he lifted it";
				world.destroyEntity(crate);
			}
		}

		// Piles come and go beside others that stay: the door goes by those in it, whichever left.
		TEST_F(DoorSystemTest, IsHeldByTheThingsInItAsOthersComeAndGo) {
			doors->setThingGround([](EntityID) { return GroundBox{.half = {0.2F, 0.2F}}; });
			const auto pileAt = [&](glm::vec2 at) {
				const EntityID pile = world.createEntity();
				setPosition(world, pile, kLanding + at);
				world.addComponent<ResourceStack>(pile, ResourceStack{.quantity = 1});
				return pile;
			};
			const auto isHeld = [&] {
				world.update(kTick);
				return !doors->heldByThings().empty();
			};
			const EntityID first = pileAt(kOutside);
			const EntityID inside = pileAt(kDoorway);
			const EntityID last = pileAt(kInside);
			EXPECT_TRUE(isHeld());
			world.destroyEntity(first);
			EXPECT_TRUE(isHeld());
			EXPECT_EQ(doors->doorwayReachedBy(inside), door);
			world.destroyEntity(inside);
			EXPECT_FALSE(isHeld());
			EXPECT_FALSE(doors->isAnyDoorwayReached());
			const EntityID next = pileAt(kDoorway);
			EXPECT_TRUE(isHeld());
			world.destroyEntity(last);
			EXPECT_TRUE(isHeld());
			setPosition(world, next, kLanding + kInside);
			pileAt(kOutside);
			EXPECT_FALSE(isHeld());
		}

		// Piles and crates come, go, and change, and doors are built and taken out of walls that lie both ways, up to four such
		// changes at once. After each update the doors held are those a look at every thing against every doorway finds.
		TEST_F(DoorSystemTest, WhatIsInDoorwaysIsAsAFullLookFindsAfterAnyChange) {
			const auto groundOf = [this](EntityID thing) {
				const auto* stack = world.getComponent<ResourceStack>(thing);
				const float half = stack != nullptr ? 0.05F * static_cast<float>(stack->quantity) : 0.4F;
				return GroundBox{.half = {half, half}};
			};
			doors->setThingGround(groundOf);
			const std::vector<SegmentId> hosts{
				wall, buildWall({0, 10000}, {8000, 10000}), buildWall({14000, 0}, {14000, 8000}), buildWall({20000, 0}, {20000, 8000})
			};
			const std::vector<glm::vec2> middles{{4.0F, 0.0F}, {4.0F, 10.0F}, {14.0F, 4.0F}, {20.0F, 4.0F}};
			std::vector<OpeningId>		 doorIn{door, construction::kInvalidOpening, construction::kInvalidOpening, construction::kInvalidOpening};
			std::mt19937				 random(1901);
			const auto					 pick = [&](std::size_t count) { return static_cast<std::size_t>(random() % count); };
			const auto					 between = [&](float low, float high) { return std::uniform_real_distribution<float>(low, high)(random); };
			const auto					 somewhere = [&] {
				const float spread = pick(4) == 0 ? 12.0F : 1.0F;
				return middles[pick(middles.size())] + glm::vec2{between(-spread, spread), between(-spread, spread)};
			};
			std::vector<EntityID> things;
			const auto			  put = [&](bool isCrate, glm::vec2 at) {
				const EntityID thing = world.createEntity();
				setPosition(world, thing, kLanding + at);
				if (isCrate) {
					world.addComponent<Packaged>(thing, Packaged{});
				} else {
					world.addComponent<ResourceStack>(thing, ResourceStack{.quantity = static_cast<std::uint32_t>(1 + pick(12))});
				}
				things.push_back(thing);
			};
			const auto takeAway = [&](std::size_t index) {
				world.destroyEntity(things[index]);
				things.erase(things.begin() + static_cast<std::ptrdiff_t>(index));
			};
			int heldLooks = 0;
			for (int update = 0; update < 1500; ++update) {
				SCOPED_TRACE(update);
				for (std::size_t changes = 1 + pick(4); changes > 0; --changes) {
					const std::size_t kind = pick(8);
					if (things.size() < 12 || (kind < 2 && things.size() < 40)) {
						put(pick(4) == 0, somewhere());
					} else if (kind < 4) {
						takeAway(pick(things.size()));
					} else if (kind == 4) { // moved
						setPosition(world, things[pick(things.size())], kLanding + somewhere());
					} else if (kind < 7) {
						const EntityID thing = things[pick(things.size())];
						if (auto* stack = world.getComponent<ResourceStack>(thing)) {
							stack->quantity = static_cast<std::uint32_t>(1 + pick(12));
						} else {
							auto* crate = world.getComponent<Packaged>(thing);
							crate->beingCarried = !crate->beingCarried;
						}
					} else if (const std::size_t host = pick(hosts.size()); doorIn[host] != construction::kInvalidOpening) {
						ASSERT_TRUE(walls.removeOpening(doorIn[host]));
						doorIn[host] = construction::kInvalidOpening;
					} else {
						doorIn[host] = buildDoor(hosts[host], between(0.3F, 0.7F));
					}
				}
				world.update(kTick);

				std::vector<OpeningId> held;
				for (const construction::Opening& opening : walls.openings()) {
					const std::optional<Doorway> doorway = Doorway::of(walls, opening);
					ASSERT_TRUE(doorway.has_value());
					const GroundBox ground{.half = glm::vec2(doorway->halfMeters), .along = glm::vec2(doorway->along)};
					const auto		isIn = [&](EntityID thing) {
						const auto* crate = world.getComponent<Packaged>(thing);
						return (crate == nullptr || !crate->beingCarried) &&
							   groundBoxesMeet({0.0F, 0.0F}, ground, doorway->frame.meters(world.getComponent<Location>(thing)->point), groundOf(thing), -0.003F);
					};
					if (std::ranges::any_of(things, isIn)) {
						held.push_back(opening.id);
					}
				}
				std::ranges::sort(held);
				ASSERT_EQ(doors->heldByThings(), held);
				EXPECT_TRUE(std::ranges::all_of(held, [this](OpeningId each) { return doors->stateOf(each)->isOpen; }));
				heldLooks += held.empty() ? 0 : 1;
			}
			EXPECT_GT(heldLooks, 300);
			EXPECT_LT(heldLooks, 1500);
		}

		// Two through it one after the other, the second before the hold is out: it never shuts between them.
		TEST_F(DoorSystemTest, StaysOpenBetweenTwoPassing) {
			const EntityID first = walk({3.9F, -1.0F}, {{3.9F, 3.0F}});
			const EntityID second = walk({4.1F, 3.0F}, {{4.1F, -3.0F}});
			for (int tick = 0; tick < 600; ++tick) {
				world.update(kTick);
			}
			EXPECT_FALSE(world.getComponent<MovementTarget>(first)->active);
			EXPECT_FALSE(world.getComponent<MovementTarget>(second)->active);
			EXPECT_FALSE(isOpen());
			EXPECT_EQ(revision(), 2U);
		}

		TEST_F(DoorSystemTest, AlwaysOpenIsOpenAndOrdinaryAgainShutsAfterTheHold) {
			world.update(kTick);
			ASSERT_TRUE(walls.setDoorSetting(door, DoorSetting::AlwaysOpen));
			world.update(kTick);
			EXPECT_TRUE(isOpen());
			EXPECT_EQ(secondsUntilShut(5.0), std::nullopt);

			ASSERT_TRUE(walls.setDoorSetting(door, DoorSetting::Ordinary));
			const std::optional<double> shut = secondsUntilShut(5.0);
			ASSERT_TRUE(shut.has_value());
			EXPECT_NEAR(*shut, kHoldOpen, 2.0 * static_cast<double>(kTick));
			EXPECT_EQ(revision(), 2U);
		}

		// Whoever gets into the doorway before the lock is taken up is not shut in it. It shuts the moment he is out, and
		// then opens for no touch and no route until it is unlocked.
		TEST_F(DoorSystemTest, LockedShutsOnceTheDoorwayIsClearAndOpensForNobody) {
			const EntityID body = stand(kOutside);
			world.update(kTick);
			setPosition(world, body, kLanding + kDoorway); // as the last tick left him
			ASSERT_TRUE(walls.setDoorSetting(door, DoorSetting::LockedClosed));
			world.update(kTick);
			EXPECT_TRUE(isOpen());
			EXPECT_EQ(secondsUntilShut(5.0), std::nullopt) << "somebody is in it";

			setPosition(world, body, kLanding + kOutside);
			world.update(kTick);
			EXPECT_FALSE(isOpen());
			setPosition(world, body, kLanding + kDoorway);
			for (int tick = 0; tick < 10; ++tick) {
				world.update(kTick);
				ASSERT_FALSE(isOpen());
			}
			EXPECT_GT(std::abs(placeOf(body).y), kBesideWall) << "it is wall to him";

			setPosition(world, body, kLanding + kOutside);
			const EntityID walker = walk({4.0F, -0.45F}, {kInside});
			world.getComponent<MovementTarget>(walker)->speed = 0.0F;
			world.update(kTick);
			ASSERT_EQ(doors->doorsOnRoute(walker).size(), 1U);
			EXPECT_FALSE(isOpen());
			ASSERT_TRUE(walls.setDoorSetting(door, DoorSetting::Ordinary));
			world.update(kTick);
			EXPECT_TRUE(isOpen());
		}

		// A door has a state from the update after it is built, and none once it is taken out. A window and a blueprint have
		// none.
		TEST_F(DoorSystemTest, ADoorStartsShutUnlessItIsKeptOpenOrSomebodyIsInIt) {
			const EntityID	body = stand({2.0F, 0.0F});
			const OpeningId planned = walls.addOpening(wall, 0.25F, "Door", "Wood", "Regular");
			const OpeningId kept = buildDoor(wall, 0.75F);
			const OpeningId window = walls.addOpening(buildWall({0, 6000}, {4000, 6000}), 0.5F, "Window", "Wood", "Regular");
			ASSERT_TRUE(walls.setOpeningState(window, FoundationState::Built));
			ASSERT_TRUE(walls.setDoorSetting(kept, DoorSetting::AlwaysOpen));
			world.update(kTick);
			EXPECT_FALSE(doors->stateOf(door).value().isOpen);
			EXPECT_TRUE(doors->stateOf(kept).value().isOpen);
			EXPECT_FALSE(doors->stateOf(planned).has_value());
			EXPECT_FALSE(doors->stateOf(window).has_value());

			setPosition(world, body, kLanding + glm::vec2{2.0F, 0.0F}); // the solid wall pushed him out
			ASSERT_TRUE(walls.setOpeningState(planned, FoundationState::Built));
			world.update(kTick);
			EXPECT_TRUE(doors->stateOf(planned).value().isOpen);

			walls.removeOpening(door);
			world.update(kTick);
			EXPECT_FALSE(doors->stateOf(door).has_value());
			EXPECT_TRUE(doors->stateOf(kept).value().isOpen) << "the others keep theirs";
		}

		// Two doors on one leg, in the order he comes to them, then one with a corner of the route in its doorway.
		TEST_F(DoorSystemTest, ListsTheDoorsARouteGoesThroughWithTheirLegs) {
			const OpeningId second = buildDoor(buildWall({0, 2000}, {8000, 2000}), 0.5F);
			const OpeningId slanted = buildDoor(buildWall({10000, 0}, {14000, 4000}), 0.5F);
			const std::vector<glm::vec2> way{{4.0F, 3.0F}, {8.0F, 5.0F}, {12.0F, 2.0F}, {14.0F, 0.0F}};
			const EntityID				 walker = walk(kOutside, way);
			world.update(kTick);
			const auto listed = doors->doorsOnRoute(walker);
			ASSERT_EQ(listed.size(), 3U);
			EXPECT_EQ(listed[0].door, door);
			EXPECT_EQ(listed[0].firstLeg, 0U);
			EXPECT_EQ(listed[0].lastLeg, 0U);
			EXPECT_LT(glm::distance(test::metersFromLanding(listed[0].enters), {4.0F, -0.1F}), 0.01F);
			EXPECT_LT(glm::distance(test::metersFromLanding(listed[0].leaves), {4.0F, 0.1F}), 0.01F);
			EXPECT_EQ(listed[1].door, second);
			EXPECT_EQ(listed[1].lastLeg, 0U);
			EXPECT_EQ(listed[2].door, slanted);
			EXPECT_EQ(listed[2].firstLeg, 2U);
			EXPECT_EQ(listed[2].lastLeg, 3U);

			send(walker, {{3.0F, -3.0F}, {7.0F, 3.0F}});
			world.update(kTick);
			EXPECT_TRUE(doors->doorsOnRoute(walker).empty()) << "a new route has a list of its own, and this one goes by them";

			// The first door goes while he is on his way: the rest are still the ones he comes to.
			send(walker, way);
			world.update(kTick);
			ASSERT_EQ(doors->doorsOnRoute(walker).size(), 3U);
			walls.removeOpening(door);
			setPosition(world, walker, kLanding + glm::vec2{4.0F, 1.55F});
			world.update(kTick);
			EXPECT_TRUE(doors->stateOf(second).value().isOpen);
			EXPECT_FALSE(doors->stateOf(slanted).value().isOpen);
			const auto left = doors->doorsOnRoute(walker);
			ASSERT_EQ(left.size(), 2U);
			EXPECT_EQ(left[0].door, second);
			EXPECT_EQ(left[1].door, slanted);
		}

		// A stride can cover two doorways: both open for it.
		TEST_F(DoorSystemTest, OneStrideThroughTwoDoorsOpensBoth) {
			const OpeningId second = buildDoor(buildWall({0, 800}, {8000, 800}), 0.5F);
			const EntityID walker = walk({4.0F, -0.45F}, {kInside});
			world.getComponent<MovementTarget>(walker)->speed = 30.0F;
			world.update(kTick);
			EXPECT_TRUE(isOpen());
			EXPECT_TRUE(doors->stateOf(second).value().isOpen);
		}

		// The world's version moves once for each door that opens, shuts, comes, or goes, and at nothing else.
		TEST_F(DoorSystemTest, TheStateVersionMovesOnlyWithADoor) {
			world.update(kTick);
			std::uint64_t version = doors->stateVersion();
			const auto	  moved = [&] { return doors->stateVersion() - std::exchange(version, doors->stateVersion()); };
			world.update(kTick);
			buildWall({0, 6000}, {4000, 6000});
			world.update(kTick);
			EXPECT_EQ(moved(), 0U) << "at rest, and a wall built elsewhere";

			const EntityID body = stand(kDoorway);
			world.update(kTick);
			EXPECT_EQ(moved(), 1U) << "opened";
			for (int tick = 0; tick < 30; ++tick) {
				world.update(kTick);
			}
			EXPECT_EQ(moved(), 0U) << "held open";
			setPosition(world, body, kLanding + kOutside);
			ASSERT_TRUE(secondsUntilShut(2.0).has_value());
			EXPECT_EQ(moved(), 1U) << "shut";
			ASSERT_TRUE(walls.setDoorSetting(door, DoorSetting::LockedClosed));
			world.update(kTick);
			EXPECT_EQ(moved(), 0U) << "a shut door locked";
			ASSERT_TRUE(walls.setDoorSetting(door, DoorSetting::AlwaysOpen));
			world.update(kTick);
			EXPECT_EQ(moved(), 1U) << "kept open";

			const OpeningId second = buildDoor(wall, 0.25F);
			world.update(kTick);
			EXPECT_EQ(moved(), 1U) << "one built";
			walls.removeOpening(second);
			world.update(kTick);
			EXPECT_EQ(moved(), 1U) << "and taken out";
			doors->setConstructionWorld(nullptr);
			EXPECT_EQ(moved(), 1U) << "and all of them gone";
		}

		// What reads the doors again after a change goes through these alone, and through every door where there are none.
		TEST_F(DoorSystemTest, TellsWhichDoorsChangedUntilOneComesOrGoes) {
			const OpeningId second = buildDoor(wall, 0.25F);
			world.update(kTick);
			const std::uint64_t start = doors->stateVersion();
			const auto			changed = [&](std::uint64_t version) -> std::optional<std::vector<OpeningId>> {
				 const auto since = doors->changedSince(version);
				 return since.has_value() ? std::optional(std::vector<OpeningId>(since->begin(), since->end())) : std::nullopt;
			};
			const auto set = [&](OpeningId which, DoorSetting setting) {
				ASSERT_TRUE(walls.setDoorSetting(which, setting));
				world.update(kTick);
			};
			EXPECT_EQ(changed(start), std::vector<OpeningId>{});
			set(second, DoorSetting::AlwaysOpen);
			set(door, DoorSetting::AlwaysOpen);
			set(second, DoorSetting::LockedClosed);
			EXPECT_EQ(changed(start), (std::vector<OpeningId>{second, door, second}));
			EXPECT_EQ(changed(start + 2), std::vector<OpeningId>{second});
			EXPECT_EQ(changed(start - 1), std::nullopt) << "from before the second was built";

			for (int turn = 0; turn < 600; ++turn) {
				set(second, DoorSetting::AlwaysOpen);
				set(second, DoorSetting::LockedClosed);
			}
			EXPECT_EQ(changed(start), std::nullopt) << "too long ago";
			EXPECT_EQ(changed(doors->stateVersion() - 1), std::vector<OpeningId>{second});

			const std::uint64_t both = doors->stateVersion();
			walls.removeOpening(second);
			world.update(kTick);
			EXPECT_EQ(changed(both), std::nullopt);
			EXPECT_EQ(changed(doors->stateVersion()), std::vector<OpeningId>{});
		}

		// It stays open until vision has looked since it was last needed, however long that is.
		TEST_F(DoorSystemTest, WaitsForALookBeforeItShuts) {
			EmptyPlacement placement;
			auto&		   vision = world.registerSystem<VisionSystem>();
			vision.setGround(testing::openLand());
			vision.setPlacementData(&placement.executor);
			vision.setConstructionWorld(&walls);
			vision.setUpdateInterval(1);
			world.addComponent<Memory>(stand({0.0F, -5.0F}), Memory{});
			const EntityID stray = stand(kDoorway);
			world.update(kTick);
			ASSERT_TRUE(vision.lastPassAt().has_value());

			vision.setUpdateInterval(1'000'000);
			world.update(kTick);
			setPosition(world, stray, kLanding + kOutside);
			EXPECT_EQ(secondsUntilShut(5.0), std::nullopt);
			vision.setUpdateInterval(1);
			world.update(kTick); // looks after the doors have run
			world.update(kTick);
			EXPECT_FALSE(isOpen());
		}

		// Each looks in his own turn, and the door waits for the last of them: for one who wakes or comes meanwhile too, who
		// looks at once, and not for a sleeper.
		TEST_F(DoorSystemTest, WaitsForEverybodyAwakeToLookBeforeItShuts) {
			EmptyPlacement placement;
			auto&		   vision = world.registerSystem<VisionSystem>();
			vision.setGround(testing::openLand());
			vision.setPlacementData(&placement.executor);
			vision.setConstructionWorld(&walls);
			constexpr int kInterval = 60; // three seconds, past the one a door is held open
			vision.setUpdateInterval(kInterval);
			const auto observer = [&](float along) {
				const EntityID who = stand({along, -5.0F});
				world.addComponent<Memory>(who, Memory{});
				return who;
			};
			const ActionValues sleep{.asleep = true};
			Action			   sleeping;
			sleeping.values = &sleep;
			for (const int wakes : {-1, 3, 25, 50}) {
				for (const int comes : {-1, 10, 45}) {
					SCOPED_TRACE(::testing::Message() << "wakes at " << wakes << ", comes at " << comes);
					std::vector<EntityID> observers{observer(0.0F), observer(1.0F), observer(2.0F)};
					const EntityID		  sleeper = observers.back();
					world.addComponent<Action>(sleeper, sleeping);
					const EntityID stray = stand(kDoorway);
					for (int update = 0; update < 20; ++update) { // so that the turns aren't the next ones
						world.update(kTick);
					}
					ASSERT_TRUE(isOpen());
					const double left = simulationSeconds(world);
					world.destroyEntity(stray);
					double lastPass = *vision.lastPassAt();
					for (int update = 0; isOpen(); ++update) {
						ASSERT_LT(update, 2 * kInterval);
						if (update == wakes) {
							world.getComponent<Action>(sleeper)->clear();
						}
						if (update == comes) {
							observers.push_back(observer(3.0F));
						}
						const bool haveLooked = std::ranges::all_of(observers, [&](EntityID who) {
							const std::optional<double> looked = vision.lastLookAt(who);
							return looked.has_value() ? *looked > left : who == sleeper || update == comes;
						});
						world.update(kTick);
						if (!isOpen()) {
							EXPECT_TRUE(haveLooked);
							EXPECT_GT(update, 25) << "one of them has his turn later than it would shut without";
						}
						if (update == wakes) {
							EXPECT_EQ(vision.lastLookAt(sleeper), simulationSeconds(world));
						}
						if (update == comes) {
							EXPECT_EQ(vision.lastLookAt(observers.back()), simulationSeconds(world));
						}
						EXPECT_GE(*vision.lastPassAt(), lastPass);
						lastPass = *vision.lastPassAt();
						for (const EntityID who : observers) {
							EXPECT_GE(vision.lastLookAt(who).value_or(lastPass), lastPass);
						}
					}
					for (const EntityID who : observers) {
						world.destroyEntity(who);
					}
				}
			}
		}

		// Somebody walks through a door and it shuts behind him: the walls, the nav mesh, and his route are as they were.
		TEST_F(DoorSystemTest, AWalkThroughMovesNeitherTheWallsNorTheMesh) {
			EmptyPlacement placement;
			auto&		   nav = world.registerSystem<NavigationSystem>();
			nav.setGround(testing::openLand());
			nav.setPlacementData(&placement.executor);
			nav.setConstructionWorld(&walls);
			// Somebody still, who sees farther than the walker goes: no ground comes in for the walk itself.
			Memory memory;
			memory.sightRadius = 100.0F;
			world.addComponent<Memory>(stand({0.0F, -5.0F}), std::move(memory));
			const EntityID walker = walk(kOutside, {kInside});
			world.getComponent<MovementTarget>(walker)->speed = 0.0F;
			world.update(kTick);
			nav.finishPendingBuilds();
			ASSERT_TRUE(nav.hasMesh());
			[[maybe_unused]] const auto wallsPatches = nav.takeLandedPatchBoxes();

			world.getComponent<MovementTarget>(walker)->speed = 2.0F;
			const std::uint64_t version = walls.version();
			const std::uint64_t generation = nav.generation();
			for (int tick = 0; tick < 600; ++tick) {
				world.update(kTick);
			}
			nav.finishPendingBuilds();
			EXPECT_FALSE(world.getComponent<MovementTarget>(walker)->active) << "he never got through";
			EXPECT_FALSE(isOpen());
			EXPECT_EQ(revision(), 2U);
			EXPECT_EQ(walls.version(), version);
			EXPECT_EQ(nav.generation(), generation);
			EXPECT_TRUE(nav.takeLandedPatchBoxes().empty());
		}

	} // namespace
} // namespace ecs
