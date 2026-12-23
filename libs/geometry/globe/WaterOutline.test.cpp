#include "WaterOutline.h"

#include "../contour/CatmullRom.h"
#include "../contour/Stroke.h"
#include "Frame.h"
#include "PlacePredicates.h"
#include "PlaceSamples.test.h"

#include <glm/common.hpp>
#include <glm/geometric.hpp>
#include <glm/vec2.hpp>

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <numbers>
#include <random>
#include <span>
#include <string>
#include <utility>
#include <vector>

// Water is laid out by hand in metres east and north of a corner where three chunks meet, and put on the planet through
// a frame there.

namespace geometry::globe {
	namespace {

		using testing::between;
		using testing::kEarthRadiusMillimeters;
		using testing::Spot;

		using Point = glm::dvec2; // east, north
		using Loop = std::vector<Point>;
		using Patch = std::vector<Loop>;
		using Water = std::vector<Patch>;
		using Links = std::vector<ShoreLink>;

		constexpr std::size_t kChunks = 3;
		constexpr double	  kChunkMeters = 44.0;

		// ---- The three chunks: one south of a row, and two north of it that share a side.

		double rowNorth(double row, double east) {
			return row - 0.0009 * east * east; // a row bends, seen in a frame
		}

		double sideEast(double column, double north) {
			return column * (1.0 - 0.0004 * north);
		}

		Point meshPoint(int column, int row) {
			return {sideEast(column, row), rowNorth(row, sideEast(column, row))};
		}

		Loop chunkOutline(std::size_t chunk) {
			constexpr int kSize = static_cast<int>(kChunkMeters);
			const int	  west = chunk == 2 ? 0 : -kSize;
			const int	  east = chunk == 1 ? 0 : kSize;
			const int	  south = chunk == 0 ? -kSize : 0;
			const int	  north = chunk == 0 ? 0 : kSize;
			Loop		  loop;
			for (int column = west; column < east; ++column) {
				loop.push_back(meshPoint(column, south));
			}
			for (int row = south; row < north; ++row) {
				loop.push_back(meshPoint(east, row));
			}
			for (int column = east; column > west; --column) {
				loop.push_back(meshPoint(column, north));
			}
			for (int row = north; row > south; --row) {
				loop.push_back(meshPoint(west, row));
			}
			return loop;
		}

		// ---- Flat measuring, for the tests alone.

		double cross(const Point& a, const Point& b) {
			return a.x * b.y - a.y * b.x;
		}

		double distanceToLine(const Point& spot, const Point& from, const Point& to) {
			const Point	 line = to - from;
			const double size = glm::dot(line, line);
			const double share = size > 0.0 ? std::clamp(glm::dot(spot - from, line) / size, 0.0, 1.0) : 0.0;
			return glm::distance(spot, from + line * share);
		}

		double distanceBetween(const Point& from, const Point& to, const Point& otherFrom, const Point& otherTo) {
			const bool crosses = (cross(to - from, otherFrom - from) > 0.0) != (cross(to - from, otherTo - from) > 0.0) &&
								 (cross(otherTo - otherFrom, from - otherFrom) > 0.0) != (cross(otherTo - otherFrom, to - otherFrom) > 0.0);
			return crosses ? 0.0
						   : std::min(
								 {distanceToLine(from, otherFrom, otherTo),
								  distanceToLine(to, otherFrom, otherTo),
								  distanceToLine(otherFrom, from, to),
								  distanceToLine(otherTo, from, to)}
							 );
		}

		bool inside(const Point& spot, const Patch& patch) {
			bool in = false;
			for (const Loop& loop : patch) {
				for (std::size_t i = 0; i < loop.size(); ++i) {
					const Point& from = loop[i];
					const Point& to = loop[(i + 1) % loop.size()];
					if ((from.y > spot.y) != (to.y > spot.y) && spot.x < from.x + (spot.y - from.y) / (to.y - from.y) * (to.x - from.x)) {
						in = !in;
					}
				}
			}
			return in;
		}

		bool lineIsNear(const Point& from, const Point& to, const Loop& loop, double reach) {
			const Point low = glm::min(from, to) - reach;
			const Point high = glm::max(from, to) + reach;
			for (std::size_t i = 0; i < loop.size(); ++i) {
				const Point& other = loop[i];
				const Point& otherTo = loop[(i + 1) % loop.size()];
				if (std::max(other.x, otherTo.x) < low.x || std::min(other.x, otherTo.x) > high.x || std::max(other.y, otherTo.y) < low.y ||
					std::min(other.y, otherTo.y) > high.y) {
					continue;
				}
				if (distanceBetween(from, to, other, otherTo) <= reach) {
					return true;
				}
			}
			return false;
		}

		bool groundIsNear(const Patch& patch, const Loop& chunk, double reach) {
			if (inside(patch.front().front(), {chunk}) || inside(chunk.front(), patch)) {
				return true;
			}
			return std::ranges::any_of(patch, [&](const Loop& loop) {
				for (std::size_t i = 0; i < loop.size(); ++i) {
					if (lineIsNear(loop[i], loop[(i + 1) % loop.size()], chunk, reach)) {
						return true;
					}
				}
				return false;
			});
		}

		// The area the water covers of a chunk, added up in strips from the outlines as they were laid out.
		double coveredArea(const Water& water, const Loop& chunk) {
			constexpr double kStrip = 0.0199;
			struct Crossing {
				double east;
				int	   water;
				int	   chunk;
			};
			std::map<int, std::vector<Crossing>> strips;
			const auto							 add = [&](const Loop& loop, int waterStep, int chunkStep) {
				  for (std::size_t i = 0; i < loop.size(); ++i) {
					  const Point& from = loop[i];
					  const Point& to = loop[(i + 1) % loop.size()];
					  const int	   sign = to.y < from.y ? 1 : -1; // going east over a line that runs south goes in
					  const int	   first = static_cast<int>(std::ceil(std::min(from.y, to.y) / kStrip));
					  const int	   last = static_cast<int>(std::ceil(std::max(from.y, to.y) / kStrip));
					  for (int strip = first; strip < last; ++strip) {
						  const double share = (strip * kStrip - from.y) / (to.y - from.y);
						  strips[strip].push_back({from.x + share * (to.x - from.x), sign * waterStep, sign * chunkStep});
					  }
				  }
			};
			add(chunk, 0, 1);
			for (const Patch& patch : water) {
				for (const Loop& loop : patch) {
					add(loop, 1, 0);
				}
			}
			double area = 0.0;
			for (auto& [strip, crossings] : strips) {
				std::ranges::sort(crossings, {}, &Crossing::east);
				int inWater = 0;
				int inChunk = 0;
				for (std::size_t i = 0; i + 1 < crossings.size(); ++i) {
					inWater += crossings[i].water;
					inChunk += crossings[i].chunk;
					if (inWater > 0 && inChunk > 0) {
						area += (crossings[i + 1].east - crossings[i].east) * kStrip;
					}
				}
			}
			return area;
		}

		// ---- Water to lay out.

		// Wanders within `size` over a few metres, with a rough edge a tenth of that.
		class Wander {
		  public:
			Wander(std::mt19937_64& random, double size)
				: size(size),
				  first(between(random, 0.0, 6.0)),
				  second(between(random, 0.0, 6.0)),
				  third(between(random, 0.0, 6.0)) {}

			double at(double along) const {
				return size *
					   (0.6 * std::sin(along * 0.9 + first) + 0.3 * std::sin(along * 2.3 + second) + 0.1 * std::sin(along * 11.0 + third));
			}

		  private:
			double size;
			double first;
			double second;
			double third;
		};

		struct River {
			Point  start;
			double heading;
			double length;
			double halfWidth;
			double bend = 0.0; // how far its heading turns in a metre
			double rough = 0.3;
		};

		constexpr double kBankStep = 0.25;

		// Patches of a few metres each, cut straight across and sharing their cuts.
		void addStretches(const Loop& leftBank, const Loop& rightBank, Water& water) {
			constexpr std::size_t kStretch = 20;
			for (std::size_t start = 0; start + 1 < leftBank.size(); start += kStretch) {
				const std::size_t end = std::min(start + kStretch, leftBank.size() - 1);
				Loop			  loop;
				for (std::size_t i = start; i <= end; ++i) {
					loop.push_back(rightBank[i]);
				}
				for (std::size_t i = end + 1; i-- > start;) {
					loop.push_back(leftBank[i]);
				}
				water.push_back({loop});
			}
		}

		void addRiver(const River& river, std::mt19937_64& random, Water& water) {
			const Wander leftWander(random, river.rough);
			const Wander rightWander(random, river.rough);
			Loop		 leftBank;
			Loop		 rightBank;
			Point		 middle = river.start;
			for (int step = 0; step * kBankStep <= river.length; ++step) {
				const double along = step * kBankStep;
				const double heading = river.heading + river.bend * along;
				const Point	 ahead{std::cos(heading), std::sin(heading)};
				const Point	 left{-ahead.y, ahead.x};
				leftBank.push_back(middle + left * (river.halfWidth + leftWander.at(along)));
				rightBank.push_back(middle - left * (river.halfWidth + rightWander.at(along)));
				middle += ahead * kBankStep;
			}
			addStretches(leftBank, rightBank, water);
		}

		Loop pond(const Point& middle, double radius, double rough, std::mt19937_64& random) {
			const Wander wander(random, rough);
			const int	 count = std::max(5, static_cast<int>(2.0 * std::numbers::pi * radius / kBankStep));
			Loop		 loop;
			for (int i = 0; i < count; ++i) {
				const double angle = 2.0 * std::numbers::pi * i / count;
				loop.push_back(middle + Point{std::cos(angle), std::sin(angle)} * (radius + wander.at(angle) * std::sin(angle / 2.0)));
			}
			return loop;
		}

		Loop hole(Loop loop) {
			std::ranges::reverse(loop);
			return loop;
		}

		// Everything south of a shore, in squares that share their sides.
		void addSea(double north, double rough, std::mt19937_64& random, Water& water) {
			constexpr double kSide = 8.0;
			const Wander	 wander(random, rough);
			const auto		 shore = [&](double east) {
				  return Point{east, north + wander.at(east) + 2.0 * std::sin(east * 0.13)};
			};
			for (double west = -64.0; west < 64.0; west += kSide) {
				const double east = west + kSide;
				Loop		 loop{{west, north - kSide}, {east, north - kSide}};
				for (double along = east; along >= west; along -= kBankStep) {
					loop.push_back(shore(along));
				}
				water.push_back({loop});
				for (double low = north - kSide; low > -64.0; low -= kSide) {
					water.push_back({{{west, low - kSide}, {east, low - kSide}, {east, low}, {west, low}}});
				}
			}
		}

		// ---- The game's own rivers: what RiverNetwork2D::gatherSegments gives, on the synthetic world of
		// RiverNetwork2D.test.cpp, round a spot where rivers meet. Each piece runs downstream.

		struct GameSegment {
			double fromEast;
			double fromNorth;
			double toEast;
			double toNorth;
			double halfWidthFrom;
			double halfWidthTo;
		};

		std::vector<GameSegment> gameSource() {
			return {
				{0.0000, 0.0000, 20.0000, 3.4566, 3.0125, 3.1365},
				{20.0000, 3.4566, 40.0000, 13.2464, 3.1365, 3.4562},
				{40.0000, 13.2464, 60.0000, 29.2112, 3.4562, 3.7410},
				{60.0000, 29.2112, 80.0000, 44.3944, 3.7410, 3.8232},
				{-6.0996, 10.9035, 0.0000, 1.8075, 2.5476, 2.3097},
				{-12.1986, 19.9999, -6.0996, 10.9035, 2.3254, 2.5476},
				{-18.3506, 29.0591, -12.1986, 19.9999, 2.1010, 2.3254},
				{-24.4813, 38.1333, -18.3506, 29.0591, 1.8931, 2.1010},
				{-30.6081, 47.2102, -24.4813, 38.1333, 1.7185, 1.8931},
				{-36.6041, 56.3789, -30.6081, 47.2102, 1.5903, 1.7185},
				{-43.0822, 65.2094, -36.6041, 56.3789, 1.5166, 1.5903},
				{-4.3836, -11.8299, 0.0000, -1.8075, 1.2177, 1.4766},
				{-8.7799, -21.8445, -4.3836, -11.8299, 1.2393, 1.2177},
				{-14.2079, -31.2371, -8.7799, -21.8445, 1.2904, 1.2393},
				{-21.1825, -39.6972, -14.2079, -31.2371, 1.3514, 1.2904},
				{-26.5742, -49.1117, -21.1825, -39.6972, 1.4033, 1.3514},
				{-31.4731, -58.8233, -26.5742, -49.1117, 1.4328, 1.4033},
				{-37.6426, -67.7688, -31.4731, -58.8233, 1.4340, 1.4328},
			};
		}

		std::vector<GameSegment> gameJoin() {
			return {
				{-69.8091, -25.3367, -49.8091, -15.3788, 6.4594, 6.2000},
				{-49.8091, -15.3788, -29.8091, -5.7696, 6.2000, 5.4301},
				{-29.8091, -5.7696, -9.8091, 0.7259, 5.4301, 4.3990},
				{-9.8091, 0.7259, 10.1909, 3.0260, 4.3990, 3.4333},
				{10.1909, 3.0260, 30.1909, 2.8443, 3.4333, 2.8187},
				{30.1909, 2.8443, 50.1909, -1.2166, 2.8187, 2.6954},
				{50.1909, -1.2166, 70.1909, -11.7642, 2.6954, 3.0098},
				{-7.2678, -8.2876, 0.0000, 0.0000, 4.4116, 2.4385},
				{-14.6685, -16.4610, -7.2678, -8.2876, 4.2541, 4.4116},
				{-22.0443, -24.6559, -14.6685, -16.4610, 3.9931, 4.2541},
				{-29.4025, -32.8658, -22.0443, -24.6559, 3.6533, 3.9931},
				{-36.9420, -40.9199, -29.4025, -32.8658, 3.2655, 3.6533},
				{-44.7400, -48.7519, -36.9420, -40.9199, 2.8634, 3.2655},
				{-52.2272, -56.8509, -44.7400, -48.7519, 2.4791, 2.8634},
				{-59.6818, -64.9780, -52.2272, -56.8509, 2.1403, 2.4791},
			};
		}

		// Strings segments into chains and strokes them with the game's own curve and banks, a stretch at a time.
		void addGameRivers(std::vector<GameSegment> segments, Water& water) {
			const auto fromOf = [](const GameSegment& segment) {
				return Vec2d{segment.fromEast, segment.fromNorth};
			};
			const auto toOf = [](const GameSegment& segment) {
				return Vec2d{segment.toEast, segment.toNorth};
			};
			while (!segments.empty()) {
				const auto first = std::ranges::find_if(segments, [&](const GameSegment& segment) {
					return std::ranges::none_of(segments, [&](const GameSegment& other) { return toOf(other) == fromOf(segment); });
				});
				ASSERT_NE(first, segments.end());
				std::vector<Vec2d>	points{fromOf(*first)};
				std::vector<double> halfWidths{first->halfWidthFrom};
				for (auto at = first; at != segments.end();
					 at = std::ranges::find_if(segments, [&](const GameSegment& segment) { return fromOf(segment) == points.back(); })) {
					points.push_back(toOf(*at));
					halfWidths.push_back(at->halfWidthTo);
					segments.erase(at);
				}

				std::vector<Vec2d>	middle;
				std::vector<double> half;
				for (const CenterlineSample& sample : sampleCatmullRom(points, halfWidths, 0.5)) {
					middle.push_back(sample.position);
					half.push_back(sample.halfWidthM);
				}
				constexpr std::size_t kStretch = 16;
				for (std::size_t start = 0; start + 1 < middle.size(); start += kStretch) {
					const std::size_t end = std::min(start + kStretch, middle.size() - 1);
					const auto		  part = std::span(half).subspan(start, end - start + 1);
					const Ring		  ring = strokePolyline({
							   .centerline = std::span(middle).subspan(start, end - start + 1),
							   .leftOffsetM = part,
							   .rightOffsetM = part,
							   .startCap = start == 0 ? StrokeCap::Round : StrokeCap::Butt,
							   .endCap = end + 1 == middle.size() ? StrokeCap::Round : StrokeCap::Butt,
							   .startNormal = strokeNormal(middle, start),
							   .endNormal = strokeNormal(middle, end),
					   });
					Loop			  loop;
					for (const Vec2i64& corner : ring) {
						loop.push_back(Point(static_cast<double>(corner.x), static_cast<double>(corner.y)) / 1000.0);
					}
					water.push_back({loop});
				}
			}
		}

		struct Scene {
			std::string													name;
			std::function<void(const Point&, std::mt19937_64&, Water&)> layOut;
		};

		std::vector<Scene> scenes() {
			return {
				{"river joins river",
				 [](const Point& at, std::mt19937_64& random, Water& water) {
					 const double heading = between(random, 0.0, 6.28);
					 const Point  ahead{std::cos(heading), std::sin(heading)};
					 addRiver({at - ahead * 60.0, heading, 120.0, 3.0, 0.004}, random, water);
					 addRiver({at - Point{-ahead.y, ahead.x} * 40.0 - ahead * 5.0, heading + 1.4, 40.0, 1.2}, random, water);
				 }},
				{"pond on a river",
				 [](const Point& at, std::mt19937_64& random, Water& water) {
					 const double heading = between(random, 0.0, 6.28);
					 addRiver({at - Point{std::cos(heading), std::sin(heading)} * 60.0, heading, 120.0, 1.5}, random, water);
					 water.push_back({pond(at + Point{0.7, 0.4}, 7.0, 0.8, random)});
				 }},
				{"mouth",
				 [](const Point& at, std::mt19937_64& random, Water& water) {
					 addSea(at.y, 0.5, random, water);
					 addRiver({at + Point{0.0, 55.0}, -std::numbers::pi / 2.0, 62.0, 4.0, 0.002}, random, water);
				 }},
				{"three rivers join",
				 [](const Point& at, std::mt19937_64& random, Water& water) {
					 const double turn = between(random, 0.0, 6.28);
					 for (int river = 0; river < 3; ++river) {
						 const double heading = turn + river * 2.09 + between(random, -0.4, 0.4);
						 addRiver({at, heading, 60.0, between(random, 0.4, 3.0), 0.003, 0.2}, random, water);
					 }
				 }},
				{"islands, one with a river over it",
				 [](const Point& at, std::mt19937_64& random, Water& water) {
					 Patch lake{pond(at, 17.0, 1.0, random)};
					 lake.push_back(hole(pond(at, 5.0, 0.6, random)));
					 lake.push_back(hole(pond(at + Point{9.0, 3.0}, 1.5, 0.2, random)));
					 lake.push_back(hole(pond(at + Point{-4.0, -9.0}, 0.4, 0.05, random)));
					 water.push_back(lake);
					 water.push_back({pond(at, 1.2, 0.2, random)}); // a pond on the island
					 addRiver({at + Point{9.0, -30.0}, std::numbers::pi / 2.0, 60.0, 0.5, 0.0, 0.1}, random, water);
				 }},
				{"banks a hair apart",
				 [](const Point& at, std::mt19937_64& random, Water& water) {
					 const double		 heading = between(random, 0.0, 6.28);
					 const Point		 ahead{std::cos(heading), std::sin(heading)};
					 const Point		 left{-ahead.y, ahead.x};
					 const Wander		 wander(random, 0.3);
					 const double		 most = between(random, 0.0, 1.0) < 0.5 ? 0.003 : 0.02;
					 std::array<Loop, 3> banks;
					 Loop				 facing;
					 for (int step = 0; step <= 200; ++step) {
						 const double along = step * kBankStep - 25.0;
						 const Point  bank = at + ahead * along + left * wander.at(along);
						 banks[0].push_back(bank - left * 2.0);
						 banks[1].push_back(bank);
						 facing.push_back(bank + left * between(random, -most, most) + ahead * between(random, 0.0, 0.1));
						 banks[2].push_back(bank + left * 2.0);
					 }
					 addStretches(banks[1], banks[0], water);
					 addStretches(banks[2], facing, water);
				 }},
				{"banks along the borders",
				 [](const Point&, std::mt19937_64& random, Water& water) {
					 const double most = between(random, 0.0, 1.0) < 0.5 ? 0.004 : 0.02;
					 Loop		  south;
					 Loop		  north;
					 for (double east = -30.0; east <= 30.0; east += 0.21) {
						 south.push_back({east, rowNorth(0.0, east) - 1.5});
						 north.push_back({east, rowNorth(0.0, east) + between(random, -most, most)});
					 }
					 addStretches(north, south, water);
					 Loop west;
					 Loop east;
					 for (double up = 0.0; up <= 30.0; up += 0.21) {
						 west.push_back({between(random, -most, most), up});
						 east.push_back({1.1, up});
					 }
					 addStretches(west, east, water);
				 }},
				{"a crowd of spiky ponds",
				 [](const Point& at, std::mt19937_64& random, Water& water) {
					 for (int i = 0; i < 40; ++i) {
						 const Point  middle = at + Point{between(random, -6.0, 6.0), between(random, -6.0, 6.0)};
						 const double radius = between(random, 0.3, 4.0);
						 const int	  count = 12 + static_cast<int>(random() % 60);
						 Loop		  loop;
						 for (int corner = 0; corner < count; ++corner) {
							 const double angle = 2.0 * std::numbers::pi * corner / count;
							 loop.push_back(middle + Point{std::cos(angle), std::sin(angle)} * radius * between(random, 0.93, 1.0));
						 }
						 water.push_back({loop});
					 }
				 }},
				{"puddles smaller than the tolerance, on the borders and off",
				 [](const Point&, std::mt19937_64& random, Water& water) {
					 for (int i = 0; i < 300; ++i) {
						 const double off = between(random, -0.01, 0.01);
						 const double along = between(random, -5.0, 5.0);
						 const Point  onRow{along, rowNorth(0.0, along) + off};
						 const Point middle = i % 3 == 0 ? onRow : i % 3 == 1 ? Point{off, std::abs(along)} : Point{along, 0.7 + 2.0 * off};
						 const double radius = between(random, 0.002, 0.03);
						 const int	  count = 3 + static_cast<int>(random() % 5);
						 Loop		  loop;
						 for (int corner = 0; corner < count; ++corner) {
							 const double angle = 2.0 * std::numbers::pi * (corner + between(random, 0.0, 0.6)) / count;
							 loop.push_back(middle + Point{std::cos(angle), std::sin(angle)} * radius);
						 }
						 water.push_back({loop});
					 }
				 }},
				{"the game's own rivers, two feeders at a source",
				 [](const Point&, std::mt19937_64&, Water& water) { addGameRivers(gameSource(), water); }},
				{"the game's own rivers, a feeder into a bend",
				 [](const Point&, std::mt19937_64&, Water& water) { addGameRivers(gameJoin(), water); }},
			};
		}

		// ---- The planet's side of it.

		std::vector<Planet> threeSizes() {
			return {Planet(kEarthRadiusMillimeters / 10), Planet(kEarthRadiusMillimeters), Planet(kLargestPlanetRadiusMillimeters)};
		}

		// The equator where the cube has an edge, 60 degrees, 51 km from a pole, a corner of the cube, and a pole.
		std::array<Spot, 5> sites(const Planet& planet) {
			const double poleDegrees = 51'000'000.0 / static_cast<double>(planet.radiusMillimeters()) * 180.0 / std::numbers::pi;
			return {{{0.0, 45.0}, {60.0, 17.0}, {90.0 - poleDegrees, 100.0}, {35.264389682754654, 45.0}, {-90.0, 0.0}}};
		}

		class Ground {
		  public:
			Ground(const Planet& planet, const Spot& spot)
				: planet(planet),
				  frame(planet, placeAtLatitudeLongitude(planet, spot.latitude, spot.longitude)) {
				for (std::size_t chunk = 0; chunk < kChunks; ++chunk) {
					outlines[chunk] = chunkOutline(chunk);
					chunks[chunk] = patchOf({outlines[chunk]});
				}
			}

			GroundPatch patchOf(const Patch& patch) const {
				GroundPatch out;
				for (const Loop& loop : patch) {
					std::vector<Place>& places = out.loops.emplace_back();
					for (const Point& point : loop) {
						places.push_back(frame.toPlace(Point{point.x, -point.y}));
					}
				}
				return out;
			}

			Point flat(const Place& place) const {
				const glm::dvec2 meters = frame.toMeters(place);
				return {meters.x, -meters.y};
			}

			// The borders of all but one chunk that come near it, uncut.
			std::vector<GroundLine> bordersNear(std::size_t chunk, double reach) const {
				std::vector<GroundLine> lines;
				for (std::size_t other = 0; other < kChunks; ++other) {
					const std::vector<Place>& loop = chunks[other].loops.front();
					for (std::size_t i = 0; other != chunk && i < loop.size(); ++i) {
						const std::size_t next = (i + 1) % loop.size();
						if (lineIsNear(outlines[other][i], outlines[other][next], outlines[chunk], reach)) {
							lines.push_back({loop[i], loop[next], 0});
						}
					}
				}
				return lines;
			}

			Planet							 planet;
			Frame							 frame;
			std::array<Loop, kChunks>		 outlines;
			std::array<GroundPatch, kChunks> chunks;
		};

		// What a chunk makes of the water and borders that come within `reach` of it, in shuffled order, each loop starting
		// anywhere.
		WaterOutline outlineFrom(
			const Ground&					ground,
			const Water&					water,
			const std::vector<GroundPatch>& patches,
			std::size_t						chunk,
			double							reach,
			std::mt19937_64&				random,
			std::size_t*					leftOut = nullptr
		) {
			std::vector<GroundPatch> gathered;
			for (std::size_t i = 0; i < water.size(); ++i) {
				if (groundIsNear(water[i], ground.outlines[chunk], reach)) {
					gathered.push_back(patches[i]);
				}
			}
			if (leftOut != nullptr) {
				*leftOut += water.size() - gathered.size();
			}
			for (GroundPatch& patch : gathered) {
				for (std::vector<Place>& loop : patch.loops) {
					std::rotate(loop.begin(), loop.begin() + static_cast<std::ptrdiff_t>(random() % loop.size()), loop.end());
				}
			}
			for (std::size_t i = gathered.size(); i > 1; --i) {
				std::swap(gathered[i - 1], gathered[random() % i]);
			}
			const std::vector<GroundLine> borders = ground.bordersNear(chunk, reach);
			return waterOutline({ground.planet, gathered, ground.chunks[chunk], borders});
		}

		// Links that cross, overlap, or touch anywhere but at an end of both.
		int crossings(const Ground& ground, Links links) {
			std::ranges::sort(links);
			links.erase(std::unique(links.begin(), links.end()), links.end());
			struct Box {
				Point	  low;
				Point	  high;
				ShoreLink link;
			};
			std::vector<Box> boxes;
			for (const ShoreLink& link : links) {
				const Point from = ground.flat(link.from);
				const Point to = ground.flat(link.to);
				boxes.push_back({glm::min(from, to) - 0.01, glm::max(from, to) + 0.01, link});
			}
			std::ranges::sort(boxes, {}, [](const Box& box) { return box.low.x; });
			int count = 0;
			for (std::size_t i = 0; i < boxes.size(); ++i) {
				for (std::size_t j = i + 1; j < boxes.size() && boxes[j].low.x <= boxes[i].high.x; ++j) {
					if (boxes[j].low.y > boxes[i].high.y || boxes[j].high.y < boxes[i].low.y) {
						continue;
					}
					const ShoreLink&		first = boxes[i].link;
					const ShoreLink&		second = boxes[j].link;
					const PlaceIntersection meeting = intersectSegments(ground.planet, {first.from, first.to}, {second.from, second.to});
					const auto				endsBoth = [&](const Place& place) {
						 return (place == first.from || place == first.to) && (place == second.from || place == second.to);
					};
					const bool fine = meeting.relation == SegmentRelation::Disjoint ||
									  (meeting.relation == SegmentRelation::EndpointTouch && endsBoth(*meeting.point));
					count += fine ? 0 : 1;
				}
			}
			return count;
		}

		// Whether as many links leave every corner as reach it, so that they all go round in loops.
		bool closes(const Links& first, const Links& second) {
			std::map<Place, int> leaving;
			for (const Links& links : {first, second}) {
				for (const ShoreLink& link : links) {
					++leaving[link.from];
					--leaving[link.to];
				}
			}
			return std::ranges::all_of(leaving, [](const auto& corner) { return corner.second == 0; });
		}

		struct Tally {
			std::size_t scenes = 0;
			std::size_t leftOut = 0;
			std::size_t beyond = 0;
			std::size_t asCut = 0;
			std::size_t thinned = 0;
			double		worstArea = 0.0; // share of what the tolerance allows
		};

		// Every promise WaterOutline.h makes, for one layout of water.
		void check(const Ground& ground, const Water& water, std::mt19937_64& random, Tally& tally) {
			constexpr double kEverything = 1'000.0;
			constexpr double kPastBorder = 6.0;

			std::vector<GroundPatch> patches;
			for (const Patch& patch : water) {
				patches.push_back(ground.patchOf(patch));
			}
			std::array<WaterOutline, kChunks> whole;
			Links							  shores;
			Links							  drawn;
			for (std::size_t chunk = 0; chunk < kChunks; ++chunk) {
				whole[chunk] = outlineFrom(ground, water, patches, chunk, kEverything, random);
				shores.insert(shores.end(), whole[chunk].shores.begin(), whole[chunk].shores.end());

				// With no more than it has to gather, a chunk gets the same.
				const WaterOutline alone = outlineFrom(ground, water, patches, chunk, kWaterGatherMeters, random, &tally.leftOut);
				ASSERT_EQ(alone.shores, whole[chunk].shores) << "chunk " << chunk;
				ASSERT_EQ(alone.coveredBorder, whole[chunk].coveredBorder) << "chunk " << chunk;
			}

			// No loop has been folded flat, no link is two chunks', and a chunk's neighbour sees the same shores past the border.
			std::ranges::sort(shores);
			ASSERT_EQ(std::ranges::adjacent_find(shores), shores.end());
			ASSERT_TRUE(std::ranges::none_of(shores, [&](const ShoreLink& link) {
				return std::ranges::binary_search(shores, ShoreLink{link.to, link.from});
			}));
			for (std::size_t chunk = 0; chunk < kChunks; ++chunk) {
				const auto nearOnes = [&](Links links) {
					std::erase_if(links, [&](const ShoreLink& link) {
						const Point from = ground.flat(link.from);
						const Point to = ground.flat(link.to);
						return !lineIsNear(from, from, ground.outlines[chunk], kPastBorder) &&
							   !lineIsNear(to, to, ground.outlines[chunk], kPastBorder);
					});
					return links;
				};
				Links theirs;
				for (std::size_t other = 0; other < kChunks; ++other) {
					if (other != chunk) {
						theirs.insert(theirs.end(), whole[other].shores.begin(), whole[other].shores.end());
					}
				}
				std::ranges::sort(theirs);
				theirs = nearOnes(theirs);
				Links seen =
					outlineFrom(ground, water, patches, chunk, kPastBorder + kThinningLookMeters + kWaterGatherMeters, random).shoresBeyond;
				// Shores outside all three chunks are nobody's here.
				std::erase_if(seen, [&](const ShoreLink& link) {
					const Point middle = (ground.flat(link.from) + ground.flat(link.to)) / 2.0;
					return !std::ranges::binary_search(shores, link) && std::ranges::none_of(ground.outlines, [&](const Loop& outline) {
						return inside(middle, {outline}) && !lineIsNear(middle, middle, outline, 0.01);
					});
				});
				ASSERT_EQ(nearOnes(seen), theirs) << "chunk " << chunk;
				tally.beyond += theirs.size();
			}

			// Nothing crosses, borders included, cut where the shores meet them.
			std::vector<GroundLine> lines;
			for (const GroundPatch& patch : patches) {
				for (const std::vector<Place>& loop : patch.loops) {
					for (std::size_t i = 0; i < loop.size(); ++i) {
						lines.push_back({loop[i], loop[(i + 1) % loop.size()], 0});
					}
				}
			}
			for (const GroundPatch& chunk : ground.chunks) {
				const std::vector<Place>& loop = chunk.loops.front();
				for (std::size_t i = 0; i < loop.size(); ++i) {
					lines.push_back({loop[i], loop[(i + 1) % loop.size()], 1});
				}
			}
			const CutLines cut = cutLines(ground.planet, lines);
			for (const ShoreLink& link : shores) {
				drawn.push_back({std::min(link.from, link.to), std::max(link.from, link.to)});
			}
			for (const CutLink& link : cut.links) {
				if (cut.sourcesOf(link).back().line == 1) {
					drawn.push_back({link.from, link.to});
				}
			}
			ASSERT_EQ(crossings(ground, drawn), 0);

			for (std::size_t chunk = 0; chunk < kChunks; ++chunk) {
				ASSERT_TRUE(closes(whole[chunk].shores, whole[chunk].coveredBorder)) << "chunk " << chunk;
				double area = 0.0;
				double length = 0.0;
				for (const Links& links : {whole[chunk].shores, whole[chunk].coveredBorder}) {
					for (const ShoreLink& link : links) {
						const Point from = ground.flat(link.from);
						const Point to = ground.flat(link.to);
						area += cross(from, to) / 2.0;
						length += glm::distance(from, to);
					}
				}
				const double allowed = length * (kShoreToleranceMeters + 0.0018) + 0.02;
				const double off = std::abs(area - coveredArea(water, ground.outlines[chunk]));
				ASSERT_LE(off, allowed) << "chunk " << chunk << " has " << area;
				tally.worstArea = std::max(tally.worstArea, off / allowed);
			}
			++tally.scenes;
			tally.asCut += cut.links.size();
			tally.thinned += shores.size();
		}

		void checkScenes(std::size_t firstScene, std::size_t scenesAtOnce) {
			const std::vector<Scene> all = scenes();
			Tally					 tally;
			std::uint64_t			 seed = 0;
			std::size_t				 turn = 0;
			for (const Planet& planet : threeSizes()) {
				for (const Spot& site : sites(planet)) {
					const Ground ground(planet, site);
					// By turns on the corner of the three chunks, on a row, and on a side.
					const std::array<Point, 3> middles{{{0.0, 0.0}, {-17.0, rowNorth(0.0, -17.0)}, {0.0, 19.0}}};
					for (std::size_t scene = firstScene; scene < firstScene + scenesAtOnce; ++scene) {
						const Point		at = middles[turn++ / scenesAtOnce % middles.size()];
						std::mt19937_64 random(++seed);
						Water			water;
						all[scene].layOut(at, random, water);
						SCOPED_TRACE(
							all[scene].name + " at " + std::to_string(at.x) + ", " + std::to_string(at.y) + ", latitude " +
							std::to_string(site.latitude) + ", radius " + std::to_string(planet.radiusMillimeters())
						);
						check(ground, water, random, tally);
						if (::testing::Test::HasFatalFailure()) {
							return;
						}
					}
				}
			}
			EXPECT_GT(tally.beyond, 1'000);
			std::printf(
				"%zu scenes, %zu patches left out, %zu links cut, %zu shores, %zu compared past a border, area off by %.2f of the limit\n",
				tally.scenes,
				tally.leftOut,
				tally.asCut,
				tally.thinned,
				tally.beyond,
				tally.worstArea
			);
		}

		TEST(GlobeWaterOutline, RiversAndPondsJoin) {
			checkScenes(0, 2);
		}
		TEST(GlobeWaterOutline, MouthsAndThreeRivers) {
			checkScenes(2, 2);
		}
		TEST(GlobeWaterOutline, IslandsAndBanksAHairApart) {
			checkScenes(4, 2);
		}
		TEST(GlobeWaterOutline, BanksAlongBordersAndCrowds) {
			checkScenes(6, 2);
		}
		TEST(GlobeWaterOutline, PuddlesSmallerThanTheTolerance) {
			checkScenes(8, 1);
		}
		TEST(GlobeWaterOutline, TheGamesOwnRivers) {
			checkScenes(9, 2);
		}

	} // namespace
} // namespace geometry::globe
