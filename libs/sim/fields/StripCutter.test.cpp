#include "StripCutter.h"

#include "FieldStore.h"
#include "WorkedGround.h"

#include <boolean/RingBoolean.h>
#include <construction/ConstructionPoints.test.h>

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <numbers>
#include <random>
#include <set>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

namespace fields {
	namespace {

		using geometry::RegionPolygon;
		using geometry::Ring;
		using geometry::Vec2i64;
		using Ground = std::vector<RegionPolygon>;

		constexpr StripSize kSize{};

		struct Shape {
			std::string name;
			Ring		ring;
		};

		// Bends in and out all the way round, 0.2 m or so between corners.
		Ring blob(int corners, double radiusMillimeters) {
			Ring ring;
			for (int corner = 0; corner < corners; ++corner) {
				const double turn = 2.0 * std::numbers::pi * corner / corners;
				const double radius = radiusMillimeters * (1.0 + 0.2 * std::sin(3.0 * turn) + 0.05 * std::sin(17.0 * turn));
				ring.push_back({std::llround(radius * std::cos(turn)), std::llround(radius * std::sin(turn))});
			}
			return ring;
		}

		const std::vector<Shape>& shapes() {
			static const std::vector<Shape> all{
				{"rectangle", {{0, 0}, {17'300, 0}, {17'300, 9400}, {0, 9400}}},
				{"U", {{0, 0}, {24'000, 0}, {24'000, 15'000}, {17'000, 15'000}, {17'000, 4300}, {6200, 4300}, {6200, 15'000}, {0, 15'000}}},
				{"notch", {{0, 0}, {12'000, 0}, {12'600, 400}, {13'200, 0}, {21'000, 0}, {21'000, 8000}, {0, 8000}}},
				{"blob", blob(1000, 25'000.0)},
			};
			return all;
		}

		double areaOf(const Ground& ground) {
			double area = 0.0;
			for (const RegionPolygon& polygon : ground) {
				area += geometry::regionAreaSquareMeters(polygon);
			}
			return area;
		}

		double perimeterMeters(const Ground& ground) {
			double millimeters = 0.0;
			for (const RegionPolygon& polygon : ground) {
				for (const Ring& ring : geometry::RegionRings(polygon)) {
					for (std::size_t corner = 0; corner < ring.size(); ++corner) {
						const Vec2i64 run = ring[(corner + 1) % ring.size()] - ring[corner];
						millimeters += std::hypot(static_cast<double>(run.x), static_cast<double>(run.y));
					}
				}
			}
			return millimeters / 1000.0;
		}

		// What a millimetre of rounding on every edge comes to.
		double roundingOf(const Ground& ground) {
			return 0.001 * perimeterMeters(ground);
		}

		std::vector<Ring> ringsOf(const Ground& ground) {
			std::vector<Ring> rings;
			for (const RegionPolygon& polygon : ground) {
				rings.push_back(polygon.outer);
				rings.insert(rings.end(), polygon.holes.begin(), polygon.holes.end());
			}
			return rings;
		}

		Ground outlineInRows(const Field& field) {
			return {movedToRows({.frame = field.frame, .origin = {}, .rowMillidegrees = 0}, axesOf(field), field.ring).value()};
		}

		// The field less the worked ground, by no strips.
		Ground unworked(const Field& field, const WorkedGround& worked) {
			std::vector<std::vector<Ring>> groups{ringsOf(outlineInRows(field)), {}};
			for (const GroundPatch& patch : worked.patches()) {
				for (const RegionPolygon& polygon : patch.ground) {
					const std::vector<Ring> rings = ringsOf({movedToRows(patch.rows, axesOf(field), polygon).value()});
					groups[1].insert(groups[1].end(), rings.begin(), rings.end());
				}
			}
			groups = geometry::snapRounded(std::move(groups));
			return geometry::regionOfFills({groups[0]}, {groups[1]});
		}

		bool allTooSmall(const Ground& ground) {
			return std::ranges::all_of(ground, [](const RegionPolygon& polygon) { return tooSmallToWork(polygon); });
		}

		std::vector<StripKey> keysOf(const Field& field, const StripCutter& cutter) {
			std::vector<StripKey> keys;
			const IndexRange	  bands = cutter.bands();
			for (std::int32_t band = bands.first; band < bands.end; ++band) {
				const IndexRange segments = cutter.segments(band);
				for (std::int32_t segment = segments.first; segment < segments.end; ++segment) {
					keys.push_back(
						{.field = field.entity,
						 .rowMillidegrees = field.rowMillidegrees,
						 .band = band,
						 .segment = fields::segmentNumber(segment)}
					);
				}
			}
			return keys;
		}

		std::pair<std::int64_t, std::int64_t> alongRow(const Ground& ground) {
			std::int64_t low = ground.front().outer.front().x;
			std::int64_t high = low;
			for (const RegionPolygon& polygon : ground) {
				for (const Vec2i64& corner : polygon.outer) {
					low = std::min(low, corner.x);
					high = std::max(high, corner.x);
				}
			}
			return {low, high};
		}

		// The corners at one place along the row.
		std::set<std::int64_t> cornersAt(const Ground& ground, std::int64_t along) {
			std::set<std::int64_t> across;
			for (const Ring& ring : ringsOf(ground)) {
				for (const Vec2i64& corner : ring) {
					if (corner.x == along) {
						across.insert(corner.y);
					}
				}
			}
			return across;
		}

		class StripCutterTest : public ::testing::Test {
		  protected:
			Field fieldOf(Ring ring, std::int32_t rowMillidegrees) const {
				return {.frame = frame, .ring = std::move(ring), .rowMillidegrees = rowMillidegrees, .entity = 7};
			}

			const world::Frame frame = world::Frame::at(construction::test::buildableAt(world::test::testPlace()));
		};

		TEST_F(StripCutterTest, StripsCoverTheFieldOnce) {
			for (const Shape& shape : shapes()) {
				for (std::int32_t angle = 0; angle < 24; ++angle) {
					SCOPED_TRACE(shape.name + " at " + std::to_string(angle));
					const Field		   field = fieldOf(shape.ring, angle * 7'500 + (angle % 3) * 137);
					WorkedGround	   worked;
					const StripCutter  cutter(field, worked, kSize);
					Ground			   all;
					for (const StripKey& key : keysOf(field, cutter)) {
						const Ground open = cutter.open(key);
						all.insert(all.end(), open.begin(), open.end());
					}
					worked.join(axesOf(field), all);
					const Ground& joined = worked.patches().front().ground;
					EXPECT_NEAR(areaOf(all), areaOf(joined), roundingOf(all)) << "worked twice";
					EXPECT_TRUE(allTooSmall(unworked(field, worked))) << "skipped";
					EXPECT_LE(areaOf(joined), areaOf(outlineInRows(field)) + roundingOf(joined)) << "outside";
				}
			}
		}

		TEST_F(StripCutterTest, ARectangleHasNoSliversAtItsSides) {
			for (int angle = 0; angle < 360; angle += 7) {
				for (const Vec2i64 corner : {Vec2i64{0, 0}, Vec2i64{60'000, -40'003}}) {
					SCOPED_TRACE(angle);
					const double turn = angle * std::numbers::pi / 180.0;
					const auto	 at = [&](double along, double across) {
						  return corner + Vec2i64{
											  std::llround(along * std::cos(turn) - across * std::sin(turn)),
											  std::llround(along * std::sin(turn) + across * std::cos(turn))
										  };
					};
					const Field		   field = fieldOf({at(0, 0), at(20'000, 0), at(20'000, 10'000), at(0, 10'000)}, angle % 180 * 1000);
					const WorkedGround nothing;
					const StripCutter  cutter(field, nothing, kSize);
					std::size_t		   strips = 0;
					for (const StripKey& key : keysOf(field, cutter)) {
						const Ground open = cutter.open(key);
						if (!open.empty()) {
							++strips;
							ASSERT_EQ(open.size(), 1U);
							EXPECT_NEAR(areaOf(open), 10.0, 0.03);
						}
					}
					EXPECT_EQ(strips, 20U);
				}
			}
		}

		// Without it ground under a trunk is worked, or what lies in one half metre keeps the rest of the strip from being worked.
		TEST_F(StripCutterTest, ClosedHalfMetresAndTheRestMakeTheStrip) {
			for (const Shape& shape : shapes()) {
				SCOPED_TRACE(shape.name);
				const Field		   field = fieldOf(shape.ring, 33'333);
				const WorkedGround nothing;
				const StripCutter  cutter(field, nothing, kSize);
				for (const StripKey& key : keysOf(field, cutter)) {
					SCOPED_TRACE("band " + std::to_string(key.band) + ", segment " + std::to_string(key.segment));
					const Ground whole = cutter.open(key);
					for (const std::uint64_t closed : {0x1ULL, 0x80000ULL, 0x00400ULL, 0xA5A5AULL}) {
						const Ground open = cutter.open(key, closed);
						for (const RegionPolygon& piece : open) {
							const auto [low, high] = alongRow({piece});
							for (std::int64_t halfMetre = 0; halfMetre < 20; ++halfMetre) {
								const std::int64_t from = key.segment * kSize.lengthMm + halfMetre * kHalfMetreMm;
								EXPECT_TRUE((closed >> halfMetre & 1U) == 0 || high <= from || low >= from + kHalfMetreMm) << halfMetre;
							}
						}
						// Each of up to ten cuts may leave a piece too small to work, and a strip too thin to work have one that isn't.
						EXPECT_NEAR(areaOf(open) + areaOf(cutter.open(key, ~closed)), areaOf(whole), 0.2 + roundingOf(whole));
					}
					EXPECT_TRUE(cutter.open(key, 0xFFFFFULL).empty());
				}
			}
		}

		// Without it ground is worked under part of a body, or kept from work where nothing is.
		TEST_F(StripCutterTest, AnOutlineClosesTheHalfMetresItLiesOver) {
			const Field		   field = fieldOf({{0, 0}, {20'000, 0}, {20'000, 3000}, {0, 3000}}, 0);
			const WorkedGround nothing;
			const StripCutter  cutter(field, nothing, kSize);
			using Closed = std::vector<std::tuple<int, int, std::uint64_t>>; // band, segment, half metres
			const auto closedBy = [&field](const Ring& outline) {
				Closed closed;
				for (const ClosedStrip& each : fields::closedBy(field.entity, 0, kSize, outline)) {
					closed.emplace_back(each.key.band, each.key.segment, each.halfMetres);
				}
				return closed;
			};
			EXPECT_EQ(closedBy({{100, 200}, {400, 200}, {400, 800}, {100, 800}}), Closed({{0, 0, 0b1}}));
			EXPECT_EQ(closedBy({{500, 0}, {1000, 0}, {1000, 1000}, {500, 1000}}), Closed({{0, 0, 0b10}})) << "flush all round";
			EXPECT_EQ(
				closedBy({{9700, 900}, {10'600, 900}, {10'600, 1100}, {9700, 1100}}),
				Closed({{0, 0, 0x80000}, {0, 1, 0b11}, {1, 0, 0x80000}, {1, 1, 0b11}})
			) << "over the corner of four";
			EXPECT_EQ(closedBy({{0, 0}, {3000, 0}, {3000, 3000}, {0, 3000}}), Closed({{0, 0, 0x3F}, {1, 0, 0x3F}, {2, 0, 0x3F}}))
				<< "the middle, which no edge comes into, too";
			EXPECT_EQ(
				closedBy({{0, 0}, {2500, 0}, {2500, 3000}, {2000, 3000}, {2000, 1000}, {500, 1000}, {500, 3000}, {0, 3000}}),
				Closed({{0, 0, 0b11111}, {1, 0, 0b10001}, {2, 0, 0b10001}})
			) << "open between its arms";
			EXPECT_EQ(closedBy({{750, 900}, {1750, 1900}, {750, 2900}, {-250, 1900}}).size(), 5U) << "a tip in band 0 and two in the segment before";
			EXPECT_EQ(closedBy({{3200, 500}}), Closed({{0, 0, 0b1000000}}));
			EXPECT_EQ(closedBy({{10'000, 1000}}), Closed({{1, 1, 0b1}})) << "on the corner of four";

			const StripKey log = fields::closedBy(field.entity, 0, kSize, {{3200, 500}}).front().key;
			EXPECT_NEAR(areaOf(cutter.open(log, 0b1000000)), 9.5, 1e-9);
		}

		// Without it work on a strip beside a trunk goes on under it, for a cut from a piece's end used to run on to the strip's.
		TEST_F(StripCutterTest, WorkFromAPiecesEndStaysOffClosedGround) {
			// The first ends 3.3 m along, partway through a half metre.
			for (const std::int64_t length : {std::int64_t{3300}, std::int64_t{10'000}}) {
				const Field		   field = fieldOf({{0, 0}, {length, 0}, {length, 1000}, {0, 1000}}, 0);
				const WorkedGround nothing;
				const StripCutter  cutter(field, nothing, kSize);
				const StripKey	   key{.field = field.entity, .rowMillidegrees = 0, .band = 0, .segment = 0};
				const Ground	   open = cutter.open(key, 0b10); // from 0.5 to 1 m
				ASSERT_EQ(open.size(), 2U);
				const double lengthMeters = static_cast<double>(length) / 1000.0;
				const auto&	 after = alongRow({open[0]}).first == 0 ? open[1] : open[0];
				EXPECT_NEAR(areaOf(cutter.openBetween(key, after, 1000, 2000)), 1.0, 1e-9);
				EXPECT_NEAR(areaOf(cutter.openBetween(key, after, 1000, length)), lengthMeters - 1.0, 1e-9);
				EXPECT_NEAR(areaOf(cutter.openBetween(key, after, length, 2000)), lengthMeters - 2.0, 1e-9);
				EXPECT_NEAR(areaOf(cutter.openBetween(key, after, length, 1000)), lengthMeters - 1.0, 1e-9);
			}
		}

		// Without it a change cuts strips it has nothing to do with, or misses one it lies on.
		TEST_F(StripCutterTest, ABoxTouchesTheStripsItLiesOver) {
			std::mt19937						  random(5);
			std::uniform_int_distribution<int>	  place(-30'000, 30'000);
			std::uniform_int_distribution<int>	  length(0, 12'000);
			for (const Shape& shape : shapes()) {
				SCOPED_TRACE(shape.name);
				const Field					field = fieldOf(shape.ring, 33'333);
				const WorkedGround			nothing;
				const StripCutter			cutter(field, nothing, kSize);
				const std::vector<StripKey> all = keysOf(field, cutter);
				for (int round = 0; round < 50; ++round) {
					const Vec2i64			low{place(random), place(random)};
					const Vec2i64			high = low + Vec2i64{1 + length(random), 1 + length(random)};
					std::vector<StripKey>	expected;
					std::ranges::copy_if(all, std::back_inserter(expected), [&](const StripKey& key) {
						const Vec2i64 start{key.segment * kSize.lengthMm, key.band * kSize.widthMm};
						return start.x < high.x && start.x + kSize.lengthMm > low.x && start.y < high.y && start.y + kSize.widthMm > low.y;
					});
					EXPECT_EQ(cutter.keysTouching(boxOf({low, high})), expected);
				}
				const StripKey& middle = all[all.size() / 2];
				const Vec2i64	start{middle.segment * kSize.lengthMm, middle.band * kSize.widthMm};
				EXPECT_EQ(cutter.keysTouching(boxOf({start, start + Vec2i64{kSize.lengthMm, kSize.widthMm}})), std::vector({middle})) << "one it borders";
			}
		}

		TEST_F(StripCutterTest, AStripIsTheSameWhateverElseIsWorked) {
			for (const Shape& shape : shapes()) {
				SCOPED_TRACE(shape.name);
				const Field					 field = fieldOf(shape.ring, 33'333);
				const WorkedGround			 nothing;
				const StripCutter			 cutter(field, nothing, kSize);
				const std::vector<StripKey>	 keys = keysOf(field, cutter);
				for (std::size_t held = 0; held < keys.size(); held += 7) {
					const Ground open = cutter.open(keys[held]);
					WorkedGround others;
					Ground		 round;
					for (std::size_t other = 0; other < keys.size(); ++other) {
						if (other != held) {
							std::ranges::move(cutter.open(keys[other]), std::back_inserter(round));
						}
					}
					others.join(axesOf(field), round);
					const Ground after = StripCutter(field, others, kSize).open(keys[held]);
					ASSERT_EQ(after.size(), open.size());
					for (std::size_t piece = 0; piece < open.size(); ++piece) {
						EXPECT_EQ(std::set(after[piece].outer.begin(), after[piece].outer.end()), std::set(open[piece].outer.begin(), open[piece].outer.end()));
					}
				}
			}
		}

		TEST_F(StripCutterTest, WorkGoesOnFromWhereItStopped) {
			// Its long sides aren't along the rows, so most stops fall on slanted edges.
			for (const Ring& ring : {Ring{{0, 0}, {30'000, 1700}, {29'000, 4200}, {500, 3900}}, Ring{{0, 0}, {20'000, 7279}, {17'000, 15'500}, {-3000, 8200}}}) {
				const Field		   field = fieldOf(ring, 0);
				const WorkedGround nothing;
				const StripCutter  cutter(field, nothing, kSize);
				int				   stops = 0;
				for (const StripKey& key : keysOf(field, cutter)) {
					SCOPED_TRACE("band " + std::to_string(key.band) + ", segment " + std::to_string(key.segment));
					const Ground open = cutter.open(key);
					if (open.empty()) {
						continue;
					}
					ASSERT_EQ(open.size(), 1U);
					const auto [low, high] = alongRow(open);
					for (const bool forward : {true, false}) {
						const std::int64_t from = forward ? low : high;
						const std::int64_t end = forward ? high : low;
						for (std::int64_t stop = low + 337; stop < high; stop += 1103) {
							const Ground done = cutter.openBetween(key, open.front(), from, stop);
							WorkedGround worked;
							worked.join(axesOf(field), done);
							const Ground rest = StripCutter(field, worked, kSize).open(key);
							EXPECT_LE(areaOf(done) + areaOf(rest), areaOf(open) + roundingOf(open));
							EXPECT_TRUE(allTooSmall(geometry::regionOfFills({ringsOf(open)}, {ringsOf(done), ringsOf(rest)})));
							if (!rest.empty() && !done.empty()) {
								const auto [doneLow, doneHigh] = alongRow(done);
								const auto [restLow, restHigh] = alongRow(rest);
								EXPECT_NEAR(static_cast<double>(forward ? doneHigh : doneLow), static_cast<double>(stop), 20.0);
								EXPECT_EQ(forward ? restLow : restHigh, forward ? doneHigh : doneLow) << "back over worked ground";
								EXPECT_EQ(cornersAt(done, stop), cornersAt(rest, stop));
								++stops;
							}
						}
						EXPECT_TRUE(cutter.openBetween(key, open.front(), from, forward ? from + 19 : from - 19).empty());
						EXPECT_NEAR(areaOf(cutter.openBetween(key, open.front(), from, forward ? end - 15 : end + 15)), areaOf(open), 1e-9)
							<< "crumbs left behind";
					}
				}
				EXPECT_GT(stops, 100);
			}
		}

		TEST_F(StripCutterTest, AStopMovesToACornerNoFurtherThanTwoCentimetres) {
			const Field		   field = fieldOf({{0, 0}, {5000, 0}, {5000, 1000}, {0, 1000}}, 0);
			const WorkedGround nothing;
			const StripCutter  cutter(field, nothing, kSize);
			const StripKey	   key{.field = field.entity, .rowMillidegrees = 0, .band = 0, .segment = 0};
			const Ground	   open = cutter.open(key);
			ASSERT_EQ(open.size(), 1U);
			EXPECT_TRUE(cutter.openBetween(key, open.front(), 0, 20).empty());
			EXPECT_NEAR(areaOf(cutter.openBetween(key, open.front(), 0, 21)), 0.021, 1e-9);
			EXPECT_NEAR(areaOf(cutter.openBetween(key, open.front(), 0, 4979)), 4.979, 1e-9);
			EXPECT_NEAR(areaOf(cutter.openBetween(key, open.front(), 0, 4980)), 5.0, 1e-9);
		}

		// Two ends joined by a neck half a centimetre wide: on the neck, what is done is thin on average.
		TEST_F(StripCutterTest, WorkNeverShrinksAsTheStopMovesOn) {
			const Field field = fieldOf(
				{{0, 0}, {200, 0}, {200, 500}, {9000, 500}, {9000, 0}, {10'000, 0}, {10'000, 1000}, {9000, 1000}, {9000, 505}, {200, 505}, {200, 1000}, {0, 1000}},
				0
			);
			const WorkedGround nothing;
			const StripCutter  cutter(field, nothing, kSize);
			const StripKey	   key{.field = field.entity, .rowMillidegrees = 0, .band = 0, .segment = 0};
			const Ground	   open = cutter.open(key);
			ASSERT_EQ(open.size(), 1U);
			double before = 0.0;
			for (std::int64_t stop = 100; stop <= 10'000; stop += 100) {
				const double done = areaOf(cutter.openBetween(key, open.front(), 0, stop));
				EXPECT_GT(done, before) << stop;
				before = done;
			}
		}

		TEST_F(StripCutterTest, WorkOnOnePieceLeavesTheOneBesideIt) {
			// A slot along the rows, so that a strip has two pieces side by side.
			const Field field = fieldOf({{0, 0}, {15'000, 0}, {15'000, 1000}, {0, 1000}, {0, 600}, {12'000, 600}, {12'000, 400}, {0, 400}}, 0);
			const WorkedGround nothing;
			const StripCutter  cutter(field, nothing, kSize);
			const StripKey	   key{.field = field.entity, .rowMillidegrees = 0, .band = 0, .segment = 0};
			const Ground	   open = cutter.open(key);
			ASSERT_EQ(open.size(), 2U);
			for (const RegionPolygon& piece : open) {
				const Ground done = cutter.openBetween(key, piece, 0, 5000);
				ASSERT_EQ(done.size(), 1U);
				EXPECT_NEAR(areaOf(done), 2.0, 1e-9);
				EXPECT_TRUE(geometry::regionOfFills({ringsOf(done)}, {ringsOf({piece})}).empty());
			}
		}

		TEST_F(StripCutterTest, AFieldWorkedInAnyOrderEndsAsOneOutline) {
			struct Order {
				std::int32_t rowMillidegrees = 0;
				unsigned	 seed = 0;
			};
			for (const Shape& shape : shapes()) {
				// Simplified as any outline is, and not by simplifyWorked, the notch in the first order and the U in the second end
				// in two pieces.
				for (const Order& order : {Order{33'333, 3}, Order{71'000, 21}, Order{12'345, 1}}) {
					SCOPED_TRACE(shape.name + " at " + std::to_string(order.rowMillidegrees));
					std::mt19937		  random(order.seed);
					const Field			  field = fieldOf(shape.ring, order.rowMillidegrees);
					WorkedGround		  worked;
					std::vector<StripKey> left = keysOf(field, StripCutter(field, worked, kSize));
					while (!left.empty()) {
						std::swap(left[random() % left.size()], left.back());
						const StripCutter cutter(field, worked, kSize);
						const Ground	  open = cutter.open(left.back());
						if (open.empty()) {
							left.pop_back();
							continue;
						}
						const auto [low, high] = alongRow({open.front()});
						const std::int64_t length = 500 + static_cast<std::int64_t>(random() % 9500);
						worked.join(
							axesOf(field),
							random() % 2 == 0 ? cutter.openBetween(left.back(), open.front(), low, std::min(low + length, high))
											  : cutter.openBetween(left.back(), open.front(), high, std::max(high - length, low))
						);
					}
					ASSERT_EQ(worked.patches().size(), 1U);
					const Ground& ground = worked.patches().front().ground;
					ASSERT_EQ(ground.size(), 1U);
					EXPECT_TRUE(ground.front().holes.empty());
					// Every metre of slanted outline has a strip's corner or a stop on it, rounded, and few of them may be kept.
					EXPECT_LE(
						static_cast<double>(ground.front().outer.size()), static_cast<double>(shape.ring.size()) + perimeterMeters(ground) / 10.0
					);
					EXPECT_TRUE(allTooSmall(unworked(field, worked)));
				}
			}
		}

		// Star-shaped, with deep notches that leave thin necks, and every stretch a few centimetres to half a metre long.
		TEST_F(StripCutterTest, StripsWorkedInManyShortStopsLeaveNothingOpenAndNoCrumbs) {
			std::mt19937 random(1886);
			for (int shape = 0; shape < 20; ++shape) {
				const int	 corners = 6 + static_cast<int>(random() % 9);
				Ring		 ring;
				for (int corner = 0; corner < corners; ++corner) {
					const double turn = 2.0 * std::numbers::pi * corner / corners;
					const double radius = random() % 4 == 0 ? 40.0 + static_cast<double>(random() % 160) : 1000.0 + static_cast<double>(random() % 2500);
					ring.push_back({std::llround(radius * std::cos(turn)), std::llround(radius * std::sin(turn))});
				}
				const Field	 field = fieldOf(ring, static_cast<std::int32_t>(random() % 180'000));
				WorkedGround worked;
				for (const StripKey& key : keysOf(field, StripCutter(field, worked, kSize))) {
					SCOPED_TRACE("field " + std::to_string(shape) + ", band " + std::to_string(key.band) + ", segment " + std::to_string(key.segment));
					while (true) {
						const StripCutter cutter(field, worked, kSize);
						const Ground	  open = cutter.open(key);
						if (open.empty()) {
							break;
						}
						const auto [low, high] = alongRow({open.front()});
						const std::int64_t stretch = 45 + static_cast<std::int64_t>(random() % 450);
						const bool		   forward = random() % 2 == 0;
						// A tip less than a millimetre wide is no ground yet, and whoever works it goes on.
						Ground done;
						for (std::int64_t length = stretch; done.empty(); length += stretch) {
							done = forward ? cutter.openBetween(key, open.front(), low, std::min(low + length, high))
										   : cutter.openBetween(key, open.front(), high, std::max(high - length, low));
							ASSERT_TRUE(!done.empty() || length < high - low) << "nothing for the whole of it";
						}
						worked.join(axesOf(field), done);
					}
				}
				const StripCutter cutter(field, worked, kSize);
				for (const StripKey& key : keysOf(field, cutter)) {
					EXPECT_TRUE(cutter.open(key).empty()) << "field " << shape;
				}
				for (const GroundPatch& patch : worked.patches()) {
					for (const RegionPolygon& polygon : patch.ground) {
						EXPECT_FALSE(tooSmallToWork(polygon)) << "field " << shape;
						EXPECT_TRUE(polygon.holes.empty()) << "field " << shape;
					}
				}
			}
		}

		TEST_F(StripCutterTest, WorkedGroundNeverShrinksOrCreepsOutOfTheField) {
			std::mt19937 random(8);
			Field		 field = fieldOf(blob(300, 14'000.0), 0);
			WorkedGround worked;
			double		 before = 0.0;
			for (int round = 0; round < 200; ++round) {
				field.rowMillidegrees = static_cast<std::int32_t>(random() % 6) * 29'217;
				const StripCutter			cutter(field, worked, kSize);
				const std::vector<StripKey> keys = keysOf(field, cutter);
				const StripKey				key = keys[random() % keys.size()];
				for (const RegionPolygon& piece : cutter.open(key)) {
					const auto [low, high] = alongRow({piece});
					worked.join(
						axesOf(field), cutter.openBetween(key, piece, low, low + (high - low) * static_cast<std::int64_t>(1 + random() % 4) / 4)
					);
				}

				double area = 0.0;
				for (const GroundPatch& patch : worked.patches()) {
					const Ground outline{movedToRows(axesOf(field), patch.rows, outlineInRows(field).front()).value()};
					area += areaOf(patch.ground);
					for (const Ring& ring : ringsOf(patch.ground)) {
						for (const Vec2i64& corner : ring) {
							ASSERT_TRUE(
								geometry::pointInRegion(corner, outline.front()) != geometry::PointInPolygon::Outside ||
								geometry::vertexTouchesRegion(corner, outline.front(), 5)
							) << "round "
							  << round;
						}
					}
				}
				ASSERT_GE(area, before - 0.002) << "round " << round;
				before = area;
			}
			const Ground outline = outlineInRows(field);
			EXPECT_LE(before, areaOf(outline) + roundingOf(outline));
			EXPECT_GT(before, 0.5 * areaOf(outline));
		}

		TEST_F(StripCutterTest, GroundWorkedAnotherWayIsNotOpenAgain) {
			const Field	 first = fieldOf(shapes()[1].ring, 20'000);
			WorkedGround worked;
			const auto	 work = [&worked](const Field& field, std::size_t every) {
				 const StripCutter			 cutter(field, worked, kSize);
				 const std::vector<StripKey> keys = keysOf(field, cutter);
				 double						 opened = 0.0;
				 Ground						 all;
				 for (std::size_t at = 0; at < keys.size(); at += every) {
					 const Ground open = cutter.open(keys[at]);
					 all.insert(all.end(), open.begin(), open.end());
					 opened += areaOf(open);
				 }
				 worked.join(axesOf(field), all);
				 return opened;
			};
			work(first, 2);
			ASSERT_EQ(worked.patches().size(), 1U);
			const Ground half = worked.patches().front().ground;

			// The rows are turned, with half the field done.
			Field turned = first;
			turned.rowMillidegrees = 81'000;
			EXPECT_TRUE(StripCutter(turned, worked, kSize).open(keysOf(first, StripCutter(first, {}, kSize)).front()).empty()) << "an old key";
			const Ground left = unworked(turned, worked);
			EXPECT_NEAR(work(turned, 1), areaOf(left), 0.02 * perimeterMeters(left));
			EXPECT_TRUE(allTooSmall(unworked(turned, worked)));
			ASSERT_EQ(worked.patches().size(), 2U);
			EXPECT_EQ(worked.patches().front().ground, half);

			// It is removed, and another drawn over part of its ground, in a frame of its own.
			const world::Frame other = world::Frame::at(frame.point(Vec2i64{60'000, 45'000}));
			Field			   second{.frame = other, .rowMillidegrees = 141'500, .entity = 8};
			second.ring = other.millimeters(frame.ring({{3000, 3000}, {30'000, 6000}, {27'000, 22'000}, {-2000, 18'000}}));
			const Ground free = unworked(second, worked);
			ASSERT_LT(areaOf(free), areaOf(outlineInRows(second)) - 50.0);
			EXPECT_NEAR(work(second, 1), areaOf(free), 0.02 * perimeterMeters(free));
			EXPECT_TRUE(allTooSmall(unworked(second, worked)));
			ASSERT_EQ(worked.patches().size(), 3U);
			EXPECT_EQ(worked.patches().front().ground, half);
		}

		TEST_F(StripCutterTest, GroundIsMetAsFarAsTwoStructuresReach) {
			const world::Frame other = world::Frame::at(frame.point(Vec2i64{3'900'000, 0}));
			const Field		   field = fieldOf({{1'940'000, 0}, {1'960'000, 0}, {1'960'000, 5000}, {1'940'000, 5000}}, 0);
			Field			   wider{.frame = other, .rowMillidegrees = 0, .entity = 8};
			wider.ring = other.millimeters(frame.ring({{1'939'000, -1000}, {1'961'000, -1000}, {1'961'000, 6000}, {1'939'000, 6000}}));
			WorkedGround worked;
			worked.join(axesOf(wider), outlineInRows(wider));
			const StripCutter cutter(field, worked, kSize);
			for (const StripKey& key : keysOf(field, cutter)) {
				EXPECT_TRUE(cutter.open(key).empty()) << "band " << key.band << ", segment " << key.segment;
			}
		}

	} // namespace
} // namespace fields
