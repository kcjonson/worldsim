#include "PlacePredicates.h"

#include "PlaceSamples.test.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <vector>

using namespace geometry;
using namespace geometry::globe;
using namespace geometry::globe::testing;

namespace {

	BigInteger volume(const Place& a, const Place& b, const Place& c) {
		return dot(big(a), cross(big(b), big(c)));
	}

	Side exactSide(const Place& from, const Place& to, const Place& place) {
		const int sign = volume(from, to, place).sign();
		return sign > 0 ? Side::Left : (sign < 0 ? Side::Right : Side::On);
	}

	// The determinant with rows (place, R^2 + |place|^2), measured from the planet's centre.
	InCircle exactCircle(const Planet& planet, const Place& a, const Place& b, const Place& c, const Place& d) {
		const auto lift = [&planet](const Place& place) {
			return BigInteger(planet.radiusMillimeters()) * planet.radiusMillimeters() + dot(big(place), big(place));
		};
		const BigInteger sum =
			lift(b) * volume(a, c, d) + lift(d) * volume(a, b, c) - lift(a) * volume(b, c, d) - lift(c) * volume(a, b, d);
		return sum.sign() > 0 ? InCircle::Outside : (sum.sign() < 0 ? InCircle::Inside : InCircle::OnCircle);
	}

	Segment turned(const Segment& segment) {
		return {segment.end, segment.start};
	}

	Frame frameAt(const Planet& planet, const Spot& spot) {
		return Frame(planet, placeAtLatitudeLongitude(planet, spot.latitude, spot.longitude));
	}

} // namespace

TEST(GlobePredicates, SideMatchesUnlimitedWholeNumbers) {
	std::mt19937_64 random(1);
	for (const Planet& planet : planets()) {
		for (const Spot& spot : kSpots) {
			const Frame frame = frameAt(planet, spot);
			for (const double span : {0.006, 2.0, 1'000.0, 300'000.0}) {
				for (int i = 0; i < 40; ++i) {
					const Place a = placeNear(frame, random, span);
					const Place b = placeNear(frame, random, span);
					// Every other one as near to the line as a place can be.
					const double	 along = between(random, 0.0, 1.0);
					const glm::dvec2 onLine = frame.toMeters(a) * (1.0 - along) + frame.toMeters(b) * along;
					const Place		 c = i % 2 == 0 ? frame.toPlace(onLine) : placeNear(frame, random, span);
					ASSERT_EQ(sideOf(a, b, c), exactSide(a, b, c));
					ASSERT_EQ(sideOf(a, b, a), Side::On);
				}
			}
		}
		for (int i = 0; i < 500; ++i) {
			const Place a = placeAnywhere(planet, random);
			const Place b = placeAnywhere(planet, random);
			const Place c = placeAnywhere(planet, random);
			const Place d = placeAnywhere(planet, random);
			ASSERT_EQ(sideOf(a, b, c), exactSide(a, b, c));
			ASSERT_EQ(inCircle(planet, a, b, c, d), exactCircle(planet, a, b, c, d));
		}
	}
}

TEST(GlobePredicates, LeftIsLeftSeenFromAbove) {
	for (const Planet& planet : planets()) {
		for (const Spot& spot : kSpots) {
			const Frame	  frame = frameAt(planet, spot);
			const Vec2i64 from{-4000, 1000};
			const Vec2i64 to{9000, 1000};
			const Vec2i64 north{0, -3000};
			EXPECT_EQ(sideOf(frame.toPlace(from), frame.toPlace(to), frame.toPlace(north)), Side::Left);
			EXPECT_EQ(sideOf(frame.toPlace(to), frame.toPlace(from), frame.toPlace(north)), Side::Right);
			EXPECT_EQ(orientation(from, to, north), Orientation::Clockwise);
		}
	}
}

TEST(GlobePredicates, CircleMatchesUnlimitedWholeNumbers) {
	std::mt19937_64 random(2);
	for (const Planet& planet : planets()) {
		for (const Spot& spot : kSpots) {
			const Frame frame = frameAt(planet, spot);
			// 128 bits do up to 3 km, so 6 km is some of each and 500 km is all wide.
			for (const double span : {0.006, 2.0, 1'000.0, 6'000.0, 500'000.0}) {
				for (int i = 0; i < 24; ++i) {
					std::array<Place, 4> places;
					for (Place& place : places) {
						place = placeNear(frame, random, span);
					}
					if (i % 2 == 0) {
						// A rectangle's corners, which rounding leaves a hair off one circle.
						const glm::dvec2 half{between(random, 0.0, span / 2.0), between(random, 0.0, span / 2.0)};
						places = {
							frame.toPlace(-half),
							frame.toPlace(glm::dvec2{half.x, -half.y}),
							frame.toPlace(half),
							frame.toPlace(glm::dvec2{-half.x, half.y})
						};
					}
					const auto [a, b, c, d] = places;
					ASSERT_EQ(inCircle(planet, a, b, c, d), exactCircle(planet, a, b, c, d));
				}
			}
			const auto around = [&frame](double angle, double radius) {
				return frame.toPlace(glm::dvec2{std::cos(angle), -std::sin(angle)} * radius);
			};
			ASSERT_EQ(sideOf(around(0.0, 50.0), around(2.0, 50.0), around(4.0, 50.0)), Side::Left);
			ASSERT_EQ(inCircle(planet, around(0.0, 50.0), around(2.0, 50.0), around(4.0, 50.0), around(1.0, 49.99)), InCircle::Inside);
			ASSERT_EQ(inCircle(planet, around(0.0, 50.0), around(2.0, 50.0), around(4.0, 50.0), around(1.0, 50.01)), InCircle::Outside);
		}
	}
}

// Where 128 bits are fullest: all three as far off as they may be, on the largest planet, then one millimetre past it.
TEST(GlobePredicates, CircleIsRightAtTheEdgeOf128Bits) {
	const Planet planet(kLargestPlanetRadiusMillimeters);
	const Place	 place = placeAtLatitudeLongitude(planet, 35.264389682754654, 45.0);
	for (const std::int64_t span : {std::int64_t{3'000'000}, std::int64_t{3'000'001}}) {
		std::vector<Place> corners;
		for (const std::int64_t x : {-span, std::int64_t{0}, span}) {
			for (const std::int64_t y : {-span, std::int64_t{0}, span}) {
				for (const std::int64_t z : {-span, std::int64_t{0}, span}) {
					corners.push_back({place.x + x, place.y + y, place.z + z});
				}
			}
		}
		for (std::size_t a = 0; a < corners.size(); ++a) {
			for (std::size_t b = a + 1; b < corners.size(); ++b) {
				for (std::size_t c = b + 1; c < corners.size(); ++c) {
					ASSERT_EQ(
						inCircle(planet, corners[a], corners[b], corners[c], place),
						exactCircle(planet, corners[a], corners[b], corners[c], place)
					);
				}
			}
		}
	}
}

TEST(GlobePredicates, ACrossingIsOnePlaceHoweverItIsAsked) {
	std::mt19937_64 random(3);
	int				crossings = 0;
	for (const Planet& planet : planets()) {
		for (const Spot& spot : kSpots) {
			const Frame frame = frameAt(planet, spot);
			for (const double span : {0.006, 1.0, 500.0, 200'000.0}) {
				for (int i = 0; i < 30; ++i) {
					const Segment first{placeNear(frame, random, span), placeNear(frame, random, span)};
					const Segment second{placeNear(frame, random, span), placeNear(frame, random, span)};
					const auto	  met = intersectSegments(planet, first, second);
					const bool	  crosses =
						volume(second.start, second.end, first.start).sign() * volume(second.start, second.end, first.end).sign() < 0 &&
						volume(first.start, first.end, second.start).sign() * volume(first.start, first.end, second.end).sign() < 0;
					ASSERT_EQ(met.relation == SegmentRelation::ProperCrossing, crosses);
					if (!crosses) {
						continue;
					}
					++crossings;
					BigVector line = cross(cross(big(first.start), big(first.end)), cross(big(second.start), big(second.end)));
					if (dot(line, big(first.start)).sign() < 0) {
						line = {-line[0], -line[1], -line[2]};
					}
					const Place exact = exactPlaceToward(planet, line);
					ASSERT_EQ(met.point, exact);
					ASSERT_EQ(intersectSegments(planet, second, first).point, exact);
					ASSERT_EQ(intersectSegments(planet, turned(first), second).point, exact);
					ASSERT_EQ(intersectSegments(planet, turned(second), turned(first)).point, exact);
				}
			}
		}
	}
	EXPECT_GT(crossings, 1000);
}

TEST(GlobePredicates, SegmentsTouchOverlapAndMiss) {
	for (const Planet& planet : planets()) {
		const std::int64_t radius = planet.radiusMillimeters();
		// Along the equator every place is exactly on one line.
		const auto at = [&planet](std::int64_t y, std::int64_t z = 0) {
			return placeToward(planet, glm::i64vec3{planet.radiusMillimeters(), y, z});
		};
		const Segment equator{at(-9000), at(9000)};

		const auto touch = intersectSegments(planet, equator, {at(50), at(50, 700)});
		EXPECT_EQ(touch.relation, SegmentRelation::EndpointTouch);
		EXPECT_EQ(touch.point, at(50));
		EXPECT_EQ(intersectSegments(planet, equator, {at(9000), at(9500, 3)}).relation, SegmentRelation::EndpointTouch);
		EXPECT_EQ(intersectSegments(planet, equator, {at(9000), at(9500)}).relation, SegmentRelation::EndpointTouch);

		const auto overlap = intersectSegments(planet, equator, {at(12000), at(-20)});
		EXPECT_EQ(overlap.relation, SegmentRelation::CollinearOverlap);
		EXPECT_EQ(std::minmax(overlap.overlapStart, overlap.overlapEnd), std::minmax(at(-20), at(9000)));
		EXPECT_LT(overlap.overlapStart, overlap.overlapEnd);

		EXPECT_EQ(intersectSegments(planet, equator, {at(9001), at(12000)}).relation, SegmentRelation::Disjoint);
		EXPECT_EQ(intersectSegments(planet, equator, {at(50, 1), at(50, 700)}).relation, SegmentRelation::Disjoint);

		// The far side of the planet, on the same line or crossing it there.
		EXPECT_EQ(intersectSegments(planet, equator, {{-radius, 0, 0}, {0, radius, 0}}).relation, SegmentRelation::Disjoint);
		const Place farNorth = placeToward(planet, glm::i64vec3{-radius, 5, 800});
		const Place farSouth = placeToward(planet, glm::i64vec3{-radius, 5, -800});
		EXPECT_EQ(intersectSegments(planet, equator, {farNorth, farSouth}).relation, SegmentRelation::Disjoint);
		EXPECT_EQ(intersectSegments(planet, equator, {farSouth, farNorth}).relation, SegmentRelation::Disjoint);
	}
}

TEST(GlobePredicates, OrderAlongAnEdgeMatchesUnlimitedWholeNumbers) {
	std::mt19937_64 random(4);
	int				compared = 0;
	for (const Planet& planet : planets()) {
		for (const Spot& spot : kSpots) {
			const Frame frame = frameAt(planet, spot);
			for (const double span : {0.03, 128.0, 512.0, 200'000.0}) {
				for (int i = 0; i < 20; ++i) {
					const Segment		 edge{placeNear(frame, random, span), placeNear(frame, random, span)};
					std::vector<Segment> crossing;
					const Place			 hub = placeNear(frame, random, span);
					for (int k = 0; k < 40 && crossing.size() < 2; ++k) {
						// Half the pairs leave one place, so they cross the edge close together when it is near.
						const Segment segment{i % 2 == 0 ? hub : placeNear(frame, random, span), placeNear(frame, random, span)};
						if (intersectSegments(planet, edge, segment).relation == SegmentRelation::ProperCrossing) {
							crossing.push_back(segment);
						}
					}
					if (crossing.size() < 2) {
						continue;
					}
					++compared;
					const auto distance = [](const Segment& line, const Place& end) {
						return volume(line.start, line.end, end).size();
					};
					const auto& [first, second] = std::tie(crossing[0], crossing[1]);
					const int exact = (distance(first, edge.start) * distance(second, edge.end) -
									   distance(second, edge.start) * distance(first, edge.end))
										  .sign();
					const auto order = compareAlongEdge(edge, first, second);
					ASSERT_EQ(order < 0 ? -1 : (order > 0 ? 1 : 0), exact);
					ASSERT_EQ(compareAlongEdge(edge, second, first), 0 <=> order);
					ASSERT_EQ(compareAlongEdge(turned(edge), first, second), 0 <=> order);
					ASSERT_EQ(compareAlongEdge(edge, first, turned(first)), std::strong_ordering::equal);
				}
			}
		}
	}
	EXPECT_GT(compared, 1000);

	const Planet planet(kEarthRadiusMillimeters);
	const Frame	 frame = frameAt(planet, {60.0, 40.0});
	const auto	 at = [&frame](std::int64_t east, std::int64_t south) {
		  return frame.toPlace(Vec2i64{east, south});
	};
	EXPECT_EQ(
		compareAlongEdge({at(0, 0), at(9000, 0)}, {at(2000, -500), at(2000, 500)}, {at(2002, 500), at(2002, -500)}),
		std::strong_ordering::less
	);
}
