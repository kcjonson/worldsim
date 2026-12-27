#include "KindRoutes.h"

#include <algorithm>
#include <cassert>
#include <iterator>
#include <utility>

namespace prototype {

	using geometry::globe::KindView;
	using geometry::globe::KindMesh;
	using geometry::globe::PatchReport;
	using geometry::globe::Place;
	using geometry::globe::SearchArgs;
	using geometry::globe::KindSearch;
	using geometry::globe::SpaceBox;
	using geometry::globe::standingTriangle;
	using geometry::nav::ChangedTriangle;
	using geometry::nav::SearchProgress;

	nav::RouteTicket KindRoutes::request(const KindMesh& mesh, const RouteAsk& ask, const IsComing& isComing) {
		const nav::RouteTicket id = nextTicket++;
		Ticket&			   ticket = tickets[id];
		SearchArgs		   search{.start = ask.start, .goals = {}, .agentRadiusMm = ask.radiusMillimeters};
		if (ask.isHopeless) {
			search.goalSidePhase = 0;
		}
		const KindView	   view = mesh.view();
		const bool		   isTruth = ask.belief.knownSegments == nullptr;
		const auto&		   labels = isTruth ? mesh.detailedComponents() : mesh.components();
		const auto		   isOff = [&](const Place& place) { return (isTruth ? mesh.locateDetailed(place) : mesh.locate(place)) < 0; };
		const std::int32_t start = standingTriangle(view, ask.start, ask.belief);
		for (std::size_t at = 0; at < ask.goals.size() && start >= 0; ++at) {
			const Place&	   place = ask.goals[at];
			const std::int32_t goal = standingTriangle(view, place, ask.belief);
			if (goal >= 0 && labels.sameComponent(start, goal)) {
				search.goals.push_back(place);
				ticket.goalIndices.push_back(static_cast<std::int32_t>(at));
			} else if (goal < 0 && !ticket.goalComing) {
				ticket.goalComing = isOff(place) && isComing(place);
			}
		}
		if (search.goals.empty()) {
			const bool waits = ticket.goalComing || (start < 0 && isOff(ask.start) && isComing(ask.start));
			ticket.answer = RouteAnswer{
				.outcome = waits ? nav::RouteOutcome::AwaitingMesh : nav::RouteOutcome::NoKnownWay,
				.epochs = {.labels = labels.epoch(), .patches = mesh.epoch()},
				.begunOn = mesh.epoch(),
			};
			ticket.answeredAt = tick;
		} else {
			search.belief = geometry::nav::copyBelief(ask.belief);
			inbox.push_back({.ticket = id, .search = KindSearch(std::move(search))});
		}
		return id;
	}

	std::optional<RouteAnswer> KindRoutes::take(nav::RouteTicket ticket) {
		const auto found = tickets.find(ticket);
		if (found == tickets.end() || !found->second.answer) {
			return std::nullopt;
		}
		std::optional<RouteAnswer> answer = std::move(found->second.answer);
		tickets.erase(found);
		return answer;
	}

	void KindRoutes::restart(Route&& route) {
		route.search.restart();
		++route.restarts;
		route.readIn.reset();
		route.boxed = 0;
		route.begunOn = 0;
		running.insert(running.begin() + static_cast<std::ptrdiff_t>(firstFrom(route.ticket)), std::move(route));
	}

	bool KindRoutes::hasRead(const Route& route, const PatchReport& report) {
		// A changed triangle has two corners at least in the report's boxes, and all of them in the route's if it was read.
		const bool isNear = route.readIn && std::ranges::any_of(report.changedGround, [&route](const SpaceBox& changed) {
								return changed.meets(*route.readIn);
							});
		return isNear &&
			   std::ranges::any_of(report.changes, [&route](const ChangedTriangle& change) { return route.search.touches(change.id); });
	}

	void KindRoutes::growBox(Route& route, const KindMesh& mesh) {
		const std::span<const std::int32_t> read = route.search.touchedTriangles();
		for (; route.boxed < read.size(); ++route.boxed) {
			const SpaceBox& box = mesh.boxOf(read[route.boxed]);
			route.readIn = route.readIn ? route.readIn->with(box) : box;
		}
	}

	void KindRoutes::note(const PatchReport& report) {
		std::vector<Route> read;
		for (std::vector<Route>* routes : {&running, &ended}) {
			const auto stale = std::ranges::stable_partition(*routes, [&](const Route& route) { return !hasRead(route, report); });
			std::ranges::move(stale, std::back_inserter(read));
			routes->erase(stale.begin(), stale.end());
		}
		for (Route& route : read) {
			restart(std::move(route));
		}
	}

	bool KindRoutes::admit(std::uint32_t step) {
		tick = step + 1; // 0 stands for never in holdFrom
		for (const Route& route : ended) {
			if (const auto asked = tickets.find(route.ticket); asked != tickets.end()) {
				asked->second.answer = answerOf(route, asked->second);
				asked->second.answeredAt = tick;
			}
		}
		ended.clear();
		std::erase_if(running, [this](const Route& route) { return !isLive(route.ticket); });
		dropUntaken();
		if (std::exchange(hasRun, false)) {
			noteSlice();
		}
		running.insert(running.end(), std::move_iterator(inbox.begin()), std::move_iterator(inbox.end()));
		inbox.clear();
		countHeld();
		// Here and not as a turn begins, or whoever asks before the worker gets to it is told of the turn before.
		work.store(0, std::memory_order_release);
		return !running.empty();
	}

	RouteAnswer KindRoutes::answerOf(const Route& route, const Ticket& ticket) const {
		const geometry::globe::PathResult& path = route.search.result();
		RouteAnswer						   answer{
								   .outcome = ticket.goalComing ? nav::RouteOutcome::AwaitingMesh : nav::RouteOutcome::NoKnownWay,
								   .epochs = route.epochs,
								   .begunOn = route.begunOn,
								   .restarts = route.restarts,
								   .expansions = path.nodesExpanded,
		   };
		if (route.search.progress() == SearchProgress::Found) {
			answer.outcome = nav::RouteOutcome::Routed;
			answer.goalIndex = ticket.goalIndices[static_cast<std::size_t>(route.search.goalIndex())];
			answer.waypoints = path.points;
			answer.lengthMeters = path.cost / static_cast<double>(geometry::kMillimetersPerMeter);
		}
		return answer;
	}

	// A search that is still waiting after its turn runs over ticks, and holds ground back from now on. Starting again
	// gives it no longer.
	void KindRoutes::noteSlice() {
		for (const nav::RouteTurn& turn : turns) {
			if (const auto asked = tickets.find(turn.ticket);
				asked != tickets.end() && !asked->second.answer && asked->second.holdFrom == 0) {
				asked->second.holdFrom = tick;
			}
		}
	}

	void KindRoutes::countHeld() {
		const bool holds = std::ranges::any_of(running, [this](const Route& route) {
			const std::uint64_t from = tickets.at(route.ticket).holdFrom;
			return from != 0 && tick - from < mostHeldSteps;
		});
		heldInARow = holds ? heldInARow + 1 : 0;
	}

	void KindRoutes::dropUntaken() {
		std::erase_if(tickets, [this](const auto& each) {
			return each.second.answer && tick - each.second.answeredAt >= kUntakenTicks;
		});
	}

	std::size_t KindRoutes::firstFrom(nav::RouteTicket ticket) const {
		return static_cast<std::size_t>(std::ranges::lower_bound(running, ticket, {}, &Route::ticket) - running.begin());
	}

	// Whether that ended it, and took it from the running.
	bool KindRoutes::takeTurn(std::size_t at, std::int64_t& left, const KindView& mesh) {
		Route& route = running[at];
		// It may go one over, for the goal that ends it.
		const std::uint32_t	 granted = static_cast<std::uint32_t>(std::min<std::int64_t>(nav::kRouteQuantum, left)) - 1;
		route.begunOn = route.begunOn == 0 ? mesh.epoch() : route.begunOn;
		const std::int64_t	 before = route.search.work();
		const SearchProgress progress = route.search.step(mesh, granted);
		const auto			 spent = static_cast<std::uint32_t>(route.search.work() - before);
		const bool			 isEnded = progress != SearchProgress::Running;
		assert(spent <= granted + 1 && (spent > 0 || isEnded));
		left -= spent;
		work.fetch_add(spent, std::memory_order_release);
		route.hadTurn = true;
		growBox(route, *mesh.mesh);
		turns.push_back({.ticket = route.ticket, .granted = granted, .spent = spent, .ended = isEnded});
		if (isEnded) {
			route.epochs = {.labels = mesh.components()->epoch(), .patches = mesh.epoch()};
			ended.push_back(std::move(route));
			running.erase(running.begin() + static_cast<std::ptrdiff_t>(at));
		}
		return isEnded;
	}

	std::int64_t KindRoutes::runSlice(const KindView& mesh, std::int64_t most) {
		assert(mesh.widthsCurrent());
		hasRun = true;
		turns.clear();
		const KindView view = mesh.resolved();
		std::int64_t   left = most;
		for (std::size_t at = 0; at < running.size() && left >= 2;) {
			if (running[at].hadTurn || !takeTurn(at, left, view)) {
				++at;
			}
		}
		std::size_t at = firstFrom(nextTurn);
		while (left >= 2 && !running.empty()) {
			at = at < running.size() ? at : 0;
			if (!takeTurn(at, left, view)) {
				++at;
			}
			nextTurn = at < running.size() ? running[at].ticket : nav::kNoRouteTicket;
		}
		return most - left;
	}

} // namespace prototype
