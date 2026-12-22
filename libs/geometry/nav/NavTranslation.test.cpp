// The translation gate for the nav mesh (world-coordinates.md section 10,
// nav-mesh-variable-resolution.md 4.13): one scenario of ground, obstacles, patches and
// routes, built again shifted by whole chunks, gives the same routes to the bit once the
// shift is taken back off: on a plane, and on the 256-chunk sheet that wraps, across its
// wrap. A band of ground closed round that sheet routes across the wrap too, and searches from
// several starts on a small one are held against brute force.

#include "nav/PatchableMesh.h"
#include "nav/PathQuery.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <limits>
#include <numeric>
#include <random>
#include <string>
#include <vector>

using geometry::Vec2i64;
using namespace geometry::nav;

namespace {

	constexpr std::int64_t kChunkMm = 512'000;
	// The small wrapping sheet tests use: 256 chunks round.
	constexpr std::int64_t kPeriodMm = 256 * kChunkMm;

	struct Route {
		SearchProgress		 progress = SearchProgress::Running;
		PathStop			 stop	  = PathStop::NoPath;
		std::int32_t		 goal	  = -1;
		std::vector<Vec2i64> points;
		double				 cost		= 0.0;
		std::int64_t		 expansions = 0;

		bool operator==(const Route&) const = default;
	};

	std::string describe(const Route& route) {
		std::string out = "goal " + std::to_string(route.goal) + " cost " + std::to_string(route.cost) + " expansions " +
						  std::to_string(route.expansions) + ":";
		for (const Vec2i64& p : route.points) {
			out += " (" + std::to_string(p.x) + ", " + std::to_string(p.y) + ")";
		}
		return out;
	}

	// The outline moved by the shift and, with a period, by whole periods so its first
	// vertex is reduced, as the game hands one over.
	std::vector<Vec2i64> placed(std::vector<Vec2i64> outline, Vec2i64 shift, std::int64_t period) {
		const Vec2i64 by{shift.x + (geometry::reduceX(outline.front().x + shift.x, period) - (outline.front().x + shift.x)), shift.y};
		for (Vec2i64& p : outline) {
			p = p + by;
		}
		return outline;
	}

	NavInputPolygon ring(std::vector<Vec2i64> outline, bool blocked, std::int64_t provenance, Vec2i64 shift, std::int64_t period) {
		NavInputPolygon polygon;
		outline = placed(std::move(outline), shift, period);
		polygon.ring		 = std::move(outline);
		polygon.blocked		 = blocked;
		polygon.provenanceId = provenance;
		return polygon;
	}

	// A square of half-side h turned 45 degrees about c.
	std::vector<Vec2i64> diamond(Vec2i64 c, std::int64_t h) {
		return {{c.x + h, c.y}, {c.x, c.y + h}, {c.x - h, c.y}, {c.x, c.y - h}};
	}

	std::vector<Vec2i64> box(Vec2i64 lo, Vec2i64 hi) {
		return {lo, {hi.x, lo.y}, hi, {lo.x, hi.y}};
	}

	struct Mover {
		Vec2i64				 start;
		std::vector<Vec2i64> goals;
		std::int64_t		 radiusMm = 0;
	};

	// Two overlapping ground outlines, obstacles that cross each other and the ground's edge
	// (two of them at crossings an exact half millimetre off the lattice), water, a patch
	// that removes one obstacle and moves another, and routes for several movers.
	// The scene runs from 100 m west of the shift to 100 m east of it, so at a shift of whole
	// periods it lies astride the wrap. Route points come back with the shift taken off and,
	// with a period, reduced.
	std::vector<Route> runScenario(Vec2i64 at, std::int64_t period) {
		const Vec2i64 shift = at - Vec2i64{100'000, 0};
		PatchableMesh mesh({.periodMm = period});
		PatchEdits	  first;
		first.adds.push_back(ring(box({0, 0}, {120'000, 80'000}), false, -100, shift, period));
		first.adds.push_back(ring(box({90'000, 30'000}, {200'000, 140'000}), false, -100, shift, period));
		first.adds.push_back(ring(diamond({40'000, 40'000}, 9'000), true, -2, shift, period));
		first.adds.push_back(ring(diamond({47'000, 47'001}, 6'000), true, -2, shift, period));
		first.adds.push_back(ring(box({60'001, 10'000}, {61'000, 70'000}), true, -2, shift, period));
		first.adds.push_back(ring({{60'000, 20'000}, {62'001, 20'001}, {62'000, 21'000}}, true, -2, shift, period));
		first.adds.push_back(ring(diamond({118'000, 60'000}, 7'000), true, -2, shift, period));
		first.adds.push_back(ring(box({140'000, 90'000}, {170'000, 120'000}), true, -1, shift, period));
		first.adds.push_back(ring(diamond({100'000, 100'000}, 4'333), true, -2, shift, period));
		const PatchReport added = mesh.applyPatch(first);
		EXPECT_EQ(added.refusedRings, 0);

		PatchEdits second;
		second.removes.push_back(added.added[8]);
		RingMove move;
		move.ring = added.added[6];
		move.outline = placed(diamond({116'500, 61'250}, 7'000), shift, period);
		second.moves.push_back(move);
		second.adds.push_back(ring(diamond({150'000, 60'000}, 3'000), true, -2, shift, period));
		mesh.applyPatch(second);
		mesh.refreshWidths();
		EXPECT_EQ(mesh.validate(), "");

		const std::vector<Mover> movers = {
			{{5'000, 5'000}, {{190'000, 130'000}}, 0},
			{{5'000, 70'000}, {{110'000, 40'000}, {180'000, 50'000}}, 250},
			{{30'000, 20'000}, {{55'000, 55'000}}, 400},
			{{100'000, 35'000}, {{20'000, 75'000}}, 300},
			{{195'000, 35'000}, {{2'000, 2'000}, {160'000, 130'000}}, 250},
		};
		std::vector<Route> routes;
		for (const Mover& mover : movers) {
			SearchArgs args;
			args.start = geometry::reduce(mover.start + shift, period);
			for (const Vec2i64& goal : mover.goals) {
				args.goals.push_back(geometry::reduce(goal + shift, period));
			}
			args.agentRadiusMm = mover.radiusMm;
			SearchState search(std::move(args));
			Route		route;
			route.progress			= search.step(mesh.view(), kRunToEnd);
			const PathResult result = search.result();
			route.stop				= result.stop;
			route.goal				= search.goalIndex();
			route.cost				= result.cost;
			route.expansions		= search.expansions();
			for (const Vec2i64& p : result.points) {
				route.points.push_back(geometry::reduce(p - at, kPeriodMm));
			}
			routes.push_back(std::move(route));
		}
		// One search from every mover's start to all their goals: each goal's walk, with the start
		// it is from as `goal`.
		SearchArgs all{.agentRadiusMm = 250, .seeds = std::vector<SearchStart>{}, .everyGoal = true};
		for (const Mover& mover : movers) {
			all.seeds->push_back({geometry::reduce(mover.start + shift, period), 1.0e9 + 10'000.0 * static_cast<double>(all.seeds->size())});
			for (const Vec2i64& goal : mover.goals) {
				all.goals.push_back(geometry::reduce(goal + shift, period));
			}
		}
		SearchState search(std::move(all));
		search.step(mesh.view(), kRunToEnd);
		for (std::size_t g = 0; g < search.goalCosts().size(); ++g) {
			const GoalCost& found = search.goalCosts()[g];
			Route			route{search.progress(), found.stop, found.start, {}, found.cost, search.expansions()};
			for (const Vec2i64& p : search.walkTo(static_cast<std::int32_t>(g))) {
				route.points.push_back(geometry::reduce(p - at, kPeriodMm));
			}
			routes.push_back(std::move(route));
		}
		return routes;
	}

} // namespace

TEST(NavTranslation, RoutesAreTheSameUnderWholeChunkShifts) {
	const std::vector<Route> home = runScenario({0, 0}, 0);
	for (const Route& route : home) {
		ASSERT_EQ(route.progress, SearchProgress::Found) << describe(route);
	}
	const std::vector<Vec2i64> shifts = {
		{kChunkMm, kChunkMm},
		{-3 * kChunkMm, 2 * kChunkMm},
		{-kChunkMm, -5 * kChunkMm},
		{10'000 * kChunkMm, -4'000 * kChunkMm},	 // 5,120 km east, 2,048 km south
		{-20'000 * kChunkMm, 9'000 * kChunkMm}, // 10,240 km west
	};
	for (const Vec2i64& shift : shifts) {
		const std::vector<Route> moved = runScenario(shift, 0);
		ASSERT_EQ(moved.size(), home.size());
		for (std::size_t i = 0; i < home.size(); ++i) {
			EXPECT_EQ(moved[i], home[i]) << "shift (" << shift.x << ", " << shift.y << ") mover " << i << "\nhome:  " << describe(home[i])
										 << "\nmoved: " << describe(moved[i]);
		}
	}
}

// On the wrapping sheet the scene gives the plane's routes wherever it lies: astride the wrap
// at shifts of whole periods, and anywhere else round the sheet.
TEST(NavTranslation, RoutesAreTheSameAcrossTheWrap) {
	const std::vector<Route>   plane = runScenario({0, 0}, 0);
	const std::vector<Vec2i64> shifts = {
		{0, 0},
		{kPeriodMm, 0},
		{-2 * kPeriodMm, 3 * kChunkMm},
		{kChunkMm, 0},
		{-kChunkMm, kChunkMm},
		{128 * kChunkMm, -2 * kChunkMm},
		{255 * kChunkMm, 0},
	};
	for (const Vec2i64& shift : shifts) {
		const std::vector<Route> moved = runScenario(shift, kPeriodMm);
		ASSERT_EQ(moved.size(), plane.size());
		for (std::size_t i = 0; i < plane.size(); ++i) {
			EXPECT_EQ(moved[i], plane[i]) << "shift (" << shift.x << ", " << shift.y << ") mover " << i << "\nplane: " << describe(plane[i])
										  << "\nmoved: " << describe(moved[i]);
		}
	}
}

// A band of ground closed round the wrapping sheet, laid in overlapping pieces each in its own
// patch, with obstacles astride the wrap: the mesh holds, a walk crosses the wrap the short
// way, and a goal past a quarter of the period is beyond the search's reach. The pieces are as
// tall as they are wide and their edges don't line up, so each patch stays near its piece (a
// straight band's cocircular corners make every merge re-make the whole band).
TEST(NavTranslation, GroundClosedRoundTheSheet) {
	PatchableMesh		   mesh({.periodMm = kPeriodMm});
	constexpr std::int64_t kPieces = 64;
	constexpr std::int64_t kPiece = kPeriodMm / kPieces;
	for (std::int64_t k = 0; k < kPieces; ++k) {
		PatchEdits edits;
		edits.adds.push_back(ring(
			{{k * kPiece - 1'000, -kPiece / 2 - (k % 3) * 37'000},
			 {(k + 1) * kPiece + 1'000, -kPiece / 2 + (k % 2) * 51'000},
			 {(k + 1) * kPiece + 3'000, kPiece / 2 + (k % 4) * 29'000},
			 {k * kPiece - 2'000, kPiece / 2 - (k % 3) * 43'000}},
			false,
			-100,
			{0, 0},
			kPeriodMm
		));
		const PatchReport report = mesh.applyPatch(edits);
		ASSERT_EQ(report.refusedRings, 0);
		ASSERT_LT(report.hi.x - report.lo.x, 4 * kPiece) << "piece " << k;
		ASSERT_EQ(mesh.validate(), "") << "piece " << k;
	}
	PatchEdits obstacles;
	obstacles.adds.push_back(ring(diamond({0, 10'000}, 3'000), true, -2, {0, 0}, kPeriodMm));
	obstacles.adds.push_back(ring(box({-6'000, 2'000}, {-5'000, 18'000}), true, -2, {0, 0}, kPeriodMm));
	obstacles.adds.push_back(ring(box({4'000, 0}, {5'000, 15'000}), true, -1, {0, 0}, kPeriodMm));
	mesh.applyPatch(obstacles);
	mesh.refreshWidths();
	ASSERT_EQ(mesh.validate(), "");

	auto route = [&](Vec2i64 start, Vec2i64 goal) {
		SearchArgs args;
		args.start = geometry::reduce(start, kPeriodMm);
		args.goals.push_back(geometry::reduce(goal, kPeriodMm));
		args.agentRadiusMm = 250;
		SearchState search(std::move(args));
		search.step(mesh.view(), kRunToEnd);
		return search.result();
	};
	const PathResult across = route({-20'000, 10'000}, {20'000, 10'000});
	EXPECT_EQ(across.stop, PathStop::Found);
	EXPECT_GT(across.cost, 40'000.0);
	EXPECT_LT(across.cost, 60'000.0);
	const PathResult far = route({-10'000'000, 10'000}, {10'000'000, 10'000});
	EXPECT_EQ(far.stop, PathStop::Found);
	EXPECT_LT(far.cost, 20'100'000.0);
	const PathResult beyond = route({1'000, 10'000}, {kPeriodMm / 2, 10'000});
	EXPECT_EQ(beyond.stop, PathStop::LimitReached);

	const auto fromSeveral = [&](std::vector<SearchStart> starts, const std::vector<Vec2i64>& goals) {
		SearchArgs args{.goals = goals, .agentRadiusMm = 250, .everyGoal = true};
		args.seeds = std::move(starts);
		SearchState search(std::move(args));
		search.step(mesh.view(), kRunToEnd);
		return search;
	};
	const SearchState wrapped = fromSeveral({{{kPeriodMm - 20'000, 10'000}, 1.0e12}, {{kPeriodMm - 30'000, 10'000}, 1.0e12}}, {{20'000, 10'000}, {kPeriodMm / 2, 10'000}});
	EXPECT_EQ(wrapped.goalCosts()[0].start, 0);
	EXPECT_NEAR(wrapped.goalCosts()[0].cost, 1.0e12 + across.cost, 1.0);
	EXPECT_EQ(wrapped.goalCosts()[1].stop, PathStop::LimitReached);

	// The start behind has the cheapest way to both goals and runs out of reach before the farther
	// one. The others get there, for more than it would cost from behind: no answer.
	const SearchState cut =
		fromSeveral({{{10'000'000, 10'000}, 1.0e7}, {{5'000'000, 10'000}, 0.0}, {{35'000'000, 10'000}, 5.0e7}}, {{30'000'000, 10'000}, {40'000'000, 10'000}});
	EXPECT_EQ(cut.goalCosts()[0].start, 1);
	EXPECT_NEAR(cut.goalCosts()[0].cost, 2.5e7, 1.0);
	EXPECT_EQ(cut.goalCosts()[1], GoalCost{PathStop::LimitReached});

	// A start that can't be used has no say in the reach, listed first or not.
	constexpr double		   kNever = std::numeric_limits<double>::infinity();
	const Vec2i64			   ahead{kPeriodMm * 3 / 10, 10'000};
	const std::vector<Vec2i64> between{{kPeriodMm / 5, 10'000}};
	for (const SearchStart& unusable : {SearchStart{{20'000, 10'000}, kNever}, SearchStart{{0, 10'000}, 0.0}, SearchStart{{0, kPeriodMm / 4}, 0.0}}) {
		const SearchState past = fromSeveral({unusable, {ahead, 0.0}}, between);
		EXPECT_EQ(past.goalCosts()[0].start, 1);
		EXPECT_NEAR(past.goalCosts()[0].cost, static_cast<double>(kPeriodMm / 10), 1.0);
		const SearchState none = fromSeveral({unusable, {ahead, kNever}}, {between[0], {kPeriodMm / 2, 10'000}});
		EXPECT_EQ(none.result().stop, PathStop::NoPath);
		EXPECT_EQ(none.goalCosts()[0], GoalCost{PathStop::NoPath});
		EXPECT_EQ(none.goalCosts()[1], GoalCost{PathStop::NoPath});
	}
}

// Starts farther apart than one search reaches are a caller's mistake: it asserts, and without
// asserts answers nothing rather than a walk that might not be the cheapest. Two that nothing joins
// each answer their own side, whatever they cost.
TEST(NavTranslation, StartsPastOneSearchsReach) {
	PatchableMesh mesh({.periodMm = kPeriodMm});
	for (const std::int64_t x : {std::int64_t{0}, std::int64_t{40'000}, kPeriodMm / 2}) {
		PatchEdits edits;
		edits.adds.push_back(ring(box({x + 1'000, 0}, {x + 21'000, 20'000}), false, -100, {0, 0}, kPeriodMm));
		mesh.applyPatch(edits);
	}
	mesh.refreshWidths();
	const auto search = [&](std::vector<SearchStart> starts, std::vector<Vec2i64> goals) {
		SearchArgs args{.goals = std::move(goals), .agentRadiusMm = 250, .everyGoal = true};
		args.seeds = std::move(starts);
		return SearchState(std::move(args));
	};
	SearchState apart = search({{{5'000, 5'000}, 0.0}, {{45'000, 5'000}, 1.0e12}}, {{50'000, 5'000}});
	apart.step(mesh.view(), kRunToEnd);
	EXPECT_EQ(apart.goalCosts()[0], (GoalCost{PathStop::Found, 1.0e12 + 5'000.0, 1}));

	SearchState tooFar = search({{{5'000, 5'000}, 1.0e9}, {{kPeriodMm / 2 + 5'000, 5'000}, 0.0}}, {{10'000, 5'000}});
	EXPECT_DEBUG_DEATH(tooFar.step(mesh.view(), kRunToEnd), "farther apart");
#ifdef NDEBUG
	EXPECT_EQ(tooFar.result().stop, PathStop::LimitReached);
	EXPECT_EQ(tooFar.goalCosts()[0], GoalCost{PathStop::LimitReached});
#endif
}

namespace {

	// A sheet 1,049 m round, the smallest a mesh takes and small enough that walls, sealed pockets, starts, and goals land on both
	// sides of the quarter a search reaches, and the same ground on a plane as three copies side by
	// side, where a walk either way round is a walk to another copy.
	struct RoundLayout {
		static constexpr std::int64_t kRound   = std::int64_t{1} << 20;
		static constexpr std::int64_t kQuarter = kRound / 4;

		PatchableMesh			 sheet{{.periodMm = kRound}};
		PatchableMesh			 plane;
		std::vector<SearchStart> starts;
		std::vector<Vec2i64>	 goals;
		std::int64_t			 radiusMm = 0;
	};

	double apartRound(const Vec2i64& a, const Vec2i64& b) {
		const Vec2i64 d = geometry::relative(a, b, RoundLayout::kRound);
		return std::hypot(static_cast<double>(d.x), static_cast<double>(d.y));
	}

	// Laid out in units of 16 mm, and scaled as it's laid.
	void layOut(std::uint32_t seed, RoundLayout& out) {
		constexpr std::int64_t kUnit   = 16;
		constexpr std::int64_t kAround = RoundLayout::kRound / kUnit;
		constexpr std::int64_t kReach  = kAround / 4;
		std::mt19937 rng(seed);
		const auto	 between = [&](std::int64_t lo, std::int64_t hi) { return lo + static_cast<std::int64_t>(rng() % static_cast<std::uint32_t>(hi - lo + 1)); };
		const auto	 lay	 = [&](std::vector<Vec2i64> outline, bool blocked, std::int64_t provenance) {
			  for (Vec2i64& p : outline) {
				  p = {p.x * kUnit, p.y * kUnit};
			  }
			  PatchEdits round;
			  round.adds.push_back(ring(outline, blocked, provenance, {0, 0}, RoundLayout::kRound));
			  out.sheet.applyPatch(round);
			  PatchEdits flat;
			  // Of an obstacle two more: it can be laid a turn on from the ground it stands on.
			  for (std::int64_t copy = blocked ? -2 : -1; copy <= (blocked ? 2 : 1); ++copy) {
				  flat.adds.push_back(ring(outline, blocked, provenance, {copy * RoundLayout::kRound, 0}, 0));
			  }
			  out.plane.applyPatch(flat);
		};
		constexpr std::int64_t kPiece = kAround / 16;
		const std::int64_t	   gap	  = between(0, 3) == 0 ? between(0, 15) : -1; // the band left open there
		for (std::int64_t k = 0; k < 16; ++k) {
			if (k != gap) {
				lay(box({k * kPiece - 50, -2'000 - 100 * (k % 3)}, {(k + 1) * kPiece + 50, 2'000 + 100 * (k % 4)}), false, -100);
			}
		}
		for (std::int64_t k = between(4, 14); k > 0; --k) {
			const Vec2i64	   at{between(0, kAround - 1), between(-2'100, 1'900)};
			const std::int64_t length = between(200, 3'500);
			const bool		   along  = rng() % 3 == 0;
			lay(along ? box(at, {at.x + length, at.y + 200}) : box({at.x, std::max<std::int64_t>(at.y - length, -2'600)}, {at.x + 200, at.y}), true, -2);
		}
		const std::int64_t	 middle = between(0, kAround - 1);
		std::vector<Vec2i64> pockets;
		const auto			 pocket = [&](const Vec2i64& at, std::int64_t halfWidth) {
			lay(box({at.x - halfWidth - 200, at.y - 1'000}, {at.x - halfWidth, at.y + 1'000}), true, -2);
			lay(box({at.x + halfWidth, at.y - 1'000}, {at.x + halfWidth + 200, at.y + 1'000}), true, -2);
			lay(box({at.x - halfWidth - 200, at.y - 1'000}, {at.x + halfWidth + 200, at.y - 800}), true, -2);
			lay(box({at.x - halfWidth - 200, at.y + 800}, {at.x + halfWidth + 200, at.y + 1'000}), true, -2);
		};
		for (std::int64_t k = between(0, 3); k > 0; --k) {
			// Half of them across the edge of the reach.
			const std::int64_t edge = middle + (rng() % 2 == 0 ? 1 : -1) * kReach;
			const std::int64_t x	= rng() % 2 == 0 ? between(0, kAround - 1) : edge + between(-900, 900);
			const Vec2i64	   at{x, between(-600, 600)};
			pocket(at, between(700, 1'800));
			pockets.push_back(at);
		}
		// A pocket across the edge of the reach on one side, for a start short of the edge and a goal
		// past it, with another goal just outside.
		const bool		   split = rng() % 3 == 0;
		const std::int64_t side	 = rng() % 2 == 0 ? 1 : -1;
		const std::int64_t half		= between(900, 1'800);
		const std::int64_t nearWall = kReach - between(half / 2, half * 3 / 2);
		const auto		   beyond = [&](std::int64_t off, std::int64_t across) { return Vec2i64{middle + side * off, between(-across, across)}; };
		if (split) {
			pocket({middle + side * (nearWall + half), 0}, half);
		}
		out.sheet.refreshWidths();
		out.plane.refreshWidths();

		// Places about one spot, out to `reach`, some at its very edge and some in a pocket.
		const auto		   place  = [&](std::int64_t reach, std::uint32_t atEdge) {
			if (!pockets.empty() && rng() % 3 == 0) {
				const Vec2i64& at = pockets[rng() % pockets.size()];
				return geometry::reduce({at.x + between(-600, 600), at.y + between(-600, 600)}, kAround);
			}
			const bool		   edge = rng() % atEdge == 0;
			const std::int64_t way	= rng() % 2 == 0 ? 1 : -1;
			const std::int64_t off	= edge ? kReach + between(-1'500, 1'500) : between(0, reach);
			return geometry::reduce({middle + way * off, between(-1'900, 1'900)}, kAround);
		};
		const double base = rng() % 4 == 0 ? 1.0e10 : 0.0;
		const std::int64_t spread = std::array<std::int64_t, 4>{0, 3'000, 12'000, 80'000}[rng() % 4];
		for (std::int64_t k = between(1, 5); k > 0; --k) {
			out.starts.push_back({out.starts.empty() ? Vec2i64{middle, between(-1'900, 1'900)} : place(kReach * 3 / 4, 12), base + static_cast<double>(between(0, spread))});
		}
		for (std::int64_t k = between(1, 5); k > 0; --k) {
			out.goals.push_back(place(rng() % 2 == 0 ? kReach : kAround / 2, 3));
		}
		if (split) {
			const std::int64_t farWall = nearWall + 2 * half;
			out.starts.resize(1 + rng() % out.starts.size());
			out.starts.push_back({geometry::reduce(beyond(nearWall + between(50, half / 2), 700), kAround), base + static_cast<double>(between(0, spread))});
			out.goals = {geometry::reduce(beyond(farWall - between(50, half / 2), 700), kAround),
						 geometry::reduce(beyond(nearWall - between(250, 1'500), 1'000), kAround)};
		}
		for (SearchStart& start : out.starts) {
			start = {{start.at.x * kUnit, start.at.y * kUnit}, start.cost * static_cast<double>(kUnit)};
		}
		for (Vec2i64& goal : out.goals) {
			goal = {goal.x * kUnit, goal.y * kUnit};
		}
		out.radiusMm = 250 * kUnit * static_cast<std::int64_t>(rng() % 2);
	}

} // namespace

// Searches from several starts on a small sheet, against one on the plane from each start alone to
// each copy of each goal. A cost given is never more than the least, and nothing a walk reaches is
// called NoPath; what lies within every start's reach is found. The searches from each start alone
// share the gates, the funnel, and the string-pull with the one tested, so this checks which
// corridor and start it chooses and what it refuses, not those.
TEST(NavTranslation, SeveralStartsAgainstBruteForceRoundASmallSheet) {
	constexpr double kNone		= std::numeric_limits<double>::infinity();
	constexpr double kRounding	= 1e-3;
	int				 found		= 0;
	int				 refused	= 0;
	int				 unreached	= 0;
	int				 tooFar		= 0;
	std::vector<std::uint32_t> seeds(60);
	std::iota(seeds.begin(), seeds.end(), 0U);
	// Where a goal past the reach was the nearest: 241, 260, and 305 give the other one if it's
	// forgotten, and 251 and 267, from one start, no path.
	seeds.insert(seeds.end(), {241, 251, 260, 267, 305});
	for (const std::uint32_t seed : seeds) {
		RoundLayout layout;
		layOut(seed, layout);
		const NavView plane	 = layout.plane.view();
		const auto	  usable = [&](const SearchStart& start) { return standingTriangle(plane, start.at, {}) >= 0; };
		const auto	  first	 = std::find_if(layout.starts.begin(), layout.starts.end(), usable);
		double		  known	 = kNone; // the least any start's walks come to where they leave the reach
		bool		  apart	 = false;
		std::vector<double> reached; // each goal's distance from the first start
		if (first != layout.starts.end()) {
			const Vec2i64 from = first->at;
			for (const Vec2i64& goal : layout.goals) {
				reached.push_back(apartRound(goal, from));
			}
			const auto	  left = [&](const SearchStart& start) { return static_cast<double>(RoundLayout::kQuarter - 1) - apartRound(start.at, from); };
#ifndef NDEBUG
			// These assert.
			std::erase_if(layout.starts, [&](const SearchStart& start) { return left(start) < 0.0; });
#endif
			for (const SearchStart& start : layout.starts) {
				if (usable(start)) {
					apart = apart || left(start) < 0.0;
					known = std::min(known, start.cost + left(start));
				}
			}
			if (apart) {
				known = -kNone;
			}
		}
		tooFar += apart ? 1 : 0;
		const bool within = std::all_of(reached.begin(), reached.end(), [](double off) { return off < static_cast<double>(RoundLayout::kQuarter - 1); });

		std::vector<double> least(layout.goals.size(), kNone);
		for (const SearchStart& start : layout.starts) {
			for (std::size_t g = 0; g < least.size(); ++g) {
				for (const std::int64_t copy : {-1, 0, 1}) {
					const PathResult alone = pathThrough(plane, start.at, layout.goals[g] + Vec2i64{copy * RoundLayout::kRound, 0}, layout.radiusMm);
					if (alone.reachable) {
						least[g] = std::min(least[g], start.cost + alone.cost);
					}
				}
			}
		}
		const auto check = [&](PathStop stop, double cost, double best, bool inReach, const std::string& what) {
			const std::string where = "seed " + std::to_string(seed) + " " + what + " least " + std::to_string(best) + " known to " + std::to_string(known);
			if (stop == PathStop::Found) {
				EXPECT_TRUE(std::isfinite(best)) << where;
				EXPECT_LE(cost, best + kRounding) << where;
				++found;
			} else if (std::isfinite(best)) {
				EXPECT_EQ(stop, PathStop::LimitReached) << where;
				EXPECT_FALSE(inReach && best + kRounding < known) << where;
				++refused;
			} else {
				++unreached;
			}
		};
		for (const bool everyGoal : {false, true}) {
			SearchArgs args{.goals = layout.goals, .agentRadiusMm = layout.radiusMm, .everyGoal = everyGoal};
			args.seeds = layout.starts;
			SearchState search(std::move(args));
			search.step(layout.sheet.view(), kRunToEnd);
			if (everyGoal) {
				for (std::size_t g = 0; g < least.size(); ++g) {
					check(search.goalCosts()[g].stop, search.goalCosts()[g].cost, least[g], true, "goal " + std::to_string(g));
				}
			} else {
				const double best = *std::min_element(least.begin(), least.end());
				check(search.result().stop, search.result().cost, best, within, "nearest");
			}
		}
	}
	EXPECT_GT(found, 50);
	EXPECT_GT(refused, 50);
	EXPECT_GT(unreached, 5);
#ifdef NDEBUG
	EXPECT_GT(tooFar, 5);
#endif
}
