#include "ResourceStack.h"

#include "../GoalTaskRegistry.h"
#include "../systems/FootprintRectangle.test.h"

#include <gtest/gtest.h>

#include <cmath>
#include <cstdint>
#include <functional>
#include <optional>
#include <utility>
#include <vector>
#include <ecs/LandingPoints.test.h>

using ecs::test::kLanding;

using namespace ecs;

namespace {

// The drop planned from the landing, in metres from it both ways, of things whose ground is a square: a radius is half its
// side.
GroundBox square(float radius) {
	return {.half = {radius, radius}};
}

struct MeterOccupant {
	glm::vec2 position{0.0F, 0.0F};
	float	  radius = 0.0F;
	uint32_t  quantity = 0;
	bool	  sameDef = false;
	bool	  body = false;
};

struct MeterPlan {
	std::vector<std::pair<std::size_t, uint32_t>> topUps;
	std::vector<std::pair<glm::vec2, uint32_t>>	   spawns;
};

MeterPlan drops(
	uint32_t							   stackCap,
	uint32_t							   totalQty,
	glm::vec2							   origin,
	float								   footprintRadius,
	const std::vector<MeterOccupant>&	   nearby,
	const std::function<bool(glm::vec2)>& isGround = {},
	const std::function<bool(glm::vec2)>& kept = {},
	std::optional<glm::vec2>			   fallback = std::nullopt,
	const std::function<bool(glm::vec2, const GroundBox&)>& offWalls = {}
) {
	std::vector<GroundOccupant> occupants;
	for (const MeterOccupant& occupant : nearby) {
		occupants.push_back({kLanding + occupant.position, square(occupant.radius), square(occupant.radius), occupant.quantity, occupant.sameDef, occupant.body});
	}
	const auto meters = [](const std::function<bool(glm::vec2)>& test) {
		return test ? std::function<bool(world::WorldPoint)>([test](world::WorldPoint point) { return test(world::offset(kLanding, point)); })
					: std::function<bool(world::WorldPoint)>{};
	};
	const PileDropPlan plan = resourcePileDrops(
		stackCap, totalQty, kLanding + origin, {.drawn = [=](uint32_t) { return square(footprintRadius); }, .fullest = square(footprintRadius)},
		occupants,
		{.isGround = meters(isGround),
		 .kept = meters(kept),
		 .offWalls = offWalls ? DropGround::AtBox([&](world::WorldPoint point, const GroundBox& box) { return offWalls(world::offset(kLanding, point), box); })
							  : DropGround::AtBox{},
		 .offThings = {}},
		fallback.has_value() ? std::optional<world::WorldPoint>(kLanding + *fallback) : std::nullopt
	);
	MeterPlan out{.topUps = plan.topUps, .spawns = {}};
	for (const auto& [point, quantity] : plan.spawns) {
		out.spawns.emplace_back(world::offset(kLanding, point), quantity);
	}
	return out;
}

// Near a full pile of Wood's: its logs draw ~1.07 m wide.
constexpr float kWoodRadius = 0.6F;

float dist(glm::vec2 a, glm::vec2 b) {
	const float dx = a.x - b.x;
	const float dy = a.y - b.y;
	return std::sqrt(dx * dx + dy * dy);
}

// How far apart two squares about these middles are, by their sides.
float apart(glm::vec2 a, glm::vec2 b) {
	return std::max(std::abs(a.x - b.x), std::abs(a.y - b.y));
}

// Every pair of new piles keeps both footprints plus the gap apart (never overlapping).
void expectSpawnsClear(const MeterPlan& plan, float radius) {
	for (size_t i = 0; i < plan.spawns.size(); ++i) {
		for (size_t j = i + 1; j < plan.spawns.size(); ++j) {
			EXPECT_GE(apart(plan.spawns[i].first, plan.spawns[j].first), 2.0F * radius + kGroundClearanceGap - 1e-3F)
				<< "piles " << i << " and " << j << " overlap";
		}
	}
}

uint32_t sumQty(const MeterPlan& plan) {
	uint32_t total = 0;
	for (const auto& [pos, qty] : plan.spawns) {
		total += qty;
	}
	for (const auto& [index, qty] : plan.topUps) {
		total += qty;
	}
	return total;
}

} // namespace

TEST(ResourcePileDropsTests, SplitsOverCapIntoFullCapsPlusRemainder) {
	const auto plan = drops(40, 90, {5.0F, 7.0F}, kWoodRadius, {});
	ASSERT_EQ(plan.spawns.size(), 3U);
	EXPECT_TRUE(plan.topUps.empty());
	EXPECT_EQ(plan.spawns[0].second, 40U);
	EXPECT_EQ(plan.spawns[1].second, 40U);
	EXPECT_EQ(plan.spawns[2].second, 10U);
	EXPECT_EQ(sumQty(plan), 90U);
	EXPECT_FLOAT_EQ(plan.spawns[0].first.x, 5.0F);
	EXPECT_FLOAT_EQ(plan.spawns[0].first.y, 7.0F);
	expectSpawnsClear(plan, kWoodRadius);
}

TEST(ResourcePileDropsTests, UnderCapStaysSinglePileAtOrigin) {
	const auto plan = drops(40, 30, {2.0F, -3.0F}, kWoodRadius, {});
	ASSERT_EQ(plan.spawns.size(), 1U);
	EXPECT_EQ(plan.spawns[0].second, 30U);
	EXPECT_FLOAT_EQ(plan.spawns[0].first.x, 2.0F);
	EXPECT_FLOAT_EQ(plan.spawns[0].first.y, -3.0F);
}

TEST(ResourcePileDropsTests, UnboundedCapStaysSinglePileRegardlessOfQty) {
	const auto plan = drops(UINT32_MAX, 100000, {0.0F, 0.0F}, kWoodRadius, {});
	ASSERT_EQ(plan.spawns.size(), 1U);
	EXPECT_EQ(plan.spawns[0].second, 100000U);
}

TEST(ResourcePileDropsTests, ZeroCapTreatedAsUnbounded) {
	const auto plan = drops(0, 500, {1.0F, 1.0F}, kWoodRadius, {});
	ASSERT_EQ(plan.spawns.size(), 1U);
	EXPECT_EQ(plan.spawns[0].second, 500U);
}

TEST(ResourcePileDropsTests, ZeroQuantityYieldsNoPiles) {
	const auto plan = drops(40, 0, {0.0F, 0.0F}, kWoodRadius, {});
	EXPECT_TRUE(plan.spawns.empty());
	EXPECT_TRUE(plan.topUps.empty());
}

// Many overflow piles of a wide item spill past the first ring and still never overlap.
TEST(ResourcePileDropsTests, OverflowPilesOfWideItemNeverOverlap) {
	const auto plan = drops(10, 200, {0.0F, 0.0F}, kWoodRadius, {}); // 20 piles -> rings 0,1,2
	ASSERT_EQ(plan.spawns.size(), 20U);
	EXPECT_EQ(sumQty(plan), 200U);
	expectSpawnsClear(plan, kWoodRadius);
}

// Ground a site will be built on is never used, whatever ring it falls on: a drop inside a footprint
// lands just past its edge.
TEST(ResourcePileDropsTests, NeverDropsOnKeptGround) {
	const auto onSite = [](glm::vec2 p) { return p.x >= -2.0F && p.x <= 2.0F && p.y >= -2.0F && p.y <= 2.0F; };
	const auto plan	  = drops(10, 60, {0.0F, 0.0F}, kWoodRadius, {}, {}, onSite);
	EXPECT_EQ(sumQty(plan), 60U);
	for (const auto& [pos, qty] : plan.spawns) {
		EXPECT_FALSE(onSite(pos)) << "a pile at (" << pos.x << ", " << pos.y << ")";
	}
	expectSpawnsClear(plan, kWoodRadius);
}

// Repeated drops at one spot grow the pile already there instead of stacking a second sprite on it.
TEST(ResourcePileDropsTests, TopsUpSameDefPileAtOrigin) {
	const std::vector<MeterOccupant> nearby{{{3.0F, 4.0F}, kWoodRadius, 5, true}};
	const auto						  plan = drops(40, 10, {3.0F, 4.0F}, kWoodRadius, nearby);
	EXPECT_TRUE(plan.spawns.empty());
	ASSERT_EQ(plan.topUps.size(), 1U);
	EXPECT_EQ(plan.topUps[0].first, 0U);
	EXPECT_EQ(plan.topUps[0].second, 10U);
}

// Once the pile at the spot is full, the overflow starts a new pile clear of it.
TEST(ResourcePileDropsTests, FillsPileToCapThenSpawnsBesideIt) {
	const std::vector<MeterOccupant> nearby{{{0.0F, 0.0F}, kWoodRadius, 35, true}};
	const auto						  plan = drops(40, 12, {0.0F, 0.0F}, kWoodRadius, nearby);
	ASSERT_EQ(plan.topUps.size(), 1U);
	EXPECT_EQ(plan.topUps[0].second, 5U);
	ASSERT_EQ(plan.spawns.size(), 1U);
	EXPECT_EQ(plan.spawns[0].second, 7U);
	EXPECT_GE(apart(plan.spawns[0].first, {0.0F, 0.0F}), 2.0F * kWoodRadius + kGroundClearanceGap - 1e-3F);
}

// A different item lying at the drop spot pushes the new pile clear by both footprints.
TEST(ResourcePileDropsTests, DifferentItemAtOriginPushesNewPileClear) {
	constexpr float					  kStoneRadius = 0.25F;
	const std::vector<MeterOccupant> nearby{{{0.0F, 0.0F}, kStoneRadius, 3, false}};
	const auto						  plan = drops(40, 20, {0.0F, 0.0F}, kWoodRadius, nearby);
	EXPECT_TRUE(plan.topUps.empty()) << "a different item never takes units";
	ASSERT_EQ(plan.spawns.size(), 1U);
	EXPECT_EQ(plan.spawns[0].second, 20U);
	EXPECT_GE(apart(plan.spawns[0].first, {0.0F, 0.0F}), kWoodRadius + kStoneRadius + kGroundClearanceGap - 1e-3F);
}

// A packaged crate's footprint (no quantity, not the item) is avoided like any other occupant.
TEST(ResourcePileDropsTests, AvoidsPackagedCrateFootprint) {
	constexpr float					  kCrateRadius = 0.63F;
	const glm::vec2					  crate{0.3F, -0.2F};
	const std::vector<MeterOccupant> nearby{{crate, kCrateRadius, 0, false}};
	const auto						  plan = drops(1, 3, {0.0F, 0.0F}, 0.3F, nearby);
	ASSERT_EQ(plan.spawns.size(), 3U) << "unstackable: one pile per unit";
	for (const auto& [pos, qty] : plan.spawns) {
		EXPECT_GE(apart(pos, crate), 0.3F + kCrateRadius + kGroundClearanceGap - 1e-3F);
	}
	expectSpawnsClear(plan, 0.3F);
}

// A second drop at a full origin pile fills the partial overflow pile the first drop left on ring 1.
TEST(ResourcePileDropsTests, TopsUpPartialRingOnePileBeforeSpawning) {
	const float						  step = 2.0F * kWoodRadius + kGroundClearanceGap;
	const std::vector<MeterOccupant> nearby{
		{{0.0F, 0.0F}, kWoodRadius, 40, true},
		{{step * std::cos(0.5236F), step * std::sin(0.5236F)}, kWoodRadius, 7, true},
	};
	const auto plan = drops(40, 5, {0.0F, 0.0F}, kWoodRadius, nearby);
	EXPECT_TRUE(plan.spawns.empty());
	ASSERT_EQ(plan.topUps.size(), 1U);
	EXPECT_EQ(plan.topUps[0].first, 1U);
	EXPECT_EQ(plan.topUps[0].second, 5U);
}

// A same-item pile just past the merge radius is left alone when the origin spot is free.
TEST(ResourcePileDropsTests, IgnoresPileOutsideMergeRadiusWhenOriginFree) {
	constexpr float					  kSmallRadius = 0.2F;
	const std::vector<MeterOccupant> nearby{{{kPileMergeRadius + 0.05F, 0.0F}, kSmallRadius, 3, true}};
	const auto						  plan = drops(40, 5, {0.0F, 0.0F}, kSmallRadius, nearby);
	EXPECT_TRUE(plan.topUps.empty());
	ASSERT_EQ(plan.spawns.size(), 1U);
	EXPECT_FLOAT_EQ(plan.spawns[0].first.x, 0.0F);
	EXPECT_FLOAT_EQ(plan.spawns[0].first.y, 0.0F);
}

// Ring top-ups go nearest first, whatever order the occupants arrive in.
TEST(ResourcePileDropsTests, RingTopUpsFillNearestFirst) {
	const std::vector<MeterOccupant> nearby{
		{{0.0F, 1.3F}, kWoodRadius, 30, true},
		{{0.0F, 0.0F}, kWoodRadius, 40, true},
		{{1.2F, 0.0F}, kWoodRadius, 35, true},
	};
	const auto plan = drops(40, 15, {0.0F, 0.0F}, kWoodRadius, nearby);
	EXPECT_TRUE(plan.spawns.empty());
	ASSERT_EQ(plan.topUps.size(), 2U);
	EXPECT_EQ(plan.topUps[0].first, 2U);
	EXPECT_EQ(plan.topUps[0].second, 5U);
	EXPECT_EQ(plan.topUps[1].first, 0U);
	EXPECT_EQ(plan.topUps[1].second, 10U);
}

// With no ground anywhere the search still ends: the goods land where they came from.
TEST(ResourcePileDropsTests, NoGroundAnywhereLandsAtTheFallback) {
	const auto plan =
		drops(40, 10, {0.0F, 0.0F}, kWoodRadius, {}, [](glm::vec2) { return false; }, {}, glm::vec2{6.0F, -2.0F});
	ASSERT_EQ(plan.spawns.size(), 1U);
	EXPECT_EQ(plan.spawns[0].second, 10U);
	EXPECT_FLOAT_EQ(plan.spawns[0].first.x, 6.0F);
	EXPECT_FLOAT_EQ(plan.spawns[0].first.y, -2.0F);
}

// No ground near the origin: the search moves to where the goods came from and finds ground there.
TEST(ResourcePileDropsTests, NoGroundNearOriginSearchesAroundTheFallback) {
	const glm::vec2 from{40.0F, 0.0F};
	const auto		isGround = [from](glm::vec2 p) { return p.x > from.x + 1.0F && p.x < from.x + 2.0F; };
	const auto		plan = drops(40, 10, {0.0F, 0.0F}, kWoodRadius, {}, isGround, {}, from);
	ASSERT_EQ(plan.spawns.size(), 1U);
	EXPECT_TRUE(isGround(plan.spawns[0].first)) << "a pile at (" << plan.spawns[0].first.x << ", " << plan.spawns[0].first.y << ")";
}

// A spot off walkable ground is skipped while the walkable search lasts.
TEST(ResourcePileDropsTests, SkipsSpotsOffGround) {
	const auto plan = drops(40, 10, {0.0F, 0.0F}, kWoodRadius, {}, [](glm::vec2 p) { return p.x > 0.5F; });
	ASSERT_EQ(plan.spawns.size(), 1U);
	EXPECT_GT(plan.spawns[0].first.x, 0.5F);
}

namespace {

// An 8 m square site about to be built at the origin, and the drop a pile on it gets: just past
// its nearest edge, falling back to the pile's old spot.
const FootprintBounds kSite = rectangleFootprint({0.0F, 0.0F}, {8.0F, 8.0F});

void expectOnGroundOffSites(
	const MeterPlan& plan, const std::function<bool(glm::vec2)>& isGround, const std::function<bool(glm::vec2)>& onSite
) {
	ASSERT_FALSE(plan.spawns.empty());
	for (const auto& [pos, qty] : plan.spawns) {
		EXPECT_TRUE(isGround(pos)) << "a pile off the ground at (" << pos.x << ", " << pos.y << ")";
		EXPECT_FALSE(onSite(pos)) << "a pile on a site at (" << pos.x << ", " << pos.y << ")";
	}
}

} // namespace

// A river runs along the site's east edge: the nearest point outside is in the water, so the pile
// goes to the nearest dry ground off the site instead.
TEST(ResourcePileDropsTests, SiteBesideWaterDropsOnDryGroundOffTheSite) {
	const glm::vec2 oldSpot{7.5F, 4.0F};
	const glm::vec2 origin = world::offset(kLanding, kSite.nearestOutside(kLanding + oldSpot, 0.5F));
	const auto		isGround = [](glm::vec2 p) { return p.x <= 8.0F || p.x >= 14.0F; };
	const auto		onSite = [](glm::vec2 p) { return kSite.contains(kLanding + p); };
	ASSERT_FALSE(isGround(origin)) << "the nearest point outside is in the river";
	const auto plan = drops(40, 60, origin, kWoodRadius, {}, isGround, onSite, oldSpot);
	EXPECT_EQ(sumQty(plan), 60U);
	expectOnGroundOffSites(plan, isGround, onSite);
}

// A built room adjoins the site's east edge, its wall band off the mesh, and a second site waits to
// the north: the pile lands on ground clear of the wall and of both sites.
TEST(ResourcePileDropsTests, SiteBesideWallDropsOnGroundOffEverySite) {
	const FootprintBounds northSite = rectangleFootprint({0.0F, 8.2F}, {8.0F, 16.0F});
	const glm::vec2		  oldSpot{7.8F, 4.0F};
	const glm::vec2		  origin = world::offset(kLanding, kSite.nearestOutside(kLanding + oldSpot, 0.5F));
	const auto			  isGround = [](glm::vec2 p) { return p.x < 8.1F || p.x > 8.6F || p.y > 16.0F || p.y < 0.0F; };
	const auto			  onSite = [northSite](glm::vec2 p) { return kSite.contains(kLanding + p) || northSite.contains(kLanding + p); };
	ASSERT_FALSE(isGround(origin)) << "the nearest point outside is in the wall";
	const auto plan = drops(40, 60, origin, kWoodRadius, {}, isGround, onSite, oldSpot);
	EXPECT_EQ(sumQty(plan), 60U);
	expectOnGroundOffSites(plan, isGround, onSite);
}

namespace {

// Drawn 0.4 m across, and 1.2 m once it holds more than ten.
const DroppedGround growing{.drawn = [](uint32_t quantity) { return square(quantity > 10 ? 0.6F : 0.2F); }, .fullest = square(0.6F)};

} // namespace

// A pile takes no more than leaves it off the wall, the furniture, the pile, or the sleeper beside it.
TEST(ResourcePileDropsTests, NeverGrowsAPileIntoWhatItIsOff) {
	const GroundOccupant pile{kLanding, square(0.2F), square(0.6F), 5, true};
	const auto			 topUps = [&](uint32_t quantity, float wallX, const std::vector<GroundOccupant>& others, float thingX = 9.0F) {
		  std::vector<GroundOccupant> nearby{pile};
		  nearby.insert(nearby.end(), others.begin(), others.end());
		  const auto westOf = [](float x) {
			  return [x](world::WorldPoint point, const GroundBox& box) { return world::offset(kLanding, point).x + box.half.x < x; };
		  };
		  const DropGround ground{
			  .isGround = [](world::WorldPoint) { return true; }, .kept = {}, .offWalls = westOf(wallX), .offThings = westOf(thingX)
		  };
		  return resourcePileDrops(40, quantity, kLanding, growing, nearby, ground).topUps.size();
	};
	EXPECT_EQ(topUps(20, 9.0F, {}), 1U);
	EXPECT_EQ(topUps(20, 0.5F, {}), 0U) << "it would grow into the wall";
	EXPECT_EQ(topUps(5, 0.5F, {}), 1U) << "it stays as small";
	EXPECT_EQ(topUps(20, 0.1F, {}), 1U) << "in the wall already";
	const GroundOccupant sleeper{kLanding + glm::vec2{0.6F, 0.0F}, square(0.3F), square(0.3F), 0, false, true};
	EXPECT_EQ(topUps(20, 9.0F, {sleeper}), 0U) << "it would grow onto him";
	const GroundOccupant sleeperOverIt{kLanding + glm::vec2{0.4F, 0.0F}, square(0.3F), square(0.3F), 0, false, true};
	EXPECT_EQ(topUps(20, 9.0F, {sleeperOverIt}), 0U) << "it would grow further over him";
	EXPECT_EQ(topUps(5, 9.0F, {sleeperOverIt}), 1U) << "no further over him";
	EXPECT_EQ(topUps(20, 9.0F, {}, 0.5F), 0U) << "it would grow into the furniture";
	const GroundOccupant crate{kLanding + glm::vec2{0.6F, 0.0F}, square(0.3F), square(0.3F)};
	EXPECT_EQ(topUps(20, 9.0F, {crate}), 0U) << "it would grow into the crate";
	const GroundOccupant crateOverIt{kLanding + glm::vec2{0.4F, 0.0F}, square(0.3F), square(0.3F)};
	EXPECT_EQ(topUps(20, 9.0F, {crateOverIt}), 1U) << "it is on the crate already";
}

// The full pile fits nowhere off the walls and crosses one; the small rest of the drop goes in the strip between them.
TEST(ResourcePileDropsTests, TheSmallRestOfADropKeepsOffTheWallsTheFullPileCrosses) {
	const PileDropPlan plan = resourcePileDrops(
		40, 44, kLanding + glm::vec2{0.0F, 1.0F}, growing, {},
		{.isGround = [](world::WorldPoint) { return true; },
		 .kept = {},
		 .offWalls = [](world::WorldPoint point,
						const GroundBox& box) { return std::abs(world::offset(kLanding, point).y) + box.half.y < 0.4F; },
		 .offThings = {}}
	);
	ASSERT_EQ(plan.spawns.size(), 2U);
	EXPECT_EQ(plan.spawns[1].second, 4U);
	EXPECT_LT(std::abs(world::offset(kLanding, plan.spawns[1].first).y), 0.2F) << "it is across a wall";
}

// What is left after a top-up keeps clear of the pile as it is drawn now, not as it was.
TEST(ResourcePileDropsTests, TheRestLiesClearOfThePileItToppedUp) {
	const auto		 inStrip = [](world::WorldPoint point) {
		  const glm::vec2 at = world::offset(kLanding, point);
		  return std::abs(at.x) < 1.05F && std::abs(at.y) < 0.15F;
	};
	const PileDropPlan plan = resourcePileDrops(
		40, 38, kLanding, growing, {{kLanding, square(0.2F), square(0.6F), 5, true}},
		{.isGround = inStrip, .kept = {}, .offWalls = {}, .offThings = {}}
	);
	ASSERT_EQ(plan.topUps.size(), 1U);
	ASSERT_EQ(plan.spawns.size(), 1U);
	EXPECT_GE(apart(world::offset(kLanding, plan.spawns[0].first), {0.0F, 0.0F}), 0.6F + 0.2F + kGroundClearanceGap - 1e-3F);
}

// With no spot apart from every other centre, on a crate's middle is better than on a sleeper; with nowhere off him, the
// spot least over him is taken, though it is not the nearest.
TEST(ResourcePileDropsTests, OnACratesMiddleBeforeOnABodyAndThenLeastOverIt) {
	const std::vector<MeterOccupant> nearby{{{1.0F, 0.0F}, 0.3F, 0, false}, {{-1.0F, 0.0F}, 0.3F, 0, false, true}};
	const auto						 byEither = [](glm::vec2 p) { return dist(p, {1.0F, 0.0F}) < 0.12F || dist(p, {-0.6F, 0.0F}) < 0.12F; };
	const auto						 onACrate = drops(40, 4, {0.0F, 0.0F}, 0.4F, nearby, byEither);
	ASSERT_EQ(onACrate.spawns.size(), 1U);
	EXPECT_LT(dist(onACrate.spawns[0].first, {1.0F, 0.0F}), 0.12F);

	const auto besideHim = [](glm::vec2 p) { return p.x > 0.35F && p.x < 0.65F && std::abs(p.y) < 0.15F; };
	const auto overHim = drops(40, 4, {0.4F, 0.0F}, 0.2F, {{{0.0F, 0.0F}, 0.5F, 0, false, true}}, besideHim);
	ASSERT_EQ(overHim.spawns.size(), 1U);
	EXPECT_GT(overHim.spawns[0].first.x, 0.55F) << "the drop's own spot, nearer his middle, is ground too";
}

// Two boxes meet by their own sides, whichever way each lies.
TEST(ResourcePileDropsTests, GroundBoxesMeetByTheirSides) {
	const GroundBox log{.half = {0.5F, 0.2F}};
	const GroundBox turned{.half = {0.5F, 0.2F}, .along = {0.0F, 1.0F}};
	EXPECT_FALSE(groundBoxesMeet({0.0F, 0.0F}, log, {0.0F, 0.5F}, log, 0.1F)) << "side by side, just the gap apart";
	EXPECT_TRUE(groundBoxesMeet({0.0F, 0.0F}, log, {0.0F, 0.45F}, log, 0.1F));
	EXPECT_TRUE(groundBoxesMeet({0.0F, 0.0F}, log, {0.0F, 0.5F}, turned, 0.0F));
	EXPECT_FALSE(groundBoxesMeet({0.0F, 0.0F}, log, {0.75F, 0.0F}, turned, 0.0F));
	const GroundBox slanted{.half = {0.95F, 0.35F}, .along = {std::sqrt(0.5F), std::sqrt(0.5F)}};
	EXPECT_FALSE(groundBoxesMeet({0.0F, 0.0F}, slanted, {0.8F, -0.6F}, log, 0.0F)) << "in the corner he leaves free";
	EXPECT_TRUE(groundBoxesMeet({0.0F, 0.0F}, slanted, {0.8F, 0.6F}, log, 0.0F));
	EXPECT_FALSE(groundBoxesMeet({0.0F, 0.0F}, log, {0.0F, 0.0F}, {.center = {0.0F, 0.6F}, .half = {0.5F, 0.2F}}, 0.0F)) << "its own middle";
}

// Ground across a wall is refused: neither the partial pile within the merge radius nor the one on ring one is filled.
TEST(ResourcePileDropsTests, NeverTopsUpAPileOffGround) {
	const auto isGround = [](glm::vec2 p) { return p.x > -0.5F; };
	const std::vector<MeterOccupant> nearby{{{-0.9F, 0.0F}, kWoodRadius, 1, true}, {{-1.2F, 0.4F}, kWoodRadius, 1, true}};
	const auto plan = drops(40, 60, {0.0F, 0.0F}, kWoodRadius, nearby, isGround);
	EXPECT_TRUE(plan.topUps.empty());
	EXPECT_EQ(sumQty(plan), 60U);
	expectOnGroundOffSites(plan, isGround, [](glm::vec2) { return false; });
}

// Off the walls comes first, the close rings included, and on top of something before that is given up. With no spot off
// them at all the pile still stays on the ground.
TEST(ResourcePileDropsTests, OffTheWallsThenOnTopOfThingsThenAcrossAWall) {
	const auto room = [](glm::vec2 p) { return std::abs(p.x) < 1.5F && std::abs(p.y) < 1.5F; };
	const auto planWith = [&](const std::vector<MeterOccupant>& nearby, float offWallsFrom) {
		return drops(40, 4, {0.0F, 0.0F}, kWoodRadius, nearby, room, {}, std::nullopt, [&](glm::vec2 p, const GroundBox& box) { return p.x - box.half.x > offWallsFrom; }).spawns.at(0).first;
	};
	EXPECT_GT(planWith({}, 0.1F).x, 0.7F);
	EXPECT_GT(planWith({{{0.0F, 0.0F}, 3.0F, 0, false}}, 0.8F).x, 1.4F) << "on top of what fills the room, off the walls";
	EXPECT_EQ(planWith({}, 9.0F), glm::vec2(0.0F)) << "no room anywhere: the drop's own spot will do";
	EXPECT_TRUE(room(planWith({{{0.0F, 0.0F}, 3.0F, 0, false}}, 9.0F))) << "on top of what fills the room";
}

// On a full floor: off the body and apart from every other centre, this drop's own piles too; on the body only when it
// covers all the ground there is.
TEST(ResourcePileDropsTests, OnAFullFloorPilesStayApartAndOffABody) {
	const auto room = [](glm::vec2 p) { return std::abs(p.x) < 1.5F && std::abs(p.y) < 1.5F; };
	const std::vector<MeterOccupant> nearby{
		{{-0.9F, 0.0F}, 0.35F, 0, false, true}, {{0.8F, 0.0F}, 0.9F, 0, false}, {{0.8F, 1.0F}, 0.9F, 0, false}, {{0.8F, -1.0F}, 0.9F, 0, false}
	};
	const auto plan = drops(40, 120, {-0.9F, 0.0F}, kWoodRadius, nearby, room);
	ASSERT_EQ(plan.spawns.size(), 3U);
	for (size_t i = 0; i < plan.spawns.size(); ++i) {
		const glm::vec2 at = plan.spawns[i].first;
		EXPECT_TRUE(room(at));
		EXPECT_GE(apart(at, nearby[0].position), 0.35F + kWoodRadius - 1e-3F) << "pile " << i << " on the body";
		for (size_t j = 1; j < nearby.size(); ++j) {
			EXPECT_GE(dist(at, nearby[j].position), kStackedPileSpacing - 1e-3F);
		}
		for (size_t j = 0; j < i; ++j) {
			EXPECT_GE(dist(at, plan.spawns[j].first), kStackedPileSpacing - 1e-3F) << "piles " << i << " and " << j;
		}
	}
	const auto underHim = [](glm::vec2 p) { return dist(p, {-0.9F, 0.0F}) < 0.3F; };
	EXPECT_TRUE(underHim(drops(40, 4, {-0.9F, 0.0F}, kWoodRadius, nearby, underHim).spawns.at(0).first)) << "no other ground";
}

// A 3 m room with someone asleep near one wall: the free ground beside him is between the wide rings.
TEST(ResourcePileDropsTests, SmallRoomKeepsThePileInside) {
	const auto inRoom = [](glm::vec2 p) { return p.x > -0.4F && p.x < 2.4F && p.y > -1.4F && p.y < 1.4F; };
	const auto plan = drops(40, 4, {0.0F, 0.0F}, kWoodRadius, {{{0.0F, 0.0F}, 0.95F, 0, false}}, inRoom);
	ASSERT_EQ(plan.spawns.size(), 1U);
	EXPECT_TRUE(inRoom(plan.spawns[0].first));
	EXPECT_GE(apart(plan.spawns[0].first, {0.0F, 0.0F}), 0.95F + kWoodRadius - 1e-3F);
}
