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

	// The sum before anything is measured from the place asked about: each place's size times the volume of the other three.
	InCircle exactCircle(const Place& a, const Place& b, const Place& c, const Place& d) {
		const BigInteger sum = big(size(a)) * volume(b, c, d) + big(size(b)) * volume(c, a, d) + big(size(c)) * volume(a, b, d) -
							   big(size(d)) * volume(a, b, c);
		return sum.sign() > 0 ? InCircle::Inside : (sum.sign() < 0 ? InCircle::Outside : InCircle::OnCircle);
	}

	Segment turned(const Segment& segment) {
		return {segment.end, segment.start};
	}

	// The same answer whichever segment comes first and whichever way each runs.
	void expectMeets(const Planet& planet, const Segment& first, const Segment& second, const PlaceIntersection& expected) {
		for (const Segment& one : {first, turned(first)}) {
			for (const Segment& other : {second, turned(second)}) {
				for (const PlaceIntersection& met : {intersectSegments(planet, one, other), intersectSegments(planet, other, one)}) {
					EXPECT_EQ(met.relation, expected.relation);
					EXPECT_EQ(met.point, expected.point);
					ASSERT_EQ(met.overlap.has_value(), expected.overlap.has_value());
					if (met.overlap) {
						EXPECT_EQ(met.overlap->start, expected.overlap->start);
						EXPECT_EQ(met.overlap->end, expected.overlap->end);
					}
				}
			}
		}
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
			ASSERT_EQ(inCircle(a, b, c, d), exactCircle(a, b, c, d));
		}
	}
}

// So close to a line that the doubles can't say, found by searching and worked out in whole numbers apart from the code.
TEST(GlobePredicates, ACloseCallGoesToWholeNumbers) {
	// The volume is -6371000000, which the doubles get too, but not past what they can be off by.
	EXPECT_EQ(
		sideOf({6371000000, -587844702, 1035154915}, {6371000000, -568121211, 1054651821}, {6371000000, -558853255, 1063813306}),
		Side::Right
	);
	// The volume is nothing and the doubles make 2^32 of it, over 2^-53 of the products' sizes.
	EXPECT_EQ(
		sideOf({-228951983, 637100000, -179317258}, {-291158857, 637100000, -188415972}, {135641672, -637100000, 165669187}), Side::On
	);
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
			for (const double span : {0.006, 2.0, 1'000.0, 500'000.0}) {
				for (int i = 0; i < 24; ++i) {
					std::array<Place, 4> places{
						placeNear(frame, random, span),
						placeNear(frame, random, span),
						placeNear(frame, random, span),
						placeNear(frame, random, span)
					};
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
					ASSERT_EQ(inCircle(a, b, c, d), exactCircle(a, b, c, d));
				}
			}
			const auto around = [&frame](double angle, double radius) {
				return frame.toPlace(glm::dvec2{std::cos(angle), -std::sin(angle)} * radius);
			};
			ASSERT_EQ(sideOf(around(0.0, 50.0), around(2.0, 50.0), around(4.0, 50.0)), Side::Left);
			ASSERT_EQ(inCircle(around(0.0, 50.0), around(2.0, 50.0), around(4.0, 50.0), around(1.0, 49.99)), InCircle::Inside);
			ASSERT_EQ(inCircle(around(0.0, 50.0), around(2.0, 50.0), around(4.0, 50.0), around(1.0, 50.01)), InCircle::Outside);
		}
	}
}

TEST(GlobePredicates, SizeIsTheRootRoundedDown) {
	std::mt19937_64	 random(5);
	const BigInteger twoPow80 = BigInteger(std::int64_t{1} << 40U) * (std::int64_t{1} << 40U);
	const auto		 expectRoot = [&twoPow80](const Place& place) {
		  const BigInteger root = big(size(place));
		  const BigInteger exact = dot(big(place), big(place)) * twoPow80;
		  ASSERT_TRUE(root * root <= exact);
		  ASSERT_TRUE(exact < (root + 1) * (root + 1));
	};
	// The double's square root of this one is a whole number too many.
	expectRoot({std::int64_t{1} << 35U, std::int64_t{1} << 18U, 0});
	for (const Planet& planet : planets()) {
		for (int i = 0; i < 2000; ++i) {
			const Spot spot = kSpots[static_cast<std::size_t>(i) % kSpots.size()];
			expectRoot(i % 2 == 0 ? placeAnywhere(planet, random) : placeNear(frameAt(planet, spot), random, 0.01));
		}
		ASSERT_EQ(size(Place{0, 0, planet.radiusMillimeters()}), Int128::product(planet.radiusMillimeters(), std::int64_t{1} << 40U));
	}
}

// Drawn in to the globe, every place has to stand clear of the flat ground at each neighbour, or some triangle of
// neighbours would hide it. With four digits fewer some don't.
TEST(GlobePredicates, NoPlaceIsHiddenByItsNeighbours) {
	for (const Planet& planet : planets()) {
		for (const Spot& spot : kSpots) {
			const Place		 place = placeAtLatitudeLongitude(planet, spot.latitude, spot.longitude);
			const BigInteger placeSize = big(size(place));
			const BigInteger squared = dot(big(place), big(place));
			for (std::int64_t x = -3; x <= 3; ++x) {
				for (std::int64_t y = -3; y <= 3; ++y) {
					for (std::int64_t z = -3; z <= 3; ++z) {
						const Place other = placeToward(planet, directionOf(place) + glm::i64vec3{x, y, z});
						if (other != place) {
							ASSERT_TRUE(placeSize * dot(big(place), big(other)) < big(size(other)) * squared);
						}
					}
				}
			}
		}
	}
}

TEST(GlobePredicates, FourCornersAtOneSizeAreOnOneCircle) {
	for (const Planet& planet : planets()) {
		const std::int64_t radius = planet.radiusMillimeters();
		EXPECT_EQ(inCircle({radius, -700, -300}, {radius, 700, -300}, {radius, 700, 300}, {radius, -700, 300}), InCircle::OnCircle);
		// Across an edge of the cube.
		const std::array<Place, 4> across{
			{{radius, radius - 90, -40}, {radius - 90, radius, -40}, {radius - 90, radius, 40}, {radius, radius - 90, 40}}
		};
		EXPECT_EQ(inCircle(across[0], across[1], across[2], across[3]), InCircle::OnCircle);
		EXPECT_EQ(inCircle(across[0], across[1], across[2], {radius, radius, 0}), InCircle::Inside);
		EXPECT_EQ(inCircle(across[0], across[1], across[2], {radius, radius - 90, 41}), InCircle::Outside);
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
		const auto touchAt = [](const Place& place) {
			return PlaceIntersection{.relation = SegmentRelation::EndpointTouch, .point = place};
		};
		const auto overlapOf = [](const Place& low, const Place& high) {
			return PlaceIntersection{.relation = SegmentRelation::CollinearOverlap, .overlap = Segment{low, high}};
		};
		const PlaceIntersection apart;
		const Segment			equator{at(-9000), at(9000)};

		expectMeets(planet, equator, {at(50), at(50, 700)}, touchAt(at(50)));
		expectMeets(planet, equator, {at(9000), at(9500, 3)}, touchAt(at(9000)));
		expectMeets(planet, equator, {at(9000), at(300, 800)}, touchAt(at(9000)));
		expectMeets(planet, equator, {at(9000), at(9500)}, touchAt(at(9000)));

		expectMeets(planet, equator, {at(-20), at(12000)}, overlapOf(at(-20), at(9000)));
		expectMeets(planet, equator, {at(-20), at(70)}, overlapOf(at(-20), at(70)));
		expectMeets(planet, equator, {at(-9000), at(70)}, overlapOf(at(-9000), at(70)));
		expectMeets(planet, equator, {at(-9000), at(9500)}, overlapOf(at(-9000), at(9000)));
		expectMeets(planet, equator, equator, overlapOf(at(-9000), at(9000)));

		expectMeets(planet, equator, {at(9001), at(12000)}, apart);
		expectMeets(planet, equator, {at(50, 1), at(50, 700)}, apart);

		// Over an edge of the cube, on the equator still.
		const Place corner{radius, radius, 0};
		const Place before{radius, radius - 800, 0};
		const Place after{radius - 800, radius, 0};
		expectMeets(planet, {before, after}, {corner, {radius, radius, 700}}, touchAt(corner));
		expectMeets(planet, {before, corner}, {corner, after}, touchAt(corner));
		expectMeets(planet, {before, after}, {corner, {radius - 900, radius, 0}}, overlapOf(after, corner));

		// The far side of the planet, on the same line or crossing it there.
		expectMeets(planet, equator, {{-radius, 0, 0}, {0, radius, 0}}, apart);
		expectMeets(planet, equator, {{-radius, 5, 800}, {-radius, 5, -800}}, apart);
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
