// Where what lies on a site is set down: over other sites, a courtyard, built floors, water, and walls.

#include "GroundOffSites.h"

#include "EntityPosition.h"
#include "World.h"
#include "components/AgentRadius.h"
#include "components/Memory.h"
#include "systems/NavigationSystem.h"
#include "systems/PlacedNothing.test.h"

#include <assets/AssetRegistry.h>
#include <assets/ConstructionRegistry.h>
#include <assets/placement/PlacementExecutor.h>
#include <construction/ConstructionPoints.test.h>
#include <construction/ConstructionWorld.h>
#include <construction/CourtyardFloor.test.h>
#include <ecs/LandingPoints.test.h>
#include <test-support/RepoRoot.h>
#include <world/globe/MadeUpGround.h>

#include <gtest/gtest.h>

#include <optional>
#include <utility>
#include <vector>

using ecs::test::kLanding;

namespace ecs::test {

	namespace {
		constexpr float kMargin = 0.5F;

		class GroundOffSitesTest : public ::testing::Test {
		  protected:
			void SetUp() override {
				ASSERT_TRUE(assets::ConstructionRegistry::Get().load((test_support::repoRoot() / "assets" / "config" / "construction").string()));
			}
			void TearDown() override { assets::ConstructionRegistry::Get().clear(); }

			construction::FoundationId foundation(glm::vec2 min, glm::vec2 max, bool built = false) {
				const auto millimeters = [](glm::vec2 at) { return geometry::quantize({at.x, at.y}); };
				const auto placed = topology.commitFoundation(
					construction::test::landingFrame(),
					{millimeters(min), millimeters({max.x, min.y}), millimeters(max), millimeters({min.x, max.y})},
					"wood"
				);
				EXPECT_TRUE(placed.ok());
				if (built) {
					topology.setState(placed.id, construction::FoundationState::Built);
				}
				return placed.id;
			}

			void wall(glm::vec2 from, glm::vec2 to) {
				const auto commit = topology.commitSegment(
					construction::test::landingFrame(), geometry::quantize({from.x, from.y}), geometry::quantize({to.x, to.y}), "Wood", "Standard",
					construction::kInvalidFoundation, topology.version()
				);
				ASSERT_TRUE(commit.ok());
				for (const auto id : commit.createdSegments) {
					topology.setSegmentState(id, construction::FoundationState::Built);
				}
			}

			/// Mesh the ground round the landing, with a square lake of `lakeMeters` whose middle is `lake`.
			void mesh(glm::vec2 lake, double lakeMeters) {
				const glm::dvec2 shore = glm::dvec2(lake) + glm::dvec2{0.0, 0.5 * lakeMeters};
				ground.addLake({.shore = (kLanding + shore).place(), .heading = 0.0, .shoreMeters = lakeMeters, .acrossMeters = lakeMeters});
				ground.stand(kLanding.place(), 300.0);
				placeEveryChunk(ground.keeper());
				placeNothingElsewhere(placement);
				navigation = &world.registerSystem<NavigationSystem>();
				navigation->setGround(&ground.keeper());
				navigation->setPlacementData(&placement);
				navigation->setConstructionWorld(&topology);
				// A mover, whose reach is what gets meshed.
				const EntityID mover = world.createEntity();
				ecs::setPosition(world, mover, kLanding + glm::vec2{-3.0F, -3.0F});
				world.addComponent<AgentRadius>(mover, AgentRadius{});
				Memory memory;
				memory.sightRadius = 60.0F;
				world.addComponent<Memory>(mover, std::move(memory));
				navigation->finishPendingBuilds();
			}

			[[nodiscard]] std::optional<glm::vec2> off(glm::vec2 from) const {
				std::vector<FootprintBounds> sites;
				for (const construction::Foundation& each : topology.foundations()) {
					if (each.state != construction::FoundationState::Built) {
						sites.push_back(FootprintBounds{each.ring});
					}
				}
				const auto at = GroundOffSites(sites, topology, kMargin, true).nearest(kLanding + from, navigation);
				return at.has_value() ? std::optional(world::offset(kLanding, *at)) : std::nullopt;
			}

			world::globe::test_support::MadeUpGround ground{world::WorldGrid::active().planet()};
			construction::ConstructionWorld			 topology;
			assets::PlacementExecutor				 placement{assets::AssetRegistry::Get()};
			World									 world;
			NavigationSystem*						 navigation = nullptr;
		};
	} // namespace

	TEST_F(GroundOffSitesTest, ItIsPastTheNearestEdge) {
		foundation({0.0F, 0.0F}, {8.0F, 8.0F});
		const auto at = off({7.0F, 4.0F});
		ASSERT_TRUE(at.has_value());
		EXPECT_NEAR(at->x, 8.5F, 0.01F);
		EXPECT_NEAR(at->y, 4.0F, 0.01F);
	}

	TEST_F(GroundOffSitesTest, ItIsOffTheSiteBesideAndOffABuiltFloor) {
		foundation({0.0F, 0.0F}, {8.0F, 8.0F});
		foundation({8.0F, 0.0F}, {16.0F, 8.0F});
		auto at = off({7.0F, 3.0F});
		ASSERT_TRUE(at.has_value());
		EXPECT_NEAR(at->x, 7.0F, 0.01F);
		EXPECT_NEAR(at->y, -0.5F, 0.01F);

		foundation({0.0F, -3.0F}, {8.0F, 0.0F}, true);
		at = off({7.0F, 3.0F});
		ASSERT_TRUE(at.has_value());
		EXPECT_FALSE(at->y < 0.0F && at->y > -3.0F && at->x < 8.0F) << "on the built floor, at (" << at->x << ", " << at->y << ")";
	}

	// The courtyard of a built floor is open ground.
	TEST_F(GroundOffSitesTest, ItMayBeInABuiltFloorsCourtyard) {
		construction::test::placeFloor(
			topology, construction::test::landingFrame(), construction::test::courtyardFloor(), construction::FoundationState::Built
		);
		foundation({4.0F, 4.0F}, {6.0F, 10.0F});
		const auto at = off({4.5F, 7.0F}); // nearer the floor on the other side
		ASSERT_TRUE(at.has_value());
		EXPECT_NEAR(at->x, 6.5F, 0.01F);
		EXPECT_NEAR(at->y, 7.0F, 0.01F);
	}

	// Water along the near edge: the ground is the nearest a mover can stand on and walk to.
	TEST_F(GroundOffSitesTest, ItIsNotInWaterNorOnGroundCutOff) {
		foundation({0.0F, 0.0F}, {8.0F, 8.0F});
		mesh({16.2F, 4.0F}, 16.0); // its west shore at x = 8.2
		const auto at = off({7.0F, 4.0F});
		ASSERT_TRUE(at.has_value());
		const world::WorldPoint spot = kLanding + *at;
		EXPECT_TRUE(navigation->isValidPosition(spot)) << "at (" << at->x << ", " << at->y << ")";
		EXPECT_EQ(navigation->componentAt(spot), navigation->componentAt(kLanding + glm::vec2{7.0F, 4.0F}));
		EXPECT_FALSE(at->x > -0.4F && at->x < 8.4F && at->y > -0.4F && at->y < 8.4F) << "on the site at (" << at->x << ", " << at->y << ")";
	}

	// A closed room of built walls past the near edge is ground nobody fetches from.
	TEST_F(GroundOffSitesTest, ItIsNotInAClosedRoom) {
		foundation({0.0F, 0.0F}, {8.0F, 8.0F});
		wall({8.2F, 0.0F}, {12.0F, 0.0F});
		wall({12.0F, 0.0F}, {12.0F, 8.0F});
		wall({12.0F, 8.0F}, {8.2F, 8.0F});
		wall({8.2F, 8.0F}, {8.2F, 0.0F});
		mesh({40.0F, 40.0F}, 8.0);
		const auto at = off({7.0F, 4.0F});
		ASSERT_TRUE(at.has_value());
		EXPECT_FALSE(at->x > 8.0F && at->x < 12.2F && at->y > -0.2F && at->y < 8.2F) << "at (" << at->x << ", " << at->y << ")";
		EXPECT_EQ(navigation->componentAt(kLanding + *at), navigation->componentAt(kLanding + glm::vec2{7.0F, 4.0F}));
	}

} // namespace ecs::test
