#include "world/rendering/TilledGroundMesh.h"

#include <cedar/vector/Types.h>
#include <core/Vec2i64.h>
#include <polygon/Polygon.h>
#include <polygon/Region.h>

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace worldview {
	namespace {

		using geometry::RegionPolygon;
		using geometry::Ring;

		struct Triangle {
			cedar::Vec2 middle; // from the rows' origin
			double		area = 0.0;
			double		tone = 0.0; // its mean
		};

		std::vector<Triangle> trianglesOf(const TilledGroundMesh& mesh, const std::vector<cedar::TessellatedMesh>& chunks) {
			const cedar::Vec2	  origin{static_cast<float>(mesh.origin.x) / 1000.0F, static_cast<float>(mesh.origin.y) / 1000.0F};
			std::vector<Triangle> triangles;
			for (const cedar::TessellatedMesh& chunk : chunks) {
				EXPECT_TRUE(chunk.hasColors());
				for (std::size_t index = 0; index + 2 < chunk.indices.size(); index += 3) {
					const std::uint16_t first = chunk.indices[index];
					const std::uint16_t second = chunk.indices[index + 1];
					const std::uint16_t third = chunk.indices[index + 2];
					const cedar::Vec2	along = chunk.vertices[second] - chunk.vertices[first];
					const cedar::Vec2	aside = chunk.vertices[third] - chunk.vertices[first];
					triangles.push_back({
						.middle = origin + (chunk.vertices[first] + chunk.vertices[second] + chunk.vertices[third]) / 3.0F,
						.area = std::abs(static_cast<double>(along.x * aside.y - along.y * aside.x)) / 2.0,
						.tone = static_cast<double>(chunk.colors[first].r + chunk.colors[second].r + chunk.colors[third].r) / 3.0,
					});
				}
			}
			return triangles;
		}

		double areaOf(const std::vector<Triangle>& triangles) {
			double area = 0.0;
			for (const Triangle& triangle : triangles) {
				area += triangle.area;
			}
			return area;
		}

		double areaOf(const std::vector<RegionPolygon>& ground) {
			double area = 0.0;
			for (const RegionPolygon& polygon : ground) {
				area += geometry::regionAreaSquareMeters(polygon);
			}
			return area;
		}

		Ring rectangle(std::int64_t west, std::int64_t north, std::int64_t east, std::int64_t south) {
			return {{west, north}, {east, north}, {east, south}, {west, south}};
		}

		/// Of the strips that go along every edge, over both sides of it.
		double hemAreaOf(const std::vector<RegionPolygon>& ground) {
			constexpr double kHemMeters = static_cast<double>(kSoilHemMm) / 1000.0;
			double			 area = 0.0;
			for (const RegionPolygon& polygon : ground) {
				for (const Ring& ring : geometry::RegionRings(polygon)) {
					for (std::size_t corner = 0; corner < ring.size(); ++corner) {
						const geometry::Vec2i64 run = ring[(corner + 1) % ring.size()] - ring[corner];
						const double			length = std::hypot(static_cast<double>(run.x), static_cast<double>(run.y)) / 1000.0;
						area += (length + 2.0 * kHemMeters) * 2.0 * kHemMeters;
					}
				}
			}
			return area;
		}

		TEST(TilledGroundMeshTest, SoilAndFurrowsCoverTheGroundAndNoMore) {
			// Before the rows' origin, slanted sides, a notch in from the east, and a hole with a corner between two furrows. Past
			// it, a low piece, and one with two slanted sides that meet on a tone line and a thin spike to the west.
			const std::vector<RegionPolygon> ground{
				{{{-9013, -7001}, {-1020, -6310}, {-3100, -4207}, {-777, -2999}, {-8100, -1033}},
				 {{{-7000, -5000}, {-6400, -3071}, {-5003, -4444}}}},
				{rectangle(500, 130, 2500, 190), {}},
				{{{4000, 1010}, {7000, 1010}, {7600, 1625}, {6900, 2240}, {4300, 2240}, {4200, 1640}, {3000, 1633}, {4180, 1620}}, {}},
			};
			const TilledGroundMesh mesh = buildTilledGroundMesh(ground).value();
			for (const std::vector<cedar::TessellatedMesh>* chunks : {&mesh.soil, &mesh.furrows}) {
				const std::vector<Triangle> triangles = trianglesOf(mesh, *chunks);
				const bool					isSoil = chunks == &mesh.soil;
				const std::int64_t			past = isSoil ? kSoilHemMm + 1 : 1;
				EXPECT_NEAR(areaOf(triangles), areaOf(ground) + (isSoil ? hemAreaOf(ground) : 0.0), 1e-3);
				for (const Triangle& triangle : triangles) {
					if (triangle.area < 1e-5) {
						continue; // its middle may round off the ground
					}
					const geometry::Vec2i64 middle{std::llround(triangle.middle.x * 1000.0F), std::llround(triangle.middle.y * 1000.0F)};
					EXPECT_TRUE(
						std::ranges::any_of(
							ground,
							[&middle, past](const RegionPolygon& polygon) {
								return geometry::vertexTouchesRegion(middle, polygon, past) ||
									   geometry::pointInRegion(middle, polygon) == geometry::PointInPolygon::Inside;
							}
						)
					) << middle.x
					  << ", " << middle.y;
				}
			}
		}

		// Faded out, the furrows leave the soil's own colour; were their mean another, the ground would change as they went.
		TEST(TilledGroundMeshTest, FurrowsAreAsDarkAsTheyAreLight) {
			const TilledGroundMesh mesh = buildTilledGroundMesh(std::vector<RegionPolygon>{{rectangle(0, 3000, 10'000, 5000), {}}}).value();
			double				   toned = 0.0;
			for (const Triangle& triangle : trianglesOf(mesh, mesh.furrows)) {
				toned += triangle.tone * triangle.area;
			}
			EXPECT_NEAR(toned / 20.0, 1.0, 1e-4);
		}

		// Ground tilled later, beginning anywhere, goes on with the furrows beside it.
		TEST(TilledGroundMeshTest, FurrowsLieOnTheSameLinesWhereverTheGroundBegins) {
			const TilledGroundMesh mesh = buildTilledGroundMesh(std::vector<RegionPolygon>{{rectangle(0, -1330, 4000, 1070), {}}}).value();
			ASSERT_EQ(mesh.furrows.size(), 1U);
			const cedar::TessellatedMesh& furrows = mesh.furrows.front();
			for (std::size_t vertex = 0; vertex < furrows.vertices.size(); ++vertex) {
				const double across = static_cast<double>(furrows.vertices[vertex].y) + static_cast<double>(mesh.origin.y) / 1000.0;
				const double fromFurrow = std::abs(std::remainder(across, 0.25));
				EXPECT_NEAR(furrows.colors[vertex].r, 2.0 * fromFurrow / 0.125, 1e-3) << "at " << across;
			}
		}

		TEST(TilledGroundMeshTest, GroundInManyPiecesIsCutIntoChunks) {
			std::vector<RegionPolygon> ground;
			for (std::int64_t piece = 0; piece < 1100; ++piece) {
				ground.push_back({rectangle(piece * 6000, 0, piece * 6000 + 5000, 1000), {}});
			}
			const TilledGroundMesh mesh = buildTilledGroundMesh(ground).value();
			EXPECT_EQ(mesh.furrows.size(), 2U);
			for (const cedar::TessellatedMesh& chunk : mesh.furrows) {
				EXPECT_LE(chunk.vertices.size(), kTilledChunkVertices);
			}
			EXPECT_NEAR(areaOf(trianglesOf(mesh, mesh.furrows)), areaOf(ground), 1.0);
		}

		TEST(TilledGroundMeshTest, APartHasTheGroundBetweenTwoPlacesAndNoMore) {
			const auto liesBetween = [](const TilledGroundMesh& part, double low, double high) {
				for (const std::vector<cedar::TessellatedMesh>* chunks : {&part.soil, &part.furrows}) {
					for (const cedar::TessellatedMesh& chunk : *chunks) {
						for (const cedar::Vec2& vertex : chunk.vertices) {
							const double along = static_cast<double>(vertex.x) + static_cast<double>(part.origin.x) / 1000.0;
							EXPECT_GT(along, low - 1e-4);
							EXPECT_LT(along, high + 1e-4);
						}
					}
				}
			};
			// A strip round a trunk.
			const Ring			   trunk{{1500, 250}, {1500, 750}, {2500, 750}, {2500, 250}};
			const TilledGroundMesh strip =
				buildTilledGroundMesh(std::vector<RegionPolygon>{{rectangle(0, 0, 4000, 1000), {trunk}}}).value();
			const TilledGroundMesh begun = partBetween(strip, 0, 2000);
			// With the hem: 4 mm wide on 5.5 m of edges, and 2 mm on the metre it is cut along.
			EXPECT_NEAR(areaOf(trianglesOf(begun, begun.soil)), 1.774, 1e-3);
			EXPECT_NEAR(areaOf(trianglesOf(begun, begun.furrows)), 1.75, 1e-4);
			liesBetween(begun, 0.0, 2.0);
			for (const cedar::TessellatedMesh& chunk : begun.furrows) {
				for (std::size_t vertex = 0; vertex < chunk.vertices.size(); ++vertex) {
					const double across = static_cast<double>(chunk.vertices[vertex].y) + static_cast<double>(begun.origin.y) / 1000.0;
					EXPECT_NEAR(chunk.colors[vertex].r, 2.0 * std::abs(std::remainder(across, 0.25)) / 0.125, 1e-3) << "at " << across;
				}
			}
			EXPECT_TRUE(partBetween(strip, 0, 0).soil.empty());

			// Slanted sides: two parts make the whole.
			const std::vector<RegionPolygon> slanted{{{{0, 0}, {9000, 300}, {7000, 1000}, {1200, 900}}, {}}};
			const TilledGroundMesh			 whole = buildTilledGroundMesh(slanted).value();
			const TilledGroundMesh			 west = partBetween(whole, -10, 777);
			const TilledGroundMesh			 east = partBetween(whole, 777, 9010);
			liesBetween(west, -0.003, 0.777);
			liesBetween(east, 0.777, 9.003);
			EXPECT_NEAR(
				areaOf(trianglesOf(west, west.soil)) + areaOf(trianglesOf(east, east.soil)), areaOf(slanted) + hemAreaOf(slanted), 1e-4
			);
			EXPECT_NEAR(areaOf(trianglesOf(west, west.furrows)) + areaOf(trianglesOf(east, east.furrows)), areaOf(slanted), 1e-4);
		}

		// Without it straws stick out over the grass, or those left jump to other places as the ground beside them is tilled.
		TEST(TilledGroundMeshTest, StrawsLieAlongTheRowsAndAreCutWithTheGround) {
			constexpr Stubble				 kStubble{.rowMm = 1000, .strawsPerSquareMeter = 18.0F};
			const Ring						 hole{{-2000, 2100}, {-1500, 3700}, {-900, 2600}};
			const std::vector<RegionPolygon> whole{{{{-6000, -3210}, {5000, -2400}, {4300, 5130}, {-5200, 4700}}, {hole}}};
			// Cut slantwise, clear of the hole.
			const std::vector<RegionPolygon> west{{{{-6000, -3210}, {500, -2731}, {900, 4976}, {-5200, 4700}}, {hole}}};
			const std::vector<RegionPolygon> east{{{{500, -2731}, {5000, -2400}, {4300, 5130}, {900, 4976}}, {}}};
			const auto						 strawsOn = [&kStubble](const std::vector<RegionPolygon>& ground) {
				  const TilledGroundMesh mesh = buildTilledGroundMesh(ground, kStubble).value();
				  return trianglesOf(mesh, mesh.straws);
			};
			const std::vector<Triangle> straws = strawsOn(whole);
			ASSERT_FALSE(straws.empty());
			// The largest is 230 by 20 mm.
			EXPECT_LT(areaOf(straws), areaOf(whole) * 18.0 * 0.23 * 0.02);
			for (const Triangle& straw : straws) {
				const double fromRow = std::abs(std::remainder(static_cast<double>(straw.middle.y) - 0.5, 1.0));
				EXPECT_LT(fromRow, 0.15 + 0.125) << "at " << straw.middle.y;
				const geometry::Vec2i64 middle{std::llround(straw.middle.x * 1000.0F), std::llround(straw.middle.y * 1000.0F)};
				EXPECT_TRUE(
					geometry::vertexTouchesRegion(middle, whole.front(), 2) ||
					geometry::pointInRegion(middle, whole.front()) == geometry::PointInPolygon::Inside
				) << middle.x
				  << ", " << middle.y;
			}
			EXPECT_NEAR(areaOf(strawsOn(west)) + areaOf(strawsOn(east)), areaOf(straws), 1e-3);
			EXPECT_TRUE(buildTilledGroundMesh(whole).value().straws.empty());
		}

		// Furrows with no soil under them would look like a fault in the ground.
		TEST(TilledGroundMeshTest, APolygonWithTooManyCornersToFillMakesNoMesh) {
			Ring comb{{0, 2000}};
			for (std::int64_t tooth = 0; tooth < 33'000; ++tooth) {
				comb.push_back({tooth * 20, 0});
				comb.push_back({tooth * 20 + 10, 1000});
			}
			comb.push_back({660'000, 2000});
			const std::vector<RegionPolygon> ground{{rectangle(0, 3000, 1000, 4000), {}}, {comb, {}}};
			EXPECT_FALSE(buildTilledGroundMesh(ground).has_value());
		}

	} // namespace
} // namespace worldview
