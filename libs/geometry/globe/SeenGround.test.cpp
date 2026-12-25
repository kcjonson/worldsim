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

#include <glm/geometric.hpp>
#include <glm/vec2.hpp>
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
#include <stdexcept>
#include <utility>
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

	Ring skirted(const Ring& look, const Vec2i64& eye, const Ring& rim, std::int64_t skirtMillimeters) {
		Ring grown = skirtedSightShape(look, eye, rim, skirtMillimeters);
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
		for (const Vec2i64& observer : buildings::observersFor(building, rng, 14)) {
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
			const Ring		grown = skirted(look, {0, 0}, rim, SeenGround::kSkirtMillimeters);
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
			SeenEdgesRead read;
			SeenGroundInFrame(seen.mesh(), eye, read).meshEdgesNear({-kSight, -kSight}, {kSight, kSight}, scratch, edges);
			edgesRead += static_cast<std::int64_t>(edges.size());

			// Grown by as much as this one, so that the two areas can be compared; the game grows a flat look by kSeenSkirtMm.
			if (!nav::sightShapeCovered(flat.mesh, flatLook, flatEye, flat.coverScratch)) {
				nav::sightShapeFrontier(flat.mesh, skirted(flatLook, flatEye, flatRim, SeenGround::kSkirtMillimeters), flatEye, flat.frontierScratch, pieces);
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
	EXPECT_GT(looks, 100);
	EXPECT_GT(samples, 2'000);
	EXPECT_LT(worst, 0.5);
	EXPECT_GE(seenAgain, looks * 9 / 10);
	// These houses are turned, so flat has the corners along walls that straightening takes out here.
	EXPECT_LT(triangles, flatTriangles / 2);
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

// Colonists look 2,000 times from the same three spots in a house, give or take 3 mm. Each look rounds the walls its own way,
// so what is left of the ground's edge after them all has to stay as near the looks as flat ground's skirt does.
TEST(SeenGround, LooksFromTheSameSpotsDontAddUp) {
	const Site&				  site = sites()[2];
	const Frame				  ground = groundAt(site);
	std::mt19937			  rng(8);
	std::mt19937_64			  random(12);
	const buildings::Building building = buildings::makeBuilding({4'000, 5'500}, {4'500}, 0.5, {0, 0}, 1.0, rng);
	struct Look {
		Frame eye;
		Ring  seen;
	};
	std::vector<Look> looks;
	SeenGround		  seen(site.planet);
	std::vector<Ring> pieces;
	int				  trianglesEarly = 0;
	for (int count = 0; count < 2'000; ++count) {
		const std::array<Vec2i64, 3> spots{building.roomCentres[0], building.roomCentres[1], building.doors[0].centre};
		const Vec2i64				 at = spots[count % 3] + Vec2i64{wholeBetween(random, -3, 3), wholeBetween(random, -3, 3)};
		const Frame					 eye(site.planet, ground.toPlace(at));
		std::vector<OccluderSegment> walls;
		for (const OccluderSegment& wall : building.walls) {
			walls.push_back({eye.toMillimeters(ground.toPlace(wall.a)), eye.toMillimeters(ground.toPlace(wall.b))});
		}
		const Ring rim = sightPolygon({0, 0}, kSight);
		const Ring look = starClippedToConvex(computeVisibilityPolygon({0, 0}, kSight + 500, walls), {0, 0}, rim);
		ASSERT_TRUE(simpleAround(look, {0, 0}));
		const SeenShape shape(site.planet, eye, look);
		if (!seen.covers(shape)) {
			seen.frontier(SeenShape(site.planet, eye, skirted(look, {0, 0}, rim, SeenGround::kSkirtMillimeters)), pieces);
			seen.add(eye, pieces);
			looks.push_back({eye, look});
		}
		if (count == 200) {
			trianglesEarly = seen.mesh().liveTriangleCount();
		}
	}
	double farthest = 0.0;
	int	   edges = 0;
	for (const Segment& edge : seen.mesh().meshEdgesNear(boxAt(site.planet, directionOf(ground.origin())).grown(100'000))) {
		double nearest = 1e300;
		for (const Look& look : looks) {
			const Vec2i64 corner = look.eye.toMillimeters(edge.start);
			nearest = std::min(
				nearest, pointInPolygon(corner, look.seen) == PointInPolygon::Outside ? distanceToOutline(corner, look.seen) : 0.0
			);
		}
		farthest = std::max(farthest, nearest);
		++edges;
	}
	EXPECT_GT(farthest, 40.0) << "the skirt";
	EXPECT_LE(farthest, static_cast<double>(kSeenSkirtMm));
	EXPECT_LE(seen.mesh().liveTriangleCount(), trianglesEarly * 11 / 10);
	std::printf(
		"[seen ground] 2,000 looks from three spots: %zu added ground, %d edges, %.1f mm at most from what was seen, %d triangles after 200 "
		"looks and %d after all\n",
		looks.size(),
		edges,
		farthest,
		trianglesEarly,
		seen.mesh().liveTriangleCount()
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
		for (int count = 0; count < 7; ++count) {
			const Frame eye(
				site.planet, ground.toPlace(Vec2i64{wholeBetween(random, -40'000, 40'000), wholeBetween(random, -40'000, 40'000)})
			);
			std::vector<OccluderSegment> walls;
			for (int wall = 0; wall < 6; ++wall) {
				const Vec2i64 from{wholeBetween(random, 2'000, 15'000), wholeBetween(random, -15'000, 15'000)};
				walls.push_back({from, from + Vec2i64{wholeBetween(random, 500, 4'000), wholeBetween(random, 500, 4'000)}});
			}
			all.push_back({eye, skirted(computeVisibilityPolygon({0, 0}, kSight, walls), {0, 0}, sightPolygon({0, 0}, kSight), SeenGround::kSkirtMillimeters)});
		}
		const auto built = [&] {
			SeenGround seen(site.planet);
			for (const Piece& piece : all) {
				seen.add(piece.frame, std::span(&piece.ring, 1));
			}
			return seen;
		};
		const SeenGround first = built();
		for (int order = 0; order < 2; ++order) {
			for (std::size_t at = all.size(); at > 1; --at) {
				std::swap(all[at - 1], all[random() % at]);
			}
			EXPECT_EQ(trianglesOf(first.mesh()), trianglesOf(built().mesh()));
		}
		EXPECT_EQ(first.mesh().validate(), "");
	}
}

// It leaves lines uncut where they are deep in ground already seen, and those that are an edge nowhere any more. A mesh that
// cuts them all has the same ground to within 2 mm, over rough shapes that pile up, some a few millimetres aside of a side
// already there. A crack thinner than that, where outlines only just overlap, can be in one and not in the other.
TEST(SeenGround, HasTheGroundOfAMeshThatCutsEveryLine) {
	std::mt19937_64 random(9);
	int				compared = 0;
	int				cracks = 0;
	int				apart = 0;
	for (const Site& site : sites()) {
		for (const std::int64_t size : {60, 3'000, 30'000}) {
			const Frame		  ground = groundAt(site);
			SeenGround		  seen(site.planet);
			PatchableMesh	  whole(site.planet, {.maxClearanceMillimeters = 1});
			std::vector<Ring> all;
			for (int count = 0; count < 40; ++count) {
				Ring piece;
				if (count % 3 == 2) {
					const Ring&		  other = all[random() % all.size()];
					const std::size_t side = random() % other.size();
					const Vec2i64&	  from = other[side];
					const Vec2i64&	  to = other[(side + 1) % other.size()];
					const Vec2i64	  aside{wholeBetween(random, -9, 9), wholeBetween(random, -9, 9)};
					const Vec2i64	  out{wholeBetween(random, -size, size), wholeBetween(random, -size, size)};
					piece = {from + aside, to + aside, to + out};
				} else {
					const Vec2i64 middle{wholeBetween(random, -size, size), wholeBetween(random, -size, size)};
					for (int corner = 0; corner < 5; ++corner) {
						const double turn = (corner + 0.8 * static_cast<double>(random() % 100) / 100.0) * std::numbers::pi * 0.4;
						const auto	 reach = static_cast<double>(wholeBetween(random, size / 4, size));
						piece.push_back(middle + Vec2i64{std::llround(reach * std::cos(turn)), std::llround(reach * std::sin(turn))});
					}
				}
				all.push_back(piece);
				PatchEdits edits;
				for (const Vec2i64& corner : piece) {
					if (edits.adds.empty()) {
						edits.adds.emplace_back();
					}
					edits.adds.back().ring.push_back(ground.toPlace(corner));
				}
				whole.applyPatch(edits);
				seen.add(ground, std::span(&piece, 1));
				using Edges = std::vector<std::pair<glm::dvec2, glm::dvec2>>;
				const auto edgesOf = [&](const PatchableMesh& mesh) {
					Edges edges;
					for (const Segment& edge : mesh.meshEdgesNear(discRound(site.planet, ground.origin(), 5 * size).box)) {
						edges.emplace_back(ground.toMeters(edge.start) * 1000.0, ground.toMeters(edge.end) * 1000.0);
					}
					return edges;
				};
				const auto isBeside = [](const glm::dvec2& spot, const Edges& edges, const std::pair<glm::dvec2, glm::dvec2>* but) {
					return std::ranges::any_of(edges, [&](const auto& edge) {
						const glm::dvec2 way = edge.second - edge.first;
						const double	 share = std::clamp(glm::dot(spot - edge.first, way) / glm::dot(way, way), 0.0, 1.0);
						return &edge != but && glm::distance(spot, edge.first + way * share) < 2.0;
					});
				};
				const Edges edges = edgesOf(seen.mesh());
				const Edges allEdges = edgesOf(whole);
				const auto	cracksIn = [&](const Edges& ours, const Edges& others) {
					 int beside = 0;
					 for (const auto& edge : ours) {
						 for (const double share : {0.1, 0.5, 0.9}) {
							 const glm::dvec2 spot = edge.first + (edge.second - edge.first) * share;
							 if (!isBeside(spot, others, nullptr)) {
								 EXPECT_TRUE(isBeside(spot, ours, &edge)) << "size " << size << ", piece " << count;
								 ++beside;
							 }
						 }
					 }
					 return beside;
				};
				cracks += cracksIn(edges, allEdges) + cracksIn(allEdges, edges) > 0 ? 1 : 0;
				for (int sample = 0; sample < 100; ++sample) {
					const Vec2i64 at{wholeBetween(random, -2 * size, 2 * size), wholeBetween(random, -2 * size, 2 * size)};
					const Place	  place = ground.toPlace(at);
					if (seen.holds(place) != (whole.locate(place) >= 0)) {
						const glm::dvec2 spot = ground.toMeters(place) * 1000.0;
						EXPECT_TRUE(isBeside(spot, edges, nullptr) || isBeside(spot, allEdges, nullptr))
							<< "size " << size << ", piece " << count;
						++apart;
					}
				}
				++compared;
			}
			EXPECT_EQ(seen.mesh().validate(), "");
		}
	}
	EXPECT_LT(cracks * 10, compared);
	std::printf("[seen ground] %d comparisons, %d with a crack in one and not the other, %d spots apart\n", compared, cracks, apart);
}

// Shapes laid along both sides of the same slanted lines, a millimetre apart or over each other: gaps and slivers a new line
// can close, with the edge on both sides of them.
TEST(SeenGround, HairThinGapsAndSliversCanClose) {
	std::mt19937_64 random(21);
	int				held = 0;
	int				bare = 0;
	for (const Site& site : sites()) {
		const Frame ground = groundAt(site);
		for (int round = 0; round < 6; ++round) {
			const std::int64_t size = round % 2 == 0 ? 400 : 8'000;
			const auto		   spot = [&](std::int64_t reach) {
				return Vec2i64{wholeBetween(random, -reach, reach), wholeBetween(random, -reach, reach)};
			};
			const std::array<Vec2i64, 6> ends{spot(size), spot(size), spot(size), spot(size), spot(size), spot(size)};
			SeenGround					 seen(site.planet);
			std::vector<Ring>			 all;
			while (all.size() < 60) {
				const std::size_t line = random() % 3;
				Ring			  piece{ends[2 * line] + spot(1), ends[2 * line + 1] + spot(1), spot(size)};
				const int		  turn = cross(piece[1] - piece[0], piece[2] - piece[0]).sign();
				if (turn == 0) {
					continue;
				}
				if (turn < 0) {
					std::swap(piece[0], piece[1]);
				}
				seen.add(ground, std::span(&piece, 1));
				all.push_back(piece);
			}
			ASSERT_EQ(seen.mesh().validate(), "") << "round " << round;
			for (int sample = 0; sample < 200; ++sample) {
				const Vec2i64 at = sample % 2 == 0 ? spot(size) : all[random() % all.size()][random() % 3] + spot(12);
				double		  deepest = 0.0;
				double		  nearest = 1e300;
				for (const Ring& piece : all) {
					const double away = distanceToOutline(at, piece);
					if (pointInPolygon(at, piece) == PointInPolygon::Inside) {
						deepest = std::max(deepest, away);
					} else {
						nearest = std::min(nearest, away);
					}
				}
				if (deepest > 2.0) {
					EXPECT_TRUE(seen.holds(ground.toPlace(at))) << "round " << round;
					++held;
				} else if (deepest == 0.0 && nearest > 2.0) {
					EXPECT_FALSE(seen.holds(ground.toPlace(at))) << "round " << round;
					++bare;
				}
			}
		}
	}
	EXPECT_GT(held, 1'000);
	EXPECT_GT(bare, 1'000);
}

// Three pieces of what was seen in a town. The second has a tip as thin as a needle that ends 2 mm past the first one's corner,
// and the third runs along the same wall. nav::PatchableMesh rounds the tip to a line, which no triangle has. Then it leaves
// that line out of the third patch and drops the ground all round it, and a few patches later refreshWidths never returns.
TEST(SeenGround, ANeedlePastACornerKeepsTheGround) {
	const std::array<Ring, 3> pieces{
		Ring{{46'899, 24'600}, {46'752, 29'449}, {44'784, 29'449}},
		Ring{{46'754, 29'449}, {46'499, 29'449}, {46'499, 29'518}, {44'846, 29'449}, {17'570, 25'730}},
		Ring{{47'513, 24'551}, {47'309, 29'449}, {46'499, 29'449}},
	};
	for (const Site& site : sites()) {
		const Frame				 ground = groundAt(site);
		std::array<std::size_t, 3> order{0, 1, 2};
		do {
			SeenGround seen(site.planet);
			for (const std::size_t piece : order) {
				seen.add(ground, std::span(&pieces[piece], 1));
				ASSERT_EQ(seen.mesh().validate(), "") << "at latitude " << site.spot.latitude;
			}
			// All three together, worked out from the outlines.
			EXPECT_NEAR(seen.squareMeters(), 9.945, 0.03) << "at latitude " << site.spot.latitude;
		} while (std::ranges::next_permutation(order).found);
	}
}

// A new line has to be cut a good way into the ground there is. With kDeepMillimeters at 1, each of these left a hole that
// didn't close.
TEST(SeenGround, SmallShapesAcrossEachOtherClose) {
	const std::array<std::array<Ring, 2>, 2> pairs{{
		{Ring{{-1, 20}, {-11, -7}, {21, -19}}, Ring{{-1, 5}, {-3, -2}, {-8, -21}}},
		{Ring{{-10, -3}, {-1, -10}, {17, 20}}, Ring{{22, 14}, {-10, -9}, {-1, -3}}},
	}};
	for (const Site& site : sites()) {
		const Frame ground = groundAt(site);
		for (const std::array<Ring, 2>& pair : pairs) {
			SeenGround seen(site.planet);
			for (const Ring& shape : pair) {
				EXPECT_NO_THROW(seen.add(ground, std::span(&shape, 1))) << "at latitude " << site.spot.latitude;
			}
			EXPECT_EQ(seen.mesh().validate(), "");
		}
	}
}

// However many outlines lie one on another, once ground is seen all round them a new one beside them isn't cut with theirs.
TEST(SeenGround, BuriedOutlinesAreCutNoMore) {
	const Site& site = sites()[2];
	const Frame ground = groundAt(site);
	const auto	linesCutAfter = [&](int outlines) {
		 SeenGround seen(site.planet);
		 const auto add = [&](std::int64_t half) {
			 const Ring square{{-half, -half}, {half, -half}, {half, half}, {-half, half}};
			 return seen.add(ground, std::span(&square, 1)).linesCut;
		 };
		 for (int count = 0; count < outlines; ++count) {
			 add(5'000);
		 }
		 add(5'004);
		 return add(5'008);
	};
	const std::int64_t once = linesCutAfter(1);
	EXPECT_GT(once, 0);
	EXPECT_EQ(linesCutAfter(30), once);
}

TEST(PatchableMeshArgs, OnlyGroundComesToAMeshThatOnlyGrows) {
	const Site&	  site = sites().front();
	const Frame	  ground = groundAt(site);
	PatchableMesh mesh(site.planet, {.onlyGrows = true});
	NavOutline	  square;
	for (const Vec2i64& corner : {Vec2i64{0, 0}, Vec2i64{900, 0}, Vec2i64{900, 900}, Vec2i64{0, 900}}) {
		square.ring.push_back(ground.toPlace(corner));
	}
	const PatchReport report = mesh.applyPatch({.adds = {square}});
	EXPECT_THROW(mesh.applyPatch({.removes = report.added}), std::invalid_argument);
	EXPECT_THROW(mesh.applyPatch({.moves = {{report.added.front(), square.ring}}}), std::invalid_argument);
	square.blocked = true;
	EXPECT_THROW(mesh.applyPatch({.adds = {square}}), std::invalid_argument);
	EXPECT_EQ(mesh.validate(), "");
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
			// Nearly the whole way round to the other side, straight on past the place 10 m east.
			const glm::dvec3 here = glm::normalize(glm::dvec3(directionOf(at(0.0, 0.0))));
			const glm::dvec3 there = glm::normalize(glm::dvec3(directionOf(at(10.0, 0.0))));
			toward(at(0.0, 0.0), placeToward(site.planet, glm::normalize(there - here) * 0.02 - here), at(70.0, 0.0));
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

// What waits and what is in the mesh meet along a line, or leave a gap.
TEST(SeenGround, AnOutlineOverAGapIsSeenWhenTheGapIsAHair) {
	for (const Site& site : sites()) {
		const Frame ground = groundAt(site);
		const auto	places = [&](const Ring& ring) {
			 std::vector<Place> out;
			 for (const Vec2i64& corner : ring) {
				 out.push_back(ground.toPlace(corner));
			 }
			 return out;
		};
		for (const std::int64_t gap : {-300, -5, -1, 0, 1, 6, 40, 700}) {
			SCOPED_TRACE("latitude " + std::to_string(site.spot.latitude) + ", a gap of " + std::to_string(gap) + " mm");
			const Ring		 west{{-9'000, -9'000}, {0, -9'000}, {300, 9'000}, {-9'000, 9'000}};
			const Frame		 eye(site.planet, ground.toPlace(Vec2i64{4'000, 0}));
			const Ring		 eastInGround{{gap, -9'000}, {9'000, -9'000}, {9'000, 9'000}, {300 + gap, 9'000}};
			const SeenShape	 east(site.planet, eye, carried(ground, eye, eastInGround));
			const std::array waiting{&east};
			SeenGround		 seen(site.planet);
			seen.add(ground, std::span(&west, 1));
			EXPECT_EQ(seen.isSeen(places({{-1'000, -500}, {1'500, -500}, {1'500, 500}, {-1'000, 500}}), waiting), gap <= 1);
			EXPECT_EQ(seen.isSeen(places({{-1'000, 500}, {1'500, 500}, {1'500, -500}, {-1'000, -500}}), waiting), gap <= 1)
				<< "the other way round";
			EXPECT_TRUE(seen.isSeen(places({{-3'000, -500}, {-1'000, -500}, {-1'000, 500}, {-3'000, 500}}), waiting));
			EXPECT_TRUE(seen.isSeen(places({{2'000, -500}, {4'000, -500}, {4'000, 500}, {2'000, 500}}), waiting));
			EXPECT_FALSE(seen.isSeen(places({{8'000, -500}, {10'000, -500}, {10'000, 500}, {8'000, 500}}), waiting));
			EXPECT_FALSE(seen.isSeen(places({{-1'000, -9'500}, {1'500, -9'500}, {1'500, -8'500}, {-1'000, -8'500}}), waiting));
		}
	}
}

// An outline on ground that is seen but for a hole in it, which a shape that waits fills or leaves.
TEST(SeenGround, AHoleUnderAnOutlineIsFound) {
	const Site&				  site = sites()[2];
	const Frame				  ground = groundAt(site);
	const std::array<Ring, 4> round{{
		{{-5'000, -5'000}, {5'000, -5'000}, {5'000, -20}, {-5'000, -20}},
		{{-5'000, 20}, {5'000, 20}, {5'000, 5'000}, {-5'000, 5'000}},
		{{-5'000, -100}, {-20, -100}, {-20, 100}, {-5'000, 100}},
		{{20, -100}, {5'000, -100}, {5'000, 100}, {20, 100}},
	}};
	SeenGround				  seen(site.planet);
	seen.add(ground, round);
	std::vector<Place> outline;
	for (const Vec2i64& corner : {Vec2i64{-1'000, -900}, Vec2i64{1'500, -900}, Vec2i64{1'500, 700}, Vec2i64{-1'000, 700}}) {
		outline.push_back(ground.toPlace(corner));
	}
	const auto isSeenWith = [&](const Ring& ring) {
		const SeenShape shape(site.planet, ground, ring);
		return seen.isSeen(outline, std::array{&shape});
	};
	EXPECT_FALSE(isSeenWith({{300, 300}, {600, 300}, {600, 600}, {300, 600}})) << "beside the hole";
	EXPECT_FALSE(isSeenWith({{-25, -25}, {5, -25}, {5, 25}, {-25, 25}})) << "over some of it";
	EXPECT_TRUE(isSeenWith({{-25, -25}, {25, -25}, {25, 25}, {-25, 25}}));
}

// No edge of what is seen comes near an outline well inside a hole, or well inside seen ground.
TEST(SeenGround, AnOutlineWellInsideAHoleIsNotSeen) {
	for (const Site& site : sites()) {
		const Frame				  ground = groundAt(site);
		const std::array<Ring, 4> round{{
			{{-20'000, -20'000}, {20'000, -20'000}, {20'000, -5'000}, {-20'000, -5'000}},
			{{-20'000, 5'000}, {20'000, 5'000}, {20'000, 20'000}, {-20'000, 20'000}},
			{{-20'000, -6'000}, {-5'000, -6'000}, {-5'000, 6'000}, {-20'000, 6'000}},
			{{5'000, -6'000}, {20'000, -6'000}, {20'000, 6'000}, {5'000, 6'000}},
		}};
		SeenGround				  seen(site.planet);
		seen.add(ground, round);
		const auto squareAt = [&](std::int64_t east) {
			const std::array<Vec2i64, 4> corners{{{east - 1'000, -1'000}, {east + 1'000, -1'000}, {east + 1'000, 1'000}, {east - 1'000, 1'000}}};
			std::vector<Place>			 outline;
			for (const Vec2i64& corner : corners) {
				outline.push_back(ground.toPlace(corner));
			}
			return outline;
		};
		const SeenShape filling(site.planet, ground, {{-7'000, -7'000}, {7'000, -7'000}, {7'000, 7'000}, {-7'000, 7'000}});
		EXPECT_FALSE(seen.isSeen(squareAt(0), {}));
		EXPECT_TRUE(seen.isSeen(squareAt(0), std::array{&filling}));
		EXPECT_TRUE(seen.isSeen(squareAt(12'000), {}));
		EXPECT_FALSE(seen.isSeen(squareAt(40'000), {})) << "outside it all";
	}
}

// Looks that are buried in others are never read again, however many there are.
TEST(SeenGround, AskingReadsNoOutlineThatIsBuried) {
	std::mt19937_64	   random(23);
	const Site&		   site = sites()[2];
	const Frame		   ground = groundAt(site);
	const SeenShape	   disc = discRound(site.planet, ground.origin(), kSight);
	const SeenShape	   waiting = discRound(site.planet, ground.toPlace(Vec2i64{59'000, 0}), kSight);
	const std::array   waitingOnes{&waiting};
	SeenGround		   seen(site.planet);
	std::vector<Place> outline;
	for (const Vec2i64& corner : {Vec2i64{28'000, -500}, Vec2i64{31'000, -500}, Vec2i64{31'000, 500}, Vec2i64{28'000, 500}}) {
		outline.push_back(ground.toPlace(corner));
	}
	seen.add(disc.frame, std::span(&disc.outline, 1));
	std::int64_t before = 0;
	EXPECT_TRUE(seen.isSeen(outline, waitingOnes, &before));
	EXPECT_GT(before, 0);
	EXPECT_LT(before, 10);
	for (int count = 0; count < 200; ++count) {
		const SeenShape buried = discRound(
			site.planet,
			ground.toPlace(Vec2i64{wholeBetween(random, 24'000, 25'000), wholeBetween(random, -1'000, 1'000)}),
			wholeBetween(random, 3'000, 4'000)
		);
		seen.add(buried.frame, std::span(&buried.outline, 1));
	}
	std::int64_t after = 0;
	EXPECT_TRUE(seen.isSeen(outline, waitingOnes, &after));
	EXPECT_EQ(after, before);
}

// A shape with a bite out of it, waiting: an outline with every corner on the shape can still run over the bite.
TEST(SeenGround, AnOutlineOverABiteIsNotSeen) {
	const Planet	 planet(kEarthRadiusMillimeters);
	const Frame		 frame(planet, placeAtLatitudeLongitude(planet, 60.0, 40.0));
	const SeenShape	 bitten(planet, frame, {{-9'000, -9'000}, {9'000, -9'000}, {9'000, 9'000}, {0, 1'000}, {-9'000, 9'000}});
	const SeenGround seen(planet);
	const auto		 isSeen = [&](const Ring& outline) {
		  std::vector<Place> places;
		  for (const Vec2i64& corner : outline) {
			  places.push_back(frame.toPlace(corner));
		  }
		  return seen.isSeen(places, std::array{&bitten});
	};
	EXPECT_FALSE(isSeen({{-8'000, -8'000}, {8'000, -8'000}, {8'000, 7'000}, {-8'000, 7'000}}));
	EXPECT_TRUE(isSeen({{-8'000, -8'000}, {8'000, -8'000}, {8'000, 500}, {-8'000, 500}}));
}

TEST(SeenGround, GroundCoversAnOutlineInAFrame) {
	const Planet	planet(kEarthRadiusMillimeters);
	const SeenShape disc = discRound(planet, placeAtLatitudeLongitude(planet, 60.0, 40.0), kSight);
	SeenGround		seen(planet);
	seen.add(disc.frame, std::span(&disc.outline, 1));
	SeenEdgesRead read;
	const SeenGroundInFrame inFrame(seen.mesh(), disc.frame, read);
	EXPECT_TRUE(inFrame.groundCovers(sightPolygon({5'000, 0}, 20'000)));
	EXPECT_FALSE(inFrame.groundCovers(sightPolygon({15'000, 0}, 20'000)));
}

// A line over ground explored far to either side of it reads the edges near the line and not the rest.
TEST(SeenGround, ALongLineReadsWhatIsNearIt) {
	const Site&	 site = sites()[2];
	const Frame	 ground = groundAt(site);
	SeenGround	 seen(site.planet);
	std::int64_t edges = 0;
	for (int north = -6; north <= 6; ++north) {
		for (int east = -6; east <= 6; ++east) {
			const SeenShape disc = discRound(site.planet, ground.toPlace(glm::dvec2{east * 300.0, north * 300.0}), kSight);
			seen.add(disc.frame, std::span(&disc.outline, 1));
			edges += static_cast<std::int64_t>(disc.outline.size());
		}
	}
	std::int64_t read = 0;
	EXPECT_FALSE(seen.lastSeenToward(
		ground.toPlace(glm::dvec2{-2'000.0, -1'850.0}), ground.toPlace(glm::dvec2{1'850.0, 2'000.0}), {}, &read
	));
	EXPECT_GT(read, 0);
	EXPECT_LT(read, edges / 2);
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

// What was read of the edge for one look isn't used for a look from elsewhere, or once the ground has grown.
TEST(SeenGround, EachLookIsCutToTheEdgeAsItLies) {
	for (const Site& site : sites()) {
		const Frame ground = groundAt(site);
		const auto	discAt = [&](const Vec2i64& middle, std::int64_t radius) {
			 return discRound(site.planet, ground.toPlace(middle), radius);
		};
		SeenGround asked(site.planet);
		SeenGround fresh(site.planet);
		const auto expectSame = [&](const SeenShape& shape) {
			std::vector<Ring> pieces;
			std::vector<Ring> expected;
			EXPECT_EQ(asked.frontier(shape, pieces), fresh.frontier(shape, expected));
			EXPECT_EQ(pieces, expected);
		};
		for (SeenGround* record : {&asked, &fresh}) {
			record->add(ground, std::array{discAt({0, 0}, 20'000).outline});
		}
		const SeenShape	  north = discAt({10'000, -10'000}, 18'000);
		std::vector<Ring> pieces;
		asked.frontier(discAt({0, 0}, 25'000), pieces);
		expectSame(discAt({4'000, 0}, 20'000));
		asked.frontier(discAt({8'000, 0}, 20'000), pieces);
		for (SeenGround* record : {&asked, &fresh}) {
			record->add(north.frame, std::array{north.outline});
		}
		expectSame(discAt({8'000, 0}, 20'000));
	}
}
