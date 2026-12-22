// The seen area's feather (sight-softening.md 7.2) on the null backend: the record's cells, and the
// cut near a pending shape, whose pieces lie on the union's boundary alone, so no seam is drawn where
// the record's edge runs inside the pending shape.

#include "world/rendering/SeenFeather.h"

#include "BaseShader.h"
#include <cedar/backend/NullBackend.h>
#include <cedar/primitives/Primitives.h>

#include <vision/SeenArea.h>
#include <vision/SightPoints.h>
#include <world/coordinates/WorldPointTestSupport.h>

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cstring>
#include <memory>
#include <optional>
#include <tuple>
#include <vector>

namespace {

	using geometry::Vec2i64;
	using worldview::ValueTriangle;

	constexpr std::int64_t kFeatherMm = 1500;

	double valueOrZero(const std::vector<ValueTriangle>& pieces, glm::dvec2 point) {
		double greatest = 0.0;
		for (const ValueTriangle& piece : pieces) {
			for (std::size_t corner = 1; corner + 1 < piece.points.size(); ++corner) {
				const glm::dvec2 origin = piece.points[0];
				const glm::dvec2 near = piece.points[corner];
				const glm::dvec2 far = piece.points[corner + 1];
				const double	 area = (near.x - origin.x) * (far.y - origin.y) - (near.y - origin.y) * (far.x - origin.x);
				if (area == 0.0) {
					continue;
				}
				const double first = ((near.x - point.x) * (far.y - point.y) - (near.y - point.y) * (far.x - point.x)) / area;
				const double second = ((far.x - point.x) * (origin.y - point.y) - (far.y - point.y) * (origin.x - point.x)) / area;
				const double third = 1.0 - first - second;
				if (first >= -1e-9 && second >= -1e-9 && third >= -1e-9) {
					greatest =
						std::max(greatest, first * piece.values[0] + second * piece.values[corner] + third * piece.values[corner + 1]);
				}
			}
		}
		return greatest;
	}

	// `pieces`, drawn about `anchor`, put back where sight has them.
	void appendAbout(std::vector<ValueTriangle>& out, const std::vector<ValueTriangle>& pieces, const Vec2i64& anchor) {
		for (ValueTriangle piece : pieces) {
			for (glm::dvec2& point : piece.points) {
				point += glm::dvec2{static_cast<double>(anchor.x), static_cast<double>(anchor.y)};
			}
			out.push_back(piece);
		}
	}

	std::vector<Vec2i64> square(double x, double y, double half) {
		const auto mm = [](double metres) {
			return std::llround(metres * 1000.0);
		};
		return {{mm(x - half), mm(y - half)}, {mm(x + half), mm(y - half)}, {mm(x + half), mm(y + half)}, {mm(x - half), mm(y + half)}};
	}

	class SeenFeatherTest : public ::testing::Test {
	  protected:
		void SetUp() override { cedar::Primitives::init(std::make_unique<cedar::backend::NullBackend>(), base_shader::source()); }
		void TearDown() override {
			feather.reset();
			cedar::Primitives::shutdown();
		}

		void frame() {
			std::vector<vision::SeenArea::Box> changed;
			seen.takeChangedBoxes(changed);
			feather->update(seen, changed, {-60000, -60000}, {60000, 60000}, kFeatherMm);
		}

		std::vector<ValueTriangle> cellPieces() const {
			std::vector<ValueTriangle> pieces;
			for (const worldview::SeenFeather::Cell* cell : feather->cellsInView()) {
				appendAbout(pieces, cell->pieces, cell->anchor);
			}
			return pieces;
		}

		vision::SeenArea						seen;
		std::unique_ptr<worldview::SeenFeather> feather = std::make_unique<worldview::SeenFeather>();
	};

} // namespace

// The record's cells feather its edge; a cell is rebuilt only when a ring registers near it.
TEST_F(SeenFeatherTest, TheRecordsCellsFeatherItsEdge) {
	seen.commitNow(square(0.0, 0.0, 10.0), {0, 0});
	frame();
	EXPECT_GT(feather->counts().cellsRebuilt, 0U);
	EXPECT_NEAR(valueOrZero(cellPieces(), {-9250.0, 0.0}), 0.5, 1e-6);
	EXPECT_NEAR(valueOrZero(cellPieces(), {3000.0, 9700.0}), 0.8, 1e-6);
	EXPECT_EQ(valueOrZero(cellPieces(), {0.0, 0.0}), 0.0);

	frame();
	EXPECT_EQ(feather->counts().cellsRebuilt, 0U) << "nothing changed";
	seen.commitNow(square(40.0, 40.0, 3.0), {40000, 40000});
	frame();
	EXPECT_GT(feather->counts().cellsRebuilt, 0U);
	EXPECT_EQ(feather->counts().cellEdgesRead, 4U) << "only the cells near the new ring, which read its four sides";
}

// A pending square overlapping the record: the record's edge inside it draws nothing, the pending
// square's sides inside the record draw nothing, and the rest fade from the union's boundary.
TEST_F(SeenFeatherTest, ThePendingCutDrawsTheUnionsBoundaryAlone) {
	seen.commitNow(square(0.0, 0.0, 10.0), {0, 0});
	seen.queue(square(12.0, 0.0, 5.0), {12000, 0});
	frame();
	EXPECT_EQ(feather->counts().pendingShapes, 1U);
	EXPECT_EQ(feather->counts().clustersCut, 1U);
	std::vector<ValueTriangle> pending;
	for (const worldview::SeenFeather::Cluster* cluster : feather->clustersInView()) {
		appendAbout(pending, cluster->pieces, cluster->anchor);
	}
	EXPECT_EQ(valueOrZero(pending, {10000.0, 0.0}), 0.0) << "no seam on the record's edge inside the pending square";
	EXPECT_EQ(valueOrZero(pending, {7500.0, 0.0}), 0.0) << "no seam on the pending side inside the record";
	EXPECT_NEAR(valueOrZero(pending, {10000.0, 4250.0}), 0.5, 1e-6) << "the pending square's top side";
	EXPECT_NEAR(valueOrZero(pending, {16500.0, 0.0}), 1.0 - 500.0 / 1500.0, 1e-6) << "its far side";
	EXPECT_NEAR(valueOrZero(pending, {9500.0, 7000.0}), 1.0 - 500.0 / 1500.0, 1e-6) << "the record's edge outside it";
	EXPECT_NEAR(valueOrZero(pending, {9700.0, 5300.0}), 0.8, 1e-6) << "beside the concave corner";

	// The cells give way to the cut inside the pending square grown by the feather.
	ASSERT_EQ(feather->clustersInView().size(), 1U);
	ASSERT_EQ(feather->clustersInView()[0]->grown.size(), 1U) << "a convex square grows as one polygon";
	frame();
	EXPECT_EQ(feather->counts().clustersCut, 0U) << "kept while nothing changes";
}

namespace {

	// A double's bits, so two runs can be held to the same value exactly.
	std::int64_t bitsOf(double value) {
		std::int64_t bits = 0;
		std::memcpy(&bits, &value, sizeof(bits));
		return bits;
	}

	void pushPieces(std::vector<std::int64_t>& out, const std::vector<ValueTriangle>& pieces) {
		out.push_back(static_cast<std::int64_t>(pieces.size()));
		for (const ValueTriangle& piece : pieces) {
			for (std::size_t corner = 0; corner < piece.points.size(); ++corner) {
				out.insert(out.end(), {bitsOf(piece.points[corner].x), bitsOf(piece.points[corner].y), bitsOf(piece.values[corner])});
			}
		}
	}

	// A cluster's pieces, grown shapes, and cut boundary, in the order it holds them, the boundary from `origin`.
	void pushCluster(std::vector<std::int64_t>& out, const worldview::SeenFeather::Cluster& cluster, const Vec2i64& origin) {
		pushPieces(out, cluster.pieces);
		for (const std::vector<glm::dvec2>& grown : cluster.grown) {
			out.push_back(static_cast<std::int64_t>(grown.size()));
			for (const glm::dvec2& point : grown) {
				out.insert(out.end(), {bitsOf(point.x), bitsOf(point.y)});
			}
		}
		out.push_back(static_cast<std::int64_t>(cluster.boundary.size()));
		for (const worldview::DirectedEdge& edge : cluster.boundary) {
			const Vec2i64 first = vision::nearestCopy(edge.first, origin) - origin;
			const Vec2i64 second = first + (edge.second - edge.first);
			out.insert(out.end(), {first.x, first.y, second.x, second.y});
		}
	}

	// What the seen feather holds, frame by frame, about the meridian at the west edge of column `column` on `sheet`: each
	// cell and cluster in view, in order of its anchor from that meridian, with its pieces about the anchor, bit for bit,
	// and a cluster's grown shapes and cut boundary. The record and the pending squares lie astride the meridian, each
	// ring built about its own centre as sight builds one, and the view is read as the cover reads it.
	std::vector<std::int64_t> featherAcrossTheLine(const world::WorldGrid& sheet, std::int32_t column) {
		const world::WorldGrid::Scope grid{sheet};
		const world::test::TestPoints at{world::test::origin({world::Sheet::Main, column, 0})};
		const Vec2i64				  meridian = vision::millimetersOf(at(0.0, 0.0));
		const auto					  squareAt = [&](double x, double y, double half) {
			 const Vec2i64		  centre = vision::millimetersOf(at(x, y));
			 const std::int64_t	  halfMm = std::llround(half * 1000.0);
			 std::vector<Vec2i64> ring	 = {
				   centre + Vec2i64{-halfMm, -halfMm}, centre + Vec2i64{halfMm, -halfMm}, centre + Vec2i64{halfMm, halfMm}, centre + Vec2i64{-halfMm, halfMm}
			   };
			 return std::pair{ring, centre};
		};
		vision::SeenArea	  seen;
		worldview::SeenFeather feather;
		std::vector<std::int64_t> held;
		const auto				  frame = [&] {
			 std::vector<vision::SeenArea::Box> changed;
			 seen.takeChangedBoxes(changed);
			 const Vec2i64 viewLow  = vision::millimetersOf(at(-45.0, -40.0));
			 const Vec2i64 viewHigh = vision::nearestCopy(vision::millimetersOf(at(45.0, 40.0)), viewLow);
			 feather.update(seen, changed, viewLow, viewHigh, kFeatherMm);
			 const auto fromMeridian = [&](const Vec2i64& point) { return vision::nearestCopy(point, meridian) - meridian; };

			 std::vector<std::pair<Vec2i64, const worldview::SeenFeather::Cell*>> cells;
			 for (const worldview::SeenFeather::Cell* cell : feather.cellsInView()) {
				 cells.emplace_back(fromMeridian(cell->anchor), cell);
			 }
			 std::ranges::sort(cells, {}, [](const auto& entry) { return std::tuple{entry.first.x, entry.first.y}; });
			 held.push_back(static_cast<std::int64_t>(cells.size()));
			 for (const auto& [anchor, cell] : cells) {
				 held.insert(held.end(), {anchor.x, anchor.y});
				 pushPieces(held, cell->pieces);
			 }

			 std::vector<std::pair<Vec2i64, const worldview::SeenFeather::Cluster*>> clusters;
			 for (const worldview::SeenFeather::Cluster* cluster : feather.clustersInView()) {
				 clusters.emplace_back(fromMeridian(cluster->anchor), cluster);
			 }
			 std::ranges::sort(clusters, {}, [](const auto& entry) { return std::tuple{entry.first.x, entry.first.y}; });
			 held.push_back(static_cast<std::int64_t>(clusters.size()));
			 for (const auto& [anchor, cluster] : clusters) {
				 held.insert(held.end(), {anchor.x, anchor.y});
				 pushCluster(held, *cluster, meridian);
			 }
		};

		for (const auto& [x, y, half] : {std::tuple{-3.0, 2.0, 8.0}, std::tuple{6.0, -5.0, 4.0}, std::tuple{-25.0, -10.0, 3.0}}) {
			const auto [ring, centre] = squareAt(x, y, half);
			seen.commitNow(ring, centre);
		}
		frame();
		{
			const auto [ring, centre] = squareAt(1.0, 8.0, 5.0);
			seen.queue(ring, centre);
		}
		frame();
		{
			const auto [ring, centre] = squareAt(-1.7, 9.3, 4.2);
			seen.queue(ring, centre);
		}
		frame();
		{
			const auto [ring, centre] = squareAt(14.0, 3.0, 6.0);
			seen.commitNow(ring, centre);
		}
		frame();
		return held;
	}

} // namespace

// What the cut holds, and in what order, is the record's to say and not the heap's: six colonists' legs, two clusters of
// three over the record's corners, opened in one order and another (so they lie differently in memory), then walked, one
// ended and another begun in its place, give the same pieces, grown shapes, and boundary in the same order on every
// frame, and those of a feather that cut the frame's shapes whole.
TEST_F(SeenFeatherTest, TheCutIsInTheRecordsOrderWhereverItsShapesLieInMemory) {
	constexpr std::int64_t kSightMm = 6000;
	const auto			   startOf = [](vision::SeenArea::LegId leg) {
		const std::int64_t side = leg < 3 ? -1 : 1;
		return Vec2i64{side * (12000 + static_cast<std::int64_t>(leg % 3) * 2500), side * 9000 + static_cast<std::int64_t>(leg % 3) * 1700};
	};
	const auto heldOpening = [&](const std::vector<vision::SeenArea::LegId>& order) {
		vision::SeenArea	   record;
		worldview::SeenFeather walked;
		record.commitNow(square(0.0, 0.0, 10.0), {0, 0});
		std::vector<std::int64_t> held;
		const auto				  heldBy = [](const worldview::SeenFeather& drawn) {
			std::vector<std::int64_t> clusters;
			for (const worldview::SeenFeather::Cluster* cluster : drawn.clustersInView()) {
				pushCluster(clusters, *cluster, {0, 0});
			}
			return clusters;
		};
		for (std::int64_t step = 0; step < 6; ++step) {
			if (step == 3) {
				record.closeLeg(1);
				record.update();
			}
			for (const vision::SeenArea::LegId leg : order) {
				const vision::SeenArea::LegId id = step >= 3 && leg == 1 ? 7 : leg;
				const Vec2i64				  at = startOf(leg) + Vec2i64{static_cast<std::int64_t>(leg) * 90 * step, 400 * step};
				EXPECT_TRUE(record.setOpenLeg(id, id == 7 ? at : startOf(leg), at, vision::equalRanges(kSightMm), std::nullopt));
			}
			std::vector<vision::SeenArea::Box> changed;
			record.takeChangedBoxes(changed);
			walked.update(record, changed, {-60000, -60000}, {60000, 60000}, kFeatherMm);
			worldview::SeenFeather whole;
			whole.update(record, {}, {-60000, -60000}, {60000, 60000}, kFeatherMm);
			EXPECT_EQ(walked.counts().clusters, 2U);
			const std::vector<std::int64_t> frameHeld = heldBy(walked);
			EXPECT_TRUE(frameHeld == heldBy(whole)) << "step " << step;
			held.insert(held.end(), frameHeld.begin(), frameHeld.end());
		}
		return held;
	};
	const std::vector<std::int64_t> first = heldOpening({0, 1, 2, 3, 4, 5});
	ASSERT_GT(first.size(), 100U);
	EXPECT_TRUE(first == heldOpening({5, 4, 3, 2, 1, 0}));
	EXPECT_TRUE(first == heldOpening({2, 5, 0, 4, 1, 3}));
}

// Over the seam meridian the feather's cells and pending cut, about their anchors, are those at the half-width line, bit
// for bit: each is worked from edges less its anchor, so the numbers its doubles hold are the same wherever it lies,
// and so on a sheet the size of the planet, where the half-width line is some 1.4e10 mm out.
TEST(SeenFeatherSeamTest, TheFeatherIsTheSameAcrossTheSeam) {
	cedar::Primitives::init(std::make_unique<cedar::backend::NullBackend>(), base_shader::source());
	const world::WorldGrid			small = world::test::smallWrappingSheet();
	const std::vector<std::int64_t> half  = featherAcrossTheLine(small, world::test::kSmallSheetColumns / 2);
	ASSERT_GT(half.size(), 100U);

	constexpr std::int32_t kPlanetColumns = 55296;
	const world::WorldGrid planet		  = world::WorldGrid::wrappingSheet(kPlanetColumns, 20480);
	for (const auto& [sheet, column, where] : {
			 std::tuple{&small, std::int32_t{0}, "the small sheet's seam"},
			 std::tuple{&planet, std::int32_t{0}, "the planet's seam"},
			 std::tuple{&planet, kPlanetColumns / 2, "half the planet round"},
		 }) {
		const std::vector<std::int64_t> walk = featherAcrossTheLine(*sheet, column);
		EXPECT_EQ(walk.size(), half.size()) << where;
		const auto differ = std::ranges::mismatch(walk, half);
		EXPECT_EQ(differ.in1, walk.end()) << where << ": first difference at " << (differ.in1 - walk.begin());
	}
	cedar::Primitives::shutdown();
}
