// Where what lies on a site is set down: over other sites, a courtyard, built floors, water, and walls, and that it is the
// spot the plain method finds, which tries every spot past every edge against every whole outline.

#include "GroundOffSites.h"

#include "EntityPosition.h"
#include "GoalTaskRegistry.h"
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

#include <predicates/Predicates.h>

#include <gtest/gtest.h>

#include <algorithm>
#include <cstdint>
#include <optional>
#include <random>
#include <span>
#include <utility>
#include <vector>

using construction::test::boxRing;
using ecs::test::kLanding;

namespace ecs::test {

	namespace {
		constexpr float kMargin = 0.5F;

		std::optional<world::WorldPoint> plainNearest(
			std::span<const FootprintBounds> sitesWithHoles, const construction::ConstructionWorld& topology, const world::WorldPoint& from,
			const NavigationSystem* navigation
		) {
			// Nothing is set down in a site's hole.
			std::vector<FootprintBounds> sites;
			for (const FootprintBounds& site : sitesWithHoles) {
				sites.emplace_back(site.ring);
			}
			struct Spot {
				world::WorldPoint at;
				float			  meters = 0.0F;
			};
			std::vector<Spot> spots;
			for (const FootprintBounds& site : sites) {
				const auto point = [&site](glm::dvec2 millimeters) { return site.frame.point(millimeters / 1000.0); };
				const auto exact = [](geometry::Vec2i64 corner) { return glm::dvec2(static_cast<double>(corner.x), static_cast<double>(corner.y)); };
				const geometry::Ring& corners = site.millimeters.outer;
				for (std::size_t index = 0; index < corners.size(); ++index) {
					const geometry::Vec2i64 start = corners[index];
					const geometry::Vec2i64 end = corners[(index + 1) % corners.size()];
					const glm::dvec2		along = exact(end - start);
					const double			marginMm = static_cast<double>(kMargin) * 1000.0;
					const glm::dvec2		push{along.y / glm::length(along) * marginMm, -along.x / glm::length(along) * marginMm};
					const double			part = geometry::closestOnSegment(site.frame.millimeters(from), start, end).t;
					for (const glm::dvec2 onEdge : {exact(start) + along * part, exact(start), exact(end)}) {
						const world::WorldPoint at = point(onEdge + push);
						spots.push_back({.at = at, .meters = metersApart(from, at)});
					}
				}
			}
			std::ranges::stable_sort(spots, {}, &Spot::meters);

			std::vector<FootprintBounds> floors;
			for (const construction::Foundation& each : topology.foundations()) {
				if (each.state == construction::FoundationState::Built) {
					floors.emplace_back(each.ring, each.holes);
				}
			}
			geometry::nav::ComponentLabel label = geometry::nav::kNoComponent;
			if (navigation != nullptr) {
				const auto beside = navigation->nearestPathablePoint(from);
				label = beside.has_value() ? navigation->componentAt(*beside) : geometry::nav::kNoComponent;
			}
			const auto isOff = [](std::span<const FootprintBounds> grounds, const world::WorldPoint& at) {
				return std::ranges::all_of(grounds, [&at](const FootprintBounds& ground) { return ground.nearestOutside(at, kMargin * 0.9F) == at; });
			};
			const auto search = [&](std::span<const FootprintBounds> floorsToAvoid, bool isSameSideOfWalls) {
				std::optional<Spot> best;
				for (const Spot& spot : spots) {
					if (best.has_value() && spot.meters >= best->meters) {
						break;
					}
					const auto at = navigation != nullptr ? navigation->nearestPathablePoint(spot.at) : std::optional(spot.at);
					if (!at.has_value() || !isOff(sites, *at) || !isOff(floorsToAvoid, *at)) {
						continue;
					}
					if (navigation != nullptr && label != geometry::nav::kNoComponent && navigation->componentAt(*at) != label) {
						continue;
					}
					if (navigation != nullptr && isSameSideOfWalls && navigation->wallBlocksReach(from, *at)) {
						continue;
					}
					if (const float meters = metersApart(from, *at); !best.has_value() || meters < best->meters) {
						best = Spot{.at = *at, .meters = meters};
					}
				}
				return best.has_value() ? std::optional(best->at) : std::nullopt;
			};
			auto found = search(floors, true);
			if (!found.has_value()) {
				found = search(floors, false);
			}
			return found.has_value() ? found : search({}, false);
		}

		/// A rectangle with a tooth half a metre deep every half metre or so, 300 corners in all.
		geometry::Ring toothed(std::int64_t width, std::int64_t height) {
			geometry::Ring	   ring;
			const std::int64_t round = 2 * (width + height);
			for (std::int64_t corner = 0; corner < 300; ++corner) {
				std::int64_t	   along = round * corner / 300;
				const std::int64_t in = corner % 2 == 0 ? 0 : 500;
				if (along < width) {
					ring.push_back({along, in});
				} else if ((along -= width) < height) {
					ring.push_back({width - in, along});
				} else if ((along -= height) < width) {
					ring.push_back({width - along, height - in});
				} else {
					ring.push_back({in, height - (along - width)});
				}
			}
			return ring;
		}

		FootprintBounds footprint(const geometry::Ring& outer, const std::vector<geometry::Ring>& holes = {}) {
			std::vector<world::PointRing> holePoints;
			for (const geometry::Ring& hole : holes) {
				holePoints.push_back(construction::test::points(hole));
			}
			return FootprintBounds{construction::test::points(outer), holePoints};
		}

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

			/// From `count` seeded places in the box and from whole half metres in it, where spots are often equally near.
			void expectAsPlain(std::span<const FootprintBounds> sites, glm::ivec2 low, glm::ivec2 high, int count) const {
				const GroundOffSites offSites(sites, topology, kMargin, true);
				std::mt19937		 random(1922);
				int					 foundCount = 0;
				const auto			 within = [&random](int least, int most, int step) {
					 return static_cast<std::int64_t>(least) * 1000 +
							static_cast<std::int64_t>(random() % static_cast<std::uint32_t>((most - least) * 1000 / step + 1)) * step;
				};
				for (int index = 0; index < count; ++index) {
					const int				step = index % 3 == 0 ? 500 : 1;
					const std::int64_t		east = within(low.x, high.x, step);
					const std::int64_t		south = within(low.y, high.y, step);
					const world::WorldPoint from = construction::test::at(east, south);
					const auto				spot = offSites.nearest(from, navigation);
					ASSERT_EQ(spot, plainNearest(sites, topology, from, navigation)) << "from (" << east << ", " << south << ") mm";
					foundCount += spot.has_value() ? 1 : 0;
				}
				EXPECT_GT(foundCount, 0) << "no place had an answer";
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

	TEST_F(GroundOffSitesTest, ItIsWhereThePlainMethodPutsItOffOneOutline) {
		const geometry::Ring square = boxRing({0, 0}, {10'000, 10'000});
		{
			SCOPED_TRACE("a square");
			expectAsPlain(std::vector{footprint(square)}, {-3, -3}, {13, 13}, 300);
		}
		{
			SCOPED_TRACE("slanted");
			expectAsPlain(std::vector{footprint({{0, 0}, {9'137, 3'411}, {7'003, 11'219}, {-2'871, 6'907}})}, {-5, -3}, {12, 14}, 300);
		}
		{
			SCOPED_TRACE("toothed");
			expectAsPlain(std::vector{footprint(toothed(50'000, 25'000))}, {-3, -3}, {53, 28}, 300);
		}
		{
			SCOPED_TRACE("holed");
			expectAsPlain(std::vector{footprint(square, {boxRing({3'000, 3'000}, {7'000, 7'000})})}, {-3, -3}, {13, 13}, 300);
		}
	}

	// From places halfway across a slanted strip a metre wide, the spots on both sides are now and then at the very same distance.
	TEST_F(GroundOffSitesTest, OfTwoSpotsAsNearItIsTheOneThePlainMethodTakes) {
		int ties = 0;
		// Which slants give any goes by how the place's numbers round.
		for (const geometry::Vec2i64 across : {geometry::Vec2i64{800, 600}, {600, 800}, {960, 280}, {280, 960}}) {
			SCOPED_TRACE(testing::Message() << across.x << ", " << across.y << " across");
			const geometry::Vec2i64 along{-across.y * 40, across.x * 40};
			const std::vector		sites{footprint({{0, 0}, across, across + along, along})};
			const GroundOffSites	offSites(sites, topology, kMargin, true);
			for (std::int64_t step = 400; step < 7'600; ++step) {
				const geometry::Vec2i64 middle{across.x / 2 - across.y * step / 200, across.y / 2 + across.x * step / 200};
				const world::WorldPoint from = construction::test::at(middle);
				if (metersApart(from, construction::test::at(middle - across)) == metersApart(from, construction::test::at(middle + across))) {
					++ties;
					ASSERT_EQ(offSites.nearest(from, nullptr), plainNearest(sites, topology, from, nullptr)) << "at step " << step;
				}
			}
		}
		EXPECT_GT(ties, 0);
	}

	// Gaps too narrow, just wide enough, and between; 950 mm leaves a spot past one edge the least it may be off the other.
	TEST_F(GroundOffSitesTest, ItIsWhereThePlainMethodPutsItOffOutlinesCloseTogether) {
		const std::vector sites{
			footprint(boxRing({0, 0}, {8'000, 8'000})),
			footprint(boxRing({8'000, 1'000}, {14'000, 8'000})),
			footprint(boxRing({-6'000, 0}, {-950, 8'000})),
			footprint({{300, 8'949}, {13'000, 8'951}, {12'000, 15'000}, {1'000, 14'200}}),
			footprint({{15'100, 0}, {19'000, 1'700}, {17'000, 9'000}, {14'700, 8'300}}),
			footprint(toothed(20'000, 10'000)),
		};
		expectAsPlain(std::span(sites).first(5), {-8, -2}, {21, 17}, 400);
		expectAsPlain(sites, {-8, -2}, {22, 17}, 200);
	}

	TEST_F(GroundOffSitesTest, ItIsWhereThePlainMethodPutsItOffBuiltFloors) {
		construction::test::placeFloor(
			topology, construction::test::landingFrame(), construction::test::courtyardFloor(), construction::FoundationState::Built
		);
		foundation({20.0F, 0.0F}, {24.0F, 10.0F}, true);
		const std::vector sites{footprint(boxRing({4'000, 4'000}, {6'000, 10'000})), footprint(boxRing({15'000, 1'000}, {20'000, 9'000}))};
		expectAsPlain(sites, {-2, -2}, {26, 14}, 300);
	}

	TEST_F(GroundOffSitesTest, ItIsWhereThePlainMethodPutsItOnAMesh) {
		foundation({0.0F, 0.0F}, {8.0F, 8.0F});
		wall({8.4F, 0.0F}, {12.0F, 0.0F});
		wall({12.0F, 0.0F}, {12.0F, 8.0F});
		wall({12.0F, 8.0F}, {8.4F, 8.0F});
		wall({8.4F, 8.0F}, {8.4F, 0.0F});
		mesh({4.0F, 16.2F}, 16.0); // its north shore at y = 8.2
		const std::vector sites{footprint(boxRing({0, 0}, {8'000, 8'000})), footprint({{-7'000, 300}, {-700, 0}, {-1'100, 7'000}, {-6'000, 6'100}})};
		expectAsPlain(sites, {-8, -2}, {14, 11}, 200);
	}

} // namespace ecs::test
