#include "AnimalWays.h"

#include <globe/PlacePredicates.h>
#include <globe/SpaceGrid.h>
#include <nav/NavMesh.h>

#include <glm/geometric.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <iterator>
#include <limits>
#include <numbers>
#include <utility>

namespace prototype {

	using geometry::globe::NavOutline;
	using geometry::globe::Place;
	using geometry::globe::Segment;

	namespace {

		// Of ways: the limits Checks.cpp has between two meshes of the same ground.
		constexpr double kSameMeters = 0.03;
		constexpr double kSameTightMeters = 0.05;
		constexpr double kSameByWallsMeters = 0.1;
		constexpr double kSameByLegsMeters = 0.2;
		constexpr double kMostExcused = 0.01;

		constexpr double kRadiusMeters = kMoverRadiusMillimeters / 1000.0;

		// The rule for gates, in Seam.cpp and here apart from each other.
		constexpr double	 kGateSpacingMeters = 4.0;
		constexpr double	 kLeastEdgeMeters = 0.3;
		constexpr double	 kInMeters = 0.05;
		constexpr std::array kTries{0.5, 0.3, 0.7, 0.1, 0.9};
		constexpr double	 kGateReachMeters = 30.0; // from where the way of one mesh crosses

		constexpr int	 kMostSplits = 3;
		constexpr double kMostNotJudged = 0.01;
		// A way that is put together goes round corners at a centimetre more than the radius, and the game's own nearer than it.
		constexpr double kSameByGatesMeters = 0.05;
		constexpr double kMostForBend = 0.04;

		double distanceTo(const glm::dvec2& from, const glm::dvec2& to, const glm::dvec2& spot) {
			const glm::dvec2 line = to - from;
			const double	 along = std::clamp(glm::dot(spot - from, line) / std::max(glm::dot(line, line), 1.0e-12), 0.0, 1.0);
			return glm::length(from + line * along - spot);
		}

		// Nothing inside a ring.
		double distanceTo(const std::vector<glm::dvec2>& ring, const glm::dvec2& spot) {
			double least = std::numeric_limits<double>::infinity();
			bool   isInside = false;
			for (std::size_t at = 0; at < ring.size(); ++at) {
				const glm::dvec2& from = ring[at];
				const glm::dvec2& to = ring[(at + 1) % ring.size()];
				least = std::min(least, distanceTo(from, to, spot));
				if ((from.y > spot.y) != (to.y > spot.y) && from.x + (to.x - from.x) * (spot.y - from.y) / (to.y - from.y) > spot.x) {
					isInside = !isInside;
				}
			}
			return isInside ? 0.0 : least;
		}

		// The part of a line inside a ring that is nowhere hollow, whichever way round it runs, as a stretch of 0 to 1.
		std::optional<std::pair<double, double>>
		stretchIn(const std::vector<glm::dvec2>& ring, const glm::dvec2& from, const glm::dvec2& to) {
			double area = 0.0;
			for (std::size_t at = 0; at < ring.size(); ++at) {
				const glm::dvec2& corner = ring[at];
				const glm::dvec2& next = ring[(at + 1) % ring.size()];
				area += corner.x * next.y - corner.y * next.x;
			}
			double low = 0.0;
			double high = 1.0;
			for (std::size_t at = 0; at < ring.size(); ++at) {
				const glm::dvec2 side = ring[(at + 1) % ring.size()] - ring[at];
				const auto		 inward = [&](const glm::dvec2& spot) {
					  const glm::dvec2 gap = spot - ring[at];
					  return (side.x * gap.y - side.y * gap.x) * (area > 0.0 ? 1.0 : -1.0);
				};
				const double first = inward(from);
				const double second = inward(to);
				if (first < 0.0 && second < 0.0) {
					return std::nullopt;
				}
				if (first < 0.0) {
					low = std::max(low, first / (first - second));
				} else if (second < 0.0) {
					high = std::min(high, first / (first - second));
				}
			}
			return low < high ? std::optional(std::pair(low, high)) : std::nullopt;
		}

		std::optional<double> metersOf(const RouteReply& answer) {
			return answer.outcome == nav::RouteOutcome::Routed ? std::optional(answer.lengthMeters) : std::nullopt;
		}
		std::string text(const std::optional<double>& meters) {
			return meters ? std::to_string(*meters) + " m" : "no way";
		}

		// The shortest that a mesh's searches find, as the game's own can miss it from one end.
		std::optional<FoundWay> bestOn(const SearchWays& mesh, const RouteRequest& route) {
			std::optional<FoundWay> there = mesh(route, SearchWay::FromStart);
			std::optional<FoundWay> back = mesh(route, SearchWay::FromGoal);
			if (back) {
				std::ranges::reverse(back->waypoints);
			}
			return there && (!back || there->lengthMeters <= back->lengthMeters) ? there : back;
		}

		RouteRequest between(const RouteRequest& route, const Place& from, const Place& to) {
			RouteRequest leg = route;
			leg.start = from;
			leg.goals = {to};
			leg.isHopeless = false;
			return leg;
		}

		// A way's length on a mesh, each leg of it searched for alone.
		std::optional<double> walkedOn(const SearchWays& mesh, const RouteRequest& route, const std::vector<Place>& way) {
			double meters = 0.0;
			for (std::size_t at = 1; at < way.size(); ++at) {
				const auto leg = mesh(between(route, way[at - 1], way[at]), SearchWay::FromStart);
				if (!leg) {
					return std::nullopt;
				}
				meters += leg->lengthMeters;
			}
			return meters;
		}

	} // namespace

	AnimalWays::AnimalWays(const CountryMap& map, const Play& play, double within)
		: map(map),
		  play(play),
		  within(within) {}

	void AnimalWays::Faults::add(const std::string& what) {
		constexpr std::size_t kListed = 6;
		if (count++ < kListed) {
			list += "; " + what;
		}
	}

	CheckResult AnimalWays::Faults::result(std::string name, const std::string& detail) const {
		return {.name = std::move(name), .isPassed = count == 0, .detail = detail + ", " + std::to_string(count) + " wrong" + list};
	}

	std::string AnimalWays::nameOf(const RouteRequest& route) const {
		const glm::dvec2 from = map.frame().toMeters(route.start);
		const glm::dvec2 to = map.frame().toMeters(route.goals.front());
		char			 out[160];
		std::snprintf(
			out,
			sizeof out,
			"route %u of tick %u from %.3f east %.3f south to %.3f %.3f, ",
			route.id,
			route.askedAt,
			from.x,
			from.y,
			to.x,
			to.y
		);
		return out;
	}

	void AnimalWays::add(
		const RouteRequest& route,
		const RouteReply&	answer,
		const RouteReply&	exact,
		const RouteReply&	merged,
		bool				isTight,
		const SearchWays&	onMerged
	) {
		++asked;
		lately.push_back(route.id);
		const auto has = metersOf(answer);
		const auto wanted = metersOf(merged);
		if (has.has_value() != wanted.has_value()) {
			missing.add(nameOf(route) + text(has) + " and on one mesh " + text(wanted));
			return;
		}
		if (!has) {
			return;
		}
		++routed;
		if (*wanted > 1.0) {
			ratios += *has / *wanted;
			mostRatio = std::max(mostRatio, *has / *wanted);
		} else {
			ratios += 1.0;
		}
		const double same = !play.crossings.empty() ? kSameByWallsMeters : (isTight ? kSameTightMeters : kSameMeters);
		if (*has < *wanted - same) {
			// Either it goes through something, or the search on one mesh missed the best way there.
			const auto best = bestOn(onMerged, route);
			const auto walked = walkedOn(onMerged, route, answer.waypoints);
			if ((best && *has >= best->lengthMeters - same) || (walked && *walked < *has + kSameByLegsMeters && *walked < *wanted)) {
				++excused;
			} else {
				shorter.add(
					nameOf(route) + text(has) + " and on one mesh " + text(wanted) + ", and the same way walked there " + text(walked)
				);
			}
		}
		if (within > 1.0) {
			const auto best = metersOf(exact);
			if (!best || *has > within * *best + 0.01) {
				longer.add(nameOf(route) + text(has) + " where the best is " + text(best));
			}
		}
	}

	// ---- The way by the check's own gates

	AnimalWays::Crossings AnimalWays::crossingsOf(const std::vector<Place>& way, const Ground& ground) const {
		constexpr double kJoined = 0.01; // discs that cover each other to within rounding are one ground
		Crossings		 found;
		bool			 isIn = false;
		for (std::size_t at = 1; at < way.size(); ++at) {
			const glm::dvec2					   from = map.frame().toMeters(way[at - 1]);
			const glm::dvec2					   to = map.frame().toMeters(way[at]);
			const double						   length = glm::length(to - from);
			std::vector<std::pair<double, double>> stretches;
			for (const std::uint32_t id : ground.grounds) {
				const GroundAsk& ask = play.grounds[id];
				if (distanceTo(from, to, map.frame().toMeters(ask.centre)) > kGroundMeters + 2.0) {
					continue;
				}
				std::vector<glm::dvec2> ring;
				for (const Place& corner : ask.outline.ring) {
					ring.push_back(map.frame().toMeters(corner));
				}
				if (const auto stretch = stretchIn(ring, from, to)) {
					stretches.push_back(*stretch);
				}
			}
			std::ranges::sort(stretches);
			const double						   joined = kJoined / std::max(length, kJoined);
			std::vector<std::pair<double, double>> inside;
			for (const auto& [low, high] : stretches) {
				if (!inside.empty() && low <= inside.back().second + joined) {
					inside.back().second = std::max(inside.back().second, high);
				} else {
					inside.emplace_back(low, high);
				}
			}
			if (at == 1) {
				isIn = !inside.empty() && inside.front().first <= joined;
				found.isInside = isIn;
			}
			const auto change = [&](double share) {
				found.spots.push_back(from + (to - from) * share);
				isIn = !isIn;
			};
			for (const auto& [low, high] : inside) {
				if (isIn && low > joined) {
					change(0.0);
				}
				if (!isIn) {
					change(low);
				}
				if (high < 1.0 - joined) {
					change(high);
				}
			}
			if (inside.empty() && isIn) {
				change(0.0);
			}
		}
		return found;
	}

	bool AnimalWays::isClear(const Place& place, const Ground& ground) const {
		const glm::dvec2 at = map.frame().toMeters(place);
		for (const NavOutline* outline : ground.solids.nearWay({place}, ground.version)) {
			std::vector<glm::dvec2> ring;
			for (const Place& corner : outline->ring) {
				ring.push_back(map.frame().toMeters(corner));
			}
			if (distanceTo(ring, at) < kRadiusMeters) {
				return false;
			}
		}
		// Water, and where active chunks end.
		constexpr int kTurns = 16;
		for (int turn = 0; turn < kTurns; ++turn) {
			const double	 angle = 2.0 * std::numbers::pi * turn / kTurns;
			const glm::dvec2 beside = at + glm::dvec2(std::cos(angle), std::sin(angle)) * kRadiusMeters;
			if (map.isWater(beside) || !ground.activeChunks.contains(map.chunkAt(map.frame().toPlace(beside)))) {
				return false;
			}
		}
		const std::int32_t triangle = ground.detailed.locate(place);
		return triangle >= 0 && geometry::nav::truthTraversable(ground.detailed.triangles()[static_cast<std::size_t>(triangle)]);
	}

	std::optional<Place> AnimalWays::gateNearest(const glm::dvec2& crossing, const Ground& ground) const {
		const std::array	 middle{map.frame().toPlace(crossing)};
		const auto			 box = boxRound(map.country().planet, middle).grown(static_cast<std::int64_t>(kGateReachMeters * 1000.0));
		std::optional<Place> nearest;
		double				 least = kGateReachMeters;
		for (const Segment& link : ground.detailed.meshEdgesNear(box)) {
			const glm::dvec2 from = map.frame().toMeters(link.start);
			const glm::dvec2 way = map.frame().toMeters(link.end) - from;
			const double	 length = glm::length(way);
			if (length < kLeastEdgeMeters || distanceTo(from, from + way, crossing) > least) {
				continue;
			}
			// Ground is on the left, and south is down.
			const glm::dvec2 inward = glm::dvec2(way.y, -way.x) * (kInMeters / length);
			const double	 count = std::ceil(length / kGateSpacingMeters);
			for (double stretch = 0.0; stretch < count; ++stretch) {
				for (const double share : kTries) {
					const glm::dvec2 spot = from + way * ((stretch + share) / count) + inward;
					const Place		 place = map.frame().toPlace(spot);
					if (!isClear(place, ground)) {
						continue;
					}
					if (glm::length(spot - crossing) < least) {
						least = glm::length(spot - crossing);
						nearest = place;
					}
					break;
				}
			}
		}
		return nearest;
	}

	bool AnimalWays::isOverInactive(const std::vector<Place>& way, const Ground& ground) const {
		constexpr double kStep = 2.0;
		for (std::size_t at = 1; at < way.size(); ++at) {
			const glm::dvec2 from = map.frame().toMeters(way[at - 1]);
			const glm::dvec2 leg = map.frame().toMeters(way[at]) - from;
			const int		 steps = std::max(1, static_cast<int>(std::ceil(glm::length(leg) / kStep)));
			for (int step = 0; step <= steps; ++step) {
				if (!ground.activeChunks.contains(map.chunkAt(map.frame().toPlace(from + leg * (static_cast<double>(step) / steps))))) {
					return true;
				}
			}
		}
		return false;
	}

	bool AnimalWays::hasTooLittleRoom(const RouteRequest& route, const std::vector<Place>& way, const Ground& ground) const {
		constexpr double kStep = 0.02;
		const glm::dvec2 start = map.frame().toMeters(route.start);
		const glm::dvec2 goal = map.frame().toMeters(route.goals.front());
		for (std::size_t at = 1; at < way.size(); ++at) {
			std::vector<std::vector<glm::dvec2>> rings;
			for (const NavOutline* outline : ground.solids.nearWay({way[at - 1], way[at]}, ground.version)) {
				std::vector<glm::dvec2>& ring = rings.emplace_back();
				for (const Place& corner : outline->ring) {
					ring.push_back(map.frame().toMeters(corner));
				}
			}
			const glm::dvec2 from = map.frame().toMeters(way[at - 1]);
			const glm::dvec2 leg = map.frame().toMeters(way[at]) - from;
			const int		 steps = std::max(1, static_cast<int>(std::ceil(glm::length(leg) / kStep)));
			for (int step = 0; step <= steps; ++step) {
				const glm::dvec2 spot = from + leg * (static_cast<double>(step) / steps);
				// However tight it is where he stands or wants to be.
				if (std::min(glm::length(spot - start), glm::length(spot - goal)) < 2.0 * kRadiusMeters) {
					continue;
				}
				const auto isTooNear = [&](const std::vector<glm::dvec2>& ring) {
					return distanceTo(ring, spot) < kRadiusMeters - kSameByGatesMeters;
				};
				if (std::ranges::any_of(rings, isTooNear) && ground.detailed.locate(map.frame().toPlace(spot)) < 0) {
					return true;
				}
			}
		}
		return false;
	}

	// The length of a way of `merged`'s with each crossing of the edge moved to the nearest gate, or nothing where that can't
	// be told.
	std::optional<double> AnimalWays::lengthByGates(
		const RouteRequest&		  route,
		const std::vector<Place>& way,
		const Meshes&			  on,
		const Ground&			  ground,
		int						  splits
	) const {
		constexpr double   kAtEnd = 1.0;
		const Crossings	   crossings = crossingsOf(way, ground);
		std::vector<Place> stops{way.front()};
		for (const glm::dvec2& crossing : crossings.spots) {
			const auto gate = gateNearest(crossing, ground);
			if (!gate) {
				return std::nullopt;
			}
			stops.push_back(*gate);
		}
		stops.push_back(way.back());
		double meters = 0.0;
		bool   isInside = crossings.isInside;
		for (std::size_t at = 1; at < stops.size(); ++at, isInside = !isInside) {
			if (stops[at - 1] == stops[at]) {
				continue;
			}
			const auto piece = bestOn(isInside ? on.detailed : on.merged, between(route, stops[at - 1], stops[at]));
			if (!piece) {
				return std::nullopt;
			}
			std::optional<double> length = piece->lengthMeters;
			if (!isInside) {
				// It begins and ends a little inside, at gates. Anywhere else it may not go over the edge but by one.
				std::vector<glm::dvec2> again = crossingsOf(piece->waypoints, ground).spots;
				std::erase_if(again, [&](const glm::dvec2& spot) {
					return glm::length(spot - map.frame().toMeters(stops[at - 1])) < kAtEnd ||
						   glm::length(spot - map.frame().toMeters(stops[at])) < kAtEnd;
				});
				if (!again.empty()) {
					length = splits < kMostSplits ? lengthByGates(route, piece->waypoints, on, ground, splits + 1) : std::nullopt;
				}
			}
			if (!length) {
				return std::nullopt;
			}
			meters += *length;
		}
		return meters;
	}

	void AnimalWays::judge(Tick tick, const Meshes& on, const Ground& ground) {
		constexpr std::size_t	kMostLately = 60;
		constexpr std::uint32_t kRimWays = 150;
		for (std::size_t at = lately.size() > kMostLately ? lately.size() - kMostLately : 0; at < lately.size(); ++at) {
			judgeOne(play.routes[lately[at]], on, ground);
		}
		lately.clear();
		for (std::uint32_t count = 0; count < kRimWays && !ground.grounds.empty(); ++count) {
			const auto share = [this] {
				return static_cast<double>(random()) * 0x1.0p-32;
			};
			const auto	 middle = map.frame().toMeters(play.grounds[ground.grounds[random() % ground.grounds.size()]].centre);
			const double angle = share() * 2.0 * std::numbers::pi;
			const double turn = 0.5 * (share() - 0.5);
			const double inside = kGroundMeters - 5.0 * share();
			const double beyond = kGroundMeters + 2.0 + 10.0 * share();
			const auto	 spot = [&](double way, double meters) {
				  return map.frame().toPlace(middle + glm::dvec2(std::cos(way), std::sin(way)) * meters);
			};
			judgeOne(
				{.id = static_cast<std::uint32_t>(play.routes.size()) + count,
				 .who = Traveller::Animal,
				 .start = spot(angle, inside),
				 .goals = {spot(angle + turn, beyond)},
				 .askedAt = tick},
				on,
				ground
			);
		}
	}

	void AnimalWays::judgeOne(const RouteRequest& route, const Meshes& on, const Ground& ground) {
		const auto wanted = bestOn(on.merged, route);
		if (!wanted) {
			return;
		}
		if (isOverInactive(wanted->waypoints, ground)) {
			++overInactive;
			return;
		}
		++judged;
		const auto most = lengthByGates(route, wanted->waypoints, on, ground, 0);
		if (!most) {
			++notJudged;
			return;
		}
		const double same = kSameByGatesMeters + kMostForBend * static_cast<double>(wanted->waypoints.size() - 1);
		const auto	 exact = bestOn(on.exact, route);
		if (exact && exact->lengthMeters > *most + same && hasTooLittleRoom(route, wanted->waypoints, ground)) {
			++notJudged;
			++tooTight;
			return;
		}
		if (exact) {
			mostOver = std::max(mostOver, exact->lengthMeters - *most);
		}
		if (!exact || exact->lengthMeters > *most + same) {
			detours.add(
				nameOf(route) + text(exact ? std::optional(exact->lengthMeters) : std::nullopt) + ", by the check's gates " + text(most) +
				", and on one mesh " + text(wanted->lengthMeters)
			);
		}
	}

	std::vector<CheckResult> AnimalWays::results() const {
		std::vector<CheckResult> all;
		const std::string		 count = std::to_string(asked) + " asked, " + std::to_string(routed) + " with a way";
		all.push_back(missing.result("animals have a way where they have one on one mesh, and none where they have none", count));

		char ratio[80];
		std::snprintf(
			ratio,
			sizeof ratio,
			", %.4f times as long on average and %.4f at the most",
			ratios / std::max(1.0, static_cast<double>(routed)),
			mostRatio
		);
		CheckResult notShorter = shorter.result("no animal's way is shorter than on one mesh", count + ratio);
		if (excused > 0) {
			const bool isTooMany = excused > std::max<std::size_t>(2, static_cast<std::size_t>(kMostExcused * static_cast<double>(routed)));
			notShorter.detail +=
				"; search bug, the one mesh has a shorter way than it gave: " + std::to_string(excused) + (isTooMany ? ", TOO MANY" : "");
			notShorter.isPassed = notShorter.isPassed && !isTooMany;
		}
		all.push_back(std::move(notShorter));

		if (within > 1.0) {
			all.push_back(
				longer.result("no animal's way is longer than it is let off with", "within " + std::to_string(within) + " of the best")
			);
		}

		CheckResult byGates = detours.result(
			"the best animals' ways are as long as one mesh's by gates the check finds",
			std::to_string(judged) + " judged, the most over its bound " + std::to_string(mostOver) + " m, " + std::to_string(notJudged) +
				" of them that couldn't be (" + std::to_string(tooTight) + " as the one mesh's way has too little room), and " +
				std::to_string(overInactive) + " more left out over chunks that aren't active"
		);
		byGates.isPassed = byGates.isPassed && judged > 0 && static_cast<double>(notJudged) <= kMostNotJudged * static_cast<double>(judged);
		all.push_back(std::move(byGates));
		return all;
	}

	CheckResult compareSolids(const std::string& when, const MeshVariant::Outlines& kept, const KnownSolids::Outlines& known) {
		const auto ringsOf = [](const std::vector<const NavOutline*>& outlines) {
			std::vector<std::vector<Place>> rings;
			for (const NavOutline* outline : outlines) {
				rings.push_back(outline->ring);
			}
			std::ranges::sort(rings);
			return rings;
		};
		const auto						has = ringsOf(kept);
		const auto						wanted = ringsOf(known);
		std::vector<std::vector<Place>> apart;
		std::ranges::set_symmetric_difference(has, wanted, std::back_inserter(apart));
		return {
			.name = when + "the solid things it keeps are those of the recorded country",
			.isPassed = apart.empty(),
			.detail =
				std::to_string(has.size()) + " and " + std::to_string(wanted.size()) + ", " + std::to_string(apart.size()) + " in one alone"
		};
	}

} // namespace prototype
