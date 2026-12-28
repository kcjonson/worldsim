#pragma once


#include <cstdint>
#include <limits>
#include <memory>
#include <span>
#include <unordered_set>
#include <vector>

// Path queries over a nav mesh: a taut polyline from start to goal that keeps a disc agent
// its radius from the corners it passes. globe/PathQuery.h has them on the planet.
//
// EXACT / FLOAT BOUNDARY. Topology is exact via the integer predicates: they locate
// an end, and the A* corridor only follows the mesh's integer adjacency, so reachability (start/goal on-mesh, corridor
// connectivity) is decided entirely by exact arithmetic. The path SHAPE is not:
// A* edge costs and heuristics are doubles (they only order the search), and the
// funnel does its apex/bound math in double, then rounds each emitted corner to
// the nearest millimeter. So whether a path exists is exact; where its bends sit
// is rounded-deterministic. The float work is platform-stable (no transcendental
// functions, fixed evaluation order), and search ties and point location on a shared
// edge are settled by coordinates, never slot ids, so the same ground gives the same
// points whatever edit history built the mesh.

namespace geometry::nav {

	// A search's work is counted in expansions, with what grows apart from their number charged as
	// well, in units of which an expansion is kWorkPerExpansion. The wall gate's asks: a triangle's first ask (a read: a
	// belief test, the touched set and the search's memo of answers, and a few exact
	// products) kWorkPerClearanceRead, a repeat (a lookup in that memo or the memo of a
	// pair's answer) kWorkPerClearanceLookup. Following corridors back, which costs more the longer
	// they are: a portal a string-pull reads (its label, and two to four turns)
	// kWorkPerPortalPulled, and a pair of stretches compared (up to eight distances and leans)
	// kWorkPerStretchCompared. The ratios are an estimate of relative cost
	// from counting what each does (an expansion narrows a funnel, scores a portal, and touches
	// the open set and two hash maps for each neighbour); nothing was timed.
	constexpr std::int64_t kWorkPerExpansion		= 24;
	constexpr std::int64_t kWorkPerClearanceRead	= 3;
	constexpr std::int64_t kWorkPerClearanceLookup = 1;
	constexpr std::int64_t kWorkPerPortalPulled = 1;
	constexpr std::int64_t kWorkPerStretchCompared = 1;

	// On points of the mesh's own kind.
	template <typename Point> struct PathResultOn {
		// False: off the mesh, an end on ground this belief can't stand on, or no corridor that reaches.
		bool				 reachable = false;
		std::vector<Point>	 points;			// taut polyline start..goal in mm; empty when !reachable
		std::uint32_t		 work	   = 0; // PathSearch::work

		// Search instrumentation: how hard the search worked. nodesExpanded counts
		// labels popped and closed (each expanded once); peakOpenSet
		// is the largest the open-set ever grew. Both stay 0 on the trivial/early-out
		// paths (off-mesh, same triangle, reachability reject) that never enter the loop.
		std::int64_t nodesExpanded = 0;
		std::int64_t peakOpenSet   = 0;
		// The wall gate: width searches it ran against the belief, the triangles it asked the
		// belief about (reads, each once a search), and its repeat asks of a triangle or a pair
		// (lookups).
		std::int64_t clearanceSearches = 0;
		std::int64_t clearanceReads	   = 0;
		std::int64_t clearanceLookups  = 0;
		// Following corridors: the portals its string-pulls read, and the pairs of stretches it
		// compared. Work is these, the gate's asks, and the expansions at their rates
		// (kWorkPerExpansion).
		std::int64_t portalsPulled = 0;
		std::int64_t stretchesCompared = 0;

		// The length the search chose this walk by: its corridor's taut length, not quite that of `points`,
		// which keep further from corners.
		double cost = 0.0;
	};

	// Per-agent belief overlay on the shared truth mesh (see pathfinding-architecture
	// section 5). The mesh triangulates the whole region, wall interiors included, and
	// each triangle carries a faceBlocker/faceOpening tag; this filter decides, per
	// agent, which blocked faces that agent may cross:
	//   knownSegments == nullptr  -> TRUTH query: knows everything (doors pass, solid walls
	//                                block).
	//   knownSegments != nullptr  -> BELIEF query: a wall segment the agent has not
	//                                seen is treated as ABSENT (path goes straight
	//                                through it); a seen wall blocks unless the agent
	//                                also knows a door through it.
	// A negative faceBlocker is a common-knowledge terrain sentinel (water/placed obstacle) and
	// always blocks, filter or not. A face tagged with a blocker group (where several blockers
	// meet, NavInputPolygon::blockerGroup) is seen when any blocker in the group is, and
	// otherwise absent.
	// closedOpenings are doors closed to this mover, truth or belief: their faces block him as the
	// rest of the wall does, so one in a wall he hasn't seen is as absent as the wall. Null for none.
	struct BeliefFilter {
		const std::unordered_set<std::uint64_t>*		  knownSegments = nullptr;
		const std::unordered_set<std::uint64_t>*		  knownOpenings = nullptr;
		std::shared_ptr<const std::vector<std::uint64_t>> closedOpenings = nullptr; // ascending
	};

	// A belief as a search holds it: its own copies, so a search that runs on another
	// thread or across ticks reads nothing the mover's owner goes on changing, and keeps
	// one belief from start to finish. Same meaning as BeliefFilter. The closed openings are
	// shared: nobody changes a list once it is made.
	struct SearchBelief {
		bool											  truth = true;	  // knows every wall; the known lists are not read
		std::vector<std::uint64_t>						  knownSegments; // ascending, each once
		std::vector<std::uint64_t>						  knownOpenings; // ascending, each once
		std::shared_ptr<const std::vector<std::uint64_t>> closedOpenings = nullptr;
	};
	SearchBelief copyBelief(const BeliefFilter& belief);

	// Expansions a single-goal search spends searching from the goal before it searches
	// from the start. A goal sealed in a pocket the belief knows runs dry within it.
	constexpr std::uint32_t kGoalSidePhase = 2000;
	// step()'s count for "until the search ends".
	constexpr std::uint32_t kRunToEnd = std::numeric_limits<std::uint32_t>::max();

	template <typename Point> struct SearchArgsOn {
		Point				 start;
		std::vector<Point>	 goals; // the answer is the one with the shortest walk
		std::int64_t		 agentRadiusMm = 0;
		SearchBelief		 belief;
		// With one goal, the search runs from the goal first for up to this many
		// expansions: running dry there, or meeting the start, answers; otherwise it
		// searches from the start. 0 searches from the start only.
		std::uint32_t goalSidePhase = kGoalSidePhase;
	};

	enum class SearchProgress { Running, Found, Exhausted };

	// A path search that runs a slice at a time: step(mesh, n) does at most n work (see
	// work()) and stops, and the next call carries on where it stopped, so a search run in
	// slices of any size expands the same labels in the same order and answers the same as
	// one run to the end. It ends Found (a goal reached) or Exhausted (no goal reachable on
	// this mesh for this disc and belief). There is no limit on the search itself.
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
	// accepted only at its exact string-pulled length. A corridor is dropped only for one that
	// is no longer whatever way they go on, so the search returns the shortest walk of all.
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
	template <typename View> class PathSearch {
	  public:
		using Point	 = typename View::Point;
		using Args	 = SearchArgsOn<Point>;
		using Result = PathResultOn<Point>;

		explicit PathSearch(Args args);
		PathSearch(PathSearch&&) noexcept;
		PathSearch& operator=(PathSearch&&) noexcept;
		~PathSearch();

		// Reads the mesh; the corridor widths must be current (a mesh whose widths lag
		// does no work and stays Running).
		SearchProgress step(const View& mesh, std::uint32_t expansions);
		SearchProgress progress() const;

		// While progress() is Running it has no answer yet: nothing reachable, and the counts of the work so far.
		Result result() const;
		// The index in args().goals of the goal answered; -1 unless Found.
		std::int32_t goalIndex() const;
		// Expansions so far, the goal-side phase included.
		std::int64_t expansions() const;
		// Work charged so far, in expansions: an expansion is one, and the rest its share
		// (kWorkPerExpansion). A step is charged at most its count and one expansion more, the goal
		// it accepts. It does at most its count and what its last label takes, whose cost grows with
		// the length of its corridor and the corridors it is compared with, and to accept a goal one
		// more pull of the goal's corridor. What it did past the charge is charged to the steps after
		// it, a step that owes its whole count doing nothing; what the last step owes is never charged.
		std::int64_t work() const;

		// Every triangle id the search has read, in the order first read.
		std::span<const std::int32_t> touchedTriangles() const;
		bool						  touches(std::int32_t triangle) const;

		// Back to before the first step, the arguments kept.
		void		restart();
		const Args& args() const;

	  private:
		struct Impl;
		std::unique_ptr<Impl> impl;
	};

} // namespace geometry::nav
