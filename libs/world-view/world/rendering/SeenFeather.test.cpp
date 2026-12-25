// The seen area's feather (sight-softening.md 7.2) on the null backend: the record's cells, and the
// cut near a pending shape, whose pieces lie on the union's boundary alone, so no seam is drawn where
// the record's edge runs inside the pending shape.

#include "world/rendering/SeenFeather.h"

#include "BaseShader.h"
#include <cedar/backend/NullBackend.h>
#include <cedar/primitives/Primitives.h>

#include <vision/SeenRules.h>
#include <vision/globe/LaidGround.test.h>
#include <vision/globe/SeenArea.h>
#include <world/coordinates/WorldPointTestSupport.h>

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <memory>
#include <optional>
#include <utility>
#include <vector>

namespace {

	using geometry::Vec2i64;
	using worldview::ValueTriangle;

	constexpr std::int64_t kFeatherMm = 1500;
	// What two roundings to the millimetre may move a value of the fade by.
	constexpr double kValueRounding = static_cast<double>(vision::globe::testing::kRoundingMm) / static_cast<double>(kFeatherMm);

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

	// The greatest value at a place of any of `drawn`, cells or clusters, each in its own frame.
	template <typename Drawn>
	double valueAtPlace(const std::vector<const Drawn*>& drawn, world::WorldPoint place) {
		double greatest = 0.0;
		for (const Drawn* part : drawn) {
			greatest = std::max(greatest, valueOrZero(part->pieces, part->frame.metersExact(place) * 1000.0));
		}
		return greatest;
	}

	std::vector<Vec2i64> square(double x, double y, double half) {
		const auto mm = [](double metres) {
			return std::llround(metres * 1000.0);
		};
		return {{mm(x - half), mm(y - half)}, {mm(x + half), mm(y - half)}, {mm(x + half), mm(y + half)}, {mm(x - half), mm(y + half)}};
	}

	// The seen ground and its feather round one place, told in metres of the frame there.
	struct Laid {
		world::Frame			  ground;
		vision::globe::SeenArea	  seen{world::WorldGrid::active().planet()};
		worldview::SeenFeather	  feather;
		geometry::globe::SpaceBox view;

		explicit Laid(world::WorldPoint middle)
			: ground(world::Frame::at(middle)),
			  view(geometry::globe::boxRound(
				  world::WorldGrid::active().planet(),
				  std::array{
					  ground.point(glm::dvec2(-60.0, -60.0)).place(),
					  ground.point(glm::dvec2(60.0, -60.0)).place(),
					  ground.point(glm::dvec2(60.0, 60.0)).place(),
					  ground.point(glm::dvec2(-60.0, 60.0)).place()
				  }
			  )) {}

		void frame() {
			std::vector<geometry::globe::SpaceBox> changed;
			seen.takeChangedBoxes(changed);
			feather.update(seen, changed, view, ground.origin().place(), kFeatherMm);
		}
		// A square, told in the frame at its own middle as sight tells what it sees.
		std::pair<geometry::globe::Frame, geometry::Ring> squareAt(double x, double y, double half) const {
			const geometry::globe::Frame own(world::WorldGrid::active().planet(), ground.point(glm::dvec2(x, y)).place());
			return {own, geometry::globe::carried(ground.globe(), own, square(x, y, half))};
		}
		void commit(double x, double y, double half) {
			const auto [own, ring] = squareAt(x, y, half);
			seen.commitNow(own, ring);
		}
		void queue(double x, double y, double half) {
			const auto [own, ring] = squareAt(x, y, half);
			seen.queue(own, ring);
		}
		double cells(double x, double y) const { return valueAtPlace(feather.cellsInView(), ground.point(glm::dvec2(x, y))); }
		double pending(double x, double y) const { return valueAtPlace(feather.clustersInView(), ground.point(glm::dvec2(x, y))); }
	};

	// Where this run of the tests is, over the pole itself, and where three faces of the places' cube meet.
	class SeenFeatherTest : public ::testing::Test {
	  protected:
		void SetUp() override { cedar::Primitives::init(std::make_unique<cedar::backend::NullBackend>(), base_shader::source()); }
		void TearDown() override { cedar::Primitives::shutdown(); }

		template <typename Test>
		static void everywhere(const Test& test) {
			const geometry::globe::Planet& planet = world::WorldGrid::active().planet();
			for (const auto& [name, middle] :
				 {std::pair{"the test's place", world::test::origin()},
				  std::pair{"the pole", world::WorldPoint(geometry::globe::placeAtLatitudeLongitude(planet, 90.0, 0.0))},
				  std::pair{"a corner of the cube", world::WorldPoint(geometry::globe::placeAtLatitudeLongitude(planet, 35.2643897, 45.0))}
				 }) {
				SCOPED_TRACE(name);
				Laid laid(middle);
				test(laid);
			}
		}
	};

} // namespace

// The record's cells feather its edge; a cell is rebuilt only when a ring registers near it.
TEST_F(SeenFeatherTest, TheRecordsCellsFeatherItsEdge) {
	everywhere([](Laid& laid) {
		laid.commit(0.0, 0.0, 10.0);
		laid.frame();
		EXPECT_GT(laid.feather.counts().cellsRebuilt, 0U);
		EXPECT_NEAR(laid.cells(-9.25, 0.0), 0.5, kValueRounding);
		EXPECT_NEAR(laid.cells(3.0, 9.7), 0.8, kValueRounding);
		EXPECT_EQ(laid.cells(0.0, 0.0), 0.0);

		laid.frame();
		EXPECT_EQ(laid.feather.counts().cellsRebuilt, 0U) << "nothing changed";
		const std::vector<geometry::globe::SeenCell> reachedBefore = laid.feather.cellsReached();
		laid.commit(55.0, 55.0, 3.0);
		laid.frame();
		const std::size_t rebuilt = laid.feather.counts().cellsRebuilt;
		const std::size_t begun = static_cast<std::size_t>(std::ranges::count_if(laid.feather.cellsReached(), [&](const geometry::globe::SeenCell& cell) {
			return !std::ranges::binary_search(reachedBefore, cell);
		}));
		EXPECT_GT(rebuilt, 0U);
		EXPECT_LE(rebuilt, begun + 8U) << "besides those the seen ground had not reached, "
									   << "only the cells near the new ring, which in space can be the eight round a corner";
		EXPECT_LE(laid.feather.counts().cellEdgesRead, 4U * rebuilt) << "which read its four sides";
		EXPECT_NEAR(laid.cells(52.75, 55.0), 0.5, kValueRounding);
		EXPECT_NEAR(laid.cells(-9.25, 0.0), 0.5, kValueRounding);
	});
}

// A pending square overlapping the record: the record's edge inside it draws nothing, the pending
// square's sides inside the record draw nothing, and the rest fade from the union's boundary.
TEST_F(SeenFeatherTest, ThePendingCutDrawsTheUnionsBoundaryAlone) {
	everywhere([](Laid& laid) {
		laid.commit(0.0, 0.0, 10.0);
		laid.queue(12.0, 0.0, 5.0);
		laid.frame();
		EXPECT_EQ(laid.feather.counts().pendingShapes, 1U);
		EXPECT_EQ(laid.feather.counts().clustersCut, 1U);
		EXPECT_EQ(laid.pending(10.0, 0.0), 0.0) << "no seam on the record's edge inside the pending square";
		EXPECT_EQ(laid.pending(7.5, 0.0), 0.0) << "no seam on the pending side inside the record";
		EXPECT_NEAR(laid.pending(10.0, 4.25), 0.5, kValueRounding) << "the pending square's top side";
		EXPECT_NEAR(laid.pending(16.5, 0.0), 1.0 - 500.0 / 1500.0, kValueRounding) << "its far side";
		EXPECT_NEAR(laid.pending(9.5, 7.0), 1.0 - 500.0 / 1500.0, kValueRounding) << "the record's edge outside it";
		EXPECT_NEAR(laid.pending(9.7, 5.3), 0.8, kValueRounding) << "beside the concave corner";

		// The cells give way to the cut inside the pending square grown by the feather.
		ASSERT_EQ(laid.feather.clustersInView().size(), 1U);
		ASSERT_EQ(laid.feather.clustersInView()[0]->grown.size(), 1U) << "a convex square grows as one polygon";
		laid.frame();
		EXPECT_EQ(laid.feather.counts().clustersCut, 0U) << "kept while nothing changes";
	});
}

// Edges that are one on the ground can be a millimetre apart where they are drawn, so every piece goes a little past its
// edge: just outside the seen ground, and at the joints between edges, the feather is as dark as unexplored ground.
TEST_F(SeenFeatherTest, NothingShowsBetweenTheFeatherAndTheEdge) {
	everywhere([](Laid& laid) {
		laid.commit(0.0, 0.0, 10.0);
		laid.queue(30.0, 0.0, 5.0);
		laid.frame();
		for (double along = -9.9; along < 10.0; along += 0.37) {
			EXPECT_NEAR(laid.cells(along, -10.004), 1.0, 1e-6) << along;
			EXPECT_NEAR(laid.cells(10.004, along), 1.0, 1e-6) << along;
			EXPECT_NEAR(laid.pending(30.0 + along / 2.0, 5.004), 1.0, 1e-6) << along;
		}
		EXPECT_NEAR(laid.cells(10.003, 10.003), 1.0, 1e-6) << "a corner";
	});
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

	// A cluster's pieces, grown shapes, and cut boundary, in the order it holds them.
	void pushCluster(std::vector<std::int64_t>& out, const worldview::SeenFeather::Cluster& cluster) {
		pushPieces(out, cluster.pieces);
		for (const std::vector<glm::dvec2>& grown : cluster.grown) {
			out.push_back(static_cast<std::int64_t>(grown.size()));
			for (const glm::dvec2& point : grown) {
				out.insert(out.end(), {bitsOf(point.x), bitsOf(point.y)});
			}
		}
		out.push_back(static_cast<std::int64_t>(cluster.boundary.size()));
		for (const worldview::DirectedEdge& edge : cluster.boundary) {
			out.insert(out.end(), {edge.first.x, edge.first.y, edge.second.x, edge.second.y});
		}
	}

} // namespace

// What the cut holds, and in what order, is the record's to say and not the heap's: six colonists' legs, two clusters of
// three over the record's corners, opened in one order and another (so they lie differently in memory), then walked, one
// ended and another begun in its place, give the same pieces, grown shapes, and boundary in the same order on every
// frame, and those of a feather that cut the frame's shapes whole.
TEST_F(SeenFeatherTest, TheCutIsInTheRecordsOrderWhereverItsShapesLieInMemory) {
	using LegId = vision::globe::SeenArea::LegId;
	everywhere([](const Laid& where) {
		const auto startOf = [](LegId leg) {
			const double side = leg < 3 ? -1.0 : 1.0;
			const double third = static_cast<double>(leg % 3);
			return glm::dvec2{side * (14.0 + third * 2.5), side * 12.0 + third * 1.7};
		};
		const vision::SightRanges ranges = vision::equalRanges(6000);
		const auto				  heldOpening = [&](const std::vector<LegId>& order) {
			   Laid laid(where.ground.origin());
			   laid.commit(0.0, 0.0, 10.0);
			   std::vector<std::int64_t> held;
			   const auto				 heldBy = [](const worldview::SeenFeather& drawn) {
				  std::vector<std::int64_t> clusters;
				  for (const worldview::SeenFeather::Cluster* cluster : drawn.clustersInView()) {
					  pushCluster(clusters, *cluster);
				  }
				  return clusters;
			   };
			   for (int step = 0; step < 6; ++step) {
				   if (step == 3) {
					   laid.seen.closeLeg(1);
					   laid.seen.update();
				   }
				   for (const LegId leg : order) {
					   const LegId		id = step >= 3 && leg == 1 ? 7 : leg;
					   const glm::dvec2 at = startOf(leg) + glm::dvec2{0.09 * static_cast<double>(leg), 0.4} * static_cast<double>(step);
					   const auto		frameAt = [&](glm::dvec2 point) {
						 return geometry::globe::Frame(laid.seen.globe(), laid.ground.point(point).place());
					   };
					   const geometry::globe::Frame start = frameAt(id == 7 ? at : startOf(leg));
					   const geometry::globe::Frame eye = frameAt(at);
					   EXPECT_TRUE(laid.seen.setOpenLeg(id, start, {.eye = eye, .middle = eye.origin(), .ranges = ranges}, std::nullopt));
				   }
				   laid.frame();
				   worldview::SeenFeather whole;
				   whole.update(laid.seen, {}, laid.view, laid.ground.origin().place(), kFeatherMm);
				   EXPECT_EQ(laid.feather.counts().clusters, 2U);
				   const std::vector<std::int64_t> frameHeld = heldBy(laid.feather);
				   EXPECT_TRUE(frameHeld == heldBy(whole)) << "step " << step;
				   held.insert(held.end(), frameHeld.begin(), frameHeld.end());
			   }
			   return held;
		};
		const std::vector<std::int64_t> first = heldOpening({0, 1, 2, 3, 4, 5});
		ASSERT_GT(first.size(), 100U);
		EXPECT_TRUE(first == heldOpening({5, 4, 3, 2, 1, 0}));
		EXPECT_TRUE(first == heldOpening({2, 5, 0, 4, 1, 3}));
	});
}
