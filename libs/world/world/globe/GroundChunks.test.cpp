#include "GroundSamples.test.h"

#include <globe/PlacePredicates.h>

#include <glm/geometric.hpp>
#include <gtest/gtest.h>

#include <algorithm>
#include <numbers>
#include <random>
#include <set>
#include <utility>

using geometry::globe::Place;
using geometry::globe::Planet;
using geometry::globe::Side;
using geometry::globe::sideOf;
using namespace world::globe;

namespace {

	double triangleArea(const glm::dvec3& a, const glm::dvec3& b, const glm::dvec3& c) {
		return 0.5 * glm::length(glm::cross(b - a, c - a));
	}

	// Every triangle turns the right way, and those of a chunk use exactly the points of its window.
	double areaOf(const GroundChunks& chunks, ChunkName name) {
		const GroundMesh& mesh = chunks.mesh();
		const MeshWindow  window = chunks.window(name);
		double			  area = 0.0;
		std::int64_t	  wrong = 0;
		for (std::int64_t row = window.firstRow(); row < window.lastRow(); ++row) {
			const auto			  south = window.run(row);
			const auto			  north = window.run(row + 1);
			const GroundMesh::Row southRow = mesh.row(row);
			const GroundMesh::Row northRow = mesh.row(row + 1);
			const auto			  spot = [&](const MeshPoint& point) {
				   return (point.row == row ? southRow : northRow).spot(point.index);
			};
			GroundMesh::eachTriangle(
				{.row = row,
				 .southPoints = south.points,
				 .northPoints = north.points,
				 .southFrom = south.first,
				 .southTo = south.first + south.count - 1,
				 .northFrom = north.first,
				 .northTo = north.first + north.count - 1},
				[&](const MeshPoint& a, const MeshPoint& b, const MeshPoint& c, bool) {
					const glm::dvec3 first = spot(a);
					const glm::dvec3 second = spot(b);
					const glm::dvec3 third = spot(c);
					wrong += glm::dot(glm::cross(second - first, third - first), first) > 0.0 ? 0 : 1;
					area += triangleArea(first, second, third);
				}
			);
		}
		EXPECT_EQ(wrong, 0) << "band " << name.band << " number " << name.number;
		return area;
	}

} // namespace

// Each link of a border is run the other way by exactly one neighbour, so chunks leave no gap and don't overlap, and the
// only links without one would be a hole in the planet.
TEST(GroundChunksTests, NeighboursShareEveryBorderPointAndLink) {
	for (const Planet& planet : world::globe::testing::planets()) {
		const GroundChunks chunks(planet);
		for (const ChunkName name : world::globe::testing::chunkSamples(chunks)) {
			SCOPED_TRACE(::testing::Message() << planet.radiusMillimeters() << " band " << name.band << " number " << name.number);
			const std::vector<MeshPoint> border = chunks.border(name);
			EXPECT_EQ(std::set<MeshPoint>(border.begin(), border.end()).size(), border.size());

			std::multiset<std::pair<MeshPoint, MeshPoint>> links;
			for (const ChunkName neighbour : chunks.neighbours(name)) {
				const std::vector<ChunkName> back = chunks.neighbours(neighbour);
				EXPECT_TRUE(std::ranges::binary_search(back, name));
				const std::vector<MeshPoint> other = chunks.border(neighbour);
				EXPECT_TRUE(std::ranges::any_of(other, [&](const MeshPoint& point) {
					return std::ranges::find(border, point) != border.end();
				}));
				for (std::size_t i = 0; i < other.size(); ++i) {
					links.emplace(other[(i + 1) % other.size()], other[i]);
				}
			}
			std::size_t shared = 0;
			for (std::size_t i = 0; i < border.size(); ++i) {
				shared += links.count({border[i], border[(i + 1) % border.size()]}) == 1 ? 1 : 0;
			}
			EXPECT_EQ(shared, border.size());
		}
	}
}

// Each of a side's lines is an edge of the triangles as the whole row makes them, whoever asks: nothing steps across it.
TEST(GroundChunksTests, SidesRunAlongTheMeshsOwnEdges) {
	for (const Planet& planet : world::globe::testing::planets()) {
		const GroundChunks chunks(planet);
		for (const ChunkName name : world::globe::testing::chunkSamples(chunks)) {
			const Meridian side = chunks.eastSide(name);
			for (std::int64_t row = chunks.firstRow(name.band); row < chunks.lastRow(name.band); ++row) {
				const std::int64_t south = chunks.mesh().rows().pointsIn(row);
				const std::int64_t north = chunks.mesh().rows().pointsIn(row + 1);
				const std::int64_t from = side.nearestPoint(south);
				const std::int64_t to = side.nearestPoint(north);
				ASSERT_TRUE(south == 1 || GroundMesh::southStepsFirst(south, from - 1, north, to)) << row;
				ASSERT_TRUE(north == 1 || !GroundMesh::southStepsFirst(south, from, north, to - 1)) << row;
			}
		}
	}
}

TEST(GroundChunksTests, AreasAddUp) {
	for (const Planet& planet : world::globe::testing::planets()) {
		const GroundChunks chunks(planet);
		const double	   radius = chunks.mesh().rows().radiusMeters();
		// The two caps whole, and a chunk with its share of its band's circle elsewhere.
		for (const std::int32_t band : {chunks.firstBand(), chunks.lastBand()}) {
			double area = 0.0;
			for (std::int32_t number = 0; number < chunks.chunksIn(band); ++number) {
				area += areaOf(chunks, {.band = band, .number = number});
			}
			const std::int64_t	  edge = band < 0 ? chunks.lastRow(band) : chunks.firstRow(band);
			const RowLattice&	  rows = chunks.mesh().rows();
			const double		  fromPole = rows.poleMeters() - std::abs(rows.northMeters(edge));
			const GroundMesh::Row edgeRow = chunks.mesh().row(edge);
			// The cap is a many-sided ring from the pole, and inside it so by the sagitta of its sides.
			const double sides = static_cast<double>(edgeRow.points());
			const double ring = radius * std::sin(fromPole / radius);
			const double flat = sides / 2.0 * ring * ring * std::sin(2.0 * std::numbers::pi / sides);
			EXPECT_NEAR(area / flat, 1.0, 1.0e-5) << planet.radiusMillimeters();
		}
		for (const ChunkName name : world::globe::testing::chunkSamples(chunks)) {
			EXPECT_LE(chunks.window(name).size(), 280'000U);
			if (name.band == chunks.firstBand() || name.band == chunks.lastBand()) {
				continue;
			}
			const double south = chunks.mesh().rows().northMeters(chunks.firstRow(name.band));
			const double north = chunks.mesh().rows().northMeters(chunks.lastRow(name.band));
			const double circle = 2.0 * std::numbers::pi * radius * radius * (std::sin(north / radius) - std::sin(south / radius));
			EXPECT_NEAR(areaOf(chunks, name) * chunks.chunksIn(name.band) / circle, 1.0, 0.01);
		}
	}
}

// Against the triangles themselves: a place inside one of a chunk's triangles is that chunk's, one on a border the
// northern or eastern chunk's, wherever it is.
TEST(GroundChunksTests, PlacesFindTheirChunk) {
	std::mt19937_64 random(20'261'223);
	for (const Planet& planet : world::globe::testing::planets()) {
		const GroundChunks chunks(planet);
		const GroundMesh&  mesh = chunks.mesh();
		for (const ChunkName name : world::globe::testing::chunkSamples(chunks)) {
			SCOPED_TRACE(::testing::Message() << planet.radiusMillimeters() << " band " << name.band << " number " << name.number);
			const std::vector<ChunkName> neighbours = chunks.neighbours(name);
			const std::vector<MeshPoint> border = chunks.border(name);

			for (std::size_t i = 0; i < border.size(); i += 7) {
				const Place		point = mesh.place(border[i]);
				const ChunkName found = chunks.chunkAt(point);
				const auto		has = [&](ChunkName candidate) {
					 const std::vector<MeshPoint> theirs = chunks.border(candidate);
					 return std::ranges::find(theirs, border[i]) != theirs.end();
				};
				ASSERT_TRUE(found == name || std::ranges::binary_search(neighbours, found));
				ASSERT_TRUE(has(found));
				// No chunk further north has the point.
				for (const ChunkName neighbour : neighbours) {
					ASSERT_FALSE(neighbour.band > found.band && has(neighbour));
				}
			}

			// Beside each border link, a millimetre to a metre in, and as far out.
			for (std::size_t i = 0; i < border.size(); i += 3) {
				const Place					 from = mesh.place(border[i]);
				const Place					 to = mesh.place(border[(i + 1) % border.size()]);
				const geometry::globe::Frame frame(planet, from);
				const glm::dvec2			 along = frame.toMeters(to);
				const glm::dvec2			 left = glm::normalize(glm::dvec2(along.y, -along.x));
				const double				 aside = geometry::globe::testing::between(random, 0.002, 0.05);
				const Place					 inside = frame.toPlace(along * 0.5 + left * aside);
				const Place					 outside = frame.toPlace(along * 0.5 - left * aside);
				ASSERT_EQ(sideOf(from, to, inside), Side::Left);
				ASSERT_EQ(chunks.chunkAt(inside), name);
				ASSERT_NE(chunks.chunkAt(outside), name);
				ASSERT_TRUE(std::ranges::binary_search(neighbours, chunks.chunkAt(outside)));
			}
		}
		EXPECT_EQ(chunks.chunkAt(Place(0, 0, planet.radiusMillimeters())), (ChunkName{chunks.lastBand(), 0}));
		EXPECT_EQ(chunks.chunkAt(Place(0, 0, -planet.radiusMillimeters())), (ChunkName{chunks.firstBand(), 0}));
	}
}

// Any size of planet leaves its own few points round the pole. Four put two sides of a wedge in one line.
TEST(GroundChunksTests, PolesCloseWhateverIsLeftOver) {
	std::set<std::int64_t> seen;
	for (std::int64_t step = 0; step < 40; ++step) {
		const Planet	   planet(700'000'000 + step * 17'321);
		const GroundChunks chunks(planet);
		const GroundMesh&  mesh = chunks.mesh();
		const std::int64_t last = mesh.rows().northPole() - 1;
		const std::int64_t points = mesh.rows().pointsIn(last);
		ASSERT_GE(points, 3);
		seen.insert(points);
		const geometry::globe::Frame frame(planet, Place(0, 0, planet.radiusMillimeters()));
		for (std::int64_t index = 0; index < points; ++index) {
			const glm::dvec2 point = frame.toMeters(mesh.place({.row = last, .index = index}));
			std::int32_t	 expected = 0;
			while (chunks.eastSide({.band = chunks.lastBand(), .number = expected}).nearestPoint(points) <= index) {
				++expected;
			}
			for (const double share : {0.999, 0.5, 0.01}) {
				ASSERT_EQ(chunks.chunkAt(frame.toPlace(point * share + glm::dvec2(0.0))).band, chunks.lastBand());
			}
			ASSERT_EQ(chunks.chunkAt(mesh.place({.row = last, .index = index})).number, expected) << points << " " << index;
		}
	}
	EXPECT_TRUE(seen.contains(4));
}
