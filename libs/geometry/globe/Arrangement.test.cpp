#include "Arrangement.h"

#include "../arrangement/Arrangement.h"
#include "Frame.h"
#include "PlaceSamples.test.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <numbers>
#include <numeric>
#include <random>
#include <stdexcept>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

namespace geometry::globe {
	namespace {

		using namespace testing;
		using FlatLines = std::vector<InputSegment>;

		std::vector<Spot> spots() {
			std::vector<Spot> all(kSpots.begin(), kSpots.end());
			all.push_back({0.0, 10.0});
			all.push_back({80.0, 25.0});
			return all;
		}

		Frame frameAt(const Planet& planet, const Spot& spot) {
			return Frame(planet, placeAtLatitudeLongitude(planet, spot.latitude, spot.longitude));
		}

		// ---- Flat shapes, in millimetres round the frame's origin, so that they lie over whatever is there.

		void addRing(FlatLines& lines, const std::vector<Vec2i64>& ring) {
			for (std::size_t i = 0; i < ring.size(); ++i) {
				lines.push_back({ring[i], ring[(i + 1) % ring.size()], static_cast<std::int64_t>(lines.size())});
			}
		}

		FlatLines rings(const std::vector<std::vector<Vec2i64>>& outlines) {
			FlatLines lines;
			for (const std::vector<Vec2i64>& ring : outlines) {
				addRing(lines, ring);
			}
			return lines;
		}

		struct Shape {
			std::string name;
			FlatLines	lines;
		};

		std::vector<Shape> shapes() {
			const std::vector<Vec2i64> square{{-2000, -2000}, {2000, -2000}, {2000, 2000}, {-2000, 2000}};
			FlatLines				   grid;
			for (const std::int64_t at : {-3000, -500, 3000}) {
				grid.push_back({{-3000, at}, {3000, at}, at});
				grid.push_back({{at, -3000}, {at, 3000}, at + 1});
			}
			FlatLines insideSquare = rings({square});
			insideSquare.push_back({{-2000, 300}, {1000, 300}, 50});  // from a wall's middle, ending in the room
			insideSquare.push_back({{-500, -900}, {700, -1100}, 51}); // free standing
			return {
				{"square", rings({square})},
				{"crossing lines", {{{-2000, -1700}, {1500, 2100}, 0}, {{-1900, 1800}, {2200, -1000}, 1}}},
				{"rooms sharing a wall", rings({square, {{2000, -2000}, {5000, -2000}, {5000, 2000}, {2000, 2000}}})},
				{"rooms sharing part of a wall", rings({square, {{2000, -900}, {5000, -900}, {5000, 3000}, {2000, 3000}}})},
				{"grid", grid},
				{"room in a room in a room",
				 rings({square, {{-1500, -900}, {-300, -1500}, {1200, 1300}}, {{-3000, -3500}, {3100, -3000}, {0, 6000}}})},
				{"bent room", rings({{{-3000, -3000}, {3000, -3000}, {3000, -1000}, {-1000, -1000}, {-1000, 3000}, {-3000, 3000}}})},
				{"rooms meeting at a corner", rings({square, {{2000, 2000}, {4000, 2500}, {2500, 4000}}})},
				{"overlapping rooms", rings({square, {{-500, -3000}, {3500, 100}, {-900, 2900}}})},
				{"walls that end inside", insideSquare},
			};
		}

		// Splits every line where another ends on it, as a structure must before its corners become places.
		FlatLines joined(const FlatLines& lines) {
			FlatLines out;
			for (const InputSegment& line : lines) {
				std::vector<Vec2i64> stops{line.a, line.b};
				for (const InputSegment& other : lines) {
					for (const Vec2i64& end : {other.a, other.b}) {
						if (end != line.a && end != line.b && withinDistanceOfSegment(end, line.a, line.b, 0)) {
							stops.push_back(end);
						}
					}
				}
				std::sort(stops.begin(), stops.end(), [&](const Vec2i64& left, const Vec2i64& right) {
					return dot(left - line.a, line.b - line.a) < dot(right - line.a, line.b - line.a);
				});
				for (std::size_t i = 0; i + 1 < stops.size(); ++i) {
					if (stops[i] != stops[i + 1]) {
						out.push_back({stops[i], stops[i + 1], line.index});
					}
				}
			}
			return out;
		}

		// Whether everything is far enough apart that rounding can't change what touches what.
		bool roomy(const geometry::Arrangement& arrangement) {
			constexpr std::int64_t kRoom = 20;
			for (const geometry::ArrangementEdge& edge : arrangement.edges) {
				for (std::size_t vertex = 0; vertex < arrangement.vertices.size(); ++vertex) {
					if (vertex != edge.from && vertex != edge.to &&
						withinDistanceOfSegment(
							arrangement.vertices[vertex], arrangement.vertices[edge.from], arrangement.vertices[edge.to], kRoom
						)) {
						return false;
					}
				}
			}
			return true;
		}

		template <typename FaceType>
		std::vector<const FaceType*> inOrder(const std::vector<FaceType>& faces, const std::function<double(const FaceType&)>& area) {
			std::vector<const FaceType*> out;
			for (const FaceType& face : faces) {
				out.push_back(&face);
			}
			std::sort(out.begin(), out.end(), [&](const FaceType* left, const FaceType* right) {
				return std::tuple(left->outer, left->provenance, area(*left)) < std::tuple(right->outer, right->provenance, area(*right));
			});
			return out;
		}

		bool nearEdge(const geometry::HalfEdgeMesh& mesh, const geometry::Face& face, const Vec2i64& point) {
			return std::any_of(face.halfEdges.begin(), face.halfEdges.end(), [&](std::size_t halfEdge) {
				const HalfEdge& side = mesh.halfEdges[halfEdge];
				return withinDistanceOfSegment(point, mesh.vertices[side.origin], mesh.vertices[side.target], 2);
			});
		}

		void expectFacesOfFlat(const Planet& planet, const Frame& frame, const FlatLines& shape) {
			const FlatLines				 lines = joined(shape);
			const geometry::HalfEdgeMesh flat = geometry::extractFaces(geometry::buildArrangement(lines));
			std::vector<GroundLine>		 onGround;
			for (const InputSegment& line : lines) {
				onGround.push_back({frame.toPlace(line.a), frame.toPlace(line.b), line.index});
			}
			const HalfEdgeMesh mesh = extractFaces(planet, buildArrangement(planet, onGround));

			const auto flatArea = [](const geometry::Face& face) {
				return face.signedAreaDoubled.toDouble() / 2.0e6;
			};
			const auto flatFaces = inOrder<geometry::Face>(flat.faces, flatArea);
			const auto faces = inOrder<Face>(mesh.faces, [](const Face& face) { return face.signedAreaSquareMeters; });
			ASSERT_EQ(faces.size(), flatFaces.size());
			for (std::size_t i = 0; i < faces.size(); ++i) {
				const Face&			  face = *faces[i];
				const geometry::Face& expected = *flatFaces[i];
				ASSERT_EQ(face.outer, expected.outer);
				ASSERT_EQ(face.provenance, expected.provenance);
				// Walls metres long, their ends within a millimetre.
				ASSERT_NEAR(face.signedAreaSquareMeters, flatArea(expected), 0.05);
				ASSERT_EQ(face.representativePoint.has_value(), expected.representativePoint.has_value());
				if (face.representativePoint) {
					const auto faceIndex = static_cast<std::size_t>(&face - mesh.faces.data());
					ASSERT_EQ(pointInCycle(*face.representativePoint, mesh, faceIndex), PointInPolygon::Inside);
					const glm::dvec2 meters = frame.toMeters(*face.representativePoint);
					const Vec2i64	 spot{roundHalfUp(meters.x * 1000.0), roundHalfUp(meters.y * 1000.0)};
					const auto		 flatIndex = static_cast<std::size_t>(&expected - flat.faces.data());
					// It may be a hair from the edge, which rounding moves by up to 2 mm.
					ASSERT_TRUE(geometry::pointInCycle(spot, flat, flatIndex) == PointInPolygon::Inside || nearEdge(flat, expected, spot));
				}
			}
		}

		// ---- What must hold of any answer.

		std::vector<std::size_t> pieceOfVertex(const Arrangement& arrangement) {
			std::vector<std::size_t> parent(arrangement.vertices.size());
			std::iota(parent.begin(), parent.end(), std::size_t{0});
			const auto root = [&](std::size_t vertex) {
				while (parent[vertex] != vertex) {
					vertex = parent[vertex];
				}
				return vertex;
			};
			for (const ArrangementEdge& edge : arrangement.edges) {
				parent[root(edge.from)] = root(edge.to);
			}
			for (std::size_t vertex = 0; vertex < parent.size(); ++vertex) {
				parent[vertex] = root(vertex);
			}
			return parent;
		}

		void expectSound(const Planet& planet, const std::vector<GroundLine>& lines, std::mt19937_64& random) {
			const Arrangement  arrangement = buildArrangement(planet, lines);
			const HalfEdgeMesh mesh = extractFaces(planet, arrangement);

			struct PieceCount {
				int	   vertices = 0;
				int	   edges = 0;
				int	   cycles = 0;
				int	   outer = 0;
				double area = 0.0;
				double covered = 0.0;
			};
			const std::vector<std::size_t> pieceOf = pieceOfVertex(arrangement);
			std::vector<PieceCount>		   pieces(arrangement.vertices.size());
			for (const std::size_t piece : pieceOf) {
				++pieces[piece].vertices;
			}
			for (const ArrangementEdge& edge : arrangement.edges) {
				++pieces[pieceOf[edge.from]].edges;
			}
			for (const Face& face : mesh.faces) {
				PieceCount& piece = pieces[pieceOf[mesh.halfEdges[face.halfEdges.front()].origin]];
				++piece.cycles;
				piece.outer += face.outer ? 1 : 0;
				piece.area += face.signedAreaSquareMeters;
				piece.covered += face.outer ? 0.0 : face.signedAreaSquareMeters;
				// Worked out without the view, so this says the view found the right side. No area is lost to rounding here:
				// the least a face can have is half a square millimetre, less what the cube's corner takes.
				ASSERT_EQ(face.outer, face.signedAreaSquareMeters < -1.0e-8);
				if (face.representativePoint) {
					const auto index = static_cast<std::size_t>(&face - mesh.faces.data());
					ASSERT_EQ(pointInCycle(*face.representativePoint, mesh, index), PointInPolygon::Inside);
				}
			}
			for (const PieceCount& piece : pieces) {
				if (piece.vertices == 0) {
					continue;
				}
				// Euler's count, which holds only when the edges are in the right order round every vertex.
				ASSERT_EQ(piece.vertices - piece.edges + piece.cycles, 2);
				ASSERT_EQ(piece.outer, piece.cycles > 1 ? 1 : 0);
				// Its faces fill the ground its outer cycle goes round.
				ASSERT_NEAR(piece.area, 0.0, 1.0e-10 + piece.covered * 1.0e-9);
			}

			std::vector<GroundLine> rearranged = lines;
			for (std::size_t i = rearranged.size(); i > 1; --i) {
				std::swap(
					rearranged[i - 1], rearranged[static_cast<std::size_t>(wholeBetween(random, 0, static_cast<std::int64_t>(i) - 1))]
				);
			}
			ASSERT_EQ(buildArrangement(planet, rearranged), arrangement);
		}

	} // namespace

	TEST(GlobeArrangement, FlatShapesHaveTheirFacesAnywhere) {
		std::mt19937_64 random(1653);
		for (const Planet& planet : planets()) {
			for (const Spot& spot : spots()) {
				const Frame		   frame = frameAt(planet, spot);
				std::vector<Shape> all = shapes();
				for (int tangle = 0; tangle < 12;) {
					FlatLines lines;
					for (int i = 0; i < 9; ++i) {
						const auto number = [&] {
							return wholeBetween(random, -5000, 5000);
						};
						lines.push_back({{number(), number()}, {number(), number()}, i});
					}
					if (roomy(geometry::buildArrangement(lines))) {
						all.push_back({"tangle " + std::to_string(tangle++), lines});
					}
				}
				for (const Shape& shape : all) {
					SCOPED_TRACE(
						::testing::Message() << shape.name << " at " << spot.latitude << ", " << spot.longitude << " on radius "
											 << planet.radiusMillimeters()
					);
					ASSERT_NO_FATAL_FAILURE(expectFacesOfFlat(planet, frame, shape.lines));
				}
			}
		}
	}

	// Lines crowded into a few millimetres, and bundles of nearly parallel ones: what never ended, or came back still
	// crossing, when lines were cut over and over.
	TEST(GlobeArrangement, CrowdedLinesMakeASoundGraph) {
		std::mt19937_64 random(7);
		for (const Planet& planet : planets()) {
			for (const Spot& spot : spots()) {
				const Frame frame = frameAt(planet, spot);
				for (const double span : {0.006, 0.03, 2.0}) {
					for (int round = 0; round < 8; ++round) {
						SCOPED_TRACE(
							::testing::Message() << "span " << span << " round " << round << " at " << spot.latitude << ", "
												 << spot.longitude << " on radius " << planet.radiusMillimeters()
						);
						std::vector<GroundLine> lines;
						for (std::int64_t i = 0; i < 24; ++i) {
							if (round % 2 == 0) {
								lines.push_back({placeNear(frame, random, span), placeNear(frame, random, span), i});
								continue;
							}
							const double	 heading = static_cast<double>(i % 3) * 2.1;
							const glm::dvec2 ahead = glm::dvec2{std::cos(heading), std::sin(heading)} * (span / 2.0);
							const auto		 jitter = [&] {
								  const double east = between(random, -0.003, 0.003);
								  return glm::dvec2{east, between(random, -0.003, 0.003)};
							};
							const Place from = frame.toPlace(jitter() - ahead);
							lines.push_back({from, frame.toPlace(jitter() + ahead), i});
						}
						ASSERT_NO_FATAL_FAILURE(expectSound(planet, lines, random));
					}
				}
			}
		}

		// The four lines that were cut for ever, and two that came back uncut.
		const auto placed =
			[](const Planet& planet, const glm::i64vec3& origin, const std::vector<std::pair<glm::i64vec3, glm::i64vec3>>& ends) {
				std::vector<GroundLine> lines;
				for (const auto& [from, to] : ends) {
					lines.push_back(
						{placeToward(planet, origin + from), placeToward(planet, origin + to), static_cast<std::int64_t>(lines.size())}
					);
				}
				return lines;
			};
		const Planet small(kEarthRadiusMillimeters / 10);
		const Planet earth(kEarthRadiusMillimeters);
		ASSERT_NO_FATAL_FAILURE(expectSound(
			small,
			placed(
				small,
				{450'476'562, 450'518'897, -6},
				{{{0, 0, 0}, {-9, 9, 34}}, {{-1, 2, -4}, {-3, 3, 39}}, {{1, -1, 4}, {-16, 16, 17}}, {{-5, 6, -5}, {2, -2, 13}}}
			),
			random
		));
		ASSERT_NO_FATAL_FAILURE(expectSound(
			earth, placed(earth, {2'440'234'572, 2'047'599'932, 5'517'447'847}, {{{0, 0, 0}, {1, -1, 0}}, {{1, -1, 1}, {1, 0, 1}}}), random
		));
	}

	TEST(GlobeArrangement, SourcesSayWhichWayTheirLinesRun) {
		const Planet	  planet(kEarthRadiusMillimeters);
		const Frame		  frame = frameAt(planet, {90.0, 0.0});
		const Place		  west = frame.toPlace(Vec2i64{-3000, 0});
		const Place		  middle = frame.toPlace(Vec2i64{0, 0});
		const Place		  east = frame.toPlace(Vec2i64{3000, 0});
		const Arrangement arrangement =
			buildArrangement(planet, std::vector<GroundLine>{{west, middle, 5}, {middle, east, 5}, {middle, west, 9}, {west, middle, 5}});
		ASSERT_EQ(arrangement.edges.size(), 2U);
		for (const ArrangementEdge& edge : arrangement.edges) {
			const bool eastward = frame.toMeters(arrangement.vertices[edge.from]).x < frame.toMeters(arrangement.vertices[edge.to]).x;
			const bool pastMiddle = arrangement.vertices[edge.from] == east || arrangement.vertices[edge.to] == east;
			const std::span<const LinkSource> sources = arrangement.sourcesOf(edge);
			const std::vector<LinkSource>	  expected =
				pastMiddle ? std::vector<LinkSource>{{5, eastward}} : std::vector<LinkSource>{{5, eastward}, {5, eastward}, {9, !eastward}};
			EXPECT_EQ(std::vector<LinkSource>(sources.begin(), sources.end()), expected);
		}
	}

	TEST(GlobeArrangement, AnEighthOfThePlanetIsOneFace) {
		for (const Planet& planet : planets()) {
			const std::vector<Spot> corners{{0.0, 0.0}, {0.0, 45.0}, {0.0, 90.0}, {45.0, 90.0}, {90.0, 0.0}, {45.0, 0.0}};
			std::vector<GroundLine> lines;
			std::vector<GroundLine> equator;
			for (std::size_t i = 0; i < corners.size(); ++i) {
				const Spot& next = corners[(i + 1) % corners.size()];
				lines.push_back(
					{placeAtLatitudeLongitude(planet, corners[i].latitude, corners[i].longitude),
					 placeAtLatitudeLongitude(planet, next.latitude, next.longitude),
					 static_cast<std::int64_t>(i)}
				);
			}
			for (int i = 0; i < 8; ++i) {
				equator.push_back(
					{placeAtLatitudeLongitude(planet, 0.0, i * 45.0), placeAtLatitudeLongitude(planet, 0.0, (i + 1) * 45.0), i}
				);
			}
			const HalfEdgeMesh mesh = extractFaces(planet, buildArrangement(planet, lines));
			ASSERT_EQ(mesh.faces.size(), 2U);
			const double radiusMeters = static_cast<double>(planet.radiusMillimeters()) / 1000.0;
			const double eighth = std::numbers::pi * radiusMeters * radiusMeters / 2.0;
			for (std::size_t face = 0; face < 2; ++face) {
				EXPECT_NEAR(mesh.faces[face].signedAreaSquareMeters, mesh.faces[face].outer ? -eighth : eighth, eighth * 1.0e-8);
				EXPECT_EQ(pointInCycle(placeAtLatitudeLongitude(planet, 30.0, 40.0), mesh, face), PointInPolygon::Inside);
				EXPECT_EQ(pointInCycle(placeAtLatitudeLongitude(planet, -30.0, -140.0), mesh, face), PointInPolygon::Outside);
				EXPECT_EQ(pointInCycle(placeAtLatitudeLongitude(planet, 30.0, -10.0), mesh, face), PointInPolygon::Outside);
			}
			EXPECT_NE(mesh.faces[0].outer, mesh.faces[1].outer);
			const HalfEdgeMesh bare = extractFaces(planet, buildArrangement(planet, lines), FaceDetail::CyclesOnly);
			for (const Face& face : bare.faces) {
				EXPECT_EQ(face.signedAreaSquareMeters, 0.0);
			}
			EXPECT_THROW(extractFaces(planet, buildArrangement(planet, equator)), std::invalid_argument);
		}
	}

	TEST(GlobeArrangement, ViewKeepsLeftAndGivesPlacesBack) {
		std::mt19937_64 random(11);
		int				compared = 0;
		for (const Planet& planet : planets()) {
			for (int round = 0; round < 3000; ++round) {
				const Frame				   frame(planet, placeAnywhere(planet, random));
				const double			   span = round % 2 == 0 ? 0.01 : 100'000.0;
				const Place				   first = placeNear(frame, random, span);
				const Place				   second = placeNear(frame, random, span);
				const Place				   third = placeNear(frame, random, span);
				const std::vector<Segment> sides{{first, second}, {second, third}, {third, first}};
				const auto				   view = CornerView::showing(planet, sides);
				if (!view) {
					continue; // a side goes over a cube edge
				}
				++compared;
				for (const Place& place : {first, second, third}) {
					ASSERT_TRUE(view->shows(place));
					ASSERT_EQ(view->place(view->flat(place)), place);
				}
				const Side		  side = sideOf(first, second, third);
				const Orientation turn = orientation(view->flat(first), view->flat(second), view->flat(third));
				ASSERT_EQ(
					turn,
					side == Side::Left ? Orientation::CounterClockwise
									   : (side == Side::Right ? Orientation::Clockwise : Orientation::Collinear)
				);
			}
		}
		EXPECT_GT(compared, 10'000);
	}

} // namespace geometry::globe
