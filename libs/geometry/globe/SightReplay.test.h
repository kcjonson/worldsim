#pragma once

#include "../core/Vec2i64.h"
#include "../polygon/Polygon.h"
#include "../predicates/Predicates.h"
#include "../visibility/SightPolygon.h"
#include "../visibility/Visibility.h"
#include "Frame.h"
#include "PlaceSamples.test.h"
#include "SightBodies.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <numbers>
#include <random>
#include <utility>
#include <vector>

// Flat scenes laid on a planet and looked at there, so that the flat suites test sight on places as well.

namespace geometry::globe::testing {

	// Where a flat scene goes. The spots are on an edge of the cube, on open ground, up north, and at a pole, with an eye at
	// most `spread` millimetres from it, so that what it sees at the last one is on both sides of the pole.
	struct Site {
		Planet		 planet;
		Spot		 spot;
		std::int64_t spread;
	};

	inline const std::vector<Site>& sites() {
		static const std::vector<Site> all = [] {
			std::vector<Site> made;
			for (const std::int64_t radius : {kEarthRadiusMillimeters / 10, kEarthRadiusMillimeters}) {
				made.push_back({Planet(radius), {0.0, 45.0}, 15'000});
				made.push_back({Planet(radius), {60.0, 40.0}, 300'000});
				made.push_back({Planet(radius), {80.0, -100.0}, 300'000});
				made.push_back({Planet(radius), {90.0, 0.0}, 15'000});
			}
			return made;
		}();
		return all;
	}

	// How far a ring round zero reaches along rays between every two of its own corners and another ring's.
	class Reaches {
	  public:
		// In square millimetres, how much lies in one ring and not the other, within `most` of zero. Both are star-shaped.
		static double areaBetween(const Ring& first, const Ring& second, double most) {
			std::vector<double> angles;
			for (int step = 0; step < 720; ++step) {
				angles.push_back((step / 360.0 - 1.0) * std::numbers::pi);
			}
			for (const Ring* ring : {&first, &second}) {
				for (const Vec2i64& corner : *ring) {
					angles.push_back(std::atan2(static_cast<double>(corner.y), static_cast<double>(corner.x)));
				}
			}
			std::ranges::sort(angles);
			angles.push_back(angles.front() + 2.0 * std::numbers::pi);
			const std::vector<double> firstReaches = along(first, angles, most);
			const std::vector<double> secondReaches = along(second, angles, most);
			double					  area = 0.0;
			for (std::size_t ray = 0; ray + 1 < angles.size(); ++ray) {
				area += std::abs(firstReaches[ray] * firstReaches[ray] - secondReaches[ray] * secondReaches[ray]) / 2.0 *
						(angles[ray + 1] - angles[ray]);
			}
			return area;
		}

	  private:
		// Along the middle of each two neighbouring angles.
		static std::vector<double> along(const Ring& ring, const std::vector<double>& angles, double most) {
			std::vector<double> reaches(angles.size() - 1, 0.0);
			std::vector<double> middles;
			for (std::size_t ray = 0; ray + 1 < angles.size(); ++ray) {
				middles.push_back((angles[ray] + angles[ray + 1]) / 2.0);
			}
			for (std::size_t corner = 0; corner < ring.size(); ++corner) {
				const Vec2i64& from = ring[corner];
				const Vec2i64& to = ring[(corner + 1) % ring.size()];
				const auto	   angleOf = [](const Vec2i64& point) {
					return std::atan2(static_cast<double>(point.y), static_cast<double>(point.x));
				};
				double low = angleOf(from);
				double high = angleOf(to);
				// An edge that steps back by a rounded hair covers nothing the others don't.
				high += high < low - std::numbers::pi ? 2.0 * std::numbers::pi : 0.0;
				const auto startX = static_cast<double>(from.x);
				const auto startY = static_cast<double>(from.y);
				const auto wayX = static_cast<double>(to.x - from.x);
				const auto wayY = static_cast<double>(to.y - from.y);
				for (const double turn : {0.0, -2.0 * std::numbers::pi}) {
					const auto first = std::ranges::lower_bound(middles, low + turn);
					for (auto at = first; at != middles.end() && *at < high + turn; ++at) {
						const double rayX = std::cos(*at);
						const double rayY = std::sin(*at);
						const double reach = (startX * wayY - startY * wayX) / (rayX * wayY - rayY * wayX);
						double&		 held = reaches[static_cast<std::size_t>(at - middles.begin())];
						held = std::max(held, std::clamp(reach, 0.0, most));
					}
				}
			}
			return reaches;
		}
	};

	// Largest differences found, for a test to print.
	struct ReplayTally {
		int	   looks = 0;
		int	   onAWall = 0; // left out: the eye is on a wall, and a millimetre decides which side of it
		double worstSquareMillimeters = 0.0;
		double worstShare = 0.0; // of what is seen
	};

	inline ReplayTally& replayTally() {
		static ReplayTally tally;
		return tally;
	}

	// A flat scene round an eye, at a site.
	struct LaidLook {
		Frame						 ground;
		Vec2i64						 offset;  // the eye, in it
		Frame						 eye;
		std::vector<OccluderSegment> edges;	  // in the eye's frame, by way of places
		std::vector<OccluderSegment> turned;  // the flat ones, turned as the eye's frame is and moved to the eye
		double						 cosine = 1.0;
		double						 sine = 0.0;

		LaidLook(const Site& site, const Vec2i64& observer, const std::vector<OccluderSegment>& occluders, std::mt19937_64& random)
			: ground(site.planet, placeAtLatitudeLongitude(site.planet, site.spot.latitude, site.spot.longitude)),
			  offset{wholeBetween(random, -site.spread, site.spread), wholeBetween(random, -site.spread, site.spread)},
			  eye(site.planet, ground.toPlace(offset)) {
			// Which way the ground's own x runs in the eye's frame.
			const glm::dvec2 east = eye.toMeters(ground.toPlace(offset + Vec2i64{100'000, 0}));
			const double	 length = std::hypot(east.x, east.y);
			cosine = east.x / length;
			sine = east.y / length;
			for (const OccluderSegment& edge : occluders) {
				edges.push_back({laid(edge.a - observer), laid(edge.b - observer)});
				turned.push_back({turn(edge.a - observer), turn(edge.b - observer)});
			}
		}

		Vec2i64 laid(const Vec2i64& fromEye) const { return eye.toMillimeters(ground.toPlace(offset + fromEye)); }

		Vec2i64 turn(const Vec2i64& fromEye) const {
			const auto x = static_cast<double>(fromEye.x);
			const auto y = static_cast<double>(fromEye.y);
			return {roundHalfUp(cosine * x - sine * y), roundHalfUp(sine * x + cosine * y)};
		}
	};

	inline bool isOnAWall(const Vec2i64& eye, const std::vector<OccluderSegment>& occluders) {
		return std::ranges::any_of(occluders, [&](const OccluderSegment& edge) {
			return withinDistanceOfSegment(eye, edge.a, edge.b, 3);
		});
	}

	// computeVisibilityPolygon, and beside it the same look on places. What the two see may differ by no more than what the
	// flat one sees when each corner of the scene is moved by a millimetre.
	inline Ring lookOnPlacesToo(const Vec2i64& observer, std::int64_t radius, const std::vector<OccluderSegment>& occluders) {
		static std::mt19937_64 random(1'664);
		static std::size_t	   turn = 0;
		ReplayTally&		   tally = replayTally();
		if (isOnAWall(observer, occluders)) {
			++tally.onAWall;
			return computeVisibilityPolygon(observer, radius, occluders);
		}
		const LaidLook laid(sites()[turn++ % sites().size()], observer, occluders, random);
		const Ring	   flat = computeVisibilityPolygon({0, 0}, radius, laid.turned);
		const Ring	   round = computeVisibilityPolygon({0, 0}, radius, laid.edges);
		const double   most = static_cast<double>(radius) + 2.0;
		const double   between = Reaches::areaBetween(flat, round, most);
		double		   allowed = 4.0 * static_cast<double>(radius);
		for (int attempt = 0; attempt < 12 && between > allowed; ++attempt) {
			std::vector<OccluderSegment> moved = laid.turned;
			for (OccluderSegment& edge : moved) {
				for (Vec2i64* corner : {&edge.a, &edge.b}) {
					// The same way wherever the corner is found.
					std::mt19937_64 way(static_cast<std::uint64_t>(corner->x * 1'000'003 + corner->y + attempt * 7'919));
					way.discard(3);
					*corner = *corner + Vec2i64{wholeBetween(way, -1, 1), wholeBetween(way, -1, 1)};
				}
			}
			allowed = std::max(allowed, 1.5 * Reaches::areaBetween(flat, computeVisibilityPolygon({0, 0}, radius, moved), most));
		}
		EXPECT_LE(between, allowed) << "at latitude " << sites()[(turn - 1) % sites().size()].spot.latitude;
		++tally.looks;
		const double seen = Reaches::areaBetween(flat, {{1, 0}, {0, 1}, {-1, 0}, {0, -1}}, most);
		tally.worstSquareMillimeters = std::max(tally.worstSquareMillimeters, between);
		tally.worstShare = std::max(tally.worstShare, between / seen);
		return computeVisibilityPolygon(observer, radius, occluders);
	}

	inline bool sightOnPlacesToo(
		const Vec2i64&						observer,
		const Vec2i64&						target,
		std::int64_t						radius,
		const std::vector<OccluderSegment>& occluders
	) {
		const bool		flat = hasLineOfSight(observer, target, radius, occluders);
		std::mt19937_64 random(7);
		for (const Site& site : sites()) {
			const LaidLook laid(site, observer, occluders, random);
			EXPECT_EQ(hasLineOfSight({0, 0}, laid.laid(target - observer), radius, laid.edges), flat) << site.spot.latitude;
		}
		return flat;
	}

} // namespace geometry::globe::testing
