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
		constexpr double kSameByLegsMeters = 0.1; // of a way walked again on one mesh, all of it: 3.3 cm is seen, over 242 m of shore
		constexpr double kMostExcused = 0.01;
		constexpr double kSameOnDetailedMeters = 0.001; // the same search over the same ground

		constexpr double kRadiusMeters = kMoverRadiusMillimeters / 1000.0;
		constexpr double kLeastClearMeters = 0.5; // as Play.cpp's kClearMeters, for each end of a way
		// How far one mesh's way goes round something solid by an end that a straight one passes: the radius, and rounding.
		constexpr double kMostRoundEndMeters = 0.35;
		constexpr double kTouchesMeters = 0.01;	  // as WalkCheck.cpp's kRoundingMeters

		// The rule for gates, in Seam.cpp and here apart from each other.
		constexpr double	 kGateSpacingMeters = 4.0;
		constexpr double	 kLeastEdgeMeters = 0.3;
		constexpr double	 kInMeters = 0.05;
		constexpr std::array kTries{0.5, 0.3, 0.7, 0.1, 0.9};
		constexpr double	 kGateReachMeters = 30.0; // from where the way of one mesh crosses

		constexpr int	 kMostSplits = 3;
		constexpr double kMostNotJudged = 0.01;
		constexpr std::size_t kMostTight = 2;		  // a case
		constexpr double	  kMostOverByTight = 1.5; // metres over the bound
		constexpr double	  kSameByApart = 0.25;	  // as a way that is put together goes by gates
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
		std::string text(const std::vector<glm::dvec2>& spots) {
			std::string all;
			for (const glm::dvec2& spot : spots) {
				char one[60];
				std::snprintf(one, sizeof one, "%s%.3f %.3f", all.empty() ? "" : ", ", spot.x, spot.y);
				all += one;
			}
			return all;
		}

		// Spots round the outward corners of a ring, so near that a way from one to the next stays `held` from it.
		void addTurns(const std::vector<glm::dvec2>& ring, double held, std::vector<glm::dvec2>& spots) {
			constexpr double kLeastTurn = 0.001;
			constexpr double kMostTurn = 0.4;
			double			 area = 0.0;
			for (std::size_t at = 0; at < ring.size(); ++at) {
				const glm::dvec2& next = ring[(at + 1) % ring.size()];
				area += ring[at].x * next.y - ring[at].y * next.x;
			}
			const double round = area > 0.0 ? 1.0 : -1.0;
			for (std::size_t at = 0; at < ring.size(); ++at) {
				const glm::dvec2 before = ring[at] - ring[(at + ring.size() - 1) % ring.size()];
				const glm::dvec2 after = ring[(at + 1) % ring.size()] - ring[at];
				const double	 turn = std::atan2(before.x * after.y - before.y * after.x, glm::dot(before, after)) * round;
				if (glm::length(before) == 0.0 || turn < kLeastTurn) {
					continue;
				}
				const double first = std::atan2(-before.x * round, before.y * round); // straight out from the edge before
				const double count = std::ceil(turn / kMostTurn);
				for (double each = 0.0; each < count; ++each) {
					const double angle = first + round * turn * (each + 0.5) / count;
					spots.push_back(ring[at] + glm::dvec2(std::cos(angle), std::sin(angle)) * (held / std::cos(turn / count / 2.0)));
				}
			}
		}

		// The shortest that a mesh's searches find, as the game's own can miss it from one end.
		std::optional<FoundWay> bestOn(const SearchWays& mesh, const RouteRequest& route) {
			std::optional<FoundWay> there = mesh(route, SearchWay::FromStart);
			std::optional<FoundWay> back = mesh(route, SearchWay::FromGoal);
			if (back) {
				std::ranges::reverse(back->waypoints);
				std::reverse(back->onSparse.begin(), back->onSparse.end());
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
		const SearchWays&	onMerged,
		const Country&		country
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
			const auto walked = walkedOn(onMerged, route, answer.waypoints, country);
			if ((best && *has >= best->lengthMeters - same) || (walked && *walked < *has + kSameByLegsMeters && *walked < *wanted)) {
				++excused;
				excusedList += "; " + nameOf(route) + text(has) + " and on one mesh " + text(wanted) + ", its best " +
							   text(best ? std::optional(best->lengthMeters) : std::nullopt) + ", and the same way walked there " + text(walked);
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

	std::string textOf(const Gap& gap, const CountryMap& map) {
		const auto spot = map.frame().toMeters(gap.spot);
		const auto one = map.frame().toMeters(gap.one);
		const auto other = map.frame().toMeters(gap.other);
		char	   out[240];
		std::snprintf(
			out, sizeof out, "%.3f m wide between %s from %.3f %.3f to %.3f %.3f, crossed at %.3f %.3f, %.3f m from an end, on leg %zu", gap.meters,
			gap.waters == 0 ? "two solids" : (gap.waters == 1 ? "a solid and water" : "water and water"), one.x, one.y, other.x, other.y, spot.x,
			spot.y, gap.metersFromEnd, gap.leg
		);
		return out;
	}

	void AnimalWays::addGaps(const RouteRequest& route, const FoundWay& way, const Walk& walk, const Walk* mergedWalk) {
		constexpr double kSamePlaceMeters = 0.6;
		const auto		 isIn = [&](const Gap& gap, const Walk& other) {
			  return std::ranges::any_of(other.gaps, [&](const Gap& each) {
				  return glm::length(map.frame().toMeters(each.spot) - map.frame().toMeters(gap.spot)) < kSamePlaceMeters;
			  });
		};
		++gapsAsked;
		for (const Gap& gap : walk.gaps) {
			const bool isOfBoth = mergedWalk != nullptr && isIn(gap, *mergedWalk);
			++gaps;
			gapsOfBoth += isOfBoth ? 1 : 0;
			gapsList += "; " + nameOf(route) + textOf(gap, map) + (way.onSparse.at(gap.leg - 1) ? ", sparse" : ", detailed") + " of " +
						std::to_string(way.onSparse.size()) + ", " + text(way.lengthMeters) +
						(isOfBoth ? ", AND ONE MESH'S GOES THERE TOO" : ", and one mesh's doesn't go there");
		}
		if (mergedWalk != nullptr) {
			gapsOfMerged += static_cast<std::size_t>(std::ranges::count_if(mergedWalk->gaps, [&](const Gap& gap) { return !isIn(gap, walk); }));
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
		for (const NavOutline* outline : ground.country.solids.nearWay({place}, ground.country.version)) {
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
			if (map.isWater(beside) || !ground.country.activeChunks.contains(map.chunkAt(map.frame().toPlace(beside)))) {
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
				if (!ground.country.activeChunks.contains(map.chunkAt(map.frame().toPlace(from + leg * (static_cast<double>(step) / steps))))) {
					return true;
				}
			}
		}
		return false;
	}

	std::optional<AnimalWays::Pinch>
	AnimalWays::pinchOn(const RouteRequest& route, const std::vector<Place>& way, const Ground& ground) const {
		constexpr double kStep = 0.02;
		const glm::dvec2 start = map.frame().toMeters(route.start);
		const glm::dvec2 goal = map.frame().toMeters(route.goals.front());
		for (std::size_t at = 1; at < way.size(); ++at) {
			const std::vector<Ring> rings = ringsNear({way[at - 1], way[at]}, ground.country);
			const glm::dvec2 from = map.frame().toMeters(way[at - 1]);
			const glm::dvec2 leg = map.frame().toMeters(way[at]) - from;
			const int		 steps = std::max(1, static_cast<int>(std::ceil(glm::length(leg) / kStep)));
			for (int step = 0; step <= steps; ++step) {
				const glm::dvec2 spot = from + leg * (static_cast<double>(step) / steps);
				// However tight it is where he stands or wants to be.
				if (std::min(glm::length(spot - start), glm::length(spot - goal)) < 2.0 * kRadiusMeters) {
					continue;
				}
				double nearest = std::numeric_limits<double>::infinity();
				for (const Ring& ring : rings) {
					nearest = std::min(nearest, distanceTo(ring, spot));
				}
				if (nearest < kRadiusMeters - kSameByGatesMeters && ground.detailed.locate(map.frame().toPlace(spot)) < 0) {
					return Pinch{.spot = spot, .meters = nearest};
				}
			}
		}
		return std::nullopt;
	}

	std::vector<AnimalWays::Ring> AnimalWays::ringsNear(const std::vector<Place>& places, const Country& country) const {
		std::vector<Ring> rings;
		for (const NavOutline* outline : country.solids.nearWay(places, country.version)) {
			Ring& ring = rings.emplace_back();
			for (const Place& corner : outline->ring) {
				ring.push_back(map.frame().toMeters(corner));
			}
		}
		return rings;
	}

	std::vector<AnimalWays::Ring> AnimalWays::ringsRound(const FoundWay& one, const FoundWay& other, const Ground& ground) const {
		constexpr double   kRound = 3.0;
		std::vector<Place> round;
		for (const FoundWay* way : {&one, &other}) {
			for (const Place& place : way->waypoints) {
				for (const glm::dvec2& off :
					 {glm::dvec2(-kRound, -kRound), glm::dvec2(kRound, -kRound), glm::dvec2(kRound, kRound), glm::dvec2(-kRound, kRound)}) {
					round.push_back(map.frame().toPlace(map.frame().toMeters(place) + off));
				}
			}
		}
		return ringsNear(round, ground.country);
	}

	std::vector<AnimalWays::Ring> AnimalWays::ringsWithin(const RouteRequest& route, double most, const Country& country) const {
		const glm::dvec2 start = map.frame().toMeters(route.start);
		const glm::dvec2 goal = map.frame().toMeters(route.goals.front());
		const double	 straight = glm::length(goal - start);
		// All such ways lie in an ellipse round the two ends, and this is half its width.
		const double	 aside = std::sqrt(std::max(0.0, most * most - straight * straight)) / 2.0 + kRadiusMeters;
		const glm::dvec2 low = glm::min(start, goal) - aside;
		const glm::dvec2 high = glm::max(start, goal) + aside;
		// All four corners: the box round two of them has its sides along the planet's axes and can leave the others out.
		std::vector<Place> corners;
		for (const glm::dvec2& corner : {low, glm::dvec2(high.x, low.y), high, glm::dvec2(low.x, high.y)}) {
			corners.push_back(map.frame().toPlace(corner));
		}
		return ringsNear(corners, country);
	}

	std::optional<double> AnimalWays::walkedOn(
		const SearchWays& mesh, const RouteRequest& route, const std::vector<Place>& way, const Country& country
	) const {
		constexpr double kStep = 0.25;
		const auto		 isWellClear = [&](const glm::dvec2& spot) {
			  constexpr int kTurns = 16;
			  for (const double off : {kLeastClearMeters / 2.0, kLeastClearMeters}) {
				  for (int turn = 0; turn < kTurns; ++turn) {
					  const double angle = 2.0 * std::numbers::pi * turn / kTurns;
					  if (map.isWater(spot + glm::dvec2(std::cos(angle), std::sin(angle)) * off)) {
						  return false;
					  }
				  }
			  }
			  return std::ranges::none_of(ringsNear({map.frame().toPlace(spot)}, country), [&](const Ring& ring) {
				  return distanceTo(ring, spot) < kLeastClearMeters;
			  });
		};
		std::vector<Place> stops{way.front()};
		for (std::size_t at = 1; at < way.size(); ++at) {
			const glm::dvec2 from = map.frame().toMeters(way[at - 1]);
			const glm::dvec2 leg = map.frame().toMeters(way[at]) - from;
			const int		 half = static_cast<int>(glm::length(leg) / 2.0 / kStep);
			for (int step = 0; step <= 2 * half; ++step) { // from the middle out, to either side in turn
				const double	 off = (step % 2 == 0 ? 0.5 : -0.5) * (step + step % 2) * kStep;
				const glm::dvec2 spot = from + leg * (0.5 + off / std::max(glm::length(leg), kStep));
				if (isWellClear(spot)) {
					stops.push_back(map.frame().toPlace(spot));
					break;
				}
			}
		}
		stops.push_back(way.back());
		double meters = 0.0;
		for (std::size_t at = 1; at < stops.size(); ++at) {
			const auto piece = mesh(between(route, stops[at - 1], stops[at]), SearchWay::FromStart);
			if (!piece) {
				return std::nullopt;
			}
			meters += piece->lengthMeters;
		}
		return meters;
	}

	double AnimalWays::metersToSolid(const Place& place, const Ground& ground) const {
		double nearest = kLeastClearMeters;
		for (const Ring& ring : ringsNear({place}, ground.country)) {
			nearest = std::min(nearest, distanceTo(ring, map.frame().toMeters(place)));
		}
		return nearest;
	}

	double AnimalWays::stepOffMeters(const Place& end, const Ground& ground) const {
		constexpr double kSlack = 0.01;
		if (ground.detailed.locate(end) >= 0) {
			return 0.0;
		}
		const glm::dvec2 at = map.frame().toMeters(end);
		double			 nearest = kRadiusMeters;
		int				 beside = 0; // that may be in the way of stepping straight off
		for (const Ring& ring : ringsNear({end}, ground.country)) {
			const double meters = distanceTo(ring, at);
			nearest = std::min(nearest, meters);
			beside += meters < 2.0 * kRadiusMeters + kSlack ? 1 : 0;
		}
		if (nearest >= kRadiusMeters) {
			return 0.0;
		}
		return 2.0 * (beside > 1 ? 2.0 * kRadiusMeters : kRadiusMeters + kSlack - nearest);
	}

	std::optional<double> AnimalWays::shortestApart(
		const RouteRequest& route, const std::vector<Ring>& rings, double most, const Country& country
	) const {
		constexpr double		kHeld = kRadiusMeters + 0.005;
		constexpr double		kRounding = 0.01;
		constexpr double		kPiece = 0.05;
		constexpr double		kStep = 0.25;
		std::vector<glm::dvec2> spots{map.frame().toMeters(route.start), map.frame().toMeters(route.goals.front())};
		const std::array		ends{spots[0], spots[1]};
		for (const Ring& ring : rings) {
			addTurns(ring, kHeld, spots);
		}
		const auto isOpenBy = [&](const Ring& ring, const glm::dvec2& from, const glm::dvec2& to) {
			if (metersBetween(from, to, ring) >= kRadiusMeters - kRounding) {
				return true;
			}
			const int pieces = std::max(1, static_cast<int>(std::ceil(glm::length(to - from) / kPiece)));
			for (int piece = 0; piece < pieces; ++piece) {
				const glm::dvec2 first = from + (to - from) * (static_cast<double>(piece) / pieces);
				const glm::dvec2 last = from + (to - from) * (static_cast<double>(piece + 1) / pieces);
				double			 allowed = kRadiusMeters;
				for (const glm::dvec2& end : ends) {
					if (glm::length((first + last) * 0.5 - end) < 2.0 * kRadiusMeters) {
						allowed = std::min(allowed, distanceTo(ring, end));
					}
				}
				const double meters = metersBetween(first, last, ring);
				if (meters == 0.0 || meters < allowed - kRounding) {
					return false;
				}
			}
			return true;
		};
		std::vector<double> reaches; // of each ring from its first corner
		for (const Ring& ring : rings) {
			double& reach = reaches.emplace_back(0.0);
			for (const glm::dvec2& corner : ring) {
				reach = std::max(reach, glm::length(corner - ring.front()));
			}
		}
		const auto isOpen = [&](const glm::dvec2& from, const glm::dvec2& to) {
			for (std::size_t at = 0; at < rings.size(); ++at) {
				if (distanceTo(from, to, rings[at].front()) < reaches[at] + kRadiusMeters && !isOpenBy(rings[at], from, to)) {
					return false;
				}
			}
			const int steps = std::max(1, static_cast<int>(std::ceil(glm::length(to - from) / kStep)));
			for (int step = 0; step <= steps; ++step) {
				const glm::dvec2 spot = from + (to - from) * (static_cast<double>(step) / steps);
				if (map.isWater(spot) || !country.activeChunks.contains(map.chunkAt(map.frame().toPlace(spot)))) {
					return false;
				}
			}
			return true;
		};
		// The nearest to the goal first, by the straight way there.
		std::vector<double> best(spots.size(), std::numeric_limits<double>::infinity());
		std::vector<bool>	isDone(spots.size(), false);
		const auto			throughTo = [&](std::size_t spot) {
			 return best[spot] + glm::length(spots[spot] - ends[1]);
		};
		best[0] = 0.0;
		while (true) {
			std::size_t next = spots.size();
			for (std::size_t spot = 0; spot < spots.size(); ++spot) {
				if (!isDone[spot] && best[spot] < std::numeric_limits<double>::infinity() &&
					(next == spots.size() || throughTo(spot) < throughTo(next))) {
					next = spot;
				}
			}
			if (next == spots.size() || throughTo(next) > most) {
				return std::nullopt;
			}
			if (next == 1) {
				return best[1];
			}
			isDone[next] = true;
			for (std::size_t to = 0; to < spots.size(); ++to) {
				const double length = best[next] + glm::length(spots[to] - spots[next]);
				if (!isDone[to] && length < best[to] && length + glm::length(spots[to] - ends[1]) <= most && isOpen(spots[next], spots[to])) {
					best[to] = length;
				}
			}
		}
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
		constexpr std::uint32_t kMostSearched = 2 * kRimWays;
		constexpr std::uint32_t kMostTried = 40 * kRimWays;
		for (std::size_t at = lately.size() > kMostLately ? lately.size() - kMostLately : 0; at < lately.size(); ++at) {
			judgeOne(play.routes[lately[at]], on, ground);
		}
		lately.clear();
		// Much of an old path is over chunks that aren't active, where there is nothing to hold a way against its bound.
		std::uint32_t held = 0;
		std::uint32_t searched = 0;
		for (std::uint32_t tried = 0; tried < kMostTried && searched < kMostSearched && held < kRimWays && !ground.grounds.empty(); ++tried) {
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
			const Place start = spot(angle, inside);
			const Place goal = spot(angle + turn, beyond);
			if (!ground.country.activeChunks.contains(map.chunkAt(start)) || !ground.country.activeChunks.contains(map.chunkAt(goal))) {
				continue;
			}
			// No way from there touches nothing, one mesh's neither.
			if (std::min(metersToSolid(start, ground), metersToSolid(goal, ground)) < kTouchesMeters) {
				continue;
			}
			++searched;
			const bool isHeld = judgeOne(
				{.id = static_cast<std::uint32_t>(play.routes.size()) + tried,
				 .who = Traveller::Animal,
				 .start = start,
				 .goals = {goal},
				 .askedAt = tick},
				on,
				ground
			);
			held += isHeld ? 1 : 0;
		}
	}

	void AnimalWays::compareOne(
		const RouteRequest&			   route,
		const std::optional<FoundWay>& exact,
		const std::optional<FoundWay>& merged,
		const Meshes&				   on,
		const Ground&				   ground
	) {
		if (!exact) {
			return;
		}
		++compared;
		const Walk				  walk = on.walk(route, *exact);
		const std::optional<Walk> mergedWalk = merged ? std::optional(on.walk(route, *merged)) : std::nullopt;
		addGaps(route, *exact, walk, mergedWalk ? &*mergedWalk : nullptr);
		if (!walk.fault.empty()) {
			wrong.add(nameOf(route) + text(exact->lengthMeters) + ", " + walk.fault);
		}
		if (!merged) {
			wrong.add(nameOf(route) + text(exact->lengthMeters) + " and on one mesh no way");
			return;
		}
		const double same = !play.crossings.empty() ? kSameByWallsMeters : (walk.isTight ? kSameTightMeters : kSameMeters);
		const double clear = std::min(metersToSolid(route.start, ground), metersToSolid(route.goals.front(), ground));
		const auto	 isShortestApart = [&] {
			  const double		most = exact->lengthMeters + same;
			  std::vector<Ring> rings = ringsWithin(route, most, ground.country);
			  if (!shortestApart(route, rings, most, ground.country)) {
				  return false;
			  }
			  Ring way;
			  for (const Place& place : exact->waypoints) {
				  way.push_back(map.frame().toMeters(place));
			  }
			  return hasRoomByWater(way, rings, [&](const glm::dvec2& spot) { return map.isWater(spot); });
		};
		const auto noteApart = [&] {
			++comparedApart;
			comparedList += "; by an end: " + nameOf(route) + text(exact->lengthMeters) + " and on one mesh " +
						 text(merged->lengthMeters) + ", an end at " + std::to_string(clear) +
						 " m from something solid";
		};
		if (exact->lengthMeters >= merged->lengthMeters - same) {
			return;
		}
		// As in `add`.
		const auto walked = walkedOn(on.merged, route, exact->waypoints, ground.country);
		if (walked && *walked < exact->lengthMeters + kSameByLegsMeters && *walked < merged->lengthMeters) {
			++comparedExcused;
			comparedList += "; search bug: " + nameOf(route) + text(exact->lengthMeters) + " and on one mesh " + text(merged->lengthMeters) +
							", the same way walked there " + text(walked);
			return;
		}
		const auto onDetailed = bestOn(on.detailed, route);
		if (onDetailed && std::abs(onDetailed->lengthMeters - exact->lengthMeters) < kSameOnDetailedMeters) {
			++comparedDetailed;
			comparedList += "; as on detailed ground alone: " + nameOf(route) + text(exact->lengthMeters) + " and on one mesh " +
							text(merged->lengthMeters) + ", on detailed ground alone " + text(onDetailed->lengthMeters);
			return;
		}
		if (clear < kLeastClearMeters && merged->lengthMeters - exact->lengthMeters <= kMostRoundEndMeters && isShortestApart()) {
			noteApart();
		} else {
			wrong.add(
				nameOf(route) + text(exact->lengthMeters) + " and on one mesh " + text(merged->lengthMeters) +
				", and the same way walked there " + text(walked)
			);
		}
	}

	void AnimalWays::judgeTight(
		const RouteRequest& route, const FoundWay& exact, const FoundWay& merged, double bound, const Pinch& pinch, const Ground& ground
	) {
		constexpr double   kBeside = 1.0;
		const auto		   spotsOf = [&](const std::vector<Place>& way) {
			Ring spots;
			for (const Place& place : way) {
				spots.push_back(map.frame().toMeters(place));
			}
			return spots;
		};
		const Ring exactSpots = spotsOf(exact.waypoints);
		const Ring mergedSpots = spotsOf(merged.waypoints);
		const std::vector<Ring> rings = ringsRound(exact, merged, ground);
		const auto				shortest = shortestApart(route, rings, exact.lengthMeters, ground.country);
		const double			over = exact.lengthMeters - bound;

		char at[120];
		std::snprintf(at, sizeof at, "; too tight at %.3f east %.3f south, %.3f m from something solid: ", pinch.spot.x, pinch.spot.y, pinch.meters);
		std::string told = at + nameOf(route) + text(exact.lengthMeters) + " by " + text(exactSpots) + ", on one mesh " +
						   text(merged.lengthMeters) + " by " + text(mergedSpots) + ", by the check's gates " + text(bound) +
						   ", and with no mesh " + (shortest ? text(shortest) : "none shorter") + ", solid beside it";
		for (const Ring& ring : rings) {
			if (distanceTo(ring, pinch.spot) < kBeside) {
				told += " (" + text(ring) + ")";
			}
		}
		if (over > kMostOverByTight || (shortest && exact.lengthMeters > *shortest + kSameByApart)) {
			detours.add(told);
		} else {
			++tooTight;
			tightList += told;
		}
	}

	bool AnimalWays::judgeOne(const RouteRequest& route, const Meshes& on, const Ground& ground) {
		const auto	 wanted = bestOn(on.merged, route);
		RouteRequest plain = route; // what a hopeless one is made to cost is nothing here
		plain.isHopeless = false;
		const auto exact = bestOn(on.exact, plain);
		compareOne(route, exact, wanted, on, ground);
		if (!wanted) {
			return false;
		}
		if (!exact) {
			detours.add(nameOf(route) + "no way, and on one mesh " + text(wanted->lengthMeters));
			return true;
		}
		if (isOverInactive(wanted->waypoints, ground)) {
			++overInactive;
			return false;
		}
		++judged;
		const auto most = lengthByGates(route, wanted->waypoints, on, ground, 0);
		if (!most) {
			++notJudged;
			return true;
		}
		const double same = kSameByGatesMeters + kMostForBend * static_cast<double>(wanted->waypoints.size() - 1) +
							stepOffMeters(route.start, ground) + stepOffMeters(route.goals.front(), ground);
		if (exact->lengthMeters > *most + same) {
			if (const auto pinch = pinchOn(route, wanted->waypoints, ground)) {
				judgeTight(route, *exact, *wanted, *most, *pinch, ground);
				return true;
			}
		}
		mostOver = std::max(mostOver, exact->lengthMeters - *most);
		if (exact->lengthMeters > *most + same) {
			detours.add(
				nameOf(route) + text(exact->lengthMeters) + ", by the check's gates " + text(most) +
				", and on one mesh " + text(wanted->lengthMeters)
			);
		}
		return true;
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
				"; search bug, the one mesh has a shorter way than it gave: " + std::to_string(excused) + (isTooMany ? ", TOO MANY" : "") + excusedList;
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
				" of them that couldn't be, " + std::to_string(tooTight) + " longer as the one mesh's way has too little room" +
				(tooTight > kMostTight ? ", TOO MANY" : "") + ", and " + std::to_string(overInactive) +
				" more left out over chunks that aren't active"
		);
		byGates.isPassed = byGates.isPassed && judged > 0 && tooTight <= kMostTight &&
						   static_cast<double>(notJudged) <= kMostNotJudged * static_cast<double>(judged);
		byGates.detail += tightList;
		all.push_back(std::move(byGates));

		const bool	isTooMany = std::max({comparedExcused, comparedDetailed, comparedApart}) >
							   std::max<std::size_t>(2, static_cast<std::size_t>(kMostExcused * static_cast<double>(compared)));
		CheckResult best = wrong.result(
			"the best ways, those over the edge of detailed ground too, touch nothing solid and are no shorter than on one mesh",
			std::to_string(compared) + " walked and compared, " + std::to_string(comparedExcused) +
				" where the one mesh has a shorter way than it gave, " + std::to_string(comparedDetailed) +
				" that a mesh of detailed ground alone gives too" + ", " + std::to_string(comparedApart) +
				" where it goes wide of something solid by an end and none is shorter by the country alone" +
				(isTooMany ? ", TOO MANY of one of these" : "")
		);
		best.detail += comparedList;
		best.isPassed = best.isPassed && compared > 0 && !isTooMany;
		all.push_back(std::move(best));

		all.push_back(
			{.name = "no animal's way goes through a gap narrower than its walker",
			 .isPassed = gaps == 0 && gapsAsked > 0,
			 .detail = std::to_string(gapsAsked) + " ways, " + std::to_string(gaps) + " gaps, " + std::to_string(gapsOfBoth) +
					   " of them where one mesh's way goes through too, and " + std::to_string(gapsOfMerged) + " that only one mesh's goes through" +
					   gapsList}
		);
		return all;
	}

	bool hasRoomByWater(
		const std::vector<glm::dvec2>& way, const std::vector<std::vector<glm::dvec2>>& rings, const std::function<bool(const glm::dvec2&)>& isWater
	) {
		constexpr double kStep = 0.05;
		constexpr double kRounding = 0.01;
		constexpr double kWidth = 2.0 * kRadiusMeters;
		constexpr int	 kTurns = 64;
		const auto		 nearestOn = [](const std::vector<glm::dvec2>& ring, const glm::dvec2& spot) {
			  glm::dvec2 nearest = ring.front();
			  for (std::size_t at = 0; at < ring.size(); ++at) {
				  const glm::dvec2 side = ring[(at + 1) % ring.size()] - ring[at];
				  const double	   along = std::clamp(glm::dot(spot - ring[at], side) / std::max(glm::dot(side, side), 1.0e-12), 0.0, 1.0);
				  if (const glm::dvec2 on = ring[at] + side * along; glm::length(on - spot) < glm::length(nearest - spot)) {
					  nearest = on;
				  }
			  }
			  return nearest;
		};
		const auto hasRoomAt = [&](const glm::dvec2& spot) {
			for (const std::vector<glm::dvec2>& ring : rings) {
				const glm::dvec2 solid = nearestOn(ring, spot);
				const glm::dvec2 to = solid - spot;
				if (glm::length(to) >= kWidth) {
					continue;
				}
				for (int turn = 0; turn < kTurns; ++turn) {
					const double	 angle = 2.0 * std::numbers::pi * turn / kTurns;
					const glm::dvec2 out(std::cos(angle), std::sin(angle));
					if (glm::dot(out, to) >= 0.0) {
						continue; // not between them
					}
					for (double off = 0.0; off < kWidth && glm::length(spot + out * off - solid) < kWidth - kRounding; off += kRounding) {
						if (isWater(spot + out * off)) {
							return false;
						}
					}
				}
			}
			return true;
		};
		for (std::size_t at = 1; at < way.size(); ++at) {
			const glm::dvec2 leg = way[at] - way[at - 1];
			const int		 steps = std::max(1, static_cast<int>(std::ceil(glm::length(leg) / kStep)));
			for (int step = 0; step <= steps; ++step) {
				const glm::dvec2 spot = way[at - 1] + leg * (static_cast<double>(step) / steps);
				if (std::min(glm::length(spot - way.front()), glm::length(spot - way.back())) >= kWidth && !hasRoomAt(spot)) {
					return false;
				}
			}
		}
		return true;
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
