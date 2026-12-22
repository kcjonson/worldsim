#pragma once

#include "../core/Vec2i64.h"
#include "NavMesh.h"

#include <cstdint>
#include <limits>
#include <memory>
#include <optional>
#include <span>
#include <unordered_set>
#include <vector>

// Path queries over a built NavMesh: locate the triangle containing a point,
// and find a taut, radius-clamped polyline from start to goal for a disc agent.
//
// EXACT / FLOAT BOUNDARY. Topology is exact via the integer predicates:
// locateTriangle uses orientation(), and the A* corridor only follows the
// mesh's integer adjacency, so reachability (start/goal on-mesh, corridor
// connectivity) is decided entirely by exact arithmetic. The path SHAPE is not:
// A* edge costs and heuristics are doubles (they only order the search), and the
// funnel does its apex/bound math in double, then rounds each emitted corner to
// the nearest millimeter. So whether a path exists is exact; where its bends sit
// is rounded-deterministic. The float work is platform-stable (no transcendental
// functions, fixed evaluation order), and search ties and point location on a shared
// edge are settled by coordinates, never slot ids, so the same ground gives the same
// points whatever edit history built the mesh.

namespace geometry::nav {

	// How a path query ended: a path found; no path at all (off-mesh, an endpoint on
	// ground this belief cannot stand on, or every corridor tried and none reaches); or a limit reached with corridors still untried, so a path
	// may exist past the limit.
	enum class PathStop { Found, NoPath, LimitReached };

	// A search's work is counted in expansions, with what its wall gate asks charged as well,
	// in units of which an expansion is kWorkPerExpansion: a triangle's first ask (a read: a
	// belief test, the touched set and the search's memo of answers, and a few exact
	// products) kWorkPerClearanceRead, a repeat (a lookup in that memo or the memo of a
	// pair's answer) kWorkPerClearanceLookup. The ratios are an estimate of relative cost
	// from counting what each does (an expansion pulls a funnel, scores a portal, and touches
	// the open set and two hash maps for each neighbour); nothing was timed. A search with
	// several starts or SearchArgs::everyGoal also charges what it compares, pulls again, and
	// scores again, at rates PathQuery.cpp keeps.
	constexpr std::int64_t kWorkPerExpansion		= 24;
	constexpr std::int64_t kWorkPerClearanceRead	= 3;
	constexpr std::int64_t kWorkPerClearanceLookup = 1;

	// Bounds on one path query, each off by default.
	struct PathLimits {
		// Give up once no corridor still open can cost this or less. Scores are lower
		// bounds on cost, so a path costing at most this is still found, and one costing
		// more than a millimetre past it is never returned: the cap is inclusive to within
		// a millimetre, since scores bound the unrounded walk and the cost is the rounded
		// one's.
		double maxCost = std::numeric_limits<double>::infinity();
		// Give up after this much work (PathResult::work); 0 is no limit. A goal popped
		// once the work is reached is still tried, so a path accepted there is Found, with
		// one expansion over the limit.
		std::uint32_t maxWork = 0;
	};

	struct PathResult {
		bool				 reachable = false; // false => no path (off-mesh or disconnected)
		std::vector<Vec2i64> points;			// taut polyline start..goal in mm; empty when !reachable
		PathStop			 stop	   = PathStop::NoPath;
		std::uint32_t		 work	   = 0; // as PathLimits::maxWork counts it (SearchState::work)

		// Search instrumentation: how hard the search worked. nodesExpanded counts
		// labels popped and closed (each expanded once); peakOpenSet
		// is the largest the open-set ever grew. Both stay 0 on the trivial/early-out
		// paths (off-mesh, same triangle, reachability reject) that never enter the loop.
		std::int64_t nodesExpanded = 0;
		std::int64_t peakOpenSet   = 0;
		// The wall gate: width searches it ran against the belief, the triangles it asked the
		// belief about (reads, each once a search), and its repeat asks of a triangle or a pair
		// (lookups). Work is these and the expansions at their rates (kWorkPerExpansion).
		std::int64_t clearanceSearches = 0;
		std::int64_t clearanceReads	   = 0;
		std::int64_t clearanceLookups  = 0;

		// The returned walk's length, on top of what its start already cost (SearchStart::cost):
		// what PathLimits::maxCost caps.
		double cost = 0.0;
	};

	// Per-agent belief overlay on the shared truth mesh (see pathfinding-architecture
	// section 5). The mesh triangulates the whole region, wall interiors included, and
	// each triangle carries a faceBlocker/faceOpening tag; this filter decides, per
	// agent, which blocked faces that agent may cross:
	//   knownSegments == nullptr  -> TRUTH query: knows everything, reproduces v1
	//                                routing exactly (doors pass, solid walls block).
	//   knownSegments != nullptr  -> BELIEF query: a wall segment the agent has not
	//                                seen is treated as ABSENT (path goes straight
	//                                through it); a seen wall blocks unless the agent
	//                                also knows a door through it.
	// A negative faceBlocker is a common-knowledge terrain sentinel (water/placed obstacle) and
	// always blocks, filter or not. A face tagged with a blocker group (where several blockers
	// meet, NavInputPolygon::blockerGroup) is seen when any blocker in the group is, and
	// otherwise absent.
	struct BeliefFilter {
		const std::unordered_set<std::uint64_t>* knownSegments = nullptr;
		const std::unordered_set<std::uint64_t>* knownOpenings = nullptr;
	};

	// A belief as a search holds it: its own copies, so a search that runs on another
	// thread or across ticks reads nothing the mover's owner goes on changing, and keeps
	// one belief from start to finish. Same meaning as BeliefFilter.
	struct SearchBelief {
		bool					   truth = true;   // knows every wall; the lists are not read
		std::vector<std::uint64_t> knownSegments;  // ascending, each once
		std::vector<std::uint64_t> knownOpenings;  // ascending, each once
	};
	SearchBelief copyBelief(const BeliefFilter& belief);

	// The triangle a search stands an end at p on under `belief`: the located triangle, or for a p
	// on its edge or corner a neighbour holding p that the belief crosses. -1 when p is off the mesh
	// or stands on nothing the belief may cross (inside a placed obstacle, or a wall it knows).
	std::int32_t standingTriangle(const NavView& mesh, const Vec2i64& p, const BeliefFilter& belief = {});

	// Triangle containing p (CCW point-in-triangle, on-edge counts as inside);
	// -1 if p is outside every triangle. Linear scan (walking-locate is a later
	// optimization behind the same signature).
	std::int32_t locateTriangle(const NavMesh& mesh, const Vec2i64& p);

	// Expansions a single-goal search spends searching from the goal before it searches
	// from the start. A goal sealed in a pocket the belief knows runs dry within it.
	constexpr std::uint32_t kGoalSidePhase = 2000;
	// step()'s count for "until the search ends".
	constexpr std::uint32_t kRunToEnd = std::numeric_limits<std::uint32_t>::max();

	// A place a search may start from and what the walk already costs there, in mm.
	struct SearchStart {
		Vec2i64 at;
		double	cost = 0.0;
	};

	struct SearchArgs {
		Vec2i64				 start;
		std::vector<Vec2i64> goals; // the answer is the one with the shortest walk
		std::int64_t		 agentRadiusMm = 0;
		SearchBelief		 belief;
		// PathLimits::maxCost.
		double maxCost = std::numeric_limits<double>::infinity();
		// With one goal, the search runs from the goal first for up to this many
		// expansions: running dry there, or meeting the start, answers; otherwise it
		// searches from the start. 0 searches from the start only.
		std::uint32_t goalSidePhase = kGoalSidePhase;
		// When set, the search starts from any of these and `start` is not read: the answer has
		// the least of starting cost and walk together, which is the cost given and capped. A
		// cost may be larger than any walk on the mesh, up to about 1e12 mm (a million km): totals
		// are doubles, good there to a ten-thousandth of a millimetre, at 1e15 to an eighth of
		// one, and past 9e15 no longer to one. A start off the mesh, on ground the belief cannot
		// cross, or with a cost that is not finite is left out; with none left there is no path.
		// Level totals go to the start listed first, except that totals within a double's rounding
		// of each other can go either way, the same way on every machine. With more than one, as
		// with everyGoal, there is no goal-side phase, so a goal nothing reaches costs a search of
		// all the ground there is up to maxCost.
		//
		// With a period, a walk stays within a quarter of it of the first start that isn't left
		// out, and all of them have to stand that near it: with one farther off the search asserts,
		// and without asserts ends LimitReached for every goal. A start's walks end where the
		// quarter does, and once one does, nothing that costs more than it had come to is given,
		// since a cheaper way may lie past there: such a goal is LimitReached, never dearer than
		// its least. So a search near its reach may refuse a goal it could have priced; keep starts
		// and goals well within the quarter. Wanting the nearest goal only, one past the reach
		// counts too: nothing is Found that costs more than a straight line to it would.
		std::optional<std::vector<SearchStart>> seeds = std::nullopt;
		// Go on past the nearest goal until every goal has its cost or cannot be reached: one
		// search for the cost from the starts to each of many places. See goalCosts().
		bool everyGoal = false;
	};

	// One goal of a search with SearchArgs::everyGoal.
	struct GoalCost {
		// NoPath once nothing can reach it; LimitReached while the search runs, and after it
		// when the cost cap or the period stopped some corridor first, or the goal lies past
		// what the period lets a search reach.
		PathStop	 stop  = PathStop::LimitReached;
		double		 cost  = 0.0; // of the cheapest walk, as PathResult::cost; when Found
		std::int32_t start = -1;  // the index in SearchArgs::seeds that walk begins at; when Found

		bool operator==(const GoalCost&) const = default;
	};

	enum class SearchProgress { Running, Found, Exhausted };

	// A path search that runs a slice at a time: step(mesh, n) does at most n work (see
	// work()) and stops, and the next call carries on where it stopped, so a search run in
	// slices of any size expands the same labels in the same order and answers the same as
	// one run to the end. It ends Found (a goal reached) or Exhausted (no goal reachable on
	// this mesh for this disc and belief, or, when the result's stop says LimitReached,
	// none within maxCost). There is no limit on the search itself.
	//
	// Triangle A* over the dual graph, then a funnel (string-pulling) shrunk by the agent
	// radius. Expansion and the start and goal triangles are gated by the belief, and a
	// step from one triangle to the next by the corridor width there: the stored width
	// (common-knowledge obstacles), then the same width measured against what the belief
	// blocks, walls included. The start triangle's exits are not width-gated, so a walker
	// standing in a gap too narrow for him can leave the triangle he stands in; past it he
	// is held to his disc (nav-mesh-variable-resolution.md, wall gaps). Each
	// corridor is scored by a lower bound on its walk to the nearest goal (its funnel so
	// far, then the best way on through the portal it last crossed), and a goal is
	// accepted only at its exact string-pulled length, so the search returns the
	// shortest walk of the corridors it keeps (see PathQuery.cpp's label cap).
	//
	// Every step must be given the same mesh, unchanged since the search began or last
	// restarted: ids it holds name that mesh's triangles. A caller that patches the mesh
	// between steps checks the patch's triangle ids against touches() and restarts the
	// search on a hit; a search no patch touched may carry on. So a search reads nothing
	// outside its touched set: never the component labels, which describe the whole mesh
	// and could drop a goal a later patch opened.
	//
	// A search's state is its own (belief included), so any number of searches, on any
	// threads, may read one mesh at once while nothing writes it; one search is stepped by
	// one thread at a time.
	class SearchState {
	  public:
		explicit SearchState(SearchArgs args);
		SearchState(SearchState&&) noexcept;
		SearchState& operator=(SearchState&&) noexcept;
		~SearchState();

		// Reads the mesh; the corridor widths must be current (a mesh whose widths lag
		// does no work and stays Running).
		SearchProgress step(const NavView& mesh, std::uint32_t expansions);
		SearchProgress progress() const;

		// Running: stop LimitReached, nothing reachable. Counts are of all the work done.
		PathResult result() const;
		// The index in args().goals of the goal answered; -1 unless Found.
		std::int32_t goalIndex() const;
		// The index in args().seeds of the start its walk begins at, 0 with none given; -1
		// unless Found.
		std::int32_t startIndex() const;
		// With args().everyGoal, each goal's cost in the order given, empty before the first
		// step; one that is Found stays as it is. The search ends Found when it reached any goal,
		// and result(), goalIndex() and startIndex() are then those of the nearest it reached.
		std::span<const GoalCost> goalCosts() const;
		// The walk to a goal that has been reached, as PathResult::points; empty for any other.
		// Reads no mesh, and belongs to the thread that steps the search.
		std::vector<Vec2i64> walkTo(std::int32_t goal);
		// Expansions so far, the goal-side phase included.
		std::int64_t expansions() const;
		// Work charged so far, in expansions: an expansion is one, and all else that is charged
		// its share (kWorkPerExpansion). A step is charged at most its count and one expansion
		// more, the goal it accepts; what its last expansion did past that is charged to the
		// steps after it, a step that owes its whole count doing no expansion.
		std::int64_t work() const;

		// Every triangle id the search has read, in the order first read.
		std::span<const std::int32_t> touchedTriangles() const;
		bool						  touches(std::int32_t triangle) const;

		// Back to before the first step, the arguments kept.
		void			  restart();
		const SearchArgs& args() const;

	  private:
		struct Impl;
		std::unique_ptr<Impl> impl;
	};

	// Path for a disc of radius agentRadiusMm from start to goal: a SearchState from the
	// start only, run to the end (or to limits.maxWork), unless the mesh's component
	// labels put the goal in another component first (no expansions then). A default
	// (empty) BeliefFilter is a truth query that routes exactly as v1 did.
	PathResult pathThrough(const NavMesh& mesh, const Vec2i64& start, const Vec2i64& goal, std::int64_t agentRadiusMm,
						   const BeliefFilter& belief = {}, const PathLimits& limits = {});
	// Any mesh through its view (see NavView). Without component labels in the view the
	// pre-check is skipped and the A* decides alone.
	PathResult pathThrough(const NavView& mesh, const Vec2i64& start, const Vec2i64& goal, std::int64_t agentRadiusMm,
						   const BeliefFilter& belief = {}, const PathLimits& limits = {});

} // namespace geometry::nav
