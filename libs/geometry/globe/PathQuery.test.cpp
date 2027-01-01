#include "PathQuery.h"
#include "../nav/FlatNavMesh.h"
#include "../nav/LimitPolygon.h"
#include "../nav/PathLayouts.test.h"
#include "../predicates/Predicates.h"
#include "ApexView.h"
#include "PatchableMesh.h"
#include "PathSurface.h"
#include "PlaceSamples.test.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <iterator>
#include <limits>
#include <numbers>
#include <optional>
#include <random>
#include <string>
#include <unordered_set>
#include <utility>
#include <vector>

using namespace geometry;
using namespace geometry::globe;
using namespace geometry::globe::testing;

namespace {

	using Known = std::unordered_set<std::uint64_t>;
	using Meters = glm::dvec2;

	double lengthOf(const Planet& planet, const PathResult& path) {
		double meters = 0.0;
		for (std::size_t at = 1; at < path.points.size(); ++at) {
			meters += groundDistanceMeters(planet, path.points[at - 1], path.points[at]);
		}
		return meters * 1000.0;
	}

	double distanceBetween(const Vec2i64& one, const Vec2i64& other) {
		return std::hypot(static_cast<double>(one.x - other.x), static_cast<double>(one.y - other.y));
	}

	// A flat layout, and the same one laid on the planet.
	struct Laid {
		Frame				 frame;
		nav::NavMesh		 flat;
		bool				 same = false; // whether both meshes were cut into the same triangles
		globe::PatchableMesh round;

		Laid(const Planet& planet, const Place& middle, const nav::NavMeshInput& layout)
			: frame(planet, middle),
			  round(planet) {
			globe::PatchEdits edits;
			for (const nav::NavInputPolygon& polygon : layout.polygons) {
				NavOutline outline{
					.ring = {},
					.blocked = polygon.blocked,
					.provenanceId = polygon.provenanceId,
					.openingId = polygon.openingId,
				};
				outline.blockerGroup = polygon.blockerGroup;
				for (const Vec2i64& corner : polygon.ring) {
					outline.ring.push_back(frame.toPlace(corner));
				}
				edits.adds.push_back(std::move(outline));
			}
			for (const nav::DoorPortal& door : layout.doors) {
				edits.doorAdds.push_back({door.openingId, frame.toPlace(door.a), frame.toPlace(door.b), door.clearWidthMm});
			}
			round.applyPatch(edits);
			round.refreshWidths();
			// Four corners all but on a circle are cut one way or the other by how they round, so try other roundings.
			const std::vector<nav::NavInputPolygon> split = splitLikeTheGround(layout.polygons);
			for (std::uint64_t attempt = 0; attempt < 20 && !same; ++attempt) {
				const auto nudged = [attempt](const Vec2i64& corner) {
					std::mt19937_64 random(attempt * 7'919 + static_cast<std::uint64_t>(corner.x * 1'000'003 + corner.y));
					random.discard(3);
					return attempt == 0 ? corner : corner + Vec2i64{wholeBetween(random, -1, 1), wholeBetween(random, -1, 1)};
				};
				nav::NavMeshInput input{.polygons = split, .doors = {}};
				for (nav::NavInputPolygon& polygon : input.polygons) {
					std::ranges::transform(polygon.ring, polygon.ring.begin(), nudged);
				}
				for (const nav::DoorPortal& door : layout.doors) {
					input.doors.push_back({door.openingId, nudged(door.a), nudged(door.b), door.clearWidthMm});
				}
				flat = nav::buildNavMesh(input);
				same = sameTriangles();
			}
		}

		// Whether both meshes were cut into the same triangles. Four corners all but on a circle can go either way.
		bool sameTriangles() const {
			using Corners = std::array<Vec2i64, 3>;
			const auto before = [](const Vec2i64& one, const Vec2i64& other) {
				return std::pair(one.x, one.y) < std::pair(other.x, other.y);
			};
			std::vector<Vec2i64> known;
			std::vector<Corners> ours;
			std::vector<Corners> theirs;
			for (const nav::NavTriangle& triangle : flat.triangles) {
				Corners& corners = ours.emplace_back();
				std::ranges::transform(triangle.v, corners.begin(), [&](std::uint32_t id) { return flat.vertices[id]; });
				known.insert(known.end(), corners.begin(), corners.end());
			}
			for (std::size_t at = 0; at < round.triangles().size(); ++at) {
				if (round.triangleLive(static_cast<int>(at))) {
					Corners& corners = theirs.emplace_back();
					std::ranges::transform(round.triangles()[at].v, corners.begin(), [&](int id) {
						const Meters where = frame.toMeters(round.vertices()[static_cast<std::size_t>(id)]) * 1000.0;
						return *std::ranges::min_element(known, {}, [&](const Vec2i64& corner) {
							return std::hypot(static_cast<double>(corner.x) - where.x, static_cast<double>(corner.y) - where.y);
						});
					});
				}
			}
			for (std::vector<Corners>* triangles : {&ours, &theirs}) {
				for (Corners& corners : *triangles) {
					std::ranges::sort(corners, before);
				}
				std::ranges::sort(*triangles, [&](const Corners& one, const Corners& other) {
					return std::ranges::lexicographical_compare(one, other, before);
				});
			}
			return ours == theirs;
		}

		// Whether rounding to a place, or how the corners here are nudged, could put the spot in the next triangle.
		bool nearALine(const Vec2i64& spot) const {
			for (const nav::NavTriangle& triangle : flat.triangles) {
				for (std::size_t side = 0; side < 3; ++side) {
					const Vec2i64& from = flat.vertices[triangle.v[side]];
					if (distanceToSegment(spot, from, flat.vertices[triangle.v[(side + 1) % 3]]) < 4.0) {
						return true;
					}
				}
			}
			return false;
		}

		// Where a line crosses an edge of the cube it has a corner more on the ground. The flat outlines get it too, so
		// that both searches walk the same triangles.
		std::vector<nav::NavInputPolygon> splitLikeTheGround(std::vector<nav::NavInputPolygon> polygons) const {
			std::vector<Vec2i64> corners;
			for (std::size_t at = 0; at < round.triangles().size(); ++at) {
				if (!round.triangleLive(static_cast<int>(at))) {
					continue;
				}
				for (const int corner : round.triangles()[at].v) {
					const Meters where = frame.toMeters(round.vertices()[static_cast<std::size_t>(corner)]) * 1000.0;
					corners.push_back({std::llround(where.x), std::llround(where.y)});
				}
			}
			std::ranges::sort(corners, {}, [](const Vec2i64& corner) { return std::pair(corner.x, corner.y); });
			corners.erase(std::ranges::unique(corners).begin(), corners.end());
			for (nav::NavInputPolygon& polygon : polygons) {
				std::vector<Vec2i64> ring;
				for (std::size_t at = 0; at < polygon.ring.size(); ++at) {
					const Vec2i64							from = polygon.ring[at];
					const Vec2i64							to = polygon.ring[(at + 1) % polygon.ring.size()];
					std::vector<std::pair<double, Vec2i64>> between;
					for (const Vec2i64& corner : corners) {
						const double along = distanceBetween(from, corner);
						if (along > 3.0 && distanceBetween(corner, to) > 3.0 && distanceToSegment(corner, from, to) < 1.6) {
							between.emplace_back(along, corner);
						}
					}
					std::ranges::sort(between, {}, &std::pair<double, Vec2i64>::first);
					ring.push_back(from);
					for (const auto& [along, corner] : between) {
						ring.push_back(corner);
					}
				}
				polygon.ring = std::move(ring);
			}
			return polygons;
		}
	};

	struct Layout {
		std::string								 name;
		nav::NavMeshInput						 input;
		std::vector<std::pair<Vec2i64, Vec2i64>> walks;
	};

	// Moves every corner up to `most` millimetres, the same way wherever it is found, so that no four are on one circle:
	// which way a square's diagonal runs is chance, and a disc's walk is pulled in along it.
	Vec2i64 shaken(const Vec2i64& corner, std::int64_t most) {
		std::mt19937_64 random(static_cast<std::uint64_t>(corner.x * 1'000'003 + corner.y));
		random.discard(3);
		return corner + Vec2i64{wholeBetween(random, -most, most), wholeBetween(random, -most, most)};
	}

	std::vector<Layout> layouts() {
		using namespace nav::testing;
		std::vector<Layout> all{
			{"sealed room", buildBoxRoom(false), {{kOutside, kInside}}},
			{"room with a door", buildBoxRoom(true), {{kOutside, kInside}}},
			{"T junction", tJunction(false), {{kNorthOfT, kSouthOfT}}},
			{"T junction group", tJunction(true), {{kNorthOfT, kSouthOfT}}},
			{"gapped band", buildGappedBand(), {{{2000, 300}, {2000, 1700}}}},
			{"wall gap",
			 buildWallGap(400),
			 {{belowWallGap(400), aboveWallGap(400)}, {{2000, 880}, {3500, 300}}, {{2000, 880}, aboveWallGap(400)}}},
			{"wall by water", buildWallGap(400, -11), {{belowWallGap(400), aboveWallGap(400)}}},
			{"slot", slotLayout(), {{{2000, 300}, {2000, 1700}}}},
			{"strip", sliverStrip(), {{{200, 20}, {5800, 20}}}},
			{"narrow door", clearWidthRoom(), {{{1500, 500}, {1500, 1500}}}},
			{"door between walls", doorBetweenWalls(), {{kOutside, kInside}}},
			{"facing tips", facingTips(), {{{2000, 200}, {2000, 1800}}}},
			{"filled slot", filledSlot(), {{{-2500, 0}, {2500, 0}}, {{-2500, 0}, {0, 0}}}},
			{"referee", refereeInput(refereeRects()), {{{5400, 3000}, {4300, 3000}}}},
		};
		for (std::uint32_t seed = 0; seed < 6; ++seed) {
			std::mt19937 random(seed);
			all.push_back({"wall and posts " + std::to_string(seed), refereeInput(wallAndPosts(random)), {}});
			all.push_back({"walls and posts " + std::to_string(seed), refereeInput(wallsAndPosts(random), true), {}});
		}
		for (Layout& layout : all) {
			const std::int64_t most = layout.name == "slot" || layout.name == "strip" ? 6 : 30;
			for (nav::NavInputPolygon& polygon : layout.input.polygons) {
				for (Vec2i64& corner : polygon.ring) {
					corner = shaken(corner, most);
				}
			}
			for (nav::DoorPortal& door : layout.input.doors) {
				door.a = shaken(door.a, most);
				door.b = shaken(door.b, most);
			}
		}
		return all;
	}

	NavOutline outline(const Frame& frame, const std::vector<Meters>& corners, bool blocked, std::int64_t name) {
		NavOutline made{.ring = {}, .blocked = blocked, .provenanceId = name};
		for (const Meters& corner : corners) {
			made.ring.push_back(frame.toPlace(corner));
		}
		return made;
	}

	std::vector<Meters> circle(const Meters& middle, double radius, int corners, double turn = 0.0) {
		std::vector<Meters> ring;
		for (int corner = 0; corner < corners; ++corner) {
			const double angle = turn + 2.0 * std::numbers::pi * corner / corners;
			ring.push_back(middle + Meters{std::cos(angle), std::sin(angle)} * radius);
		}
		return ring;
	}

	// The shortest walk through any corridor that enters no triangle twice, by trying them all.
	class EveryCorridor {
	  public:
		using Surface = nav::search::PathSurface<NavView>;
		using Portal = nav::search::Portal<Surface::Spot>;

		EveryCorridor(const NavView& view, const Place& start, const Place& goal, std::int64_t agentRadiusMm)
			: mesh(view),
			  surface(view, start),
			  startSpot(surface.spot(start)),
			  goalSpot(surface.spot(goal)),
			  goalTriangle(surface.locate(view, goal)),
			  radiusMm(agentRadiusMm) {
			follow(surface.locate(view, start), -1);
		}

		double shortest = std::numeric_limits<double>::infinity();

	  private:
		// To the last corner the portals bend it at, and straight on from there.
		double pulledLength() const {
			auto funnel = nav::search::funnelAt(startSpot, -1);
			nav::search::pull(surface, funnel, portals, [](const auto&) {});
			return funnel.length + surface.distance(funnel.apex, goalSpot);
		}

		void follow(std::int32_t triangle, int entry) {
			if (triangle == goalTriangle) {
				portals.push_back({goalSpot, goalSpot, -1});
				shortest = std::min(shortest, pulledLength());
				portals.pop_back();
				return;
			}
			if (pulledLength() >= shortest) {
				return; // no way on from here is shorter
			}
			entered.insert(triangle);
			const nav::NavTriangle& face = mesh.triangle(triangle);
			for (int edge = 0; edge < 3; ++edge) {
				const std::int32_t next = face.neighbor[edge];
				if (edge == entry || next < 0 || entered.contains(next) || !nav::search::traversable(mesh, next, belief)) {
					continue;
				}
				if (entry >= 0) {
					const int apex = nav::search::apexVertexOfEdgePair(entry, edge);
					if (!nav::search::widthAdmits(face, apex, 2 * radiusMm) ||
						!clearance.admits(mesh, triangle, apex, 2 * radiusMm, radiusMm, belief, touched)) {
						continue;
					}
				}
				const auto isCorner = [&](int corner) {
					return nav::search::isCorner(mesh, triangle, corner, belief);
				};
				const auto span = nav::search::portalSpan(surface, mesh, triangle, edge, static_cast<double>(radiusMm), isCorner);
				portals.push_back({span.left, span.right, -1});
				follow(next, nav::search::sharedEdgeIndex(mesh.triangle(next), triangle));
				portals.pop_back();
			}
			entered.erase(triangle);
		}

		NavView							 mesh;
		Surface							 surface;
		Surface::Spot					 startSpot;
		Surface::Spot					 goalSpot;
		std::int32_t					 goalTriangle;
		std::int64_t					 radiusMm;
		nav::SearchBelief				 belief;
		nav::search::BeliefClearance	 clearance;
		nav::search::Touched			 touched;
		std::vector<Portal>				 portals;
		std::unordered_set<std::int32_t> entered;
	};

	globe::PatchableMesh meshOf(const Planet& planet, std::vector<NavOutline> outlines) {
		globe::PatchableMesh mesh(planet);
		mesh.applyPatch({.adds = std::move(outlines)});
		mesh.refreshWidths();
		return mesh;
	}

	double millimetersBetween(const Planet& planet, const Place& one, const Place& other) {
		return groundDistanceMeters(planet, one, other) * 1000.0;
	}

} // namespace

// The mesh's edge narrows a way as an obstacle does, here to 1 m beside a spike. Ground added past the edge dissolves it
// and the way widens; taken off again, it narrows.
TEST(GlobePathQuery, DissolvedEdgeWidensAgain) {
	const Planet planet(kEarthRadiusMillimeters);
	const Frame	 frame(planet, placeAtLatitudeLongitude(planet, 60.0, 40.0));
	const auto	 laid = [&](const std::vector<Vec2i64>& corners, bool blocked, std::int64_t name) {
		  NavOutline made{.ring = {}, .blocked = blocked, .provenanceId = name};
		  for (const Vec2i64& corner : corners) {
			  made.ring.push_back(frame.toPlace(corner));
		  }
		  return made;
	};
	const std::vector<Vec2i64> limit = nav::limitPolygon({0, 0}, 10000);
	globe::PatchableMesh	   mesh =
		meshOf(planet, {laid(limit, false, 1), laid({{-500, -12000}, {500, -12000}, {0, limit[4].y - 1020}}, true, -2)});
	const Place west = frame.toPlace(Vec2i64{-5000, 0});
	const Place east = frame.toPlace(Vec2i64{5000, 0});
	const auto	passes = [&](std::int64_t radius) {
		 return pathThrough(mesh.view(), west, east, radius).reachable;
	};
	EXPECT_TRUE(passes(400));
	EXPECT_FALSE(passes(600));

	const nav::RingId added = mesh.applyPatch({.adds = {laid(nav::limitPolygon({0, 8000}, 10000), false, 1)}}).added.front();
	mesh.refreshWidths();
	ASSERT_EQ(mesh.validate(), "");
	EXPECT_TRUE(passes(600));

	mesh.applyPatch({.removes = {added}});
	mesh.refreshWidths();
	ASSERT_EQ(mesh.validate(), "");
	EXPECT_FALSE(passes(600));
	EXPECT_TRUE(passes(400));
}

// A view taken before a patch gets no path while widths lag, and after that what a fresh view gets.
TEST(GlobePathQuery, ViewTakenBeforeAPatch) {
	const Planet		 planet(kEarthRadiusMillimeters);
	const Frame			 frame(planet, placeAtLatitudeLongitude(planet, 60.0, 40.0));
	globe::PatchableMesh mesh = meshOf(planet, {outline(frame, {{-9, -9}, {9, -9}, {9, 9}, {-9, 9}}, false, 1)});
	const globe::NavView early = mesh.view();
	const std::uint64_t	 epoch = early.epoch();
	const Place			 from = frame.toPlace(Meters{-7, 0});
	const Place			 to = frame.toPlace(Meters{7, 0});
	ASSERT_TRUE(pathThrough(early, from, to, 300).reachable);
	mesh.applyPatch({.adds = {outline(frame, {{-1, -3}, {1, -3}, {1, 3}, {-1, 3}}, true, 2)}});
	EXPECT_NE(early.epoch(), epoch);
	EXPECT_FALSE(early.widthsCurrent());
	EXPECT_DEBUG_DEATH(EXPECT_FALSE(pathThrough(early, from, to, 300).reachable), "widths lag");
	mesh.refreshWidths();
	const PathResult old = pathThrough(early, from, to, 300);
	ASSERT_TRUE(old.reachable);
	EXPECT_DOUBLE_EQ(old.cost, pathThrough(mesh.view(), from, to, 300).cost);
}

TEST(GlobePathQuery, FlatLayoutsOnTheGround) {
	std::mt19937_64			  random(21);
	const std::vector<Planet> all = planets();
	const std::vector<Layout> laidOut = layouts();
	std::size_t				  turn = 0;
	std::mt19937_64			  sliced(1969);
	int						  extents = 0;
	int						  alike = 0;
	int						  unlike = 0;
	int						  found = 0;
	int						  refused = 0;
	int						  longer = 0;
	for (const Spot& spot :
		 {Spot{0.0, 10.0}, Spot{60.0, 40.0}, Spot{80.0, -100.0}, Spot{89.99999, 20.0}, Spot{90.0, 0.0}, Spot{35.264389682754654, 45.0}}) {
		for (const Layout& layout : laidOut) {
			const Planet& planet = all[turn++ % all.size()];
			const Laid	  laid(planet, placeAtLatitudeLongitude(planet, spot.latitude, spot.longitude), layout.input);
			SCOPED_TRACE(layout.name + " at latitude " + std::to_string(spot.latitude));
			ASSERT_EQ(laid.round.validate(), "");
			++(laid.same ? alike : unlike);
			std::vector<std::pair<Vec2i64, Vec2i64>> walks = layout.walks;
			Vec2i64									 low = layout.input.polygons.front().ring.front();
			Vec2i64									 high = low;
			for (const Vec2i64& corner : layout.input.polygons.front().ring) {
				low = {std::min(low.x, corner.x), std::min(low.y, corner.y)};
				high = {std::max(high.x, corner.x), std::max(high.y, corner.y)};
			}
			const auto anywhere = [&] {
				return Vec2i64{wholeBetween(random, low.x, high.x), wholeBetween(random, low.y, high.y)};
			};
			while (walks.size() < 14) {
				const std::pair<Vec2i64, Vec2i64> walk{anywhere(), anywhere()};
				if (!laid.nearALine(walk.first) && !laid.nearALine(walk.second)) {
					walks.push_back(walk);
				}
			}
			const Known none;
			Known		some;
			Known		doors;
			for (const nav::NavInputPolygon& polygon : layout.input.polygons) {
				if (polygon.provenanceId > 1 && random() % 2 == 0) {
					some.insert(static_cast<std::uint64_t>(polygon.provenanceId));
				}
				if (random() % 2 == 0) {
					doors.insert(static_cast<std::uint64_t>(polygon.openingId));
				}
			}
			for (const nav::BeliefFilter& belief :
				 {nav::BeliefFilter{}, nav::BeliefFilter{&none, &none}, nav::BeliefFilter{&some, &doors}}) {
				for (const auto& [from, to] : walks) {
					for (const std::int64_t radius : {0, 15, 150, 300}) {
						const nav::PathResult flat = nav::pathThrough(nav::navView(laid.flat), from, to, radius, belief);
						const PathResult	  walk =
							pathThrough(laid.round.view(), laid.frame.toPlace(from), laid.frame.toPlace(to), radius, belief);
						ASSERT_EQ(walk.reachable, flat.reachable) << radius;
						const Place start = laid.frame.toPlace(from);
						ReachFrom	reach(laid.round.view(), start, laid.frame.toPlace(to), radius, belief);
						ASSERT_EQ(reach.reaches(laid.frame.toPlace(to)), walk.reachable) << radius;
						// What it has found out by now is of use to the next question, and must not mislead it.
						for (const auto& [otherFrom, otherTo] : walks) {
							const Place other = laid.frame.toPlace(otherFrom);
							ASSERT_EQ(reach.reaches(other), pathThrough(laid.round.view(), start, other, radius, belief).reachable) << radius;
						}
						ReachFrom inSlices(
							laid.round.view(),
							start,
							laid.frame.toPlace(to),
							radius,
							belief,
							sliced() % 2 == 0 ? ReachFrom::Lives::OnOneMesh : ReachFrom::Lives::OverPatches
						);
						for (const auto& [otherFrom, otherTo] : walks) {
							const Place			other = laid.frame.toPlace(otherTo);
							std::optional<bool> isReached;
							while (!isReached.has_value()) {
								std::size_t steps = 1 + sliced() % 40;
								isReached = inSlices.reaches(other, steps);
								if (sliced() % 4 == 0) {
									(void)inSlices.extent(sliced() % 60);
								}
							}
							ASSERT_EQ(isReached, pathThrough(laid.round.view(), start, other, radius, belief).reachable) << radius;
						}
						// What was asked before is nothing to how far the ground reaches, nor to how many steps are too few to tell.
						for (const std::size_t mostSteps : {static_cast<std::size_t>(sliced() % 60), std::size_t{2000}}) {
							ReachFrom						  fresh(laid.round.view(), start, laid.frame.toPlace(to), radius, belief);
							const std::optional<GroundExtent> expected = fresh.extent(mostSteps);
							for (ReachFrom* const asked : {&reach, &inSlices}) {
								const std::optional<GroundExtent> extent = asked->extent(mostSteps);
								ASSERT_EQ(extent.has_value(), expected.has_value()) << radius << ", " << mostSteps << " steps";
								if (extent.has_value()) {
									++extents;
									ASSERT_EQ(extent->millimeters(), expected->millimeters()) << radius;
								}
							}
						}
						if (!flat.reachable) {
							++refused;
							continue;
						}
						++found;
						double flatLength = 0.0;
						for (std::size_t at = 1; at < flat.points.size(); ++at) {
							flatLength += distanceBetween(flat.points[at - 1], flat.points[at]);
						}
						if (belief.knownSegments != nullptr && walk.cost > flat.cost + 4.0) {
							++longer; // a gap past a wall it doesn't know, which the flat widths let it through too wide for
							continue;
						}
						if (!laid.same) {
							ASSERT_NEAR(walk.cost, flat.cost, 100.0) << radius; // each pulled in along its own diagonals
							continue;
						}
						ASSERT_NEAR(walk.cost, flat.cost, 4.0) << radius;
						ASSERT_NEAR(lengthOf(planet, walk), flatLength, 4.0) << radius;
					}
				}
			}
		}
	}
	EXPECT_GT(alike, 5 * unlike);
	EXPECT_GT(found, 10'000);
	EXPECT_GT(refused, 1'000);
	EXPECT_LT(longer, found / 500);
	EXPECT_GT(extents, 0);
}

// A few steps at a time, while things are set down and taken away in the middle of it: what it keeps of each patch still
// holds, so the last answers are those of the last ground.
TEST(GlobePathQuery, ReachFromOverPatchesTellsOfTheLastGround) {
	constexpr std::int64_t kRadius = 300;
	constexpr double	   kSide = 30.0;
	const Planet		   planet(kEarthRadiusMillimeters);
	const Frame			   frame(planet, placeAtLatitudeLongitude(planet, 60.0, 40.0));
	std::mt19937_64		   random(1969);
	const auto			   between = [&random](double low, double high) {
		return low + (high - low) * static_cast<double>(random() % 10'000) / 10'000.0;
	};
	std::int64_t name = 1;
	const auto	 thing = [&] {
		  const Meters middle{between(-kSide, kSide), between(-kSide, kSide)};
		  const Meters half = random() % 2 == 0 ? Meters{between(1.0, 8.0), 0.15} : Meters{0.15, between(1.0, 8.0)};
		  ++name;
		  return outline(
			  frame,
			  {middle - half, middle + Meters{half.x, -half.y}, middle + half, middle + Meters{-half.x, half.y}},
			  true,
			  random() % 2 == 0 ? name : -name
		  );
	};
	std::vector<NavOutline> first{outline(frame, {{-kSide, -kSide}, {kSide, -kSide}, {kSide, kSide}, {-kSide, kSide}}, false, 1)};
	for (int count = 0; count < 40; ++count) {
		first.push_back(thing());
	}
	globe::PatchableMesh	   mesh(planet);
	std::vector<nav::RingId>   standing = mesh.applyPatch({.adds = std::move(first)}).added;
	std::array<std::size_t, 3> kept{};
	standing.erase(standing.begin());
	mesh.refreshWidths();

	for (int round = 0; round < 300; ++round) {
		const auto anywhere = [&] {
			return frame.toPlace(Meters{between(-kSide, kSide), between(-kSide, kSide)});
		};
		const Place			 start = anywhere();
		const std::array		 goals{anywhere(), anywhere(), anywhere(), anywhere(), anywhere(), anywhere()};
		std::optional<ReachFrom> reach;
		const auto				 begin = [&] {
			  reach.emplace(mesh.view(), start, goals.front(), kRadius, nav::BeliefFilter{}, ReachFrom::Lives::OverPatches);
		};
		begin();
		std::vector<bool> answers;
		int				  patches = static_cast<int>(random() % 4);
		while (answers.size() < goals.size() || patches > 0) {
			if (patches > 0 && (answers.size() == goals.size() || random() % 4 == 0)) {
				--patches;
				globe::PatchEdits edits;
				if (!standing.empty() && random() % 2 == 0) {
					const std::size_t gone = random() % standing.size();
					edits.removes.push_back(standing[gone]);
					standing.erase(standing.begin() + static_cast<std::ptrdiff_t>(gone));
				} else {
					edits.adds.push_back(thing());
				}
				const std::array<PatchReport, 2> reports{mesh.applyPatch(edits), mesh.refreshWidths()};
				std::ranges::copy_if(reports.front().added, std::back_inserter(standing), [](nav::RingId ring) {
					return ring != nav::kNoRing;
				});
				ReachFrom::Kept least = ReachFrom::Kept::All;
				for (const PatchReport& report : reports) {
					least = std::max(least, reach->patched(report.changes));
				}
				++kept[static_cast<std::size_t>(least)];
				if (least != ReachFrom::Kept::All) {
					answers.clear();
				}
				if (least == ReachFrom::Kept::Nothing) {
					begin();
				}
				continue;
			}
			std::size_t steps = 1 + random() % 8;
			if (const std::optional<bool> isReached = reach->reaches(goals[answers.size()], steps)) {
				answers.push_back(*isReached);
			}
		}
		ASSERT_EQ(mesh.validate(), "");
		for (std::size_t goal = 0; goal < goals.size(); ++goal) {
			const bool isReached = answers[goal];
			ASSERT_EQ(isReached, pathThrough(mesh.view(), start, goals[goal], kRadius).reachable) << "round " << round << ", goal " << goal;
		}
	}
	EXPECT_TRUE(std::ranges::all_of(kept, [](std::size_t count) { return count > 0; }))
		<< kept[0] << " kept whole, " << kept[1] << " from the start alone, " << kept[2] << " begun again";
}

// Without it each place he has a way to is walked to anew, or each shut one costs his side of the walk again.
TEST(GlobePathQuery, ReachFromOverPatchesWalksHisSideOnceForAllItIsAsked) {
	constexpr std::int64_t	kRadius = 300;
	constexpr double		kSide = 30.0;
	constexpr double		kApart = 2.5; // the things, and the places asked about between them
	constexpr double		kShutAt = 15.0;
	constexpr double		kShutHalf = 8.0;
	const Planet			planet(kEarthRadiusMillimeters);
	const Frame				frame(planet, placeAtLatitudeLongitude(planet, 60.0, 40.0));
	std::vector<NavOutline> outlines;
	const auto				lay = [&](const Meters& middle, const Meters& half, bool isBlocked) {
		 const auto name = static_cast<std::int64_t>(outlines.size()) + 1;
		 outlines.push_back(outline(
			 frame, {middle - half, middle + Meters{half.x, -half.y}, middle + half, middle + Meters{-half.x, half.y}}, isBlocked, name
		 ));
	};
	lay({0.0, 0.0}, {kSide, kSide}, false);
	for (const double at : {-kShutAt, kShutAt}) {
		for (const double side : {-kShutHalf, kShutHalf}) {
			lay({at + side, 0.0}, {0.15, kShutHalf + 0.15}, true);
			lay({at, side}, {kShutHalf + 0.15, 0.15}, true);
		}
	}
	for (int column = -11; column <= 11; ++column) {
		for (int row = -11; row <= 11; ++row) {
			lay({column * kApart, row * kApart}, {0.2, 0.2}, true);
		}
	}
	globe::PatchableMesh mesh(planet);
	(void)mesh.applyPatch({.adds = std::move(outlines)});
	(void)mesh.refreshWidths();
	ASSERT_EQ(mesh.validate(), "");

	const Place start = frame.toPlace(Meters{1.25, -28.75});
	const auto	stepsTo = [&](ReachFrom& reach, const Meters& goal, bool isOpen) {
		 constexpr std::size_t kPlenty = std::numeric_limits<std::size_t>::max();
		 std::size_t		   steps = kPlenty;
		 EXPECT_EQ(reach.reaches(frame.toPlace(goal), steps), isOpen) << goal.x << ", " << goal.y;
		 return kPlenty - steps;
	};
	const auto begun = [&] {
		return ReachFrom(mesh.view(), start, start, kRadius, nav::BeliefFilter{}, ReachFrom::Lives::OverPatches);
	};
	ReachFrom whole = begun();
	(void)whole.extent(std::numeric_limits<std::size_t>::max());

	ReachFrom	open = begun();
	std::size_t spent = 0;
	for (int column = -11; column <= 10; ++column) {
		for (const int row : {-11, -10, -9, -8, -7, -6, 5, 6, 7, 8, 9, 10}) {
			spent += stepsTo(open, {(column + 0.5) * kApart, (row + 0.5) * kApart}, true);
		}
	}
	EXPECT_LT(spent, 3 * whole.stepsFromStart()) << "264 places";

	ReachFrom shut = begun();
	// Not const: MSVC then takes both products below for 0.
	std::size_t first = stepsTo(shut, {-kShutAt - 1.25, 1.25}, false);
	std::size_t second = stepsTo(shut, {kShutAt + 1.25, 1.25}, false);
	EXPECT_LT(10 * second, 7 * first) << second << " steps after " << first;
}

// Both by one ReachFrom, asked about each place in turn. Three fins hang from a ceiling to within half a metre of a wall: the
// bays between them are shut to the disc, though the triangle between the three tips lets it round the outer two. And a gap
// too narrow for the disc, which may stand in the gap's triangle but not go through.
TEST(GlobePathQuery, ReachFromPassesTheSearchsSqueezes) {
	nav::NavMeshInput fins;
	fins.polygons.push_back(nav::testing::border({{-12000, -3000}, {12000, -3000}, {12000, 9000}, {-12000, 9000}}));
	fins.polygons.push_back(nav::testing::blocked({{-10000, -200}, {10000, -200}, {10000, 0}, {-10000, 0}}, 10));
	fins.polygons.push_back(nav::testing::blocked(
		{{-10000, 6000}, {-2100, 6000}, {-2000, 500}, {-1900, 6000}, {-100, 6000}, {0, 550}, {100, 6000}, {1900, 6000}, {2000, 500}, {2100, 6000},
		 {10000, 6000}, {10000, 6200}, {-10000, 6200}},
		11
	));
	// The first place in each is shut off from the second.
	const std::vector<std::pair<nav::NavMeshInput, std::vector<Vec2i64>>> laidOut{
		{fins, {{-1000, 3000}, {1000, 3000}, {0, 300}, {-5000, 3000}, {5000, 3000}}},
		{nav::testing::buildWallGap(500), {{300, 300}, {300, 1700}, {2050, 1000}, {300, 1700}, {2050, 300}, {2050, 1700}, {3700, 300}, {3700, 1700}}},
	};
	for (const Planet& planet : planets()) {
		for (const auto& [input, stands] : laidOut) {
			const Laid laid(planet, placeAtLatitudeLongitude(planet, 35.0, 20.0), input);
			ASSERT_EQ(laid.round.validate(), "");
			ASSERT_FALSE(pathThrough(laid.round.view(), laid.frame.toPlace(stands[0]), laid.frame.toPlace(stands[1]), 300).reachable);
			for (const Vec2i64& from : stands) {
				const Place start = laid.frame.toPlace(from);
				ReachFrom	reach(laid.round.view(), start, laid.frame.toPlace(stands.front()), 300);
				for (const Vec2i64& to : stands) {
					const Place goal = laid.frame.toPlace(to);
					const bool	isReachable = pathThrough(laid.round.view(), start, goal, 300).reachable;
					EXPECT_EQ(reach.reaches(goal), isReachable) << from.x << ", " << from.y << " to " << to.x << ", " << to.y;
				}
			}
		}
	}
}

// How far the ground a disc can walk to reaches in a walled room 4 m by 2 m, a pond or an obstacle in it or not: to the wall
// across it, or past that by a gap wide enough. A walk stopped short tells nothing, nor does one from inside a wall, or one
// that comes to the edge of the mesh.
TEST(GlobePathQuery, ReachFromTellsHowFarTheGroundReaches) {
	constexpr double kRounded = 2.0; // millimetres
	for (const Planet& planet : planets()) {
		for (const auto& [gap, south] : {std::pair{0, 600.0}, std::pair{1000, 1700.0}}) {
			const nav::NavMeshInput noOuterWalls = nav::testing::buildWallGap(gap);
			nav::NavMeshInput		input = noOuterWalls;
			input.polygons.front() = nav::testing::border({{-1000, -1000}, {5000, -1000}, {5000, 3000}, {-1000, 3000}});
			for (const auto& ring : std::vector<std::vector<Vec2i64>>{
					 {{-200, -200}, {4200, -200}, {4200, 0}, {-200, 0}},
					 {{-200, 2000}, {4200, 2000}, {4200, 2200}, {-200, 2200}},
					 {{-200, -100}, {0, -100}, {0, 2100}, {-200, 2100}},
					 {{4000, -100}, {4200, -100}, {4200, 2100}, {4000, 2100}}
				 }) {
				input.polygons.push_back(nav::testing::blocked(ring, 50 + static_cast<std::int64_t>(input.polygons.size())));
			}
			// Common knowledge to all, as water and a placed thing are.
			input.polygons.push_back(nav::testing::blocked({{1100, 750}, {1200, 750}, {1200, 850}, {1100, 850}}, -11));
			const Laid	laid(planet, placeAtLatitudeLongitude(planet, 35.0, 20.0), input);
			const Place start = laid.frame.toPlace(Vec2i64{300, 300});
			const Laid	bare(planet, placeAtLatitudeLongitude(planet, 35.0, 20.0), noOuterWalls);
			ReachFrom	toTheEdge(bare.round.view(), start, start, 300);
			EXPECT_FALSE(toTheEdge.extent(1000).has_value());
			ReachFrom	stopped(laid.round.view(), start, start, 300);
			EXPECT_FALSE(stopped.extent(0).has_value());

			ReachFrom						  reach(laid.round.view(), start, start, 300);
			const std::optional<GroundExtent> extent = reach.extent(1000);
			ASSERT_TRUE(extent.has_value()) << gap;
			EXPECT_NEAR(static_cast<double>(extent->millimeters()[0]), 3700.0, kRounded) << gap;
			EXPECT_NEAR(static_cast<double>(extent->millimeters()[4]), south, kRounded) << gap;
			EXPECT_NEAR(static_cast<double>(extent->millimeters()[8]), 300.0, kRounded) << gap;
			EXPECT_NEAR(static_cast<double>(extent->millimeters()[12]), 300.0, kRounded) << gap;
			EXPECT_FALSE(extent->isPast({3.6, 0.5}, 0.0));
			EXPECT_FALSE(extent->isPast({0.0, 2.0}, 1.5));
			EXPECT_EQ(extent->isPast({0.0, 2.0}, 1.0), gap == 0);

			const Place inWall = laid.frame.toPlace(Vec2i64{500, 1000});
			ReachFrom	fromWall(laid.round.view(), inWall, inWall, 300);
			EXPECT_FALSE(fromWall.extent(1000).has_value());
		}
	}
}

TEST(GlobePathQuery, OverAPole) {
	for (const Planet& planet : planets()) {
		for (const double latitude : {90.0, -90.0}) {
			for (const double size : {30.0, 40'000.0}) {
				const Frame frame(planet, placeAtLatitudeLongitude(planet, latitude, 0.0));
				const Place from = frame.toPlace(Meters{size * 0.8, size * 0.1});
				const Place to = frame.toPlace(Meters{size * -0.8, size * -0.1});
				const auto	ice = outline(frame, circle({}, size, 24, 0.1), false, 1);

				const globe::PatchableMesh open = meshOf(planet, {ice});
				const PathResult		   over = pathThrough(open.view(), from, to, 300);
				ASSERT_TRUE(over.reachable);
				EXPECT_EQ(over.points.size(), 2U);
				EXPECT_NEAR(over.cost, millimetersBetween(planet, from, to), 1e-3);
				EXPECT_LT(over.cost, 0.7 * std::numbers::pi * size * 806.0);

				// A square pond on it: past one corner of it or the other, or two.
				const auto				   pond = outline(frame, circle({}, size * 0.2, 4, 0.7), true, -2);
				const globe::PatchableMesh ringed = meshOf(planet, {ice, pond});
				double					   shortest = 1e300;
				for (std::size_t first = 0; first < 4; ++first) {
					for (const std::size_t second : {first, (first + 1) % 4, (first + 3) % 4}) {
						const Meters one = frame.toMeters(pond.ring[first]);
						const Meters other = frame.toMeters(pond.ring[second]);
						const Meters start = frame.toMeters(from);
						const Meters end = frame.toMeters(to);
						bool		 clear = true;
						for (const auto& [a, b] : {std::pair{start, one}, std::pair{one, other}, std::pair{other, end}}) {
							for (int step = 1; step < 400; ++step) {
								const Meters spot = a + (b - a) * (step / 400.0);
								bool		 inside = true;
								for (std::size_t side = 0; side < 4; ++side) {
									const Meters corner = frame.toMeters(pond.ring[side]);
									const Meters way = frame.toMeters(pond.ring[(side + 1) % 4]) - corner;
									const Meters gap = spot - corner;
									inside = inside && way.x * gap.y - way.y * gap.x > 1e-3 * size;
								}
								clear = clear && !inside;
							}
						}
						if (clear) {
							shortest = std::min(
								shortest,
								millimetersBetween(planet, from, pond.ring[first]) +
									millimetersBetween(planet, pond.ring[first], pond.ring[second]) +
									millimetersBetween(planet, pond.ring[second], to)
							);
						}
					}
				}
				const PathResult round = pathThrough(ringed.view(), from, to, 0);
				ASSERT_TRUE(round.reachable);
				EXPECT_NEAR(round.cost, shortest, 4.0);
			}
		}
	}
}

// A road round the planet along a parallel, cut in one place, so that the only way is the long one, more than half way
// round, along the corners of its northern side. Along the 10th it passes all but opposite its start.
TEST(GlobePathQuery, LapsOfThePlanet) {
	constexpr int kPieces = 360;
	for (const Planet& planet : planets()) {
		for (const double latitude : {80.0, 10.0}) {
			SCOPED_TRACE(latitude);
			const auto corner = [&](double at, int piece) {
				return placeAtLatitudeLongitude(planet, at, piece - 180.0);
			};
			std::vector<NavOutline> road;
			for (int piece = 0; piece + 1 < kPieces; ++piece) {
				road.push_back({
					.ring =
						{corner(latitude - 0.01, piece),
						 corner(latitude - 0.01, piece + 1),
						 corner(latitude, piece + 1),
						 corner(latitude, piece)},
					.blocked = false,
					.provenanceId = 1,
				});
			}
			const globe::PatchableMesh mesh = meshOf(planet, std::move(road));
			const PathResult		   lap = pathThrough(mesh.view(), corner(latitude, 0), corner(latitude, kPieces - 1), 0);
			ASSERT_TRUE(lap.reachable);
			EXPECT_EQ(lap.points.size(), static_cast<std::size_t>(kPieces));
			// By the haversine of one piece.
			const double half = std::cos(latitude * std::numbers::pi / 180.0) * std::sin(std::numbers::pi / kPieces);
			const double expected = (kPieces - 1) * 2.0 * static_cast<double>(planet.radiusMillimeters()) * std::asin(half);
			EXPECT_NEAR(lap.cost, expected, 100.0); // a corner is rounded to a millimetre, 360 times
			EXPECT_NEAR(lap.cost, lengthOf(planet, lap), 1.0);
		}
	}
}

TEST(GlobePathQuery, PatchedInAnyOrder) {
	std::mt19937_64			  random(8);
	const std::vector<Planet> all = planets();
	int						  found = 0;
	int						  refused = 0;
	for (std::size_t at = 0; at < 24; ++at) {
		const Planet&			planet = all[at % all.size()];
		const Spot&				spot = kSpots[at % kSpots.size()];
		const Frame				frame(planet, placeAtLatitudeLongitude(planet, spot.latitude, spot.longitude));
		std::vector<NavOutline> outlines;
		for (const Meters& corner : {Meters{-9, -9}, Meters{0, -9}, Meters{-9, 0}, Meters{0, 0}}) {
			outlines.push_back(outline(frame, {corner, corner + Meters{9, 0}, corner + Meters{9, 9}, corner + Meters{0, 9}}, false, 1));
		}
		for (std::int64_t name = 2; name < 40; ++name) {
			const Meters middle{between(random, -9, 9), between(random, -9, 9)};
			const double angle = between(random, 0.0, 6.3);
			const Meters along = Meters{std::cos(angle), std::sin(angle)} * between(random, 0.2, 3.0);
			const Meters aside = Meters{-std::sin(angle), std::cos(angle)} * between(random, 0.05, 0.3);
			outlines.push_back(outline(
				frame,
				{middle - along - aside, middle + along - aside, middle + along + aside, middle - along + aside},
				true,
				name % 3 == 0 ? -name : name
			));
		}
		const globe::PatchableMesh whole = meshOf(planet, outlines);

		for (std::size_t last = outlines.size() - 1; last > 0; --last) {
			std::swap(outlines[last], outlines[random() % (last + 1)]);
		}
		globe::PatchableMesh	 patched(planet);
		std::vector<nav::RingId> passing;
		for (std::size_t next = 0; next < outlines.size();) {
			globe::PatchEdits edits{.removes = std::exchange(passing, {})};
			for (std::uint64_t some = 1 + random() % 6; some > 0 && next < outlines.size(); --some) {
				edits.adds.push_back(outlines[next++]);
			}
			const bool extra = next < outlines.size();
			if (extra) {
				edits.adds.push_back(outline(frame, circle({between(random, -9, 9), between(random, -9, 9)}, 1.5, 5), true, 99));
			}
			const PatchReport report = patched.applyPatch(edits);
			if (extra) {
				passing.push_back(report.added.back());
			}
			ASSERT_EQ(patched.validate(), "");
			if (random() % 2 == 0) {
				patched.refreshWidths();
			}
		}
		patched.refreshWidths();
		ASSERT_EQ(patched.validate(), "");

		const Known				some{2, 4, 5, 7, 10, 11, 13, 20, 22, 25, 31};
		const nav::BeliefFilter partly{&some, nullptr};
		for (int walk = 0; walk < 40; ++walk) {
			const Place from = placeNear(frame, random, 18);
			const Place to = placeNear(frame, random, 18);
			for (const std::int64_t radius : {0, 100, 300}) {
				const nav::BeliefFilter belief = walk % 2 == 0 ? nav::BeliefFilter{} : partly;
				const PathResult		one = pathThrough(whole.view(), from, to, radius, belief);
				const PathResult		other = pathThrough(patched.view(), from, to, radius, belief);
				ASSERT_EQ(one.reachable, other.reachable);
				++(one.reachable ? found : refused);
				ASSERT_NEAR(one.cost, other.cost, 0.01);

				// A little at a time, from both ends, gives the same length.
				SearchState search(SearchArgs{
					.start = from,
					.goals = {to},
					.agentRadiusMm = radius,
					.belief = nav::copyBelief(belief),
					.goalSidePhase = 0,
				});
				while (search.step(patched.view(), 5) == nav::SearchProgress::Running) {}
				ASSERT_EQ(search.result().reachable, one.reachable);
				ASSERT_NEAR(search.result().cost, one.cost, 0.01);
			}
		}
	}
	EXPECT_GT(found, 500);
	EXPECT_GT(refused, 100);
}

// A gap lets through the walkers that fit it and no other, whichever way it lies.
TEST(GlobePathQuery, NarrowGaps) {
	std::mt19937_64 random(3);
	for (const Planet& planet : planets()) {
		for (const Spot& spot : kSpots) {
			const Frame	 frame(planet, placeAtLatitudeLongitude(planet, spot.latitude, spot.longitude));
			const double turn = between(random, 0.0, 6.3);
			const double gap = between(random, 0.02, 0.9);
			const auto	 at = [&](double x, double y) {
				  return Meters{std::cos(turn) * x - std::sin(turn) * y, std::sin(turn) * x + std::cos(turn) * y};
			};
			// Two tips that face each other, each on a wall across the ground.
			const NavOutline		   left = outline(frame, {at(-6, -1), at(-gap / 2, 0), at(-6, 1)}, true, 10);
			const NavOutline		   right = outline(frame, {at(6, -1), at(gap / 2, 0), at(6, 1)}, true, 11);
			const globe::PatchableMesh mesh =
				meshOf(planet, {outline(frame, {at(-5, -4), at(5, -4), at(5, 4), at(-5, 4)}, false, 1), left, right});
			const double wide = millimetersBetween(planet, left.ring[1], right.ring[1]);
			for (std::int64_t radius = static_cast<std::int64_t>(wide / 2) - 3; radius <= static_cast<std::int64_t>(wide / 2) + 3;
				 ++radius) {
				if (radius < 0) {
					continue;
				}
				const auto diameter = static_cast<double>(2 * radius);
				const bool through = pathThrough(mesh.view(), frame.toPlace(at(0.1, -3)), frame.toPlace(at(-0.1, 3)), radius).reachable;
				if (diameter <= wide - 1.0) {
					EXPECT_TRUE(through) << diameter << " through " << wide;
				} else if (diameter > wide + 1.0) {
					EXPECT_FALSE(through) << diameter << " through " << wide;
				}
			}
		}
	}
}

// A colonist fits a 0.9 m door wherever in it an edge of the cube crosses a face of the wall. That puts a corner there, and
// a third of the way across is a radius from one jamb and a diameter from the other with nothing to spare.
TEST(GlobePathQuery, DoorsOnAnEdgeOfTheCube) {
	const glm::dvec3 onEdge{0.0, 1.0, 1.0};
	const auto		 expectThrough = [&onEdge](const Planet& planet, double turn, double off, double door, double thick) {
		  const Frame frame(planet, placeToward(planet, onEdge));
		  const auto  at = [&](double x, double y) {
			   return Meters{std::cos(turn) * x - std::sin(turn) * (y + off), std::sin(turn) * x + std::cos(turn) * (y + off)};
		  };
		  const auto box = [&at](double left, double right, double half) {
			  return std::vector{at(left, -half), at(right, -half), at(right, half), at(left, half)};
		  };
		  NavOutline doorway = outline(frame, box(door, door + 0.9, thick / 2), true, 10);
		  doorway.openingId = 7;
		  globe::PatchableMesh mesh = meshOf(
			  planet,
			  {outline(frame, box(-6, 6, 6), false, 1),
			   outline(frame, box(-7, door, thick / 2), true, 10),
			   doorway,
			   outline(frame, box(door + 0.9, 7, thick / 2), true, 10)}
		  );
		  mesh.applyPatch({.doorAdds = {{7, frame.toPlace(at(door, 0)), frame.toPlace(at(door + 0.9, 0)), 900}}});
		  mesh.refreshWidths();
		  const Place from = frame.toPlace(at(door + 0.6, -3));
		  const Place to = frame.toPlace(at(door - 0.2, 3));
		  EXPECT_TRUE(pathThrough(mesh.view(), from, to, 300).reachable) << turn << ' ' << off << ' ' << door << ' ' << thick;
		  EXPECT_FALSE(pathThrough(mesh.view(), from, to, 460).reachable) << turn << ' ' << off << ' ' << door << ' ' << thick;
	};
	expectThrough(Planet(kEarthRadiusMillimeters), 1.8201273943164353, 0.4958, -0.1990, 0.20);

	std::mt19937_64 random(5);
	for (const Planet& planet : planets()) {
		const Meters along =
			glm::normalize(Frame(planet, placeToward(planet, onEdge)).toMeters(placeToward(planet, onEdge + glm::dvec3{1e-8, 0.0, 0.0})));
		for (int turned = 0; turned < 60; ++turned) {
			const double turn = between(random, 0.0, 6.3);
			const double across = along.y * std::cos(turn) - along.x * std::sin(turn);
			if (std::abs(across) < 0.05) {
				continue; // all but along the wall
			}
			const double half = turned % 2 == 0 ? 0.1 : -0.1;
			const double corner = half * (along.x * std::cos(turn) + along.y * std::sin(turn)) / across;
			expectThrough(planet, turn, 0.0, corner - between(random, 0.2985, 0.3012), 0.20);
			expectThrough(planet, turn, 0.0, corner - between(random, 0.5988, 0.6015), 0.20);
		}
	}
}

// This way turns straight round at a corner in the open. The path has to say where, or it is shorter than its cost.
TEST(GlobePathQuery, StraightBack) {
	const Planet			   planet(kEarthRadiusMillimeters);
	const Frame				   frame(planet, placeToward(planet, glm::dvec3{1.0, -1.0, 0.0}));
	const globe::PatchableMesh mesh = meshOf(
		planet,
		{outline(frame, {{0.4, -6}, {0.36, -0.85}, {-6, -0.8}}, false, 1),
		 outline(frame, {{-6, -0.8}, {0.36, -0.85}, {0.4, 6}}, false, 1),
		 outline(frame, {{0.4, -6}, {6, -0.855}, {0.35, -0.85}}, false, 1),
		 outline(frame, {{0.35, -0.85}, {6, -0.9}, {0.4, 6}}, false, 1),
		 outline(frame, {{0.5, -1.3}, {0.5, -1.1}, {-0.7, -1.2}}, true, 14),
		 outline(frame, {{0.2, -0.4}, {2.4, -2.7}, {0.5, -0.1}}, true, 15)}
	);
	const Known		 known{14};
	const Known		 none;
	const PathResult path =
		pathThrough(mesh.view(), frame.toPlace(Meters{1.5, -4.9}), frame.toPlace(Meters{0.5, -1.0}), 450, {&known, &none});
	ASSERT_TRUE(path.reachable);
	EXPECT_NEAR(lengthOf(planet, path), path.cost, 5.0);
}

// Corridors that come together and bend at different corners: which is shorter turns on what lies beyond, so the search has
// to keep them all until it knows.
TEST(GlobePathQuery, TheShorterWayRoundIsKept) {
	const Planet planet(kEarthRadiusMillimeters);
	const auto	 expectShortestBothWays = [&](const Place&							 start,
											  const Place&							 goal,
											  const std::vector<std::vector<Place>>& ground,
											  const std::vector<std::vector<Place>>& obstacles) {
		  std::vector<NavOutline> outlines;
		  for (const std::vector<Place>& ring : ground) {
			  outlines.push_back({.ring = ring, .blocked = false, .provenanceId = 1});
		  }
		  for (const std::vector<Place>& ring : obstacles) {
			  outlines.push_back({.ring = ring, .blocked = true, .provenanceId = 2});
		  }
		  const globe::PatchableMesh mesh = meshOf(planet, std::move(outlines));
		  for (const std::int64_t radius : {0, 300}) {
			  SCOPED_TRACE(radius);
			  const double	   shortest = EveryCorridor(mesh.view(), start, goal, radius).shortest;
			  const PathResult there = pathThrough(mesh.view(), start, goal, radius);
			  const PathResult back = pathThrough(mesh.view(), goal, start, radius);
			  ASSERT_TRUE(there.reachable);
			  ASSERT_TRUE(back.reachable);
			  EXPECT_NEAR(there.cost, shortest, 0.01);
			  EXPECT_NEAR(back.cost, shortest, 0.01);
		  }
	};
	{
		// The start is on an edge of the mesh, as near as a place can be.
		SCOPED_TRACE("four huts in a row");
		const Frame frame(planet, placeToward(planet, glm::dvec3{1.0, -1.0, 0.3}));
		const auto	square = [&](const Meters& middle, double reach) {
			 return outline(
						frame,
						{middle + Meters{-reach, -reach},
						 middle + Meters{reach, -reach},
						 middle + Meters{reach, reach},
						 middle + Meters{-reach, reach}},
						false,
						1
			 )
				 .ring;
		};
		expectShortestBothWays(
			frame.toPlace(Meters{0.0, -16.0}),
			frame.toPlace(Meters{0.0, 16.0}),
			{square({0.0, 0.0}, 36.0)},
			{square({-0.2, -8.0}, 1.0), square({0.16, -4.0}, 1.0), square({-0.07, 0.0}, 1.0), square({0.12, 4.0}, 1.0)}
		);
	}
	{
		SCOPED_TRACE("two huts in the open");
		expectShortestBothWays(
			{6'371'000'000, 2'901'584'913, 3'822'158'476},
			{6'371'000'000, 2'901'879'366, 3'822'057'162},
			{{{6'371'000'000, 2'901'946'132, 3'821'856'347},
			  {6'371'000'000, 2'901'947'362, 3'822'586'943},
			  {6'371'000'000, 2'901'243'050, 3'821'779'985},
			  {6'371'000'000, 2'901'242'769, 3'821'778'496}}},
			{{{6'371'000'000, 2'901'583'428, 3'822'140'616},
			  {6'371'000'000, 2'901'583'532, 3'822'140'532},
			  {6'371'000'000, 2'901'597'550, 3'822'165'455},
			  {6'371'000'000, 2'901'597'414, 3'822'165'482}},
			 {{6'371'000'000, 2'901'597'414, 3'822'165'482},
			  {6'371'000'000, 2'901'597'550, 3'822'165'455},
			  {6'371'000'000, 2'901'600'197, 3'822'179'853},
			  {6'371'000'000, 2'901'600'074, 3'822'179'953}},
			 {{6'371'000'000, 2'901'598'981, 3'822'133'559},
			  {6'371'000'000, 2'901'598'877, 3'822'133'643},
			  {6'371'000'000, 2'901'589'231, 3'822'116'494},
			  {6'371'000'000, 2'901'589'271, 3'822'116'296}},
			 {{6'371'000'000, 2'901'602'421, 3'822'136'721},
			  {6'371'000'000, 2'901'602'317, 3'822'136'805},
			  {6'371'000'000, 2'901'598'877, 3'822'133'643},
			  {6'371'000'000, 2'901'598'981, 3'822'133'559}},
			 {{6'371'000'000, 2'901'606'647, 3'822'144'234},
			  {6'371'000'000, 2'901'606'543, 3'822'144'318},
			  {6'371'000'000, 2'901'602'317, 3'822'136'805},
			  {6'371'000'000, 2'901'602'421, 3'822'136'721}},
			 {{6'371'000'000, 2'901'723'892, 3'822'065'712},
			  {6'371'000'000, 2'901'723'996, 3'822'065'628},
			  {6'371'000'000, 2'901'738'015, 3'822'090'551},
			  {6'371'000'000, 2'901'737'879, 3'822'090'578}},
			 {{6'371'000'000, 2'901'737'879, 3'822'090'578},
			  {6'371'000'000, 2'901'738'015, 3'822'090'551},
			  {6'371'000'000, 2'901'742'936, 3'822'117'322},
			  {6'371'000'000, 2'901'742'789, 3'822'117'288}},
			 {{6'371'000'000, 2'901'737'879, 3'822'141'777},
			  {6'371'000'000, 2'901'738'015, 3'822'141'866},
			  {6'371'000'000, 2'901'723'996, 3'822'160'444},
			  {6'371'000'000, 2'901'723'892, 3'822'160'313}},
			 {{6'371'000'000, 2'901'742'789, 3'822'117'288},
			  {6'371'000'000, 2'901'742'936, 3'822'117'322},
			  {6'371'000'000, 2'901'738'015, 3'822'141'866},
			  {6'371'000'000, 2'901'737'879, 3'822'141'777}}}
		);
	}
	{
		SCOPED_TRACE("ground round three ponds, where three corridors meet");
		expectShortestBothWays(
			{6'371'000'000, 2'902'437'088, 3'822'017'222},
			{6'371'000'000, 2'902'496'937, 3'822'438'570},
			{{{6'371'000'000, 2'902'371'232, 3'821'982'935},
			  {6'371'000'000, 2'902'376'143, 3'822'009'648},
			  {6'371'000'000, 2'902'481'387, 3'822'055'172},
			  {6'371'000'000, 2'902'495'376, 3'822'036'634}},
			 {{6'371'000'000, 2'902'535'164, 3'822'458'203},
			  {6'371'000'000, 2'902'500'240, 3'822'414'089},
			  {6'371'000'000, 2'902'475'546, 3'822'537'218},
			  {6'371'000'000, 2'902'500'241, 3'822'537'715}},
			 {{6'371'000'000, 2'902'541'545, 3'822'260'934},
			  {6'371'000'000, 2'902'546'457, 3'822'287'648},
			  {6'371'000'000, 2'902'651'704, 3'822'333'176},
			  {6'371'000'000, 2'902'665'694, 3'822'314'638}},
			 {{6'371'000'000, 2'902'608'733, 3'822'304'396},
			  {6'371'000'000, 2'902'594'743, 3'822'322'934},
			  {6'371'000'000, 2'902'608'733, 3'822'399'013},
			  {6'371'000'000, 2'902'629'667, 3'822'418'256}},
			 {{6'371'000'000, 2'902'446'915, 3'822'023'449},
			  {6'371'000'000, 2'902'411'993, 3'822'051'752},
			  {6'371'000'000, 2'902'471'609, 3'822'157'751},
			  {6'371'000'000, 2'902'496'303, 3'822'158'248}},
			 {{6'371'000'000, 2'902'479'026, 3'822'147'943},
			  {6'371'000'000, 2'902'549'348, 3'822'272'979},
			  {6'371'000'000, 2'902'570'283, 3'822'263'213},
			  {6'371'000'000, 2'902'584'272, 3'822'244'675}},
			 {{6'371'000'000, 2'902'634'122, 3'822'405'567},
			  {6'371'000'000, 2'902'613'188, 3'822'386'324},
			  {6'371'000'000, 2'902'523'963, 3'822'427'940},
			  {6'371'000'000, 2'902'528'874, 3'822'454'655}}},
			{{{6'371'000'000, 2'902'449'533, 3'822'099'378},
			  {6'371'000'000, 2'902'449'809, 3'822'099'440},
			  {6'371'000'000, 2'902'449'809, 3'822'099'154},
			  {6'371'000'000, 2'902'449'533, 3'822'099'092}},
			 {{6'371'000'000, 2'902'450'996, 3'822'113'417},
			  {6'371'000'000, 2'902'451'282, 3'822'113'482},
			  {6'371'000'000, 2'902'451'282, 3'822'113'185},
			  {6'371'000'000, 2'902'450'996, 3'822'113'120}},
			 {{6'371'000'000, 2'902'454'874, 3'822'078'731},
			  {6'371'000'000, 2'902'455'224, 3'822'078'810},
			  {6'371'000'000, 2'902'455'224, 3'822'078'447},
			  {6'371'000'000, 2'902'454'874, 3'822'078'368}}}
		);
	}
}

// Ice tens of kilometres across with next to nothing on it: lines this long must still pass a corner on the right side.
TEST(GlobePathQuery, BareIce) {
	constexpr double kSize = 30'000.0;
	std::mt19937_64	 random(4);
	for (const Planet& planet : planets()) {
		for (const Spot& spot : kSpots) {
			const Frame				   frame(planet, placeAtLatitudeLongitude(planet, spot.latitude, spot.longitude));
			const double			   reach = between(random, -2'000, 2'000);
			const auto				   wall = outline(frame, {{-kSize, -1}, {reach, -1}, {reach, 1}, {-kSize, 1}}, true, 10);
			const globe::PatchableMesh mesh = meshOf(
				planet, {outline(frame, {{-kSize * 0.9, -kSize}, {kSize, -kSize}, {kSize, kSize}, {-kSize * 0.9, kSize}}, false, 1), wall}
			);
			ASSERT_EQ(mesh.validate(), "");
			for (int walk = 0; walk < 10; ++walk) {
				// Nearly in line with the end of the wall, on one side or the other.
				const double	 away = between(random, 5'000, 20'000);
				const double	 lean = between(random, -0.7, 0.7);
				const double	 past = between(random, -0.02, 0.02);
				const Place		 from = frame.toPlace(Meters{reach - lean * away + past, -away});
				const Place		 to = frame.toPlace(Meters{reach + lean * away + past, away});
				const double	 straight = millimetersBetween(planet, from, to);
				const PathResult path = pathThrough(mesh.view(), from, to, 0);
				ASSERT_TRUE(path.reachable);
				double expected = straight;
				for (const Place& bend : {wall.ring[1], wall.ring[2]}) {
					if (sideOf(from, to, bend) == Side::Right) {
						expected = std::max(expected, millimetersBetween(planet, from, bend) + millimetersBetween(planet, bend, to));
					}
				}
				EXPECT_GE(path.cost, straight - 1e-3);
				EXPECT_NEAR(path.cost, expected, 2.0);
				EXPECT_NEAR(lengthOf(planet, path), path.cost, 1e-2);
			}
		}
	}
}

// Lines tens of kilometres long that pass the tip of a wall by some 1e-8 mm, less than a double can tell, bend there only
// if they must. On one face of the cube the three places are on a flat grid of whole millimetres. So two gaps whose cross
// product is one put the line as near the tip as it can be without touching it.
TEST(GlobePathQuery, PastATipByAHair) {
	std::mt19937_64 random(12);
	int				bends = 0;
	int				straight = 0;
	for (const Planet& planet : planets()) {
		for (const Spot& spot : kSpots) {
			const Frame		 frame(planet, placeAtLatitudeLongitude(planet, spot.latitude, spot.longitude));
			const Meters	 tipAt{3, 5}; // off the spot, which may be on an edge of the cube
			const NavOutline wall = outline(frame, {tipAt, {40, 3'000}, {-40, 3'000}}, true, 10);
			const NavOutline ground =
				outline(frame, {{-45'000, -30'000}, {45'000, -30'000}, {45'000, 30'000}, {-45'000, 30'000}}, false, 1);
			const globe::PatchableMesh mesh = meshOf(planet, {ground, wall});
			const glm::i64vec3		   tip = directionOf(wall.ring.front());
			int						   up = 0;
			while (std::abs(tip[up]) != planet.radiusMillimeters()) {
				++up;
			}
			const int first = (up + 1) % 3;
			const int second = (up + 2) % 3;
			for (int attempt = 0; attempt < 30; ++attempt) {
				const Place		   from = frame.toPlace(tipAt - Meters{between(random, 12'000, 20'000), between(random, -10'000, 10'000)});
				const glm::i64vec3 back = tip - directionOf(from);
				// Euclid's steps, which end with the numbers that make back's cross product with them one.
				std::int64_t whole = back[first];
				std::int64_t left = back[second];
				std::int64_t alongFirst = 0;
				std::int64_t nextFirst = 1;
				std::int64_t alongSecond = 1;
				std::int64_t nextSecond = 0;
				while (left != 0) {
					const std::int64_t times = whole / left;
					whole = std::exchange(left, whole - times * left);
					alongSecond = std::exchange(nextSecond, alongSecond - times * nextSecond);
					alongFirst = std::exchange(nextFirst, alongFirst - times * nextFirst);
				}
				glm::i64vec3 ahead = back;
				ahead[first] -= alongFirst;
				ahead[second] += alongSecond;
				const glm::i64vec3 beyond = tip + ahead;
				if (std::abs(whole) != 1 || back[up] != 0 || std::abs(beyond[first]) > std::abs(tip[up]) ||
					std::abs(beyond[second]) > std::abs(tip[up])) {
					continue;
				}
				const Place to = placeToward(planet, beyond);
				ASSERT_EQ(std::abs(back[first] * ahead[second] - back[second] * ahead[first]), 1);

				const PathResult path = pathThrough(mesh.view(), from, to, 0);
				ASSERT_TRUE(path.reachable);
				// Eastward, with the wall to the south: in the way when its tip is left of the line.
				const bool blocked = sideOf(from, to, wall.ring.front()) == Side::Left;
				EXPECT_EQ(path.points.size(), blocked ? 3U : 2U);

				// The same line walked from a bend at its start, round the end of another wall.
				const Meters fromAt = frame.toMeters(from);
				NavOutline	 other = outline(frame, {fromAt, fromAt + Meters{-20, -3'000}, fromAt + Meters{20, -3'000}}, true, 11);
				other.ring.front() = from;
				const PathResult bent =
					pathThrough(meshOf(planet, {ground, wall, other}).view(), frame.toPlace(fromAt + Meters{-100, -100}), to, 0);
				ASSERT_TRUE(bent.reachable);
				EXPECT_EQ(bent.points.size(), blocked ? 4U : 3U);
				++(blocked ? bends : straight);
			}
		}
	}
	EXPECT_GT(bends, 100);
	EXPECT_GT(straight, 100);
}

// Along the edges of obstacles, some of them across each other, and of the ground. Rounding puts about half of such spots on
// the wrong side of the edge.
TEST(GlobePathQuery, AnEndOnAnEdge) {
	std::mt19937_64			  random(17);
	const std::vector<Planet> all = planets();
	int						  onEdges = 0;
	int						  offTheMesh = 0;
	int						  inObstacles = 0;
	std::size_t				  turn = 0;
	for (const Spot& spot :
		 {Spot{0.0, 10.0}, Spot{60.0, 40.0}, Spot{89.5413, 20.0}, Spot{90.0, 0.0}, Spot{0.0, 45.0}, Spot{35.264389682754654, 45.0}}) {
		for (int layout = 0; layout < 10; ++layout) {
			const Planet& planet = all[turn++ % all.size()];
			const Frame	  frame(planet, placeAtLatitudeLongitude(planet, spot.latitude, spot.longitude));
			SCOPED_TRACE("latitude " + std::to_string(spot.latitude) + ", layout " + std::to_string(layout));
			std::vector<std::vector<Vec2i64>> rings{{{-12'000, -12'000}, {12'000, -12'000}, {12'000, 12'000}, {-12'000, 12'000}}};
			while (rings.size() < 25) {
				// Whole numbers at each quarter of an edge, for the flat mesh.
				const Vec2i64 low{wholeBetween(random, -10'000, 9'000), wholeBetween(random, -10'000, 9'000)};
				const Vec2i64 along{wholeBetween(random, 320, 700), wholeBetween(random, -300, 300)};
				const Vec2i64 aside{wholeBetween(random, -300, 300), wholeBetween(random, 320, 700)};
				rings.push_back(
					{low,
					 low + Vec2i64{4 * along.x, 4 * along.y},
					 low + Vec2i64{4 * (along.x + aside.x), 4 * (along.y + aside.y)},
					 low + Vec2i64{4 * aside.x, 4 * aside.y}}
				);
			}
			nav::NavMeshInput		flatInput;
			std::vector<NavOutline> outlines;
			for (const std::vector<Vec2i64>& ring : rings) {
				const bool isGround = outlines.empty();
				flatInput.polygons.push_back({.ring = ring, .blocked = !isGround, .provenanceId = isGround ? 1 : -3});
				NavOutline& made = outlines.emplace_back(NavOutline{.ring = {}, .blocked = !isGround, .provenanceId = isGround ? 1 : -3});
				for (const Vec2i64& corner : ring) {
					made.ring.push_back(frame.toPlace(corner));
				}
			}
			const nav::NavMesh		   flat = nav::buildNavMesh(flatInput);
			const globe::PatchableMesh mesh = meshOf(planet, outlines);
			std::ranges::reverse(outlines);
			const globe::PatchableMesh otherIds = meshOf(planet, outlines);
			const auto				   cornersOf = [](const globe::PatchableMesh& of, std::int32_t triangle) {
				const auto&			 v = of.triangles()[static_cast<std::size_t>(triangle)].v;
				std::array<Place, 3> corners{of.vertices()[v[0]], of.vertices()[v[1]], of.vertices()[v[2]]};
				std::ranges::sort(corners);
				return corners;
			};
			for (std::size_t ring = 0; ring < rings.size(); ++ring) {
				for (std::size_t edge = 0; edge < 4; ++edge) {
					const Vec2i64 from = rings[ring][edge];
					const Vec2i64 way = rings[ring][(edge + 1) % 4] - from;
					for (std::int64_t quarter = 0; quarter < 4; ++quarter) {
						const Vec2i64	   at = from + Vec2i64{way.x * quarter / 4, way.y * quarter / 4};
						const Place		   place = frame.toPlace(at);
						const std::int32_t standing = standingTriangle(mesh.view(), place);
						if (nav::standingTriangle(nav::navView(flat), at) >= 0) {
							ASSERT_GE(standing, 0) << "ring " << ring << ", edge " << edge << ", quarter " << quarter;
							ASSERT_TRUE(nav::isFloorFace(mesh.triangles()[static_cast<std::size_t>(standing)]));
							ASSERT_EQ(cornersOf(mesh, standing), cornersOf(otherIds, standingTriangle(otherIds.view(), place)));
							++onEdges;
							offTheMesh += mesh.locate(place) < 0 ? 1 : 0;
						}
						// Well inside it is still inside.
						const Meters inward = glm::normalize(Meters{-static_cast<double>(way.y), static_cast<double>(way.x)}) * 0.005;
						if (ring > 0 && quarter > 0) {
							const Meters inside = Meters{static_cast<double>(at.x), static_cast<double>(at.y)} / 1000.0 + inward;
							ASSERT_LT(standingTriangle(mesh.view(), frame.toPlace(inside)), 0);
							++inObstacles;
						}
					}
				}
			}
		}
	}
	// Between a wall he knows of and one he doesn't.
	const Known		   knownWall{10};
	std::array<int, 2> inKnown{};
	for (const Spot& spot : kSpots) {
		const Planet& planet = all[turn++ % all.size()];
		const Frame	  frame(planet, placeAtLatitudeLongitude(planet, spot.latitude, spot.longitude));
		const double  angle = between(random, 0.0, 6.3);
		const auto	  at = [angle](double x, double y) {
			   return Meters{std::cos(angle) * x - std::sin(angle) * y, std::sin(angle) * x + std::cos(angle) * y};
		};
		const globe::PatchableMesh mesh = meshOf(
			planet,
			{outline(frame, circle({}, 9.0, 8), false, 1),
			 outline(frame, {at(-3, -1), at(0, -1), at(0, 1), at(-3, 1)}, true, 10),
			 outline(frame, {at(0, -1), at(3, -1), at(3, 1), at(0, 1)}, true, 11)}
		);
		for (int step = -9; step <= 9; ++step) {
			const Place place = frame.toPlace(at(0, step * 0.1));
			++inKnown[mesh.triangles()[static_cast<std::size_t>(mesh.locate(place))].faceBlocker == 10 ? 1 : 0];
			EXPECT_GE(standingTriangle(mesh.view(), place, {&knownWall, nullptr}), 0) << spot.latitude << ", " << step;
			EXPECT_LT(standingTriangle(mesh.view(), place), 0);
		}
	}
	EXPECT_GT(inKnown[0], 50);
	EXPECT_GT(inKnown[1], 50);
	EXPECT_GT(onEdges, 10'000);
	EXPECT_GT(offTheMesh, 100);
	EXPECT_GT(inObstacles, 10'000);
}

// The labels hold the whole mesh, and not what a search has read, so a search doesn't go by them: it looks for a goal across
// water until it runs dry. pathThrough turns such a goal down first. The labels read every wall open, so even pathThrough
// searches for a goal in a sealed room.
TEST(GlobePathQuery, OnlyPathThroughReadsTheLabels) {
	const Planet planet(kEarthRadiusMillimeters);
	const Frame	 frame(planet, placeAtLatitudeLongitude(planet, 45.0, 10.0));
	const auto	 box = [&](double west, double north, double east, double south, bool blocked, std::int64_t name) {
		  return outline(frame, {{west, north}, {east, north}, {east, south}, {west, south}}, blocked, name);
	};
	const Place start = frame.toPlace(Meters{1, 1});
	const Place goal = frame.toPlace(Meters{1, 5});

	const globe::PatchableMesh split = meshOf(planet, {box(0, 0, 6, 6, false, 1), box(0, 2.8, 6, 3.2, true, -1)});
	SearchState				   search({.start = start, .goals = {goal}, .agentRadiusMm = 0});
	EXPECT_EQ(search.step(split.view(), nav::kRunToEnd), nav::SearchProgress::Exhausted);
	EXPECT_GT(search.result().nodesExpanded, 0);
	const PathResult across = pathThrough(split.view(), start, goal, 0);
	EXPECT_FALSE(across.reachable);
	EXPECT_EQ(across.nodesExpanded, 0);

	const globe::PatchableMesh room = meshOf(
		planet,
		{box(0, 0, 6, 6, false, 1),
		 box(0, 4, 2, 4.2, true, 10),
		 box(1.8, 4, 2, 6, true, 11)}
	);
	const PathResult sealed = pathThrough(room.view(), start, goal, 0);
	EXPECT_FALSE(sealed.reachable);
	EXPECT_GT(sealed.nodesExpanded, 0);
}

TEST(GlobePathQuery, WhatIsInAPathsWay) {
	const Planet planet(kEarthRadiusMillimeters);
	for (const double latitude : {0.0, 60.0, 90.0}) {
		SCOPED_TRACE(latitude);
		const Frame frame(planet, placeAtLatitudeLongitude(planet, latitude, 30.0));
		const auto	placesOf = [&frame](const std::vector<Meters>& corners) {
			 std::vector<Place> places;
			 for (const Meters& corner : corners) {
				 places.push_back(frame.toPlace(corner));
			 }
			 return places;
		};
		const std::vector<Place> path = placesOf({{-20.0, 0.0}, {20.0, 0.0}, {20.0, 30.0}});
		struct Case {
			std::vector<Meters> outline;
			double				meters; // from the path
		};
		const std::vector<Case> cases{
			{{{-1.0, 0.5}, {1.0, 0.5}, {0.0, 2.0}}, 0.5},						 // a corner or an edge beside a leg
			{{{25.0, 40.0}, {24.0, 34.0}, {30.0, 34.0}}, 5.6569},				 // past the end
			{{{-1.0, -1.0}, {1.0, -1.0}, {1.0, 1.0}}, 0.0},						 // across
			{{{-90.0, -90.0}, {90.0, -90.0}, {90.0, 90.0}, {-90.0, 90.0}}, 0.0}, // all round it
			{{{0.0, 10.0}, {15.0, 10.0}}, 5.0},									 // a line, as of a door
		};
		for (const auto& [outline, meters] : cases) {
			const std::vector<Place> places = placesOf(outline);
			EXPECT_TRUE(passesWithin(planet, path, places, meters + 0.01)) << meters;
			EXPECT_TRUE(meters == 0.0 || !passesWithin(planet, path, places, meters - 0.01)) << meters;
			// One place, as at a path's end.
			EXPECT_EQ(passesWithin(planet, std::span(path).subspan(2), places, 1.0), outline.size() == 4);
		}
	}
}
