#include "StructureJoin.h"

#include "../nav/NavMesh.h"
#include "../nav/PathQuery.h"
#include "../offset/WallOffset.h"
#include "../visibility/Visibility.h"
#include "Arrangement.h"
#include "PlaceSamples.test.h"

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
			std::vector<Segment>			outline;   // of sight
			std::size_t						walls = 0; // how many of the rings are structures' own
		};

		// The ground round a joint: the solids as places, cut there by the game's cutter and asked which open ground connects,
		// and as flat millimetres in one frame, for the game's sight and nav.
		class Site {
		  public:
			Site(const Planet& planet, const Frame& frame, double halfWindowMillimeters, const Solids& solids)
				: frame(frame) {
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
				for (const Segment& edge : solids.outline) {
					occluders.push_back({flatOf(edge.start), flatOf(edge.end)});
				}
				navMesh = nav::buildNavMesh(input);
			}

			Vec2i64 flatOf(const Place& place) const {
				const glm::dvec2 meters = frame.toMeters(place);
				return {roundHalfUp(meters.x * 1000.0), roundHalfUp(meters.y * 1000.0)};
			}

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

			Frame						frame;
			Ring						window;
			std::optional<HalfEdgeMesh> mesh;
			std::vector<bool>			open;
			std::vector<std::size_t>	ground;
			nav::NavMesh				navMesh;
		};

		// Two structures and where they meet. `apart` are spots the joint has to keep apart, in millimetres in the frame there.
		struct Meeting {
			Planet				 planet;
			Structure			 first;
			Structure			 second;
			Frame				 joint;
			double				 halfWindow = 420.0;
			std::vector<Vec2i64> apart;
			std::string			 name;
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

		Solids placesOf(const Meeting& meeting, Joining joining) {
			Solids					out;
			const std::vector<Ring> firstSolids = meeting.first.solids();
			const std::vector<Ring> secondSolids = meeting.second.solids();
			for (const auto& [structure, solids] : {std::pair{&meeting.first, &firstSolids}, std::pair{&meeting.second, &secondSolids}}) {
				for (const Ring& ring : *solids) {
					std::vector<Place>& places = out.rings.emplace_back();
					for (const Vec2i64& corner : ring) {
						places.push_back(structure->frame.toPlace(corner));
					}
				}
				for (const OutlineEdge& edge : structure->outline()) {
					out.outline.push_back({structure->frame.toPlace(edge.from), structure->frame.toPlace(edge.to)});
				}
			}
			out.walls = out.rings.size();
			if (joining != Joining::Nothing) {
				for (JoinPiece& piece :
					 joinPieces(meeting.planet, {meeting.first.frame, firstSolids}, {meeting.second.frame, secondSolids})) {
					if (joining == Joining::ShavedPieces) {
						piece.corners = shaved(meeting.joint, piece.corners);
					}
					for (std::size_t corner = 0; corner < piece.corners.size(); ++corner) {
						out.outline.push_back({piece.corners[corner], piece.corners[(corner + 1) % piece.corners.size()]});
					}
					out.rings.push_back(std::move(piece.corners));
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
				const Ring seen = site.seenFrom(eye.point);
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
		constexpr std::array<double, 7>		  kTurns{0.001, 0.01, 0.1, 0.5, 1.0, 3.0, 5.0};
		constexpr std::array<std::int64_t, 5> kLengths{1'000, 3'000, 10'000, 30'000, 100'000};

		// A wall's end `gap` millimetres short of the other structure's wall, or run into it when below zero.
		// Where along the other wall an end comes to it: at one of the hard spots or anywhere, or always just past its corner.
		enum class Along { Any, PastTheCorner };

		Meeting meetingOf(
			Shape			 shape,
			double			 turnDegrees,
			std::int64_t	 gap,
			const Planet&	 planet,
			std::mt19937_64& random,
			Along			 where = Along::Any
		) {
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
					const std::int64_t anywhere = oneOf(spots);
					const std::int64_t along = where == Along::Any ? anywhere : spots.front();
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
					const std::int64_t anywhere = oneOf(spots);
					const std::int64_t sideways = where == Along::Any ? anywhere : most + 7;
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
		double farthestFromWalls(const Site& site, std::size_t walls) {
			double farthest = 0.0;
			for (std::size_t piece = walls; piece < site.flat.size(); ++piece) {
				const Ring& ring = site.flat[piece];
				for (std::size_t corner = 0; corner < ring.size(); ++corner) {
					for (int step = 0; step < 20; ++step) {
						const Vec2i64 way = ring[(corner + 1) % ring.size()] - ring[corner];
						const Vec2i64 point = ring[corner] + Vec2i64{way.x * step / 20, way.y * step / 20};
						double		  nearest = std::numeric_limits<double>::infinity();
						for (std::size_t wall = 0; wall < walls; ++wall) {
							const Ring& band = site.flat[wall];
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

	} // namespace

	// Across today's foundation seam two walls are up to 9 mm apart. The rest are walls that touch, that miss or overlap by
	// a rounding, and that run in by more.
	TEST_P(StructureJoin, LetsNothingThrough) {
		std::mt19937_64 random(1657);
		int				openWithoutPieces = 0;
		for (const double size : kTurns) {
			for (const double turn : {size, -size}) {
				for (const std::int64_t gap : {9, 4, 1, 0, -1, -5, -11, -13, -75}) {
					for (const std::int64_t radius : {testing::kEarthRadiusMillimeters / 10, testing::kEarthRadiusMillimeters}) {
						const Meeting meeting = meetingOf(GetParam(), turn, gap, Planet(radius), random);
						const Solids  solids = placesOf(meeting, Joining::Pieces);
						const Site	  site(meeting.planet, meeting.joint, meeting.halfWindow, solids);
						EXPECT_EQ(leaks(meeting, site, random), "") << meeting.name;
						EXPECT_LT(farthestFromWalls(site, solids.walls), 21.0) << meeting.name;

						const Site worst(meeting.planet, meeting.joint, meeting.halfWindow, placesOf(meeting, Joining::ShavedPieces));
						EXPECT_EQ(leaks(meeting, worst, random), "") << "with the worst rounding, " << meeting.name;

						const Site bare(meeting.planet, meeting.joint, meeting.halfWindow, placesOf(meeting, Joining::Nothing));
						openWithoutPieces += leaks(meeting, bare, random).empty() ? 0 : 1;
					}
				}
			}
		}
		EXPECT_GT(openWithoutPieces, 60) << "the joints that need a piece leak without one";
	}

	INSTANTIATE_TEST_SUITE_P(Shapes, StructureJoin, ::testing::ValuesIn(kShapes), nameOf);

	// Turned about its middle, the end of the widest wall has a corner 13 mm farther off, and 7 mm past the other wall's
	// corner nothing faces it.
	TEST(StructureJoinPieces, CloseCornersThatMissEachOtherAtFiveDegrees) {
		std::mt19937_64 random(5);
		for (const Shape shape : {Shape::EndToSide, Shape::EndToEnd, Shape::RoomCornerToRoomCorner}) {
			for (const double turn : {-5.0, -4.0, -3.0, 3.0, 4.0, 5.0}) {
				for (int count = 0; count < 20; ++count) {
					const Planet  planet(count % 2 == 0 ? testing::kEarthRadiusMillimeters / 10 : testing::kEarthRadiusMillimeters);
					const Meeting meeting = meetingOf(shape, turn, 9, planet, random, Along::PastTheCorner);
					const Site	  site(planet, meeting.joint, meeting.halfWindow, placesOf(meeting, Joining::Pieces));
					EXPECT_EQ(leaks(meeting, site, random), "") << meeting.name;
				}
			}
		}
	}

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
