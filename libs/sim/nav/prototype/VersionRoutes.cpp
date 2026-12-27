#include "VersionRoutes.h"

#include <globe/SpaceGrid.h>

#include <glm/geometric.hpp>
#include <glm/vec3.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <iterator>
#include <thread>
#include <utility>

namespace prototype {

	using geometry::globe::KindMesh;
	using geometry::globe::KindSearch;
	using geometry::globe::KindView;
	using geometry::globe::Place;
	using geometry::globe::SearchArgs;
	using geometry::globe::SpaceBox;
	using geometry::nav::SearchProgress;

	namespace {

		bool isSameThere(std::int32_t triangle, const KindMesh& one, const KindMesh& other) {
			const auto at = static_cast<std::size_t>(triangle);
			if (at >= other.triangles().size() || !other.triangleLive(triangle) || one.isDetailed(triangle) != other.isDetailed(triangle)) {
				return false;
			}
			const geometry::nav::NavTriangle& here = one.triangles()[at];
			const geometry::nav::NavTriangle& there = other.triangles()[at];
			if (here.faceBlocker != there.faceBlocker || here.faceOpening != there.faceOpening || here.edgeOpening != there.edgeOpening ||
				here.edgeClearWidthMm != there.edgeClearWidthMm) {
				return false;
			}
			for (std::size_t corner = 0; corner < 3; ++corner) {
				if (one.vertices()[here.v[corner]] != other.vertices()[there.v[corner]]) {
					return false;
				}
			}
			return true;
		}

		// Whether every triangle a mover comes over or beside on its way is the same in both.
		bool isWaySame(const std::vector<Place>& waypoints, const KindMesh& began, const KindMesh& newest) {
			constexpr double kPieceMillimeters = 4000.0;
			for (std::size_t leg = 0; leg + 1 < waypoints.size(); ++leg) {
				const glm::dvec3 from(directionOf(waypoints[leg]));
				const glm::dvec3 along = glm::dvec3(directionOf(waypoints[leg + 1])) - from;
				const auto		 pieces = static_cast<int>(std::ceil(glm::length(along) / kPieceMillimeters));
				Place			 start = waypoints[leg];
				for (int piece = 1; piece <= pieces; ++piece) {
					const Place end = piece == pieces
										  ? waypoints[leg + 1]
										  : placeToward(began.globe(), from + along * (static_cast<double>(piece) / pieces));
					const SpaceBox box = boxRound(began.globe(), std::array{start, end}).grown(kMoverRadiusMillimeters + 1);
					for (const std::int32_t triangle : began.trianglesNear(box)) {
						if (began.triangleLive(triangle) && !isSameThere(triangle, began, newest)) {
							return false;
						}
					}
					start = end;
				}
			}
			return true;
		}

	} // namespace

	VersionRoutes::VersionRoutes(Args args)
		: args(std::move(args)) {}

	VersionRoutes::~VersionRoutes() {
		for (Searcher& searcher : searchers) {
			searcher.worker.wait();
		}
	}

	// KindRoutes::request.
	void VersionRoutes::ask(const RouteRequest& route, const MeshVersion& newest, std::uint32_t restarts) {
		const KindMesh&					 mesh = *newest;
		const geometry::nav::BeliefFilter belief = args.beliefOf(route.who);
		const bool						 isTruth = belief.knownSegments == nullptr;
		const auto&						 labels = isTruth ? mesh.detailedComponents() : mesh.components();
		const KindView					 view = mesh.view();
		const auto						 isOff = [&](const Place& place) {
			  return (isTruth ? mesh.locateDetailed(place) : mesh.locate(place)) < 0;
		};
		SearchArgs search{.start = route.start, .goals = {}, .agentRadiusMm = kMoverRadiusMillimeters};
		if (route.isHopeless) {
			search.goalSidePhase = 0;
		}
		std::vector<std::int32_t> goalIndices;
		bool					  isGoalComing = false;
		const std::int32_t		  start = standingTriangle(view, route.start, belief);
		for (std::size_t at = 0; at < route.goals.size() && start >= 0; ++at) {
			const Place&	   place = route.goals[at];
			const std::int32_t goal = standingTriangle(view, place, belief);
			if (goal >= 0 && labels.sameComponent(start, goal)) {
				search.goals.push_back(place);
				goalIndices.push_back(static_cast<std::int32_t>(at));
			} else if (goal < 0 && !isGoalComing) {
				isGoalComing = isOff(place) && args.isComing(route, place);
			}
		}
		if (search.goals.empty()) {
			const bool waits = isGoalComing || (start < 0 && isOff(route.start) && args.isComing(route, route.start));
			ready.push_back(
				{.id = route.id,
				 .outcome = waits ? nav::RouteOutcome::AwaitingMesh : nav::RouteOutcome::NoKnownWay,
				 .version = mesh.epoch(),
				 .begunOn = mesh.epoch(),
				 .restarts = restarts,
				 .waypoints = {}}
			);
			return;
		}
		search.belief = geometry::nav::copyBelief(belief);
		waiting.push_back(
			{.route = route,
			 .search = KindSearch(std::move(search)),
			 .goalIndices = std::move(goalIndices),
			 .isGoalComing = isGoalComing,
			 .restarts = restarts,
			 .on = nullptr}
		);
	}

	void VersionRoutes::serve(std::deque<Search>& queue, std::int64_t& left, Searcher& searcher) const {
		while (left >= 2 && !queue.empty()) {
			Search search = std::move(queue.front());
			queue.pop_front();
			// It may go one over, for the goal that ends it.
			const auto			 most = static_cast<std::uint32_t>(std::min<std::int64_t>(nav::kRouteQuantum, left)) - 1;
			const std::int64_t	 before = search.search.work();
			const SearchProgress progress = search.search.step(search.on->view(), most);
			const std::int64_t	 spent = search.search.work() - before;
			left -= spent;
			searcher.work.fetch_add(spent, std::memory_order_release);
			search.hadTurn = true;
			if (progress == SearchProgress::Running) {
				queue.push_back(std::move(search));
			} else {
				searcher.ended.push_back(std::move(search));
			}
		}
	}

	void VersionRoutes::run(Searcher& searcher) const {
		std::int64_t left = searcher.granted;
		if (!args.isColonistsFirst) {
			serve(searcher.searches, left, searcher);
			return;
		}
		std::deque<Search> animals;
		std::deque<Search> colonists;
		for (Search& search : searcher.searches) {
			(search.route.who == Traveller::Colonist ? colonists : animals).push_back(std::move(search));
		}
		serve(colonists, left, searcher);
		serve(animals, left, searcher);
		std::ranges::move(animals, std::back_inserter(colonists));
		searcher.searches = std::move(colonists);
	}

	// InPlaceMesh::isSearchDue, for one thread.
	bool VersionRoutes::isDue(Searcher& searcher, Step step) {
		const auto stepsIn = static_cast<std::int64_t>(step - searcher.turn->startedAt);
		const auto isLater = [&] {
			return static_cast<std::int64_t>(args.budgets.stepsForSearch(searcher.work.load(std::memory_order_acquire))) > stepsIn;
		};
		if (!searcher.worker.isBusy()) {
			return !isLater();
		}
		if (isLater()) {
			return false;
		}
		{
			const Waiting waits(args.waits, WaitFor::Due);
			while (searcher.worker.isBusy() && !isLater()) {
				std::this_thread::yield();
			}
		}
		searcher.turn->isLate = !isLater();
		return searcher.turn->isLate;
	}

	void VersionRoutes::land(Step step, const MeshVersion& newest) {
		for (std::size_t at = 0; at < searchers.size(); ++at) {
			Searcher& searcher = searchers[at];
			if (!searcher.turn || !isDue(searcher, step)) {
				continue;
			}
			SliceRecord turn = *std::exchange(searcher.turn, std::nullopt);
			turn.dueAt = step;
			turn.work = searcher.work.load(std::memory_order_acquire);
			slices.push_back(turn);
			const auto charge = std::ranges::find_if(charges, [at](const Charge& each) { return !each.hasLanded && each.searcher == at; });
			charge->work = turn.work;
			charge->hasLanded = true;
			collect(searcher, newest);
		}
	}

	void VersionRoutes::collect(Searcher& searcher, const MeshVersion& newest) {
		std::ranges::move(searcher.searches, std::back_inserter(waiting));
		searcher.searches.clear();
		for (Search& search : std::exchange(searcher.ended, {})) {
			answer(search, newest);
			leftBehind.push_back(std::move(search.on));
		}
	}

	void VersionRoutes::answer(Search& search, const MeshVersion& newest) {
		const geometry::globe::PathResult& path = search.search.result();
		const bool						   isFound = search.search.progress() == SearchProgress::Found;
		if (isFound && search.on != newest && !isWaySame(path.points, *search.on, *newest)) {
			ask(search.route, newest, search.restarts + 1);
			return;
		}
		RouteReply reply{
			.id = search.route.id,
			.outcome = search.isGoalComing ? nav::RouteOutcome::AwaitingMesh : nav::RouteOutcome::NoKnownWay,
			.version = search.on->epoch(),
			.begunOn = search.on->epoch(),
			.restarts = search.restarts,
			.expansions = path.nodesExpanded,
			.waypoints = {}
		};
		if (isFound) {
			reply.outcome = nav::RouteOutcome::Routed;
			reply.goal = search.goalIndices[static_cast<std::size_t>(search.search.goalIndex())];
			reply.lengthMeters = path.cost / static_cast<double>(geometry::kMillimetersPerMeter);
			reply.waypoints = path.points;
		}
		ready.push_back(std::move(reply));
	}

	VersionRoutes::Load VersionRoutes::with(const Load& load, const Charge& charge) const {
		const std::int64_t passed = args.budgets.search * static_cast<std::int64_t>(charge.step - load.step);
		return {.step = charge.step, .work = std::max<std::int64_t>(0, load.work - passed) + charge.work};
	}

	std::int64_t VersionRoutes::underWay(Step step) {
		while (!charges.empty() && charges.front().hasLanded) {
			before = with(before, charges.front());
			charges.pop_front();
		}
		Load load = before;
		for (const Charge& charge : charges) {
			load = with(load, charge);
		}
		return with(load, {.step = step}).work;
	}

	void VersionRoutes::begin(Step step, const MeshVersion& newest) {
		std::vector<std::size_t> free;
		for (std::size_t at = 0; at < searchers.size(); ++at) {
			if (!searchers[at].turn) {
				free.push_back(at);
			}
		}
		const std::int64_t left = args.budgets.search * args.budgets.searchTurn - underWay(step);
		const auto		   turns = std::min(
			{static_cast<std::int64_t>(free.size()), static_cast<std::int64_t>(waiting.size()), left / std::int64_t{nav::kRouteQuantum}}
		);
		if (turns <= 0) {
			return;
		}
		// Whoever has had no turn yet first, as in KindRoutes, and then whoever waits longest for another.
		std::ranges::stable_partition(waiting, [](const Search& search) { return !search.hadTurn; });
		if (args.isColonistsFirst) {
			std::ranges::stable_partition(waiting, [](const Search& search) { return search.route.who == Traveller::Colonist; });
		}
		const std::int64_t granted = left / turns;
		// No more than each can give a quantum to: the rest may find another thread free sooner.
		const auto dealt = std::min(static_cast<std::int64_t>(waiting.size()), turns * (granted / std::int64_t{nav::kRouteQuantum}));
		for (std::int64_t each = 0; each < dealt; ++each) {
			Search search = std::move(waiting.front());
			waiting.pop_front();
			if (search.on == nullptr) {
				search.on = newest;
			}
			searchers[free[static_cast<std::size_t>(each % turns)]].searches.push_back(std::move(search));
		}
		for (std::size_t each = 0; each < static_cast<std::size_t>(turns); ++each) {
			Searcher& searcher = searchers[free[each]];
			searcher.granted = granted;
			searcher.work.store(0, std::memory_order_release);
			searcher.turn = SliceRecord{.startedAt = step};
			charges.push_back({.step = step, .work = granted, .searcher = free[each]});
			searcher.worker.start([this, &searcher] {
				const WorkTimer timer(searcher.turn->time);
				run(searcher);
			});
		}
	}

	void VersionRoutes::settle(const MeshVersion& newest) {
		for (Searcher& searcher : searchers) {
			searcher.worker.wait();
			searcher.turn.reset();
			collect(searcher, newest);
		}
		charges.clear();
		before = {};
		constexpr std::int64_t kEnough = 1'000'000'000;
		Searcher&			   searcher = searchers.front();
		while (!waiting.empty()) {
			for (Search& search : waiting) {
				search.on = search.on == nullptr ? newest : std::move(search.on);
			}
			searcher.searches = std::exchange(waiting, {});
			searcher.granted = kEnough;
			run(searcher);
			collect(searcher, newest);
		}
	}

	bool VersionRoutes::isIdle() const {
		return std::ranges::none_of(searchers, [](const Searcher& searcher) { return searcher.worker.isBusy(); });
	}

} // namespace prototype
