// The translation gate for the nav mesh (world-coordinates.md section 10,
// nav-mesh-variable-resolution.md 4.13): one scenario of ground, obstacles, patches and
// routes, built again shifted by whole chunks, gives the same routes to the bit once the
// shift is taken back off.

#include "nav/PatchableMesh.h"
#include "nav/PathQuery.h"

#include <gtest/gtest.h>

#include <cstdint>
#include <string>
#include <vector>

using geometry::Vec2i64;
using namespace geometry::nav;

namespace {

	constexpr std::int64_t kChunkMm = 512'000;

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

	NavInputPolygon ring(std::vector<Vec2i64> outline, bool blocked, std::int64_t provenance, Vec2i64 shift) {
		NavInputPolygon polygon;
		for (Vec2i64& p : outline) {
			p = p + shift;
		}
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
	std::vector<Route> runScenario(Vec2i64 shift) {
		PatchableMesh mesh;
		PatchEdits	  first;
		first.adds.push_back(ring(box({0, 0}, {120'000, 80'000}), false, -100, shift));
		first.adds.push_back(ring(box({90'000, 30'000}, {200'000, 140'000}), false, -100, shift));
		first.adds.push_back(ring(diamond({40'000, 40'000}, 9'000), true, -2, shift));
		first.adds.push_back(ring(diamond({47'000, 47'001}, 6'000), true, -2, shift));
		first.adds.push_back(ring(box({60'001, 10'000}, {61'000, 70'000}), true, -2, shift));
		first.adds.push_back(ring({{60'000, 20'000}, {62'001, 20'001}, {62'000, 21'000}}, true, -2, shift));
		first.adds.push_back(ring(diamond({118'000, 60'000}, 7'000), true, -2, shift));
		first.adds.push_back(ring(box({140'000, 90'000}, {170'000, 120'000}), true, -1, shift));
		first.adds.push_back(ring(diamond({100'000, 100'000}, 4'333), true, -2, shift));
		const PatchReport added = mesh.applyPatch(first);
		EXPECT_EQ(added.refusedRings, 0);

		PatchEdits second;
		second.removes.push_back(added.added[8]);
		RingMove move;
		move.ring = added.added[6];
		for (const Vec2i64& p : diamond({116'500, 61'250}, 7'000)) {
			move.outline.push_back(p + shift);
		}
		second.moves.push_back(move);
		second.adds.push_back(ring(diamond({150'000, 60'000}, 3'000), true, -2, shift));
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
			args.start = mover.start + shift;
			for (const Vec2i64& goal : mover.goals) {
				args.goals.push_back(goal + shift);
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
				route.points.push_back(p - shift);
			}
			routes.push_back(std::move(route));
		}
		return routes;
	}

} // namespace

TEST(NavTranslation, RoutesAreTheSameUnderWholeChunkShifts) {
	const std::vector<Route> home = runScenario({0, 0});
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
		const std::vector<Route> moved = runScenario(shift);
		ASSERT_EQ(moved.size(), home.size());
		for (std::size_t i = 0; i < home.size(); ++i) {
			EXPECT_EQ(moved[i], home[i]) << "shift (" << shift.x << ", " << shift.y << ") mover " << i << "\nhome:  " << describe(home[i])
										 << "\nmoved: " << describe(moved[i]);
		}
	}
}
