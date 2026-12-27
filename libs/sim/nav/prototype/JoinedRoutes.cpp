#include "JoinedRoutes.h"

#include <algorithm>
#include <iterator>
#include <utility>

namespace prototype {

	using geometry::globe::Place;
	using geometry::globe::Planet;

	nav::RouteTicket JoinedRoutes::request(const JoinedGround& ground, const JoinedArgs& ask, const IsComing& isComing) {
		const nav::RouteTicket ticket = nextTicket++;
		bool				   canStand = true;
		bool				   isAwaited = false;
		for (const Place& place : {ask.start, ask.goal}) {
			const Footing on = footingOf(ground.meshes, place, ground.belief);
			if (on[kSparse] < 0 && on[kDetailed] < 0) {
				canStand = false;
				const bool isOff = ground.meshes.sparse.locate(place) < 0 && ground.meshes.detailed.locate(place) < 0;
				isAwaited = isAwaited || (isOff && isComing(place));
			}
		}
		if (canStand) {
			inbox.push_back({.ticket = ticket, .search = JoinedSearch(ask)});
		} else {
			answers[ticket] = {
				.answer =
					{.outcome = isAwaited ? nav::RouteOutcome::AwaitingMesh : nav::RouteOutcome::NoKnownWay,
					 .epochs = {.patches = ground.version},
					 .begunOn = ground.version},
				.at = tick
			};
		}
		return ticket;
	}

	std::optional<RouteAnswer> JoinedRoutes::take(nav::RouteTicket ticket) {
		const auto found = answers.find(ticket);
		if (found == answers.end()) {
			return std::nullopt;
		}
		std::optional<RouteAnswer> answer = std::move(found->second.answer);
		answers.erase(found);
		return answer;
	}

	void JoinedRoutes::note(const GroundChanges& changes, const Planet& planet) {
		if (changes.isEmpty()) {
			return;
		}
		for (Route& route : running) {
			// One that only pays for its work has its answer, as those that ended have.
			if (route.search.isDone() ? route.search.isCrossedBy(changes, planet) : route.search.hasRead(changes)) {
				route.search.restart();
			}
		}
		const auto stale =
			std::ranges::stable_partition(ended, [&](const Route& route) { return !route.search.isCrossedBy(changes, planet); });
		for (Route& route : stale) {
			route.search.restart();
			running.insert(running.begin() + static_cast<std::ptrdiff_t>(firstFrom(route.ticket)), std::move(route));
		}
		ended.erase(stale.begin(), stale.end());
	}

	void JoinedRoutes::noteGates(const std::vector<geometry::globe::PlainVector3>& moved) {
		if (moved.empty()) {
			return;
		}
		for (Route& route : running) {
			if (!route.search.isDone() && route.search.hasTaken(moved)) {
				route.search.restart();
			}
		}
	}

	// Hands out what the last slice found and lets in what was asked since. Whether there is anything to search for.
	bool JoinedRoutes::admit(std::uint32_t step) {
		tick = step + 1; // 0 stands for never in holdFrom
		for (const Route& route : ended) {
			answers[route.ticket] = {.answer = answerOf(route), .at = tick};
		}
		ended.clear();
		std::erase_if(answers, [this](const auto& each) { return tick - each.second.at >= KindRoutes::kUntakenTicks; });
		isHolding = false;
		for (Route& route : running) {
			if (route.hadTurn && route.holdFrom == 0) {
				route.holdFrom = tick;
			}
			isHolding = isHolding || (route.holdFrom != 0 && tick - route.holdFrom < mostHeldSteps);
		}
		running.insert(running.end(), std::move_iterator(inbox.begin()), std::move_iterator(inbox.end()));
		inbox.clear();
		work.store(0, std::memory_order_release);
		return !running.empty();
	}

	RouteAnswer JoinedRoutes::answerOf(const Route& route) {
		const bool isFound = !route.search.waypoints().empty();
		return {
			.outcome = isFound ? nav::RouteOutcome::Routed : nav::RouteOutcome::NoKnownWay,
			.goalIndex = isFound ? 0 : -1,
			.waypoints = route.search.waypoints(),
			.lengthMeters = route.search.lengthMeters(),
			.epochs = {.patches = route.search.doneOn()},
			.begunOn = route.search.begunOn(),
			.restarts = route.search.restarts(),
			.expansions = route.search.expansions(),
		};
	}

	std::size_t JoinedRoutes::firstFrom(nav::RouteTicket ticket) const {
		return static_cast<std::size_t>(std::ranges::lower_bound(running, ticket, {}, &Route::ticket) - running.begin());
	}

	// Whether that ended it, and took it from the running.
	bool JoinedRoutes::takeTurn(std::size_t at, std::int64_t& left, const JoinedGround& ground) {
		Route&			   route = running[at];
		const std::int64_t spent = route.search.step(ground, std::min<std::int64_t>(nav::kRouteQuantum, left));
		left -= spent;
		count(spent);
		tally += route.search.takeTally();
		route.hadTurn = true;
		if (!route.search.isEnded()) {
			return false;
		}
		ended.push_back(std::move(route));
		running.erase(running.begin() + static_cast<std::ptrdiff_t>(at));
		return true;
	}

	std::uint64_t JoinedRoutes::oldestNamed() const {
		std::uint64_t oldest = std::numeric_limits<std::uint64_t>::max();
		for (const std::vector<Route>* routes : {&running, &ended}) {
			for (const Route& route : *routes) {
				oldest = route.search.isDone() ? std::min(oldest, route.search.doneOn()) : oldest;
			}
		}
		for (const auto& [ticket, answered] : answers) {
			oldest = std::min(oldest, answered.answer.epochs.patches);
		}
		return oldest;
	}

	std::int64_t JoinedRoutes::runSlice(const JoinedGround& ground, std::int64_t most) {
		std::int64_t left = most;
		for (std::size_t at = 0; at < running.size() && left > 0;) {
			if (running[at].hadTurn || !takeTurn(at, left, ground)) {
				++at;
			}
		}
		std::size_t at = firstFrom(nextTurn);
		while (left > 0 && !running.empty()) {
			at = at < running.size() ? at : 0;
			if (!takeTurn(at, left, ground)) {
				++at;
			}
			nextTurn = at < running.size() ? running[at].ticket : nav::kNoRouteTicket;
		}
		return most - left;
	}

} // namespace prototype
