#include "SeenGround.h"

#include "../nav/PatchableMesh.h"
#include "../nav/SightCover.h"
#include "../nav/SightFrontier.h"
#include "../predicates/Predicates.h"
#include "../visibility/Buildings.test.h"
#include "../visibility/SightClip.h"
#include "../visibility/SightPolygon.h"
#include "../visibility/SightSkirt.h"
#include "../visibility/Visibility.h"
#include "SightReplay.test.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <numbers>
#include <optional>
#include <random>
#include <ranges>
#include <set>
#include <vector>

using namespace geometry;
using namespace geometry::globe;
using namespace geometry::globe::testing;

namespace {

	constexpr std::int64_t kSight = 30'000;

	Frame groundAt(const Site& site) {
		return {site.planet, placeAtLatitudeLongitude(site.planet, site.spot.latitude, site.spot.longitude)};
	}

	SeenShape discRound(const Planet& planet, const Place& place, std::int64_t radius) {
		return {planet, Frame(planet, place), sightPolygon({0, 0}, radius)};
	}

	// What a flat record holds, by the same steps.
	struct FlatRecord {
		nav::PatchableMesh		  mesh;
		nav::SightCoverScratch	  coverScratch;
		nav::SightFrontierScratch frontierScratch;

		double squareMeters() const {
			double doubled = 0.0;
			for (std::size_t triangle = 0; triangle < mesh.triangles().size(); ++triangle) {
				if (mesh.triangleLive(static_cast<std::int32_t>(triangle))) {
					const auto&	   corners = mesh.triangles()[triangle].v;
					const Vec2i64& first = mesh.vertices()[corners[0]];
					doubled += cross(mesh.vertices()[corners[1]] - first, mesh.vertices()[corners[2]] - first).toDouble();
				}
			}
			return doubled / 2e6;
		}
	};

	Ring skirted(const Ring& look, const Vec2i64& eye, const Ring& rim) {
		Ring grown = skirtedSightShape(look, eye, rim, kSeenSkirtMm);
		return grown.empty() ? look : grown;
	}

	double distanceToOutline(const Vec2i64& point, const Ring& ring) {
		double nearest = 1e300;
		for (std::size_t corner = 0; corner < ring.size(); ++corner) {
			nearest = std::min(nearest, distanceToSegment(point, ring[corner], ring[(corner + 1) % ring.size()]));
		}
		return nearest;
	}

	// The ground's own triangles by their corners, whatever ids they have.
	std::set<std::array<Place, 3>> trianglesOf(const PatchableMesh& mesh) {
		std::set<std::array<Place, 3>> out;
		for (std::size_t triangle = 0; triangle < mesh.triangles().size(); ++triangle) {
			if (mesh.triangleLive(static_cast<std::int32_t>(triangle))) {
				const auto&			 ids = mesh.triangles()[triangle].v;
				std::array<Place, 3> corners{mesh.vertices()[ids[0]], mesh.vertices()[ids[1]], mesh.vertices()[ids[2]]};
				std::ranges::sort(corners);
				out.insert(corners);
			}
		}
		return out;
	}


} // namespace

// Colonists look about in and round random buildings, and every look goes into a flat record and into this one by the same
// steps: cut to its rim, tested, grown by the skirt, cut to what it adds, and put in. On the ground each look is worked out
// in the eye's own frame. Its rim is the flat one's, so that both are turned the same way.
TEST(SeenGround, HoldsWhatTheFlatRecordDoes) {
	std::mt19937	rng(3'301);
	std::mt19937_64 random(77);
	int				looks = 0;
	int				samples = 0;
	int				flatPieces = 0;
	int				roundPieces = 0;
	int				seenAgain = 0;
	double			worst = 0.0;
	double			worstShare = 0.0;
	double			squareMeters = 0.0;
	std::int64_t	edgesRead = 0;
	std::int64_t	flatEdgesRead = 0;
	std::int64_t	linesCut = 0;
	std::size_t		triangles = 0;
	std::size_t		flatTriangles = 0;
	for (const Site& site : sites()) {
		const Frame				  ground = groundAt(site);
		const buildings::Building building = buildings::randomBuilding(rng);
		const Vec2i64			  middle = building.roomCentres.front();
		SeenGround				  seen(site.planet);
		FlatRecord				  flat;
		std::vector<Ring>		  pieces;
		for (const Vec2i64& observer : buildings::observersFor(building, rng, 24)) {
			const auto toGround = [&](const Vec2i64& point) {
				return ground.toPlace(point - middle);
			};
			const Frame					 eye(site.planet, toGround(observer));
			std::vector<OccluderSegment> walls;
			for (const OccluderSegment& wall : building.walls) {
				walls.push_back({eye.toMillimeters(toGround(wall.a)), eye.toMillimeters(toGround(wall.b))});
			}
			const Vec2i64				 flatEye = observer - middle;
			std::vector<OccluderSegment> flatWalls;
			for (const OccluderSegment& wall : building.walls) {
				flatWalls.push_back({wall.a - middle, wall.b - middle});
			}
			const Ring flatRim = sightPolygon(flatEye, kSight);
			const Ring rim = carried(ground, eye, flatRim);
			const Ring look = starClippedToConvex(computeVisibilityPolygon({0, 0}, kSight + 500, walls), {0, 0}, rim);
			const Ring flatLook = starClippedToConvex(computeVisibilityPolygon(flatEye, kSight + 500, flatWalls), flatEye, flatRim);
			if (!simpleAround(look, {0, 0}) || !simpleAround(flatLook, flatEye)) {
				continue;
			}
			++looks;
			const Ring		grown = skirted(look, {0, 0}, rim);
			const SeenShape shape(site.planet, eye, look);
			if (!seen.covers(shape)) {
				seen.frontier(SeenShape(site.planet, eye, grown), pieces);
				roundPieces += static_cast<int>(pieces.size());
				for (const Ring& piece : pieces) {
					EXPECT_TRUE(isSimple(piece).pass);
					linesCut += seen.add(eye, std::span(&piece, 1)).linesCut;
				}
			}
			std::vector<std::pair<Vec2i64, Vec2i64>> edges;
			std::vector<std::int32_t>				 scratch;
			SeenGroundInFrame(seen.mesh(), eye).meshEdgesNear({-kSight, -kSight}, {kSight, kSight}, scratch, edges);
			edgesRead += static_cast<std::int64_t>(edges.size());

			if (!nav::sightShapeCovered(flat.mesh, flatLook, flatEye, flat.coverScratch)) {
				nav::sightShapeFrontier(flat.mesh, skirted(flatLook, flatEye, flatRim), flatEye, flat.frontierScratch, pieces);
				flatPieces += static_cast<int>(pieces.size());
				for (const Ring& piece : pieces) {
					nav::PatchEdits edits;
					edits.adds.push_back({.ring = piece});
					flat.mesh.applyPatch(edits);
				}
			}
			flat.mesh.meshEdgesNear(flatEye - Vec2i64{kSight, kSight}, flatEye + Vec2i64{kSight, kSight}, scratch, edges);
			flatEdgesRead += static_cast<std::int64_t>(edges.size());

			for (int count = 0; count < 100; ++count) {
				const Vec2i64 point{wholeBetween(random, -kSight, kSight), wholeBetween(random, -kSight, kSight)};
				if (pointInPolygon(point, look) == PointInPolygon::Inside && distanceToOutline(point, look) > 7.0) {
					++samples;
					EXPECT_TRUE(seen.holds(eye.toPlace(point))) << point.x << ", " << point.y << " at latitude " << site.spot.latitude;
				}
			}
			// Another look from the same spot, or a step of a millimetre away, finds nothing new.
			seenAgain += seen.covers(shape) ? 1 : 0;
		}
		EXPECT_EQ(seen.mesh().validate(), "");
		const double apart = std::abs(seen.squareMeters() - flat.squareMeters());
		worst = std::max(worst, apart);
		worstShare = std::max(worstShare, apart / flat.squareMeters());
		squareMeters += flat.squareMeters();
		triangles += static_cast<std::size_t>(seen.mesh().liveTriangleCount());
		for (std::size_t triangle = 0; triangle < flat.mesh.triangles().size(); ++triangle) {
			flatTriangles += flat.mesh.triangleLive(static_cast<std::int32_t>(triangle)) ? 1 : 0;
		}
	}
	EXPECT_GT(looks, 150);
	EXPECT_GT(samples, 2'000);
	EXPECT_LT(worst, 0.5);
	EXPECT_GE(seenAgain, looks * 9 / 10);
	std::printf(
		"[seen ground] %d looks, %d samples; %.0f m2 seen, at most %.4f m2 (%.5f%%) more or less than flat; pieces %d, flat %d; "
		"edges read %lld, flat %lld; lines cut %lld; triangles %zu, flat %zu; %d looks taken again found nothing\n",
		looks,
		samples,
		squareMeters,
		worst,
		worstShare * 100.0,
		roundPieces,
		flatPieces,
		static_cast<long long>(edgesRead),
		static_cast<long long>(flatEdgesRead),
		static_cast<long long>(linesCut),
		triangles,
		flatTriangles,
		seenAgain
	);
}

// The same pieces in any order make the same mesh.
TEST(SeenGround, IsTheSameInAnyOrder) {
	std::mt19937_64 random(5);
	for (const Site& site : sites()) {
		struct Piece {
			Frame frame;
			Ring  ring;
		};
		const Frame		   ground = groundAt(site);
		std::vector<Piece> all;
		for (int count = 0; count < 10; ++count) {
			const Frame eye(
				site.planet, ground.toPlace(Vec2i64{wholeBetween(random, -40'000, 40'000), wholeBetween(random, -40'000, 40'000)})
			);
			std::vector<OccluderSegment> walls;
			for (int wall = 0; wall < 6; ++wall) {
				const Vec2i64 from{wholeBetween(random, 2'000, 15'000), wholeBetween(random, -15'000, 15'000)};
				walls.push_back({from, from + Vec2i64{wholeBetween(random, 500, 4'000), wholeBetween(random, 500, 4'000)}});
			}
			all.push_back({eye, skirted(computeVisibilityPolygon({0, 0}, kSight, walls), {0, 0}, sightPolygon({0, 0}, kSight))});
		}
		const auto built = [&] {
			SeenGround seen(site.planet);
			for (const Piece& piece : all) {
				seen.add(piece.frame, std::span(&piece.ring, 1));
			}
			return seen;
		};
		const SeenGround first = built();
		for (int order = 0; order < 3; ++order) {
			for (std::size_t at = all.size(); at > 1; --at) {
				std::swap(all[at - 1], all[random() % at]);
			}
			EXPECT_EQ(trianglesOf(first.mesh()), trianglesOf(built().mesh()));
		}
		EXPECT_EQ(first.mesh().validate(), "");
	}
}

// A colonist walks 60 m in the open, over the pole at the sites that have one. The leg is the hull of the rims round each
// spot on the way, each made in the frame there, and holds all that he saw.
TEST(SeenGround, ALegGoesOverThePole) {
	for (const Site& site : sites()) {
		const Frame ground = groundAt(site);
		const Frame start(site.planet, ground.toPlace(Vec2i64{-30'000, 200}));
		const auto	spotAt = [&](std::int64_t along) {
			 return ground.toPlace(Vec2i64{along - 30'000, 200});
		};
		std::vector<Vec2i64> points;
		for (std::int64_t along = 0; along <= 60'000; along += 5'000) {
			const Frame here(site.planet, spotAt(along));
			const Ring	rim = carried(here, start, sightPolygon({0, 0}, kSight));
			points.insert(points.end(), rim.begin(), rim.end());
		}
		std::ranges::sort(points);
		Ring hull;
		for (int pass = 0; pass < 2; ++pass) {
			const std::size_t least = hull.size() + 2;
			for (const Vec2i64& point : points) {
				while (hull.size() >= least && orientation(hull[hull.size() - 2], hull.back(), point) != Orientation::CounterClockwise) {
					hull.pop_back();
				}
				hull.push_back(point);
			}
			hull.pop_back();
			std::ranges::reverse(points);
		}
		ASSERT_TRUE(simpleAround(hull, {0, 0}));
		const SeenShape leg(site.planet, start, hull);
		EXPECT_TRUE(leg.isConvex);
		SeenGround seen(site.planet);
		EXPECT_FALSE(seen.covers(leg));
		seen.add(leg.frame, std::span(&leg.outline, 1));
		EXPECT_TRUE(seen.covers(leg));
		for (std::int64_t along = 0; along <= 60'000; along += 2'500) {
			EXPECT_TRUE(seen.covers(discRound(site.planet, spotAt(along), kSight - 60))) << along;
		}
		// 60 m by 60 m, and the two half discs.
		EXPECT_NEAR(seen.squareMeters(), 3'600.0 + std::numbers::pi * 900.0, 25.0);
	}
}

// Two discs that overlap, asked about with neither, one, and both of them in the mesh.
TEST(SeenGround, WhatWaitsAnswersToo) {
	for (const Site& site : sites()) {
		const Frame ground = groundAt(site);
		const auto	at = [&](double east, double south) {
			 return ground.toPlace(glm::dvec2{east, south});
		};
		const auto square = [&](double west, double east, double half) {
			return std::vector<Place>{at(west, -half), at(east, -half), at(east, half), at(west, half)};
		};
		const SeenShape						near = discRound(site.planet, at(0.0, 0.0), kSight);
		const SeenShape						far = discRound(site.planet, at(40.0, 0.0), kSight);
		const std::array<const SeenShape*, 2> both{&near, &far};
		SeenGround							seen(site.planet);
		for (const std::size_t in : {0U, 1U, 2U}) {
			const auto waiting = std::span<const SeenShape* const>(both).subspan(in);
			SCOPED_TRACE("latitude " + std::to_string(site.spot.latitude) + ", " + std::to_string(waiting.size()) + " waiting");
			EXPECT_TRUE(seen.isSeen(at(-29.0, 0.0), waiting));
			EXPECT_TRUE(seen.isSeen(at(69.0, 0.0), waiting));
			EXPECT_FALSE(seen.isSeen(at(20.0, 25.0), waiting)) << "the notch between them";
			EXPECT_TRUE(seen.isSeen(square(-5.0, 5.0, 5.0), waiting));
			EXPECT_TRUE(seen.isSeen(square(35.0, 45.0, 5.0), waiting));
			EXPECT_TRUE(seen.isSeen(square(-10.0, 50.0, 10.0), waiting)) << "needs both";
			EXPECT_FALSE(seen.isSeen(square(-10.0, 50.0, 23.0), waiting)) << "runs over the notch";
			EXPECT_FALSE(seen.isSeen(square(65.0, 75.0, 2.0), waiting));

			const auto toward = [&](const Place& from, const Place& to, const std::optional<Place>& expected) {
				const std::optional<Place> last = seen.lastSeenToward(from, to, waiting);
				ASSERT_EQ(last.has_value(), expected.has_value());
				if (last) {
					EXPECT_LT(groundDistanceMeters(site.planet, *last, *expected), 0.07);
					EXPECT_TRUE(seen.isSeen(*last, waiting));
				}
			};
			toward(at(0.0, 0.0), at(60.0, 0.0), at(60.0, 0.0));
			toward(at(0.0, 0.0), at(90.0, 0.0), at(70.0, 0.0));
			toward(at(-50.0, 0.0), at(5'000.0, 0.0), at(70.0, 0.0));
			toward(at(20'000.0, 0.0), at(-90.0, 0.0), at(-30.0, 0.0));
			toward(at(0.0, 35.0), at(90.0, 35.0), std::nullopt);

			const auto around = [&](double east, double south, double half) {
				return boxRound(
					site.planet, std::array{at(east - half, south - half), at(east + half, south + half), at(east + half, south - half)}
				);
			};
			EXPECT_TRUE(seen.anySeenBox(around(0.0, 0.0, 32.0), waiting));
			EXPECT_TRUE(seen.anySeenBox(around(40.0, 0.0, 500.0), waiting));
			EXPECT_FALSE(seen.anySeenBox(around(300.0, 0.0, 32.0), waiting));
			if (waiting.size() == 2) {
				seen.add(near.frame, std::span(&near.outline, 1));
			} else if (waiting.size() == 1) {
				seen.add(far.frame, std::span(&far.outline, 1));
			}
		}
	}
}

// Every seen spot is in a box, and there are few of them however much is seen in one place.
TEST(SeenGround, BoxesHoldAllThatIsSeen) {
	std::mt19937_64 random(11);
	for (const Site& site : sites()) {
		const Frame			   ground = groundAt(site);
		SeenGround			   seen(site.planet);
		std::vector<SeenShape> discs;
		for (int count = 0; count < 12; ++count) {
			discs.push_back(discRound(
				site.planet,
				ground.toPlace(Vec2i64{wholeBetween(random, -90'000, 90'000), wholeBetween(random, -90'000, 90'000)}),
				wholeBetween(random, 5'000, 40'000)
			));
			if (count < 9) {
				seen.add(discs.back().frame, std::span(&discs.back().outline, 1));
			}
		}
		std::vector<const SeenShape*> waiting{&discs[9], &discs[10], &discs[11]};
		int							  spots = 0;
		for (int count = 0; count < 1'000; ++count) {
			const Place spot = ground.toPlace(Vec2i64{wholeBetween(random, -130'000, 130'000), wholeBetween(random, -130'000, 130'000)});
			if (!seen.isSeen(spot, waiting)) {
				continue;
			}
			++spots;
			std::vector<SpaceBox> boxes;
			const SpaceBox		  asked = boxAt(site.planet, directionOf(spot));
			seen.appendSeenBoxes(asked.grown(5'000), waiting, boxes);
			EXPECT_TRUE(std::ranges::any_of(boxes, [&](const SpaceBox& box) { return box.meets(asked); }));
		}
		EXPECT_GT(spots, 100);
		std::vector<SpaceBox> all;
		seen.appendSeenBoxes(boxAt(site.planet, directionOf(ground.origin())).grown(1'000'000), {}, all);
		EXPECT_LE(all.size(), 60U);
	}
}
