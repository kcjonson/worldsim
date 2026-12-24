#include "Cutting.h"

#include "PlacePredicates.h"
#include "PlaceSamples.test.h"

#include <glm/geometric.hpp>
#include <glm/vec2.hpp>
#include <glm/vec3.hpp>

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <map>
#include <numbers>
#include <random>
#include <set>
#include <span>
#include <stdexcept>
#include <utility>
#include <vector>

namespace geometry::globe {
	namespace {

		using testing::BigInteger;
		using testing::planets;
		using Numbers = std::array<std::int64_t, 3>;
		using Lines = std::vector<GroundLine>;

		constexpr std::int64_t kEarth = 6'371'000'000;

		Numbers numbersOf(const Place& place) {
			return {place.x, place.y, place.z};
		}

		std::int64_t largest(const Numbers& numbers) {
			return std::max({std::abs(numbers[0]), std::abs(numbers[1]), std::abs(numbers[2])});
		}

		glm::i64vec3 vectorOf(const Numbers& numbers) {
			return {numbers[0], numbers[1], numbers[2]};
		}

		Int128 along(const Place& a, const Place& b) {
			return Int128::product(a.x, b.x) + Int128::product(a.y, b.y) + Int128::product(a.z, b.z);
		}

		// ---- A simple exact version: every pair, unlimited whole numbers, and each face's part of a line found by clipping
		// the line to that face.

		struct Fraction {
			BigInteger top;
			BigInteger bottom = 1; // above zero

			bool operator<(const Fraction& other) const { return top * other.bottom < other.top * bottom; }
			bool operator==(const Fraction& other) const { return top * other.bottom == other.top * bottom; }
		};

		Fraction fraction(const BigInteger& top, const BigInteger& bottom) {
			return bottom.sign() < 0 ? Fraction{-top, -bottom} : Fraction{top, bottom};
		}

		// Halves up, for an answer from low to high.
		std::int64_t nearest(const Fraction& value, std::int64_t low, std::int64_t high) {
			while (low < high) {
				const std::int64_t middle = high - (high - low) / 2;
				if ((BigInteger(middle) * 2 - 1) * value.bottom <= value.top * 2) {
					low = middle;
				} else {
					high = middle - 1;
				}
			}
			return low;
		}

		// A stretch of a line, from 0 at its start to 1 at its end, with either end of it in or out.
		struct Stretch {
			Fraction low{0, 1};
			Fraction high{1, 1};
			bool	 lowOut = false;
			bool	 highOut = false;

			void startAt(const Fraction& at, bool out) {
				if (low < at || low == at) {
					lowOut = low == at ? lowOut || out : out;
					low = at;
				}
			}
			void endAt(const Fraction& at, bool out) {
				if (at < high || at == high) {
					highOut = at == high ? highOut || out : out;
					high = at;
				}
			}
			bool empty() const { return high < low || (low == high && (lowOut || highOut)); }
		};

		struct Piece {
			Numbers		 from;
			Numbers		 to;
			std::int64_t line;

			auto operator<=>(const Piece&) const = default;
		};

		struct SimpleLink {
			Place		 from;
			Place		 to;
			std::int64_t line;
			bool		 forward;

			auto operator<=>(const SimpleLink&) const = default;
		};

		std::vector<SimpleLink> simpleCut(const Planet& planet, const Lines& lines) {
			const std::int64_t				  radius = planet.radiusMillimeters();
			std::array<std::vector<Piece>, 6> pieces;
			std::set<Numbers>				  hot;
			std::set<Piece>					  seen; // a run along a cube edge is on two faces
			for (std::size_t face = 0; face < 6; ++face) {
				const std::size_t  axis = face / 2;
				const std::int64_t sign = face % 2 == 0 ? 1 : -1;
				for (const GroundLine& line : lines) {
					const Numbers from = numbersOf(line.from);
					const Numbers to = numbersOf(line.to);
					Stretch		  stretch;
					bool		  outside = false;
					for (std::size_t other = 0; other < 3; ++other) {
						for (const std::int64_t side : {-1, 1}) {
							if (other == axis) {
								continue;
							}
							const std::int64_t start = sign * from[axis] + side * from[other];
							const std::int64_t end = sign * to[axis] + side * to[other];
							if (start == end) {
								outside = outside || start < 0;
							} else if (end > start) {
								stretch.startAt({-start, end - start}, false);
							} else {
								stretch.endAt({start, start - end}, false);
							}
						}
					}
					if (outside || !(stretch.low < stretch.high)) {
						continue;
					}
					const auto spot = [&](const Fraction& at) {
						const auto number = [&](std::size_t which) {
							return at.bottom * from[which] + at.top * (BigInteger(to[which]) - from[which]);
						};
						Numbers out{};
						for (std::size_t which = 0; which < 3; ++which) {
							out[which] = nearest(fraction(number(which) * radius, number(axis) * sign), -radius, radius);
						}
						return out;
					};
					const Piece piece{spot(stretch.low), spot(stretch.high), line.line};
					if (piece.from != piece.to && seen.insert(piece).second) {
						pieces[face].push_back(piece);
						hot.insert({piece.from, piece.to});
					}
				}
			}

			for (std::size_t face = 0; face < 6; ++face) {
				const std::size_t u = (face / 2 + 1) % 3;
				const std::size_t v = (face / 2 + 2) % 3;
				for (const Piece& first : pieces[face]) {
					for (const Piece& second : pieces[face]) {
						const BigInteger runU = first.to[u] - first.from[u];
						const BigInteger runV = first.to[v] - first.from[v];
						const BigInteger otherU = second.to[u] - second.from[u];
						const BigInteger otherV = second.to[v] - second.from[v];
						const BigInteger gapU = second.from[u] - first.from[u];
						const BigInteger gapV = second.from[v] - first.from[v];
						const BigInteger whole = runU * otherV - runV * otherU;
						if (whole.sign() == 0) {
							continue;
						}
						const Fraction	 onFirst = fraction(gapU * otherV - gapV * otherU, whole);
						const Fraction	 onSecond = fraction(gapU * runV - gapV * runU, whole);
						const BigInteger zero;
						if (onFirst.top < zero || onFirst.bottom < onFirst.top || onSecond.top < zero || onSecond.bottom < onSecond.top) {
							continue;
						}
						Numbers spot = first.from;
						for (const std::size_t which : {u, v}) {
							const std::int64_t low = std::min(first.from[which], first.to[which]);
							const std::int64_t high = std::max(first.from[which], first.to[which]);
							const BigInteger   run = BigInteger(first.to[which]) - first.from[which];
							spot[which] = nearest({onFirst.bottom * first.from[which] + onFirst.top * run, onFirst.bottom}, low, high);
						}
						hot.insert(spot);
					}
				}
			}

			std::vector<SimpleLink> links;
			for (std::size_t face = 0; face < 6; ++face) {
				const std::size_t axis = face / 2;
				for (const Piece& piece : pieces[face]) {
					std::vector<std::pair<Stretch, Numbers>> chain;
					for (const Numbers& centre : hot) {
						bool	outside = centre[axis] != piece.from[axis];
						Stretch stretch;
						for (std::size_t which = 0; which < 3 && !outside; ++which) {
							const std::int64_t start = 2 * (piece.from[which] - centre[which]);
							const std::int64_t run = 2 * (piece.to[which] - piece.from[which]);
							// The part where -1 <= start + run * t < 1.
							if (run == 0) {
								outside = start < -1 || start >= 1;
							} else if (std::min(start, start + run) > 1 || std::max(start, start + run) < -1) {
								outside = true;
							} else if (run > 0) {
								stretch.startAt({-1 - start, run}, false);
								stretch.endAt({1 - start, run}, true);
							} else {
								stretch.startAt({start - 1, -run}, true);
								stretch.endAt({start + 1, -run}, false);
							}
						}
						if (!outside && !stretch.empty()) {
							chain.emplace_back(stretch, centre);
						}
					}
					std::sort(chain.begin(), chain.end(), [](const auto& left, const auto& right) {
						return left.first.low == right.first.low ? left.first.lowOut < right.first.lowOut
																 : left.first.low < right.first.low;
					});
					for (std::size_t at = 0; at + 1 < chain.size(); ++at) {
						const auto [ax, ay, az] = chain[at].second;
						const auto [bx, by, bz] = chain[at + 1].second;
						const Place start{ax, ay, az};
						const Place end{bx, by, bz};
						links.push_back({std::min(start, end), std::max(start, end), piece.line, start < end});
					}
				}
			}
			std::sort(links.begin(), links.end());
			return links;
		}

		// ---- What must hold of any answer.

		std::vector<SimpleLink> listed(const CutLines& cut) {
			std::vector<SimpleLink> links;
			for (const CutLink& link : cut.links) {
				for (const LinkSource& source : cut.sourcesOf(link)) {
					links.push_back({link.from, link.to, source.line, source.forward});
				}
			}
			return links;
		}

		// Whether the two are either side of the line, neither on it.
		bool astride(const Place& from, const Place& to, const Place& first, const Place& second) {
			const Side firstSide = sideOf(from, to, first);
			const Side secondSide = sideOf(from, to, second);
			return firstSide != Side::On && secondSide != Side::On && firstSide != secondSide;
		}

		// Links are short beside the planet or on one face, so on the same great circle "between" is a matter of boxes.
		bool insideLink(const CutLink& link, const Place& place) {
			if (place == link.from || place == link.to || sideOf(link.from, link.to, place) != Side::On) {
				return false;
			}
			const Numbers from = numbersOf(link.from);
			const Numbers to = numbersOf(link.to);
			const Numbers at = numbersOf(place);
			for (std::size_t axis = 0; axis < 3; ++axis) {
				if (at[axis] < std::min(from[axis], to[axis]) || at[axis] > std::max(from[axis], to[axis])) {
					return false;
				}
			}
			return true;
		}

		bool meetPastAnEnd(const CutLink& first, const CutLink& second) {
			const Numbers firstFrom = numbersOf(first.from);
			const Numbers firstTo = numbersOf(first.to);
			const Numbers secondFrom = numbersOf(second.from);
			const Numbers secondTo = numbersOf(second.to);
			for (std::size_t axis = 0; axis < 3; ++axis) {
				if (std::max(firstFrom[axis], firstTo[axis]) < std::min(secondFrom[axis], secondTo[axis]) ||
					std::max(secondFrom[axis], secondTo[axis]) < std::min(firstFrom[axis], firstTo[axis])) {
					return false;
				}
			}
			return insideLink(first, second.from) || insideLink(first, second.to) || insideLink(second, first.from) ||
				   insideLink(second, first.to) ||
				   (astride(first.from, first.to, second.from, second.to) && astride(second.from, second.to, first.from, first.to));
		}

		int crossingsLeft(const CutLines& cut) {
			int count = 0;
			for (std::size_t i = 0; i < cut.links.size(); ++i) {
				for (std::size_t j = 0; j < i; ++j) {
					count += meetPastAnEnd(cut.links[i], cut.links[j]) ? 1 : 0;
				}
			}
			return count;
		}

		// Every line still leaves its start, reaches its end, and leaves every other place as often as it reaches it. So
		// whatever outlines were closed still are, and every place is still in or out of them by the same count.
		bool linesUnbroken(const Lines& lines, const CutLines& cut) {
			std::map<std::pair<std::int64_t, Place>, int> flow;
			for (const GroundLine& line : lines) {
				--flow[{line.line, line.from}];
				++flow[{line.line, line.to}];
			}
			for (const SimpleLink& link : listed(cut)) {
				const int leaving = link.forward ? 1 : -1;
				flow[{link.line, link.from}] += leaving;
				flow[{link.line, link.to}] -= leaving;
			}
			return std::all_of(flow.begin(), flow.end(), [](const auto& place) { return place.second == 0; });
		}

		glm::dvec3 real(const Place& place) {
			return {static_cast<double>(place.x), static_cast<double>(place.y), static_cast<double>(place.z)};
		}

		// How far any corner of a line's chain is from the line, in millimetres.
		double worstDrift(const Lines& lines, const CutLines& cut) {
			std::map<std::int64_t, glm::dvec3> across;
			for (const GroundLine& line : lines) {
				if (line.from != line.to) {
					across[line.line] = glm::normalize(glm::cross(real(line.from), real(line.to) - real(line.from)));
				}
			}
			double worst = 0.0;
			for (const SimpleLink& link : listed(cut)) {
				worst = std::max(
					{worst,
					 std::abs(glm::dot(across.at(link.line), real(link.from))),
					 std::abs(glm::dot(across.at(link.line), real(link.to)))}
				);
			}
			return worst;
		}

		// ---- Cases made to be awkward.

		class Awkward {
		  public:
			Awkward(const Planet& planet, std::uint64_t seed)
				: planet(planet),
				  random(seed) {}

			std::int64_t whole(std::int64_t low, std::int64_t high) {
				return low + static_cast<std::int64_t>(random() % static_cast<std::uint64_t>(high - low + 1));
			}

			double between(double low, double high) {
				return low + (high - low) * (static_cast<double>(random() >> 11U) / 9007199254740992.0);
			}

			// The middle of a face, somewhere on one, on a cube edge, or a corner of the cube.
			Numbers centre() {
				const std::int64_t radius = planet.radiusMillimeters();
				const auto		   edge = [&] {
					return whole(0, 1) == 0 ? radius : -radius;
				};
				Numbers out{};
				switch (whole(0, 5)) {
					case 0:
						out = {edge(), 0, 0};
						break;
					case 1:
						out = {edge(), whole(-radius, radius), whole(-radius, radius)};
						break;
					case 2:
					case 3:
						out = {edge(), edge(), whole(-radius, radius)};
						break;
					default:
						out = {edge(), edge(), edge()};
						break;
				}
				std::rotate(out.begin(), out.begin() + whole(0, 2), out.end());
				return out;
			}

			// Often still on whatever cube edge or corner the centre is on.
			Place near(const Numbers& centre, std::int64_t reach) {
				Numbers out = centre;
				for (std::int64_t& number : out) {
					if (std::abs(number) != planet.radiusMillimeters() || whole(0, 1) == 0) {
						number += whole(-reach, reach);
					}
				}
				return largest(out) == 0 ? placeToward(planet, glm::i64vec3{1, 0, 0}) : placeToward(planet, vectorOf(out));
			}

			Lines lines() {
				const std::int64_t					 radius = planet.radiusMillimeters();
				const Numbers						 middle = centre();
				const std::int64_t					 count = whole(3, 9);
				std::vector<std::pair<Place, Place>> ends;
				const auto							 shifted = [&](std::int64_t reach, const Numbers& by, std::int64_t sign) {
					  const Numbers at = numbersOf(near(middle, reach));
					  const Numbers moved{at[0] + sign * by[0], at[1] + sign * by[1], at[2] + sign * by[2]};
					  return largest(moved) == 0 ? placeToward(planet, vectorOf(middle)) : placeToward(planet, vectorOf(moved));
				};
				const auto step = [&](std::int64_t reach) {
					const std::int64_t limit = std::min(reach, radius / 3);
					return Numbers{whole(-limit, limit), whole(-limit, limit), whole(-limit, limit)};
				};
				switch (whole(0, 5)) {
					case 0: // crowded into a few millimetres
						for (std::int64_t i = 0; i < count; ++i) {
							const std::int64_t reach = whole(1, 5);
							ends.emplace_back(near(middle, reach), near(middle, reach));
						}
						break;
					case 1: { // nearly parallel
						const Numbers by = step(20'000);
						for (std::int64_t i = 0; i < count; ++i) {
							ends.emplace_back(shifted(2, by, -1), shifted(2, by, 1));
						}
						break;
					}
					case 2: // all through one spot, so that many just touch its square
						for (std::int64_t i = 0; i < count; ++i) {
							const Numbers by = step(whole(1, 2) == 1 ? 5 : 3'000);
							ends.emplace_back(shifted(1, by, -1), shifted(1, by, 1));
						}
						break;
					case 3: // repeats, returns, and lines of no length
						for (std::int64_t i = 0; i < count; ++i) {
							const Place start = near(middle, 3);
							const Place end = near(middle, 6);
							ends.emplace_back(start, end);
							ends.emplace_back(whole(0, 1) == 0 ? std::pair(end, start) : std::pair(start, start));
						}
						break;
					case 4: // across whole faces
						for (std::int64_t i = 0; i < count; ++i) {
							const Place start = near(middle, radius);
							const Place end = near(middle, radius / 2 + 1);
							ends.emplace_back(start, end);
							ends.emplace_back(near(numbersOf(start), 1), near(numbersOf(end), 1));
						}
						break;
					default: { // a closed ring over everything
						const Place first = near(middle, 40);
						Place		last = first;
						for (std::int64_t i = 0; i < count; ++i) {
							const Place next = near(middle, whole(1, 40));
							ends.emplace_back(last, next);
							last = next;
						}
						ends.emplace_back(last, first);
						break;
					}
				}
				Lines out;
				for (const auto& [from, to] : ends) {
					if (along(from, to).sign() > 0) {
						out.push_back({from, to, static_cast<std::int64_t>(out.size())});
					}
				}
				return out;
			}

			// The links of the same lines given in another order, some of them running the other way, told as if none had been.
			std::vector<SimpleLink> cutRearranged(Lines lines) {
				for (std::size_t i = lines.size(); i > 1; --i) {
					std::swap(lines[i - 1], lines[static_cast<std::size_t>(whole(0, static_cast<std::int64_t>(i) - 1))]);
				}
				std::set<std::int64_t> turned;
				for (GroundLine& line : lines) {
					if (whole(0, 1) == 0) {
						std::swap(line.from, line.to);
						turned.insert(line.line);
					}
				}
				std::vector<SimpleLink> links = listed(cutLines(planet, lines));
				for (SimpleLink& link : links) {
					link.forward = link.forward != turned.contains(link.line);
				}
				std::sort(links.begin(), links.end());
				return links;
			}

		  private:
			Planet			planet;
			std::mt19937_64 random;
		};

		void expectRight(const Planet& planet, const Lines& lines, Awkward& awkward) {
			const CutLines				  cut = cutLines(planet, lines);
			const std::vector<SimpleLink> links = listed(cut);
			ASSERT_EQ(links, simpleCut(planet, lines));
			ASSERT_EQ(crossingsLeft(cut), 0);
			ASSERT_TRUE(linesUnbroken(lines, cut));
			ASSERT_LT(worstDrift(lines, cut), 0.5 + std::numbers::sqrt2 / 2.0 + 0.001);
			ASSERT_EQ(links, awkward.cutRearranged(lines));
		}

		// ---- Flat ground round a spot, in millimetres. Straight lines on the planet are straight in it.

		Frame groundAt(const Planet& planet, const Numbers& toward) {
			return {planet, placeToward(planet, vectorOf(toward))};
		}

		Place placeAt(const Frame& ground, const glm::dvec2& millimeters) {
			return ground.toPlace(millimeters / 1000.0);
		}

		glm::dvec2 flat(const Frame& ground, const Place& place) {
			return ground.toMeters(place) * 1000.0;
		}

		double crossOf(const glm::dvec2& a, const glm::dvec2& b) {
			return a.x * b.y - a.y * b.x;
		}

		double distance(const glm::dvec2& point, const glm::dvec2& from, const glm::dvec2& to) {
			const glm::dvec2 run = to - from;
			const double	 size = glm::dot(run, run);
			const double	 at = size > 0.0 ? std::clamp(glm::dot(point - from, run) / size, 0.0, 1.0) : 0.0;
			return glm::length(point - (from + run * at));
		}

		double distance(const glm::dvec2& a, const glm::dvec2& b, const glm::dvec2& from, const glm::dvec2& to) {
			if (crossOf(b - a, from - a) * crossOf(b - a, to - a) < 0.0 &&
				crossOf(to - from, a - from) * crossOf(to - from, b - from) < 0.0) {
				return 0.0;
			}
			return std::min({distance(a, from, to), distance(b, from, to), distance(from, a, b), distance(to, a, b)});
		}

		bool contains(const std::vector<glm::dvec2>& ring, const glm::dvec2& point) {
			bool in = false;
			for (std::size_t i = 0, last = ring.size() - 1; i < ring.size(); last = i++) {
				if ((ring[i].y > point.y) != (ring[last].y > point.y) &&
					point.x < (ring[last].x - ring[i].x) * (point.y - ring[i].y) / (ring[last].y - ring[i].y) + ring[i].x) {
					in = !in;
				}
			}
			return in;
		}

		double distanceFromRing(const std::vector<glm::dvec2>& ring, const glm::dvec2& a, const glm::dvec2& b) {
			if (contains(ring, a) || contains(ring, b)) {
				return 0.0;
			}
			double nearest = distance(a, b, ring.back(), ring.front());
			for (std::size_t i = 0; i + 1 < ring.size(); ++i) {
				nearest = std::min(nearest, distance(a, b, ring[i], ring[i + 1]));
			}
			return nearest;
		}

		// A corner of the cube, two cube edges, the middle of a face, which is a pole, and ordinary ground.
		constexpr std::array<Numbers, 5> kSpots{{{1, 1, -1}, {1, 1, 0}, {-7, 3, 7}, {0, 0, 1}, {3, -5, 11}}};

	} // namespace

	TEST(GlobeCutting, MatchesTheSimpleExactVersion) {
		// On a planet of a few millimetres every line is at a cube edge, a corner, or both.
		for (const std::int64_t radius :
			 {std::int64_t{4},
			  std::int64_t{7},
			  std::int64_t{30},
			  kEarth / 10,
			  std::int64_t{1'234'567'891},
			  kEarth,
			  kLargestPlanetRadiusMillimeters}) {
			const Planet planet(radius);
			Awkward		 awkward(planet, static_cast<std::uint64_t>(radius));
			for (int round = 0; round < 120; ++round) {
				SCOPED_TRACE(::testing::Message() << "radius " << radius << " round " << round);
				ASSERT_NO_FATAL_FAILURE(expectRight(planet, awkward.lines(), awkward));
			}
		}
	}

	TEST(GlobeCutting, CasesThatBrokeEarlierVersions) {
		const auto check = [](std::int64_t radius, const Numbers& origin, const std::vector<std::array<Numbers, 2>>& offsets) {
			const Planet planet(radius);
			Awkward		 awkward(planet, 1);
			const auto	 at = [&](const Numbers& offset) {
				  return placeToward(planet, vectorOf(origin) + vectorOf(offset));
			};
			Lines lines;
			for (const auto& [from, to] : offsets) {
				lines.push_back({at(from), at(to), static_cast<std::int64_t>(lines.size())});
			}
			expectRight(planet, lines, awkward);
		};
		// Went on for ever.
		check(
			kEarth / 10,
			{450'476'562, 450'518'897, -6},
			{{{{0, 0, 0}, {-9, 9, 34}}}, {{{-1, 2, -4}, {-3, 3, 39}}}, {{{1, -1, 4}, {-16, 16, 17}}}, {{{-5, 6, -5}, {2, -2, 13}}}}
		);
		// Came back still crossing.
		check(kEarth, {2'440'234'572, 2'047'599'932, 5'517'447'847}, {{{{0, 0, 0}, {1, -1, 0}}}, {{{1, -1, 1}, {1, 0, 1}}}});
	}

	TEST(GlobeCutting, FarLinesChangeNothing) {
		int compared = 0;
		int dropped = 0;
		for (const Planet& planet : planets()) {
			Awkward awkward(planet, 5);
			for (const Numbers& spot : kSpots) {
				const Frame ground = groundAt(planet, spot);
				for (int round = 0; round < 20; ++round) {
					// Half the time a bundle 4 mm wide, where one line's bend could pass to the next.
					const double heading = awkward.between(0.0, std::numbers::pi);
					const double width = round % 2 == 0 ? 2.0 : 300.0;
					const auto	 end = [&](double side) {
						  const double out = side * awkward.between(300.0, 20'000.0);
						  const double off = awkward.between(-width, width);
						  return placeAt(ground, 
							  {out * std::cos(heading) - off * std::sin(heading), out * std::sin(heading) + off * std::cos(heading)}
						  );
					};
					Lines all;
					for (int i = 0; i < 12; ++i) {
						all.push_back({end(-1.0), end(1.0), i});
					}
					Lines some;
					Lines gone;
					for (const GroundLine& line : all) {
						(awkward.whole(0, 3) == 0 ? gone : some).push_back(line);
					}
					dropped += static_cast<int>(gone.size());
					const auto farLinks = [&](const Lines& lines) {
						std::vector<SimpleLink> links = listed(cutLines(planet, lines));
						std::erase_if(links, [&](const SimpleLink& link) {
							return std::any_of(gone.begin(), gone.end(), [&](const GroundLine& line) {
								return distance(
										   flat(ground, link.from), flat(ground, link.to), flat(ground, line.from), flat(ground, line.to)
									   ) < 4.0;
							});
						});
						return links;
					};
					const std::vector<SimpleLink> withAll = farLinks(all);
					ASSERT_EQ(withAll, farLinks(some));
					compared += static_cast<int>(withAll.size());
				}
			}
		}
		EXPECT_GT(compared, 1'000);
		EXPECT_GT(dropped, 300);
	}

	TEST(GlobeCutting, AddingLinesToCutOnesCutsThemAll) {
		int moved = 0;
		for (const std::int64_t radius : {std::int64_t{30}, kEarth / 10, kEarth, kLargestPlanetRadiusMillimeters}) {
			const Planet planet(radius);
			Awkward		 awkward(planet, static_cast<std::uint64_t>(radius));
			// Every place each line runs through, by line.
			const auto placesOf = [&](const Lines& lines) {
				std::map<std::int64_t, std::set<Place>> places;
				for (const SimpleLink& link : listed(cutLines(planet, lines))) {
					places[link.line].insert({link.from, link.to});
				}
				return places;
			};
			for (int round = 0; round < 200; ++round) {
				SCOPED_TRACE(::testing::Message() << "radius " << radius << " round " << round);
				const Lines all = awkward.lines();
				Lines		fresh;
				Lines		standing;
				for (const GroundLine& line : all) {
					const Numbers from = numbersOf(line.from);
					const Numbers to = numbersOf(line.to);
					bool		  onOneFace = false;
					for (std::size_t axis = 0; axis < 3; ++axis) {
						onOneFace = onOneFace || (std::abs(from[axis]) == radius && from[axis] == to[axis]);
					}
					(line.from != line.to && onOneFace && awkward.whole(0, 2) > 0 ? standing : fresh).push_back(line);
				}
				auto			   before = placesOf(standing);
				auto			   after = placesOf(all);
				std::vector<Place> cutAt;
				for (const auto& [line, places] : before) {
					cutAt.insert(cutAt.end(), places.begin(), places.end());
				}
				const AddedLines added = addLines(planet, fresh, standing, cutAt);
				for (std::size_t at = 0; at < standing.size(); ++at) {
					std::set<Place>&			 places = before[standing[at].line];
					const std::size_t			 stood = places.size();
					const std::span<const Place> chain = added.standing.chain(at);
					places.insert(chain.begin(), chain.end());
					ASSERT_EQ(places, after[standing[at].line]);
					moved += places.size() > stood ? 1 : 0;
				}
				for (std::size_t at = 0; at < fresh.size(); ++at) {
					const std::span<const Place> chain = added.fresh.chain(at);
					if (fresh[at].from == fresh[at].to) {
						ASSERT_LE(chain.size(), 1U);
						continue;
					}
					ASSERT_EQ(chain.front(), fresh[at].from);
					ASSERT_EQ(chain.back(), fresh[at].to);
					ASSERT_EQ(std::set<Place>(chain.begin(), chain.end()), after[fresh[at].line]);
				}
			}
		}
		EXPECT_GT(moved, 100);
	}

	// Three rivers join right on the corner of three chunks, and each chunk has only the lines Cutting.h says to gather.
	TEST(GlobeCutting, ThreeRiversJoinOnAThreeChunkCorner) {
		constexpr int kSteps = 12;
		int			  compared = 0;
		int			  leftOut = 0;
		int			  wrongWithoutNeighbours = 0;
		for (const Planet& planet : planets()) {
			Awkward awkward(planet, 9);
			for (int round = 0; round < 40; ++round) {
				const Frame ground = groundAt(planet, kSpots[static_cast<std::size_t>(round) % kSpots.size()]);
				Lines		 lines;
				const auto	 addRun = [&lines](const std::vector<Place>& places) {
					  for (std::size_t i = 0; i + 1 < places.size(); ++i) {
						  lines.push_back({places[i], places[i + 1], static_cast<std::int64_t>(lines.size())});
					  }
				};
				// A metre at a time out from the corner, never quite straight.
				const auto run = [&](double heading, double off, int firstStep, double jitter) {
					std::vector<Place> places;
					for (int step = firstStep; step <= kSteps; ++step) {
						const double	 side = off + (step == 0 ? 0.0 : awkward.between(-jitter, jitter));
						const glm::dvec2 ahead{std::cos(heading), std::sin(heading)};
						places.push_back(placeAt(ground, ahead * (step * 1'000.0) + glm::dvec2{-ahead.y, ahead.x} * side));
					}
					return places;
				};

				std::array<std::vector<Place>, 3> borders;
				std::array<double, 3>			  headings{};
				for (std::size_t arm = 0; arm < 3; ++arm) {
					headings[arm] = static_cast<double>(arm) * 2.0 * std::numbers::pi / 3.0 + awkward.between(-0.3, 0.3);
					borders[arm] = run(headings[arm], 0.0, 0, 9.0);
					addRun(borders[arm]);
				}
				for (std::size_t arm = 0; arm < 3; ++arm) {
					lines.push_back({borders[arm].back(), borders[(arm + 1) % 3].back(), static_cast<std::int64_t>(lines.size())});
				}
				for (std::size_t river = 0; river < 3; ++river) {
					// Half of them run down a border, their banks weaving over it.
					const bool	 onBorder = awkward.whole(0, 1) == 0;
					const double heading = onBorder ? headings[river] : awkward.between(0.0, 2.0 * std::numbers::pi);
					const double halfWidth = onBorder ? awkward.between(0.0, 3.0) : awkward.between(50.0, 900.0);
					addRun(run(heading, -halfWidth, -2, 6.0));
					addRun(run(heading, halfWidth, -2, 6.0));
				}

				const CutLines				  cut = cutLines(planet, lines);
				const std::vector<SimpleLink> whole = listed(cut);
				ASSERT_EQ(crossingsLeft(cut), 0);
				for (std::size_t chunk = 0; chunk < 3; ++chunk) {
					std::vector<glm::dvec2> outline;
					for (const Place& place : borders[chunk]) {
						outline.push_back(flat(ground, place));
					}
					const std::vector<Place>& back = borders[(chunk + 1) % 3];
					for (std::size_t i = back.size(); i-- > 1;) {
						outline.push_back(flat(ground, back[i]));
					}
					const auto near = [&](std::vector<SimpleLink> links) {
						std::erase_if(links, [&](const SimpleLink& link) {
							const glm::dvec2 from = flat(ground, link.from);
							const glm::dvec2 to = flat(ground, link.to);
							const glm::dvec2 middle = (from + to) / 2.0;
							return std::max(
									   {distanceFromRing(outline, from, from),
										distanceFromRing(outline, to, to),
										distanceFromRing(outline, middle, middle)}
								   ) > 2.0;
						});
						return links;
					};

					Lines gathered;
					for (const GroundLine& line : lines) {
						if (distanceFromRing(outline, flat(ground, line.from), flat(ground, line.to)) <
							static_cast<double>(kGatherMillimeters)) {
							gathered.push_back(line);
						}
					}
					const std::vector<SimpleLink> expected = near(whole);
					ASSERT_EQ(near(awkward.cutRearranged(gathered)), expected) << "round " << round << " chunk " << chunk;
					compared += static_cast<int>(expected.size());
					leftOut += static_cast<int>(lines.size() - gathered.size());

					// The border that only touches this chunk's corner is one it has to gather.
					const auto neighbours = static_cast<std::int64_t>((chunk + 2) % 3);
					std::erase_if(gathered, [&](const GroundLine& line) {
						return line.line < 3 * kSteps && line.line / kSteps == neighbours;
					});
					const auto drawn = [&](std::vector<SimpleLink> links) {
						std::erase_if(links, [&](const SimpleLink& link) {
							return link.line < 3 * kSteps && link.line / kSteps == neighbours;
						});
						return near(std::move(links));
					};
					wrongWithoutNeighbours += drawn(listed(cutLines(planet, gathered))) == drawn(whole) ? 0 : 1;
				}
			}
		}
		EXPECT_GT(compared, 10'000);
		EXPECT_GT(leftOut, 1'000);
		EXPECT_GT(wrongWithoutNeighbours, 0);
	}

	TEST(GlobeCutting, WhatCannotBeCutIsRefused) {
		const Planet	   earth(kEarth);
		const std::int64_t radius = kEarth;
		const auto		   refused = [&earth](const Place& from, const Place& to) {
			  EXPECT_THROW(cutLines(earth, Lines{{from, to, 0}}), std::invalid_argument) << from.x << ' ' << from.y << ' ' << from.z;
		};
		refused({radius, 5, 0}, {-radius, -5, 0});
		refused({radius, 0, 0}, {0, radius, 0});
		// A smaller planet's places, and a larger one's with a number that is this one's radius.
		refused({radius / 10, 5, 0}, {radius / 10, 50, 0});
		refused({radius, 5, 0}, {radius, 10 * radius, 0});
		refused({radius, 10 * radius, 0}, {radius, 5, 0});
	}

	// Cutting to nearest places over and over made 9,966 pieces of 13 lines like these.
	TEST(GlobeCutting, NearlyParallelLinesStayBounded) {
		for (const Planet& planet : planets()) {
			Awkward awkward(planet, 13);
			for (const Numbers& spot : kSpots) {
				const Frame ground = groundAt(planet, spot);
				for (const int count : {5, 13, 30}) {
					const double heading = awkward.between(0.0, std::numbers::pi);
					const auto	 end = [&](double side) {
						  const double out = side * awkward.between(8'000.0, 20'000.0);
						  const double off = awkward.between(-1.5, 1.5);
						  return placeAt(ground, 
							  {out * std::cos(heading) - off * std::sin(heading), out * std::sin(heading) + off * std::cos(heading)}
						  );
					};
					Lines lines;
					for (int i = 0; i < count; ++i) {
						lines.push_back({end(-1.0), end(1.0), i});
					}
					const CutLines cut = cutLines(planet, lines);
					ASSERT_EQ(crossingsLeft(cut), 0);
					ASSERT_TRUE(linesUnbroken(lines, cut));
					std::map<std::int64_t, int> pieces;
					for (const SimpleLink& link : listed(cut)) {
						++pieces[link.line];
					}
					// One for each place a line can bend at: every end, every crossing, and the cube edge each line may pass.
					const int bends = count * 2 + count * (count - 1) / 2 + count;
					for (const auto& [line, ofLine] : pieces) {
						ASSERT_LT(ofLine, bends);
					}
				}
			}
		}
	}

} // namespace geometry::globe
