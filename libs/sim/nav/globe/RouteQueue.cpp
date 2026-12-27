#include "RouteQueue.h"

#include <algorithm>
#include <cassert>
#include <iterator>
#include <utility>

namespace nav::globe {

	using geometry::globe::NavView;
	using geometry::globe::PatchableMesh;
	using geometry::globe::PatchReport;
	using geometry::globe::Place;
	using geometry::globe::SearchArgs;
	using geometry::globe::SearchState;
	using geometry::globe::SpaceBox;
	using geometry::globe::standingTriangle;
	using geometry::nav::ChangedTriangle;
	using geometry::nav::SearchProgress;

	RouteTicket RouteQueue::request(const PatchableMesh& mesh, const RouteAsk& ask, const IsComing& isComing) {
		const RouteTicket id = nextTicket++;
		++counts.requests;
		Ticket&			   ticket = tickets[id];
		ticket.mover = ask.mover;
		ticket.askedBy = ask.askedBy;
		SearchArgs		   search{.start = ask.start, .goals = {}, .agentRadiusMm = ask.radiusMillimeters};
		const NavView	   view = mesh.view();
		const std::int32_t start = standingTriangle(view, ask.start, ask.belief);
		for (std::size_t at = 0; at < ask.goals.size() && start >= 0; ++at) {
			const Place&	   place = ask.goals[at];
			const std::int32_t goal = standingTriangle(view, place, ask.belief);
			if (goal >= 0 && mesh.components().sameComponent(start, goal)) {
				search.goals.push_back(place);
				ticket.goalIndices.push_back(static_cast<std::int32_t>(at));
			} else if (goal < 0 && !ticket.goalComing) {
				ticket.goalComing = mesh.locate(place) < 0 && isComing(place);
			}
		}
		if (search.goals.empty()) {
			const bool waits = ticket.goalComing || (start < 0 && mesh.locate(ask.start) < 0 && isComing(ask.start));
			ticket.answer = RouteAnswer{
				.outcome = waits ? RouteOutcome::AwaitingMesh : RouteOutcome::NoKnownWay,
				.epochs = {.labels = mesh.components().epoch(), .patches = mesh.epoch()},
			};
			ticket.answeredAt = tick;
			++counts.answeredAtOnce;
		} else {
			search.belief = geometry::nav::copyBelief(ask.belief);
			inbox.push_back({.ticket = id, .search = SearchState(std::move(search))});
		}
		counts.outstanding = tickets.size();
		return id;
	}

	RouteTicket RouteQueue::refuse() {
		const RouteTicket id = nextTicket++;
		tickets[id] = {.answer = RouteAnswer{}, .answeredAt = tick};
		++counts.requests;
		++counts.answeredAtOnce;
		counts.outstanding = tickets.size();
		return id;
	}

	void RouteQueue::cancel(RouteTicket ticket) {
		tickets.erase(ticket);
		std::erase_if(inbox, [ticket](const Route& route) { return route.ticket == ticket; });
		counts.outstanding = tickets.size();
	}

	void RouteQueue::dropWhere(const std::function<bool(const Ticket&)>& isDropped) {
		std::erase_if(tickets, [&isDropped](const auto& each) { return isDropped(each.second); });
		std::erase_if(inbox, [this](const Route& route) { return !isLive(route.ticket); });
		counts.outstanding = tickets.size();
	}

	void RouteQueue::dropFor(RouteMover mover) {
		dropWhere([mover](const Ticket& ticket) { return ticket.mover == mover; });
	}

	void RouteQueue::dropAskedBy(std::uint64_t asker) {
		dropWhere([asker](const Ticket& ticket) { return ticket.askedBy == asker; });
	}

	std::optional<RouteAnswer> RouteQueue::take(RouteTicket ticket) {
		const auto found = tickets.find(ticket);
		if (found == tickets.end() || !found->second.answer) {
			return std::nullopt;
		}
		std::optional<RouteAnswer> answer = std::move(found->second.answer);
		tickets.erase(found);
		++counts.answered;
		counts.restarts += answer->restarts;
		counts.outstanding = tickets.size();
		return answer;
	}

	void RouteQueue::restart(Route&& route) {
		route.search.restart();
		++route.restarts;
		route.readIn.reset();
		route.boxed = 0;
		running.insert(running.begin() + static_cast<std::ptrdiff_t>(firstFrom(route.ticket)), std::move(route));
	}

	bool RouteQueue::hasRead(const Route& route, const PatchReport& report) {
		// A changed triangle has two corners at least in the report's boxes, and all of them in the route's if it was read.
		const bool isNear = route.readIn && std::ranges::any_of(report.changedGround, [&route](const SpaceBox& changed) {
								return changed.meets(*route.readIn);
							});
		return isNear &&
			   std::ranges::any_of(report.changes, [&route](const ChangedTriangle& change) { return route.search.touches(change.id); });
	}

	void RouteQueue::growBox(Route& route, const PatchableMesh& mesh) {
		const std::span<const std::int32_t> read = route.search.touchedTriangles();
		for (; route.boxed < read.size(); ++route.boxed) {
			const SpaceBox& box = mesh.boxOf(read[route.boxed]);
			route.readIn = route.readIn ? route.readIn->with(box) : box;
		}
	}

	void RouteQueue::note(const PatchReport& report) {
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

	bool RouteQueue::admit() {
		++tick;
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
		return !running.empty();
	}

	RouteAnswer RouteQueue::answerOf(const Route& route, const Ticket& ticket) const {
		const geometry::globe::PathResult& path = route.search.result();
		RouteAnswer						   answer{
								   .outcome = ticket.goalComing ? RouteOutcome::AwaitingMesh : RouteOutcome::NoKnownWay,
								   .epochs = route.epochs,
								   .restarts = route.restarts,
								   .expansions = path.nodesExpanded,
		   };
		if (route.search.progress() == SearchProgress::Found) {
			answer.outcome = RouteOutcome::Routed;
			answer.goalIndex = ticket.goalIndices[static_cast<std::size_t>(route.search.goalIndex())];
			answer.waypoints = path.points;
			answer.lengthMeters = path.cost / static_cast<double>(geometry::kMillimetersPerMeter);
		}
		return answer;
	}

	// A search that is still waiting after its turn runs over ticks, and holds ground back from now on. Starting again
	// gives it no longer.
	void RouteQueue::noteSlice() {
		++counts.slices;
		counts.lastSliceWork = 0;
		for (const RouteTurn& turn : turns) {
			counts.lastSliceWork += turn.spent;
			if (const auto asked = tickets.find(turn.ticket);
				asked != tickets.end() && !asked->second.answer && asked->second.holdFrom == 0) {
				asked->second.holdFrom = tick;
			}
		}
		counts.sliceWork += counts.lastSliceWork;
		counts.maxSliceWork = std::max(counts.maxSliceWork, counts.lastSliceWork);
	}

	void RouteQueue::countHeld() {
		const bool holds = std::ranges::any_of(running, [this](const Route& route) {
			const std::uint64_t from = tickets.at(route.ticket).holdFrom;
			return from != 0 && tick - from < kMostHeldTicks;
		});
		heldInARow = holds ? heldInARow + 1 : 0;
		counts.ticksHeld += holds ? 1 : 0;
		counts.longestHold = std::max(counts.longestHold, heldInARow);
	}

	void RouteQueue::dropUntaken() {
		counts.dropped += std::erase_if(tickets, [this](const auto& each) {
			return each.second.answer && tick - each.second.answeredAt >= kUntakenTicks;
		});
		counts.outstanding = tickets.size();
	}

	std::size_t RouteQueue::firstFrom(RouteTicket ticket) const {
		return static_cast<std::size_t>(std::ranges::lower_bound(running, ticket, {}, &Route::ticket) - running.begin());
	}

	// Whether that ended it, and took it from the running.
	bool RouteQueue::takeTurn(std::size_t at, std::uint32_t& left, const NavView& mesh) {
		Route& route = running[at];
		// It may go one over, for the goal that ends it.
		const std::uint32_t	 granted = std::min(kRouteQuantum, left) - 1;
		const std::int64_t	 before = route.search.work();
		const SearchProgress progress = route.search.step(mesh, granted);
		const auto			 spent = static_cast<std::uint32_t>(route.search.work() - before);
		const bool			 isEnded = progress != SearchProgress::Running;
		assert(spent <= granted + 1 && (spent > 0 || isEnded));
		left -= spent;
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

	void RouteQueue::runSlice(const NavView& mesh) {
		assert(mesh.widthsCurrent());
		hasRun = true;
		turns.clear();
		const NavView view = mesh.resolved();
		std::uint32_t left = kRouteWorkPerSlice;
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
			nextTurn = at < running.size() ? running[at].ticket : kNoRouteTicket;
		}
	}

} // namespace nav::globe
