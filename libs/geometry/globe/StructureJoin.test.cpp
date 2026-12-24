#include "StructureJoin.h"

#include "../nav/NavMesh.h"
#include "../nav/PathQuery.h"
#include "../offset/WallOffset.h"
#include "../visibility/Visibility.h"
#include "Arrangement.h"
#include "PlaceSamples.test.h"
#include "SightBodies.h"

#include <glm/geometric.hpp>
#include <glm/vec2.hpp>
#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <numbers>
#include <numeric>
#include <optional>
#include <random>
#include <string>
#include <vector>

// Two structures, each in its own frame with its walls square in its own numbers, turned from each other because north is
// not the same way at both. Everything is asked of the ground round where they meet.

namespace geometry::globe {

	namespace {

		using testing::between;
		using testing::wholeBetween;

		constexpr std::array<std::int64_t, 3> kHalfThicknesses{75, 100, 150}; // Light, Standard, Heavy (materials.xml)
		constexpr double					  kDegree = std::numbers::pi / 180.0;

		struct Structure {
			Frame							  frame;
			std::vector<WallSegment>		  walls;
			std::vector<std::vector<WallGap>> gaps;
			std::vector<std::vector<WallGap>> windows{}; // cut for sight and left solid for nav

			// The same with its windows open, as sight takes it.
			Structure withOpenWindows() const { return {frame, walls, windows.empty() ? gaps : windows}; }

			// What nav reads.
			std::vector<Ring> solids() const {
				const WallBands	  bands = resolveWallBands(walls, kDefaultMiterLimit, gaps);
				std::vector<Ring> out = bands.junctions;
				for (const std::vector<Ring>& pieces : wallPiecesAndOutline(walls, gaps, bands).pieces) {
					out.insert(out.end(), pieces.begin(), pieces.end());
				}
				return out;
			}

			// What sight reads: the outline round all of them.
			std::vector<OutlineEdge> outline() const {
				return wallPiecesAndOutline(walls, gaps, resolveWallBands(walls, kDefaultMiterLimit, gaps)).outline;
			}
		};

		struct Solids {
			std::vector<std::vector<Place>> rings;	   // of nav: both structures' solids, then the pieces
			std::vector<SightBody>			toSight;   // each structure's outline, then the pieces
			std::size_t						walls = 0; // how many of the rings are structures' own
		};

		// The ground round a joint: the solids as places, cut there by the game's cutter and asked which open ground connects,
		// and as flat millimetres in one frame, for the game's sight and nav.
		class Site {
		  public:
			Site(const Planet& planet, const Frame& frame, double halfWindowMillimeters, const Solids& solids)
				: planet(planet),
				  frame(frame),
				  bodies(planet) {
				std::vector<GroundLine> lines;
				const auto				addRing = [&](const std::vector<Place>& ring, std::int64_t name) {
					 for (std::size_t corner = 0; corner < ring.size(); ++corner) {
						 lines.push_back({ring[corner], ring[(corner + 1) % ring.size()], name});
					 }
				};
				const auto half = static_cast<std::int64_t>(halfWindowMillimeters);
				window = {{-half, -half}, {half, -half}, {half, half}, {-half, half}};
				std::vector<Place> windowPlaces;
				for (const Vec2i64& corner : window) {
					windowPlaces.push_back(frame.toPlace(corner));
				}
				addRing(windowPlaces, 0);
				for (const std::vector<Place>& solid : solids.rings) {
					addRing(solid, 1);
					Ring& ring = flat.emplace_back();
					for (const Place& corner : solid) {
						ring.push_back(flatOf(corner));
					}
				}
				const Arrangement arrangement = buildArrangement(planet, lines);
				mesh = extractFaces(planet, arrangement, FaceDetail::CyclesOnly);
				label(arrangement);

				nav::NavMeshInput input;
				input.polygons.push_back({.ring = window, .blocked = false, .provenanceId = 1});
				for (const Ring& ring : flat) {
					input.polygons.push_back({.ring = ring, .blocked = true, .provenanceId = -1});
				}
				for (const SightBody& body : solids.toSight) {
					bodies.add(body);
					for (const Segment& edge : body.edges) {
						occluders.push_back({flatOf(edge.start), flatOf(edge.end)});
					}
				}
				navMesh = nav::buildNavMesh(input);
			}

			Vec2i64 flatOf(const Place& place) const { return frame.toMillimeters(place); }
			Place	placeOf(const Vec2i64& point) const { return frame.toPlace(point); }

			// The open ground `point` is on, or nothing for one in a solid, on an edge, or outside the window. Two points on the
			// same ground have the same number, and nothing however thin gets from one ground to another.
			std::optional<std::size_t> groundAt(const Vec2i64& point) const {
				const Place place = frame.toPlace(point);
				for (std::size_t face = 0; face < mesh->faces.size(); ++face) {
					if (!mesh->faces[face].outer && pointInCycle(place, *mesh, face) == PointInPolygon::Inside) {
						return open[face] ? std::optional(ground[face]) : std::nullopt;
					}
				}
				return std::nullopt;
			}

			bool walks(const Vec2i64& from, const Vec2i64& to, std::int64_t radius) const {
				return nav::pathThrough(navMesh, from, to, radius).reachable;
			}

			// hasLineOfSight takes a line that meets solids only at their very corners for one that grazes them, inside one
			// building as much as at a joint. The seen area makes no such exception, so it answers for those lines.
			bool sees(const Vec2i64& from, const Vec2i64& to) const {
				if (!hasLineOfSight(from, to, 30'000, occluders)) {
					return false;
				}
				const bool pastACorner = std::ranges::any_of(occluders, [&](const OccluderSegment& edge) {
					return orientation(from, to, edge.a) == Orientation::Collinear;
				});
				return !pastACorner || pointInPolygon(to, seenFrom(from)) != PointInPolygon::Outside;
			}

			Ring seenFrom(const Vec2i64& eye) const { return computeVisibilityPolygon(eye, 30'000, occluders); }

			// The same look as the game takes it, in the eye's own frame, with the faces that look away left out.
			struct Look {
				Frame frame;
				Ring  seen;

				bool holds(const Place& place) const {
					return pointInPolygon(frame.toMillimeters(place), seen) != PointInPolygon::Outside;
				}
			};
			Look lookFrom(const Vec2i64& eye) const {
				const Frame own(planet, frame.toPlace(eye));
				return {own, computeVisibilityPolygon({0, 0}, 30'000, bodies.facing(own, 30'000).edges)};
			}

			std::vector<Ring>			 flat; // nav's solids
			std::vector<OccluderSegment> occluders;

		  private:
			void label(const Arrangement& arrangement) {
				const std::size_t				faces = mesh->faces.size();
				std::vector<std::array<int, 2>> winding(faces, {0, 0});
				std::vector<bool>				known(faces, false);
				std::vector<std::size_t>		waiting;
				for (std::size_t face = 0; face < faces; ++face) {
					if (mesh->faces[face].outer) {
						known[face] = true;
						waiting.push_back(face);
					}
				}
				EXPECT_EQ(waiting.size(), 1U) << "the walls run out of the window, so all the lines are in one piece";
				while (!waiting.empty()) {
					const std::size_t from = waiting.back();
					waiting.pop_back();
					for (const std::size_t side : mesh->faces[from].halfEdges) {
						const std::size_t across = mesh->halfEdges[side].twin;
						const std::size_t to = mesh->halfEdges[across].face;
						if (known[to]) {
							continue;
						}
						winding[to] = winding[from];
						for (const LinkSource& source : arrangement.sourcesOf(arrangement.edges[mesh->halfEdges[across].edge])) {
							winding[to][static_cast<std::size_t>(source.line)] += source.forward == (across % 2 == 0) ? 1 : -1;
						}
						known[to] = true;
						waiting.push_back(to);
					}
				}
				for (std::size_t face = 0; face < faces; ++face) {
					open.push_back(winding[face][0] != 0 && winding[face][1] == 0);
				}
				ground.resize(faces);
				std::iota(ground.begin(), ground.end(), std::size_t{0});
				const auto rootOf = [&](std::size_t face) {
					while (ground[face] != face) {
						face = ground[face];
					}
					return face;
				};
				for (const HalfEdge& side : mesh->halfEdges) {
					const std::size_t across = mesh->halfEdges[side.twin].face;
					if (open[side.face] && open[across]) {
						ground[rootOf(side.face)] = rootOf(across);
					}
				}
				for (std::size_t face = 0; face < faces; ++face) {
					ground[face] = rootOf(face);
				}
			}

			Planet						planet;
			Frame						frame;
			SightBodies					bodies;
			Ring						window;
			std::optional<HalfEdgeMesh> mesh;
			std::vector<bool>			open;
			std::vector<std::size_t>	ground;
			nav::NavMesh				navMesh;
		};

		// Two structures and where they meet. `apart` are spots the joint has to keep apart, in millimetres in the frame there.
		struct Meeting {
			Planet					 planet;
			Structure				 first;
			Structure				 second;
			Frame					 joint;
			double					 halfWindow = 420.0;
			std::vector<Vec2i64>	 apart;
			std::string				 name;
			std::optional<Structure> third{};
		};

		enum class Joining { Pieces, ShavedPieces, Nothing };

		// A convex ring with every side moved in by 3.2 mm, the most that rounding and cutting move one. Empty when nothing is
		// left.
		std::vector<Place> shaved(const Frame& frame, const std::vector<Place>& ring) {
			constexpr double		kShaving = 0.0032;
			std::vector<glm::dvec2> sides;
			for (const Place& corner : ring) {
				sides.push_back(frame.toMeters(corner));
			}
			std::vector<glm::dvec2> left = sides;
			for (std::size_t side = 0; side < sides.size(); ++side) {
				const glm::dvec2 along = glm::normalize(sides[(side + 1) % sides.size()] - sides[side]);
				const auto		 inside = [&](const glm::dvec2& point) {
					  const glm::dvec2 from = point - sides[side];
					  return along.x * from.y - along.y * from.x - kShaving;
				};
				std::vector<glm::dvec2> kept;
				for (std::size_t corner = 0; corner < left.size(); ++corner) {
					const glm::dvec2& here = left[corner];
					const glm::dvec2& next = left[(corner + 1) % left.size()];
					if (inside(here) >= 0.0) {
						kept.push_back(here);
					}
					if ((inside(here) < 0.0) != (inside(next) < 0.0)) {
						kept.push_back(here + (next - here) * (inside(here) / (inside(here) - inside(next))));
					}
				}
				left = std::move(kept);
			}
			std::vector<Place> out;
			for (const glm::dvec2& corner : left) {
				out.push_back(frame.toPlace(corner));
			}
			return out;
		}

		std::vector<Place> placesOf(const Frame& frame, const Ring& ring) {
			std::vector<Place> places;
			for (const Vec2i64& corner : ring) {
				places.push_back(frame.toPlace(corner));
			}
			return places;
		}

		// The pieces between every two of the structures.
		std::vector<std::vector<Place>> piecesOf(const Meeting& meeting, const std::vector<Structure>& structures, Joining joining) {
			std::vector<std::vector<Place>> out;
			if (joining == Joining::Nothing) {
				return out;
			}
			for (std::size_t one = 0; one < structures.size(); ++one) {
				for (std::size_t other = one + 1; other < structures.size(); ++other) {
					const std::vector<Ring> firstSolids = structures[one].solids();
					const std::vector<Ring> secondSolids = structures[other].solids();
					for (JoinPiece& piece :
						 joinPieces(meeting.planet, {structures[one].frame, firstSolids}, {structures[other].frame, secondSolids})) {
						out.push_back(joining == Joining::ShavedPieces ? shaved(meeting.joint, piece.corners) : std::move(piece.corners));
					}
				}
			}
			return out;
		}

		Solids placesOf(const Meeting& meeting, Joining joining) {
			std::vector<Structure> structures{meeting.first, meeting.second};
			if (meeting.third) {
				structures.push_back(*meeting.third);
			}
			Solids				   out;
			std::vector<Structure> toSight;
			for (const Structure& structure : structures) {
				for (const Ring& ring : structure.solids()) {
					out.rings.push_back(placesOf(structure.frame, ring));
				}
				toSight.push_back(structure.withOpenWindows());
				SightBody& body = out.toSight.emplace_back();
				for (const OutlineEdge& edge : toSight.back().outline()) {
					body.edges.push_back({structure.frame.toPlace(edge.from), structure.frame.toPlace(edge.to)});
				}
			}
			out.walls = out.rings.size();
			for (std::vector<Place>& piece : piecesOf(meeting, structures, joining)) {
				out.rings.push_back(std::move(piece));
			}
			for (const std::vector<Place>& piece : piecesOf(meeting, toSight, joining)) {
				SightBody& body = out.toSight.emplace_back();
				for (std::size_t corner = 0; corner < piece.size(); ++corner) {
					body.edges.push_back({piece[corner], piece[(corner + 1) % piece.size()]});
				}
			}
			return out;
		}

		// Everything that gets from one of the spots kept apart to another, or nothing.
		std::string leaks(const Meeting& meeting, const Site& site, std::mt19937_64& random) {
			std::vector<std::size_t> grounds;
			for (const Vec2i64& spot : meeting.apart) {
				const std::optional<std::size_t> ground = site.groundAt(spot);
				if (!ground) {
					return "a spot is not on open ground";
				}
				if (std::ranges::find(grounds, *ground) != grounds.end()) {
					return "open ground runs through";
				}
				grounds.push_back(*ground);
			}
			for (std::size_t from = 0; from < meeting.apart.size(); ++from) {
				for (std::size_t to = from + 1; to < meeting.apart.size(); ++to) {
					if (site.walks(meeting.apart[from], meeting.apart[to], 1)) {
						return "a walker of 1 mm gets through";
					}
				}
			}

			// Sight from points all over the window, and along the lines through any two corners at the joint, which pass solids
			// at their very corners.
			const auto half = static_cast<std::int64_t>(meeting.halfWindow) - 5;
			struct Spot {
				Vec2i64		point;
				std::size_t ground;
			};
			std::vector<Spot> spots;
			const auto		  addSpot = [&](const Vec2i64& point) {
				   if (std::abs(point.x) < half && std::abs(point.y) < half) {
					   // Nobody's eye is on a wall's face, where sight sees into the wall.
					   const bool onAWall = std::ranges::any_of(site.occluders, [&](const OccluderSegment& edge) {
						   return withinDistanceOfSegment(point, edge.a, edge.b, 5);
					   });
					   if (const std::optional<std::size_t> ground = site.groundAt(point); ground && !onAWall) {
						   spots.push_back({point, *ground});
					   }
				   }
			};
			for (int count = 0; count < 24; ++count) {
				const std::int64_t reach = count % 2 == 0 ? half : half / 2;
				addSpot({wholeBetween(random, -reach, reach), wholeBetween(random, -reach, reach)});
			}
			for (const Vec2i64& spot : meeting.apart) {
				addSpot(spot);
			}
			for (const Spot& eye : spots) {
				const Ring		 seen = site.seenFrom(eye.point);
				const Site::Look look = site.lookFrom(eye.point);
				for (const Spot& target : spots) {
					if (eye.ground == target.ground) {
						continue;
					}
					if (site.sees(eye.point, target.point)) {
						return "a sight line gets through";
					}
					if (pointInPolygon(target.point, seen) != PointInPolygon::Outside) {
						return "the seen area gets through";
					}
					if (look.holds(site.placeOf(target.point))) {
						return "a look in the eye's own frame gets through";
					}
				}
			}
			std::vector<Vec2i64> corners;
			for (const OccluderSegment& edge : site.occluders) {
				for (const Vec2i64& corner : {edge.a}) {
					if (std::abs(corner.x) < half && std::abs(corner.y) < half) {
						corners.push_back(corner);
					}
				}
			}
			std::ranges::sort(corners);
			corners.erase(std::unique(corners.begin(), corners.end()), corners.end());
			for (const Vec2i64& one : corners) {
				for (const Vec2i64& other : corners) {
					if (one == other) {
						continue;
					}
					const glm::dvec2 way =
						glm::normalize(glm::dvec2(static_cast<double>(other.x - one.x), static_cast<double>(other.y - one.y)));
					const Vec2i64 step{std::llround(way.x * 350.0), std::llround(way.y * 350.0)};
					const Vec2i64 from = one - step;
					const Vec2i64 to = other + step;
					const auto	  fromGround = site.groundAt(from);
					const auto	  toGround = site.groundAt(to);
					if (fromGround && toGround && *fromGround != *toGround && site.sees(from, to)) {
						return "a sight line past two corners gets through";
					}
				}
			}
			return {};
		}

		enum class Shape { EndToSide, EndToEnd, SlantedEnd, RoomCornerToSide, RoomCornerToRoomCorner };

		constexpr std::array<Shape, 5>
			kShapes{Shape::EndToSide, Shape::EndToEnd, Shape::SlantedEnd, Shape::RoomCornerToSide, Shape::RoomCornerToRoomCorner};
		// Two structures that each reach 2 km from their origins, 50 km from a pole, are turned 4.6 degrees at most.
		constexpr std::array<double, 3>		  kTurns{0.01, 1.0, 5.0};
		constexpr std::array<std::int64_t, 5> kLengths{1'000, 3'000, 10'000, 30'000, 100'000};

		// A wall's end `gap` millimetres short of the other structure's wall, or run into it when below zero.
		Meeting meetingOf(Shape shape, double turnDegrees, std::int64_t gap, const Planet& planet, std::mt19937_64& random) {
			const auto oneOf = [&](const auto& from) {
				return from[random() % from.size()];
			};

			// The structures are apart along a parallel by enough for north to turn by `turnDegrees`.
			const double radiusMeters = static_cast<double>(planet.radiusMillimeters()) / 1000.0;
			const double latitude = std::abs(turnDegrees) < 0.05 && random() % 2 == 0 ? 60.0 : 90.0 - 51'000.0 / radiusMeters / kDegree;
			const double longitude = between(random, -180.0, 180.0);
			const Frame	 hostFrame(planet, placeAtLatitudeLongitude(planet, latitude, longitude));
			const Frame	 guestFrame(
				 planet, placeAtLatitudeLongitude(planet, latitude, longitude + turnDegrees / std::sin(latitude * kDegree))
			 );

			// The host's wall runs along `right`, and the guest comes from `out`.
			const std::size_t quarter = random() % 4;
			const auto		  turned = [quarter](Vec2i64 point) {
				   for (std::size_t turn = 0; turn < quarter; ++turn) {
					   point = {-point.y, point.x};
				   }
				   return point;
			};
			const auto turnedBack = [quarter](glm::dvec2 point) {
				for (std::size_t turn = 0; turn < quarter; ++turn) {
					point = {-point.y, point.x};
				}
				return point;
			};
			// Half way between the two origins.
			const auto halfWay = static_cast<std::int64_t>(
				radiusMeters * 1000.0 * std::cos(latitude * kDegree) / std::sin(latitude * kDegree) * turnDegrees * kDegree / 2.0
			);
			const Vec2i64	   start{halfWay + wholeBetween(random, -200'000, 200'000), wholeBetween(random, -200'000, 200'000)};
			const std::int64_t hostHalf = oneOf(kHalfThicknesses);
			const std::int64_t guestHalf = oneOf(kHalfThicknesses);
			const std::int64_t hostLength = oneOf(kLengths);
			const std::int64_t guestLength = oneOf(kLengths);
			const auto		   host = [&](std::int64_t right, std::int64_t out) {
				return start + turned({right, out});
			};
			// A point beside the host's wall, in the guest's own whole millimetres.
			const auto guestAt = [&](double right, double out) {
				const glm::dvec2 offset = turnedBack({right, out});
				const glm::dvec2 meters = guestFrame.toMeters(
					hostFrame.toPlace(glm::dvec2(static_cast<double>(start.x), static_cast<double>(start.y)) / 1000.0 + offset / 1000.0)
				);
				return Vec2i64{roundHalfUp(meters.x * 1000.0), roundHalfUp(meters.y * 1000.0)};
			};

			Meeting meeting{planet, {hostFrame, {}, {}}, {guestFrame, {}, {}}, hostFrame, 420.0, {}, {}};
			// Turns the picture to put the joint in the middle, once it is known where that is.
			glm::dvec2				middle{0.0};
			std::vector<glm::dvec2> apart;
			const auto				gapOut = static_cast<double>(gap);
			const auto				hostSide = static_cast<double>(hostHalf);
			const auto				guestSide = static_cast<double>(guestHalf);
			switch (shape) {
				case Shape::EndToSide: {
					// Where along the host's wall: past its end but for a hair, flush with its end, at its corner, or anywhere.
					const std::array<std::int64_t, 8> spots{
						-guestHalf - 7,
						-guestHalf,
						-guestHalf + 2,
						0,
						guestHalf,
						guestHalf + 3,
						wholeBetween(random, 0, hostLength / 2),
						hostLength / 2
					};
					const std::int64_t along = oneOf(spots);
					const auto		   right = static_cast<double>(along);
					meeting.first.walls = {{host(0, 0), host(hostLength, 0), hostHalf}};
					const Vec2i64 end = guestAt(right, hostSide + gapOut);
					meeting.second.walls = {{end, end + turned({0, guestLength}), guestHalf}};
					middle = {right, hostSide};
					apart = {{right + guestSide + 80.0, hostSide + 80.0}, {right - guestSide - 80.0, hostSide + 80.0}};
					if (right - 420.0 > 20.0) {
						apart.push_back({right, -hostSide - 80.0});
					}
					break;
				}
				case Shape::EndToEnd: {
					const std::int64_t				  most = hostHalf + guestHalf;
					const std::array<std::int64_t, 7> spots{
						0, hostHalf - guestHalf, most, most - 2, most + 7, -most + 2, wholeBetween(random, -most, most)
					};
					const std::int64_t sideways = oneOf(spots);
					meeting.first.walls = {{host(0, 0), host(hostLength, 0), hostHalf}};
					const Vec2i64 end = guestAt(-gapOut, static_cast<double>(sideways));
					meeting.second.walls = {{end, end + turned({-guestLength, 0}), guestHalf}};
					middle = {0.0, static_cast<double>(sideways) / 2.0};
					meeting.halfWindow = 480.0;
					const double upper = std::max(hostSide, static_cast<double>(sideways) + guestSide);
					const double lower = std::min(-hostSide, static_cast<double>(sideways) - guestSide);
					apart = {{0.0, upper + 60.0}, {0.0, lower - 60.0}};
					break;
				}
				case Shape::SlantedEnd: {
					// The guest's wall is slanted in its own numbers. The nearer corner of its end is the one `gap` away.
					const double	 slant = between(random, 30.0, 150.0) * kDegree;
					const glm::dvec2 way{std::cos(slant), std::sin(slant)};
					const auto		 right = static_cast<double>(wholeBetween(random, 0, hostLength / 2));
					const glm::dvec2 end{right, hostSide + gapOut + guestSide * std::abs(way.x)};
					const Vec2i64	 guestStart = guestAt(end.x, end.y);
					const glm::dvec2 run = turnedBack(way * static_cast<double>(std::max<std::int64_t>(guestLength, 3'000)));
					meeting.first.walls = {{host(-2'000, 0), host(hostLength + 2'000, 0), hostHalf}};
					meeting.second.walls = {{guestStart, guestStart + Vec2i64{std::llround(run.x), std::llround(run.y)}, guestHalf}};
					middle = end;
					meeting.halfWindow = 900.0;
					const glm::dvec2 beside = end + way * 600.0;
					const glm::dvec2 across{way.y, -way.x};
					apart = {beside + across * (guestSide + 100.0), beside - across * (guestSide + 100.0), {right, -hostSide - 60.0}};
					break;
				}
				case Shape::RoomCornerToSide:
				case Shape::RoomCornerToRoomCorner: {
					// A room's mitred corner pokes at the middle of a slanted wall, or at another room's corner.
					const double tip = guestSide * std::numbers::sqrt2;
					double		 facing = hostSide;
					if (shape == Shape::RoomCornerToSide) {
						meeting.first.walls = {{host(-2'000, 0), host(hostLength + 2'000, 0), hostHalf}};
					} else {
						const std::int64_t arm = std::max<std::int64_t>(hostLength, 3'000);
						meeting.first.walls = {{host(0, 0), host(-arm, -arm), hostHalf}, {host(0, 0), host(arm, -arm), hostHalf}};
						facing = hostSide * std::numbers::sqrt2;
					}
					const std::int64_t arm = std::max<std::int64_t>(guestLength, 3'000);
					// Two points miss each other sideways by a little too.
					const double  aside = shape == Shape::RoomCornerToRoomCorner ? between(random, -4.0, 4.0) : 0.0;
					const Vec2i64 corner = guestAt(aside, facing + gapOut + tip);
					meeting.second.walls = {
						{corner, corner + turned({-arm, arm}), guestHalf}, {corner, corner + turned({arm, arm}), guestHalf}
					};
					middle = {0.0, facing};
					meeting.halfWindow = 600.0;
					apart = {{450.0, facing + 60.0}, {-450.0, facing + 60.0}, {0.0, facing + 560.0}, {0.0, facing - 560.0}};
					break;
				}
			}
			const glm::dvec2 startMeters = glm::dvec2(static_cast<double>(start.x), static_cast<double>(start.y)) / 1000.0;
			const auto		 placeOf = [&](const glm::dvec2& point) {
				  return hostFrame.toPlace(startMeters + turnedBack(point) / 1000.0);
			};
			meeting.joint = Frame(planet, placeOf(middle));
			for (const glm::dvec2& spot : apart) {
				const glm::dvec2 meters = meeting.joint.toMeters(placeOf(spot));
				meeting.apart.push_back({roundHalfUp(meters.x * 1000.0), roundHalfUp(meters.y * 1000.0)});
			}
			if (random() % 2 == 0) {
				std::swap(meeting.first, meeting.second);
			}
			meeting.name = "shape " + std::to_string(static_cast<int>(shape)) + " turn " + std::to_string(turnDegrees) + " gap " +
						   std::to_string(gap) + " radius " + std::to_string(planet.radiusMillimeters()) + " host half " +
						   std::to_string(hostHalf) + " length " + std::to_string(hostLength) + " guest half " + std::to_string(guestHalf) +
						   " length " + std::to_string(guestLength) + " middle " + std::to_string(middle.x) + "," +
						   std::to_string(middle.y);
			return meeting;
		}

		std::vector<std::vector<Place>> sortedPieces(const Planet& planet, const StructureSolids& first, const StructureSolids& second) {
			std::vector<std::vector<Place>> out;
			for (JoinPiece& piece : joinPieces(planet, first, second)) {
				out.push_back(std::move(piece.corners));
			}
			std::ranges::sort(out);
			return out;
		}

		// How far the farthest corner or side of a piece is from the walls, looked for along its sides.
		double farthestFromWalls(const std::vector<Ring>& flat, std::size_t walls) {
			double farthest = 0.0;
			for (std::size_t piece = walls; piece < flat.size(); ++piece) {
				const Ring& ring = flat[piece];
				for (std::size_t corner = 0; corner < ring.size(); ++corner) {
					for (int step = 0; step < 20; ++step) {
						const Vec2i64 way = ring[(corner + 1) % ring.size()] - ring[corner];
						const Vec2i64 point = ring[corner] + Vec2i64{way.x * step / 20, way.y * step / 20};
						double		  nearest = std::numeric_limits<double>::infinity();
						for (std::size_t wall = 0; wall < walls; ++wall) {
							const Ring& band = flat[wall];
							if (pointInPolygon(point, band) != PointInPolygon::Outside) {
								nearest = 0.0;
							}
							for (std::size_t side = 0; side < band.size(); ++side) {
								nearest = std::min(nearest, distanceToSegment(point, band[side], band[(side + 1) % band.size()]));
							}
						}
						farthest = std::max(farthest, nearest);
					}
				}
			}
			return farthest;
		}

		std::string nameOf(const ::testing::TestParamInfo<Shape>& shape) {
			constexpr std::array<const char*, 5> kNames{
				"EndToSide", "EndToEnd", "SlantedEnd", "RoomCornerToSide", "RoomCornerToRoomCorner"
			};
			return kNames[static_cast<std::size_t>(shape.param)];
		}

		class StructureJoin : public ::testing::TestWithParam<Shape> {};

		// Two structures 51 km from a pole, turned from each other.
		std::pair<Frame, Frame> framesTurned(const Planet& planet, double turnDegrees) {
			const double latitude = 90.0 - 51'000'000.0 / static_cast<double>(planet.radiusMillimeters()) / kDegree;
			return {
				Frame(planet, placeAtLatitudeLongitude(planet, latitude, 20.0)),
				Frame(planet, placeAtLatitudeLongitude(planet, latitude, 20.0 + turnDegrees / std::sin(latitude * kDegree)))
			};
		}

		// `point` of one frame, in the other's whole millimetres.
		Vec2i64 movedTo(const Frame& to, const Frame& from, const Vec2i64& point) {
			const glm::dvec2 meters = to.toMeters(from.toPlace(point));
			return {roundHalfUp(meters.x * 1000.0), roundHalfUp(meters.y * 1000.0)};
		}

		// How far apart two rings are, and the nearest point of each to the other. They overlap where a corner of one is in the
		// other or two sides cross.
		struct Nearest {
			double	   distance = std::numeric_limits<double>::infinity();
			glm::dvec2 first{0.0};
			glm::dvec2 second{0.0};
		};

		using Polygon = std::vector<glm::dvec2>;

		double cross(const glm::dvec2& a, const glm::dvec2& b) {
			return a.x * b.y - a.y * b.x;
		}

		bool isInside(const glm::dvec2& point, const Polygon& polygon) {
			bool inside = false;
			for (std::size_t side = 0; side < polygon.size(); ++side) {
				const glm::dvec2& from = polygon[side];
				const glm::dvec2& to = polygon[(side + 1) % polygon.size()];
				if ((from.y > point.y) != (to.y > point.y) && point.x < from.x + (to.x - from.x) * (point.y - from.y) / (to.y - from.y)) {
					inside = !inside;
				}
			}
			return inside;
		}

		Nearest nearestOf(const Polygon& first, const Polygon& second) {
			Nearest	   out;
			const auto take = [&](const glm::dvec2& corner, const glm::dvec2& from, const glm::dvec2& to, bool cornerIsFirst) {
				const glm::dvec2 along = to - from;
				const glm::dvec2 point = from + along * std::clamp(glm::dot(corner - from, along) / glm::dot(along, along), 0.0, 1.0);
				if (const double distance = glm::length(corner - point); distance < out.distance) {
					out = {distance, cornerIsFirst ? corner : point, cornerIsFirst ? point : corner};
				}
			};
			for (std::size_t one = 0; one < first.size(); ++one) {
				for (std::size_t other = 0; other < second.size(); ++other) {
					const glm::dvec2& from = first[one];
					const glm::dvec2& to = first[(one + 1) % first.size()];
					const glm::dvec2& start = second[other];
					const glm::dvec2& end = second[(other + 1) % second.size()];
					if (cross(to - from, start - from) * cross(to - from, end - from) < 0.0 &&
						cross(end - start, from - start) * cross(end - start, to - start) < 0.0) {
						return {0.0, from, from};
					}
					take(from, start, end, true);
					take(start, from, to, false);
				}
			}
			if (isInside(first.front(), second) || isInside(second.front(), first)) {
				out.distance = 0.0;
			}
			return out;
		}

		Polygon polygonOf(const Frame& frame, const std::vector<Place>& places) {
			Polygon out;
			for (const Place& place : places) {
				out.push_back(frame.toMeters(place) * 1000.0);
			}
			return out;
		}

		// How many of the gaps under kJoinGapMillimeters between a ring of one and a ring of the other are still open, taking
		// each at its narrowest: shut is a piece right there that is in both structures by more than rounding can take away.
		struct Gaps {
			int found = 0;
			int open = 0;
		};

		Gaps gapsLeft(const Meeting& meeting) {
			const auto seen = [&](const Structure& structure) {
				std::vector<Polygon> out;
				for (const Ring& ring : structure.solids()) {
					out.push_back(polygonOf(meeting.joint, placesOf(structure.frame, ring)));
				}
				return out;
			};
			const std::vector<Polygon> firstRings = seen(meeting.first);
			const std::vector<Polygon> secondRings = seen(meeting.second);
			std::vector<Polygon>	   pieces;
			for (const std::vector<Place>& piece : piecesOf(meeting, {meeting.first, meeting.second}, Joining::ShavedPieces)) {
				if (piece.size() >= 3) {
					pieces.push_back(polygonOf(meeting.joint, piece));
				}
			}
			Gaps out;
			for (const Polygon& first : firstRings) {
				for (const Polygon& second : secondRings) {
					const Nearest gap = nearestOf(first, second);
					if (gap.distance == 0.0 || gap.distance >= static_cast<double>(kJoinGapMillimeters)) {
						continue;
					}
					++out.found;
					const glm::dvec2 middle = (gap.first + gap.second) / 2.0;
					const bool		 shut = std::ranges::any_of(pieces, [&](const Polygon& piece) {
						  const auto isIn = [&](const Polygon& ring) {
							  return nearestOf(piece, ring).distance == 0.0;
						  };
						  return (isInside(middle, piece) || nearestOf({middle, middle + glm::dvec2{0.01, 0.0}}, piece).distance < 4.0) &&
								 std::ranges::any_of(firstRings, isIn) && std::ranges::any_of(secondRings, isIn);
					  });
					out.open += shut ? 0 : 1;
				}
			}
			return out;
		}

		// A junction of one to four walls at any angles down to 20 degrees, at the frame's `at`.
		std::vector<WallSegment> junctionAt(const Vec2i64& at, std::mt19937_64& random) {
			std::vector<double>		 ways;
			std::vector<WallSegment> walls;
			const std::size_t		 count = 1 + random() % 4;
			while (ways.size() < count) {
				// Often as sharp as may be to the last one.
				const double way =
					!ways.empty() && random() % 3 == 0 ? ways.back() + 20.1 * kDegree : between(random, 0.0, 360.0) * kDegree;
				if (std::ranges::all_of(ways, [&](double other) { return std::cos(way - other) < std::cos(20.0 * kDegree); })) {
					const double length = between(random, 1'500.0, 4'000.0);
					ways.push_back(way);
					walls.push_back(
						{at,
						 at + Vec2i64{std::llround(length * std::cos(way)), std::llround(length * std::sin(way))},
						 kHalfThicknesses[random() % kHalfThicknesses.size()]}
					);
				}
			}
			return walls;
		}

	} // namespace

	// Across today's foundation seam two walls are up to 9 mm apart. The rest are walls that touch, that miss or overlap by
	// a rounding, and that run in by more.
	TEST_P(StructureJoin, LetsNothingThrough) {
		std::mt19937_64 random(1657);
		int				openWithoutPieces = 0;
		for (const double size : kTurns) {
			for (const double turn : {size, -size}) {
				for (const std::int64_t gap : {9, 1, -1, -11, -75}) {
					for (const std::int64_t radius : {testing::kEarthRadiusMillimeters / 10, testing::kEarthRadiusMillimeters}) {
						const Meeting meeting = meetingOf(GetParam(), turn, gap, Planet(radius), random);
						const Solids  solids = placesOf(meeting, Joining::Pieces);
						const Site	  site(meeting.planet, meeting.joint, meeting.halfWindow, solids);
						EXPECT_LT(farthestFromWalls(site.flat, solids.walls), 21.0) << meeting.name;

						const Site worst(meeting.planet, meeting.joint, meeting.halfWindow, placesOf(meeting, Joining::ShavedPieces));
						EXPECT_EQ(leaks(meeting, worst, random), "") << "with the worst rounding, " << meeting.name;

						const Site bare(meeting.planet, meeting.joint, meeting.halfWindow, placesOf(meeting, Joining::Nothing));
						openWithoutPieces += leaks(meeting, bare, random).empty() ? 0 : 1;
					}
				}
			}
		}
		EXPECT_GT(openWithoutPieces, 15) << "the joints that need a piece leak without one";
	}

	INSTANTIATE_TEST_SUITE_P(Shapes, StructureJoin, ::testing::ValuesIn(kShapes), nameOf);

	TEST(StructureJoinPieces, AreTheSameWhicheverStructureIsFirst) {
		std::mt19937_64 random(7);
		std::size_t		pieces = 0;
		for (int count = 0; count < 200; ++count) {
			const Meeting meeting = meetingOf(kShapes[count % kShapes.size()], between(random, -5.0, 5.0), 3, Planet(637'100'000), random);
			const std::vector<Ring> firstSolids = meeting.first.solids();
			const std::vector<Ring> secondSolids = meeting.second.solids();
			const StructureSolids	first{meeting.first.frame, firstSolids};
			const StructureSolids	second{meeting.second.frame, secondSolids};
			const auto				oneWay = sortedPieces(meeting.planet, first, second);
			EXPECT_EQ(oneWay, sortedPieces(meeting.planet, second, first)) << meeting.name;
			pieces += oneWay.size();
		}
		EXPECT_GE(pieces, 200U);

		// Two frames 1.1 km apart on Earth, where a wall's end is a rounding from the widest gap in one and past it in the
		// other.
		const Planet			planet(testing::kEarthRadiusMillimeters);
		const Frame				one(planet, placeAtLatitudeLongitude(planet, 60.0, 10.0));
		const Frame				other(planet, placeAtLatitudeLongitude(planet, 60.001, 10.02));
		const std::vector<Ring> firstSolids{band({0, 0}, {5'000, 0}, 100)};
		for (std::int64_t up = -40; up <= 40; ++up) {
			const std::vector<Ring> secondSolids{band({-1'110'949, 111'116 + up}, {-1'110'949, 115'116 + up}, 100)};
			EXPECT_EQ(
				sortedPieces(planet, {one, firstSolids}, {other, secondSolids}),
				sortedPieces(planet, {other, secondSolids}, {one, firstSolids})
			) << up;
		}
	}

	// Walls meeting in a junction leave notches between them, and sharp corners. The guest comes up to them from any side.
	TEST(StructureJoinPieces, CloseEveryGapWhateverTheShape) {
		std::mt19937_64 random(20);
		int				found = 0;
		for (int count = 0; count < 600; ++count) {
			const Planet planet(count % 2 == 0 ? testing::kEarthRadiusMillimeters / 10 : testing::kEarthRadiusMillimeters);
			const auto	 frames = framesTurned(planet, between(random, -5.0, 5.0));
			const Frame& host = frames.first;
			const Frame& guest = frames.second;
			// Half way between the two origins.
			const glm::dvec2 halfWay = host.toMeters(guest.origin()) * 500.0;
			const Vec2i64	 start{roundHalfUp(halfWay.x), roundHalfUp(halfWay.y)};
			Meeting			 meeting{
				 planet, {host, junctionAt(start, random), {}}, {guest, {}, {}}, Frame(planet, host.toPlace(start)), 420.0, {}, {}
			 };
			const std::vector<WallSegment> walls = junctionAt(movedTo(guest, host, start), random);

			const double		 way = between(random, 0.0, 2.0 * std::numbers::pi);
			const double		 wanted = between(random, 0.0, 28.0);
			std::vector<Polygon> hostRings;
			for (const Ring& ring : meeting.first.solids()) {
				hostRings.push_back(polygonOf(meeting.joint, placesOf(host, ring)));
			}
			double least = 0.0;
			for (double out = 9'000.0; out > 0.0; out -= std::max(least - wanted, 0.5)) {
				const Vec2i64 offset{std::llround(out * std::cos(way)), std::llround(out * std::sin(way))};
				meeting.second.walls = walls;
				for (WallSegment& wall : meeting.second.walls) {
					wall.a = wall.a + offset;
					wall.b = wall.b + offset;
				}
				least = std::numeric_limits<double>::infinity();
				for (const Ring& ring : meeting.second.solids()) {
					const Polygon guestRing = polygonOf(meeting.joint, placesOf(guest, ring));
					for (const Polygon& hostRing : hostRings) {
						least = std::min(least, nearestOf(hostRing, guestRing).distance);
					}
				}
				if (least <= wanted + 0.5) {
					break;
				}
			}
			const Gaps gaps = gapsLeft(meeting);
			EXPECT_EQ(gaps.open, 0) << count;
			found += gaps.found;

			const Solids	  solids = placesOf(meeting, Joining::Pieces);
			std::vector<Ring> flat;
			for (const std::vector<Place>& ring : solids.rings) {
				Ring& corners = flat.emplace_back();
				for (const glm::dvec2& corner : polygonOf(meeting.joint, ring)) {
					corners.emplace_back(roundHalfUp(corner.x), roundHalfUp(corner.y));
				}
			}
			EXPECT_LT(farthestFromWalls(flat, solids.walls), 36.0) << count;

			const std::vector<Ring> firstSolids = meeting.first.solids();
			const std::vector<Ring> secondSolids = meeting.second.solids();
			EXPECT_EQ(
				sortedPieces(planet, {host, firstSolids}, {guest, secondSolids}),
				sortedPieces(planet, {guest, secondSolids}, {host, firstSolids})
			) << count;
		}
		EXPECT_GT(found, 400);
	}

	// In one frame, so the numbers are the ones written. The first two have a wall's end in a notch, 4 and 12 mm from its
	// sides. In the last a door leaves 8 mm of wall standing, too thin to hold the whole overlap.
	TEST(StructureJoinPieces, CloseNotchesAndRunsOfWallThinnerThanTheOverlap) {
		const Planet planet(testing::kEarthRadiusMillimeters);
		const Frame	 frame(planet, placeAtLatitudeLongitude(planet, 60.0, 20.0));
		const auto	 left = [&](std::vector<WallSegment> host, std::vector<std::vector<WallGap>> gaps, WallSegment guest) {
			  return gapsLeft({planet, {frame, std::move(host), std::move(gaps)}, {frame, {guest}, {}}, frame, 420.0, {}, {}});
		};
		const Gaps fourWalls = left(
			{{{0, 0}, {3'000, 0}, 100}, {{0, 0}, {-3'000, 0}, 100}, {{0, 0}, {2'121, 2'121}, 100}, {{0, 0}, {-2'121, -2'121}, 100}},
			{},
			{{-55, 133}, {-1'203, 2'905}, 75}
		);
		EXPECT_GT(fourWalls.found, 0);
		EXPECT_EQ(fourWalls.open, 0);
		const Gaps threeWalls = left(
			{{{0, 0}, {2'447, 0}, 150}, {{0, 0}, {-2'253, 0}, 150}, {{0, 0}, {2'334, 1'594}, 75}}, {}, {{208, 290}, {-1'365, 1'731}, 150}
		);
		EXPECT_GT(threeWalls.found, 0);
		EXPECT_EQ(threeWalls.open, 0);
		const Gaps thinRun = left({{{0, 0}, {3'000, 0}, 100}}, {{{2'092, 2'992}}}, {{3'010, 0}, {5'000, 0}, 100});
		EXPECT_EQ(thinRun.found, 1);
		EXPECT_EQ(thinRun.open, 0);
	}

	// Beside a door, and where walls of unlike thickness run on nearly straight, a ring comes to a point much sharper than
	// two walls make.
	TEST(StructureJoinPieces, CloseAtPointsSharperThanACorner) {
		const Planet planet(testing::kEarthRadiusMillimeters);
		const Frame	 frame(planet, placeAtLatitudeLongitude(planet, 60.0, 20.0));
		const auto	 left = [&](std::vector<WallSegment> host, std::vector<std::vector<WallGap>> gaps, WallSegment guest) {
			  return gapsLeft({planet, {frame, std::move(host), std::move(gaps)}, {frame, {guest}, {}}, frame, 420.0, {}, {}});
		};
		const Gaps besideADoor = left({{{0, 0}, {2'121, 2'121}, 100}}, {{{2'000, 2'989}}}, {{2'234, 2'022}, {4'349, 4'137}, 100});
		EXPECT_GT(besideADoor.found, 0);
		EXPECT_EQ(besideADoor.open, 0);
		const Gaps nearlyStraight = left(
			{{{0, 0}, {0, -3'000}, 100}, {{0, 0}, {16, 3'000}, 150}, {{0, 0}, {-1'486, 2'606}, 75}}, {}, {{154, -100}, {3'154, -100}, 75}
		);
		EXPECT_GT(nearlyStraight.found, 0);
		EXPECT_EQ(nearlyStraight.open, 0);
	}

	// On a small planet the corners of a side a millimetre or two long can round to one place, or so that it bends inward.
	TEST(StructureJoinPieces, CloseBesideSidesThatRoundingBends) {
		const Planet planet(testing::kEarthRadiusMillimeters / 10);
		const auto	 bothHeld = [&](const Frame& hostFrame, const Ring& host, const Frame& guestFrame, const Ring& guest) {
			  const std::vector<Ring> hosts{host};
			  const std::vector<Ring> guests{guest};
			  const auto			  pieces = joinPieces(planet, {hostFrame, hosts}, {guestFrame, guests});
			  const auto			  isHeld = [&](const Frame& frame, const Ring& ring) {
				   const Polygon solid = polygonOf(hostFrame, placesOf(frame, ring));
				   return std::ranges::any_of(pieces, [&](const JoinPiece& piece) {
					   return nearestOf(polygonOf(hostFrame, piece.corners), solid).distance == 0.0;
				   });
			  };
			  return isHeld(hostFrame, host) && isHeld(guestFrame, guest);
		};

		const auto frames = framesTurned(planet, 0.1);
		int		   sharing = 0;
		for (std::int64_t step = 0; step < 40; ++step) {
			const Vec2i64 at{800'000 + 37 * step, 700'000 + 53 * step};
			sharing += frames.first.toPlace(at) == frames.first.toPlace(at + Vec2i64{1, 0}) ? 1 : 0;
			const Ring host{at, at + Vec2i64{1, 0}, at + Vec2i64{300, 200}, at + Vec2i64{0, 200}};
			Ring	   guest;
			for (const Vec2i64& corner : Ring{{-100, -3'000}, {100, -3'000}, {100, -8}, {-100, -8}}) {
				guest.push_back(movedTo(frames.second, frames.first, at + corner));
			}
			EXPECT_TRUE(bothHeld(frames.first, host, frames.second, guest)) << step;
		}
		EXPECT_GT(sharing, 0);

		// Here the side from (630, -474) to (632, -475) turns by 22 degrees, and the wall's end is 24 mm from another.
		const Frame hostFrame(planet, {31'947'532, 38'286'229, -637'100'000});
		const Frame guestFrame(planet, {33'495'955, 38'576'575, -637'100'000});
		Ring		host;
		for (const Vec2i64& corner : Ring{{0, 0}, {209, -263}, {630, -474}, {632, -475}, {710, -347}, {749, -151}}) {
			host.push_back(Vec2i64{196'617, -1'236'282} + corner);
		}
		const Vec2i64 end{1'195'206, -5'711};
		const Ring	  guest{end, end + Vec2i64{1'451, 0}, end + Vec2i64{1'451, 150}, end + Vec2i64{0, 150}};
		EXPECT_TRUE(bothHeld(hostFrame, host, guestFrame, guest));
	}

	// The first ring is a junction where cutting one notch leaves a side 0.04 mm long, which rounding tilts. In the second
	// some corners are in line with others, so a cut runs along a side or stops at a corner.
	TEST(StructureJoinPieces, CutRingsWithTinySidesAndCornersInLine) {
		const Planet  planet(testing::kEarthRadiusMillimeters);
		const Frame	  frame(planet, placeAtLatitudeLongitude(planet, 60.0, 20.0));
		const Vec2i64 at{552'527, 1'234'142};
		const Gaps	  tinySide = gapsLeft(
			   {planet,
				{frame, {{at, {549'347, 1'231'929}, 100}, {at, {554'668, 1'235'620}, 75}}, {}},
				{frame, {{at + Vec2i64{0, 110}, at + Vec2i64{0, 4'100}, 100}}, {}},
				Frame(planet, frame.toPlace(at)),
				420.0,
				{},
				{}}
		   );
		EXPECT_GT(tinySide.found, 0);
		EXPECT_EQ(tinySide.open, 0);

		const std::vector<Ring> inLine{
			{{400, 200},
			 {400, 400},
			 {800, 400},
			 {800, 600},
			 {600, 600},
			 {600, 1'000},
			 {200, 1'000},
			 {200, 800},
			 {400, 800},
			 {400, 600},
			 {0, 600},
			 {0, 200}}
		};
		const std::vector<Ring> block{{{134, 845}, {190, 845}, {190, 901}, {134, 901}}};
		const auto				pieces = joinPieces(planet, {frame, inLine}, {frame, block});
		ASSERT_EQ(pieces.size(), 1U);
		for (const glm::dvec2& corner : polygonOf(frame, pieces.front().corners)) {
			EXPECT_LT(glm::length(corner - glm::dvec2{195.0, 873.0}), 60.0);
		}
	}

	// Each host comes to x = 0, 10 mm from the guest.
	TEST(StructureJoinPieces, HoldNoFartherInThanItTakes) {
		const Planet planet(testing::kEarthRadiusMillimeters);
		const Frame	 frame(planet, placeAtLatitudeLongitude(planet, 60.0, 20.0));
		const auto	 heldTo = [&](const Ring& host) {
			  const std::vector<Ring> hosts{host};
			  const std::vector<Ring> guests{{{10, -100}, {3'000, -100}, {3'000, 100}, {10, 100}}};
			  double				  farthest = 0.0;
			  for (const JoinPiece& piece : joinPieces(planet, {frame, hosts}, {frame, guests})) {
				  for (const glm::dvec2& corner : polygonOf(frame, piece.corners)) {
					  farthest = std::max(farthest, -corner.x);
				  }
			  }
			  return farthest;
		};
		// A run of wall 8 mm wide is held by all of its width, a little way in.
		EXPECT_NEAR(heldTo({{-1'000, -4}, {0, -4}, {0, 4}, {-1'000, 4}}), 8.0, 1.0);
		// A spur of 4 degrees is 12 mm wide 172 mm in. One of a degree is not before 690, too far to go.
		EXPECT_NEAR(heldTo({{0, 0}, {-1'500, 105}, {-1'500, 0}}), 172.0, 2.0);
		EXPECT_NEAR(heldTo({{0, 0}, {-3'000, 52}, {-3'000, 0}}), 191.0, 2.0);
	}

	// A junction's convex parts overlap, and so would the pieces for each.
	TEST(StructureJoinPieces, AreEachThereOnce) {
		std::mt19937_64 random(18);
		const Planet	planet(testing::kEarthRadiusMillimeters);
		const Frame		frame(planet, placeAtLatitudeLongitude(planet, 60.0, 20.0));
		std::size_t		pieces = 0;
		for (int count = 0; count < 100; ++count) {
			const Structure host{frame, junctionAt({0, 0}, random), {}};
			const Structure guest{frame, junctionAt({wholeBetween(random, -200, 200), wholeBetween(random, -200, 200)}, random), {}};
			const std::vector<Ring> firstSolids = host.solids();
			const std::vector<Ring> secondSolids = guest.solids();
			std::vector<JoinPiece>	found = joinPieces(planet, {frame, firstSolids}, {frame, secondSolids});
			for (const JoinPiece& one : found) {
				for (const JoinPiece& other : found) {
					if (&one == &other || one.firstRing != other.firstRing || one.secondRing != other.secondRing) {
						continue;
					}
					const Polygon around = polygonOf(frame, other.corners);
					const bool	  within = std::ranges::all_of(polygonOf(frame, one.corners), [&](const glm::dvec2& corner) {
						   for (std::size_t side = 0; side < around.size(); ++side) {
							   const glm::dvec2 along = glm::normalize(around[(side + 1) % around.size()] - around[side]);
							   if (cross(along, corner - around[side]) < 0.0) {
								   return false;
							   }
						   }
						   return true;
					   });
					EXPECT_FALSE(within) << count;
				}
			}
			pieces += found.size();
		}
		EXPECT_GT(pieces, 50U);
	}

	// Three walls' ends round one spot, from three structures.
	TEST(StructureJoinPieces, CloseWhereThreeStructuresMeet) {
		std::mt19937_64 random(3);
		for (const double turn : {0.01, 1.0, 2.5}) {
			for (const std::int64_t gap : {0, 5, 12}) {
				const Planet planet(testing::kEarthRadiusMillimeters / 10);
				const auto	 frames = framesTurned(planet, turn);
				const Frame	 other = framesTurned(planet, -turn).second;
				const Frame& joint = frames.first;
				Meeting		 meeting{planet, {joint, {}, {}}, {frames.second, {}, {}}, joint, 480.0, {}, {}, Structure{other, {}, {}}};
				double		 way = 0.0;
				for (Structure* structure : {&meeting.first, &meeting.second, &*meeting.third}) {
					const auto along = [&](double angle, double distance) {
						return Vec2i64{
							std::llround(distance * std::cos(angle * kDegree)), std::llround(distance * std::sin(angle * kDegree))
						};
					};
					// The corners of three ends 200 mm wide touch when each is 58 mm from the middle.
					structure->walls = {
						{movedTo(structure->frame, joint, along(way, 58.0 + static_cast<double>(gap))),
						 movedTo(structure->frame, joint, along(way, 4'000.0)),
						 100}
					};
					meeting.apart.push_back(along(way + 60.0, 300.0));
					way += 120.0;
				}
				const Site site(planet, joint, meeting.halfWindow, placesOf(meeting, Joining::ShavedPieces));
				EXPECT_EQ(leaks(meeting, site, random), "") << turn << " " << gap;
				const Site bare(planet, joint, meeting.halfWindow, placesOf(meeting, Joining::Nothing));
				EXPECT_TRUE(gap == 0 || !leaks(meeting, bare, random).empty()) << turn << " " << gap;
			}
		}
	}

	// Two walls back to back, 10 mm apart, with an opening of 1 m through both, and a third wall's end against the first
	// right beside the opening. Through windows one sees and doesn't walk, and through doors one does both.
	TEST(StructureJoinPieces, LeaveWindowsAndDoorsOpen) {
		const Planet planet(testing::kEarthRadiusMillimeters / 10);
		for (const double turn : {-0.2, 0.001, 0.2}) {
			const auto	 frames = framesTurned(planet, turn);
			const Frame& host = frames.first;
			const Frame& guest = frames.second;
			for (const bool window : {true, false}) {
				const std::vector<std::vector<WallGap>> opening{{{1'500, 2'500}}, {}};
				const std::vector<std::vector<WallGap>> solid{{}, {}};
				const auto								at = [&](std::int64_t x, std::int64_t y) {
					 return movedTo(guest, host, {x, y});
				};
				Meeting meeting{
					planet,
					{host, {{{-2'000, 0}, {2'000, 0}, 100}}, {window ? solid.front() : opening.front()}},
					{guest, {{at(-2'000, 210), at(2'000, 210), 100}, {at(600, -110), at(600, -3'000), 100}}, window ? solid : opening},
					host,
					1'400.0,
					{},
					{}
				};
				if (window) {
					meeting.first.windows = {opening.front()};
					meeting.second.windows = opening;
				}
				const Site site(planet, host, meeting.halfWindow, placesOf(meeting, Joining::Pieces));
				EXPECT_EQ(site.walks({0, -700}, {0, 900}, window ? 1 : 450), !window) << turn;
				for (const std::int64_t x : {-455, 0, 455}) {
					EXPECT_TRUE(site.sees({x, -700}, {x, 900})) << turn << " at " << x;
				}
				EXPECT_FALSE(site.sees({-700, -700}, {-700, 900})) << turn;
				EXPECT_FALSE(site.walks({0, -700}, {900, -700}, 1)) << turn << ", past the end beside the opening";
			}
		}
	}

	TEST(StructureJoinPieces, LeaveRealGapsOpen) {
		std::mt19937_64 random(11);
		for (const double turn : {-5.0, -0.01, 0.01, 5.0}) {
			for (const std::int64_t radius : {testing::kEarthRadiusMillimeters / 10, testing::kEarthRadiusMillimeters}) {
				const Planet planet(radius);
				const double latitude = 90.0 - 51'000'000.0 / static_cast<double>(radius) / kDegree;
				const Frame	 hostFrame(planet, placeAtLatitudeLongitude(planet, latitude, 20.0));
				const Frame	 guestFrame(planet, placeAtLatitudeLongitude(planet, latitude, 20.0 + turn));
				const auto	 guestAt = [&](const Vec2i64& point) {
					  const glm::dvec2 meters = guestFrame.toMeters(hostFrame.toPlace(point));
					  return Vec2i64{roundHalfUp(meters.x * 1000.0), roundHalfUp(meters.y * 1000.0)};
				};
				const auto spotAt = [&](const Meeting& meeting, const Vec2i64& point) {
					const glm::dvec2 meters = meeting.joint.toMeters(hostFrame.toPlace(point));
					return Vec2i64{roundHalfUp(meters.x * 1000.0), roundHalfUp(meters.y * 1000.0)};
				};

				// A doorway in the host's wall, as near the joint as one may be: 0.3 m from the guest's face.
				const Vec2i64 end = guestAt({0, 104});
				Meeting		  door{
					  planet,
						  {hostFrame, {{{-5'000, 0}, {5'000, 0}, 100}}, {{{5'450, 6'350}}}},
						  {guestFrame, {{end, end + Vec2i64{0, 8'000}, 150}}, {}},
					  Frame(planet, hostFrame.toPlace(Vec2i64{0, 0})),
					  1'600.0,
						  {},
					  "door"
				  };
				const Vec2i64 left = spotAt(door, {-900, 800});
				const Vec2i64 right = spotAt(door, {900, 800});
				const Vec2i64 beyond = spotAt(door, {900, -800});
				door.apart = {left, right};
				const Site site(planet, door.joint, door.halfWindow, placesOf(door, Joining::Pieces));
				EXPECT_EQ(leaks(door, site, random), "") << turn;
				EXPECT_TRUE(site.walks(right, beyond, 300)) << turn;
				EXPECT_TRUE(site.sees(right, beyond)) << turn;
				EXPECT_FALSE(site.walks(left, beyond, 1)) << turn;

				// The guest's wall stops short, by a crack and by enough to walk through.
				for (const std::int64_t gap : {50, 750}) {
					Meeting		  cut = door;
					const Vec2i64 stop = guestAt({0, 100 + gap});
					cut.first.gaps.clear();
					cut.second.walls = {{stop, stop + Vec2i64{0, 8'000}, 150}};
					const Solids solids = placesOf(cut, Joining::Pieces);
					EXPECT_EQ(solids.rings.size(), solids.walls) << "no piece across " << gap;
					const Site	  open(planet, cut.joint, cut.halfWindow, solids);
					const Vec2i64 from = spotAt(cut, {-900, 100 + gap / 2});
					const Vec2i64 to = spotAt(cut, {900, 100 + gap / 2});
					EXPECT_EQ(open.walks(from, to, 300), gap == 750) << turn;
					if (gap == 750) {
						EXPECT_TRUE(open.sees(from, to)) << turn;
					}
				}
			}
		}
	}

	// The block is in the crook of a ring, 63 mm from its sides. A cut there ends on the crook's own corner.
	TEST(StructureJoinPieces, LeaveACrookOpen) {
		const Planet			planet(testing::kEarthRadiusMillimeters);
		const Frame				frame(planet, placeAtLatitudeLongitude(planet, 60.0, 20.0));
		const std::vector<Ring> crooked{
			{{600, 400}, {1'000, 400}, {1'000, 600}, {600, 600}, {600, 1'000}, {400, 1'000}, {400, 0}, {800, 0}, {800, 200}, {600, 200}}
		};
		const std::vector<Ring> block{{{663, 752}, {733, 752}, {733, 822}, {663, 822}}};
		EXPECT_TRUE(joinPieces(planet, {frame, crooked}, {frame, block}).empty());
	}

	// How far out a wall is on the ground from what its structure's own numbers say, 400 m of it `metersOut` from the frame's
	// origin, where it runs straight away from there and is worst.
	TEST(StructureJoinPieces, StructureNumbersHoldAsFarAsItMayStretch) {
		const Planet planet(testing::kEarthRadiusMillimeters / 10);
		const Frame	 frame(planet, placeAtLatitudeLongitude(planet, 60.0, 40.0));
		const auto	 millimetersShort = [&](double metersOut) {
			  const Place from = frame.toPlace(glm::dvec2{metersOut - 200.0, 0.0});
			  const Place to = frame.toPlace(glm::dvec2{metersOut + 200.0, 0.0});
			  return (400.0 - groundDistanceMeters(planet, from, to)) * 1000.0;
		};
		constexpr double kRounding = 1.5;
		EXPECT_LT(millimetersShort(kStructureReachMeters), 4.0 + kRounding); // 1 mm in 100 m
		EXPECT_GT(millimetersShort(2.0 * kStructureReachMeters), 16.0 - kRounding);
	}

} // namespace geometry::globe
