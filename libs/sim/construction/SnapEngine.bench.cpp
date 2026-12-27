// Snapping beside shapes of the most points a drawn outline may have. A row's argument is how many such shapes stand
// round the pointer; every aid is on, and the pointer moves a little each time, as it does while drawing.

#include "SnapEngine.h"
#include "ConstructionPoints.test.h"
#include "RectangleSnap.h"
#include "SnapShapes.h"

#include <assets/ConstructionRegistry.h>
#include <core/Vec2i64.h>
#include <polygon/Polygon.h>

#include <benchmark/benchmark.h>

#include <cmath>
#include <cstdint>
#include <numbers>
#include <vector>

namespace {

	using namespace construction;
	using ::cedar::Vec2;

	constexpr int	 kPoints = 1000;
	constexpr double kRadiusMm = 170'000.0; // points about a metre apart

	constexpr DrawingAids kEveryAid{
		.angleSteps = true,
		.guidesFromShape = true,
		.alignToExistingBuildings = true,
		.guidesFromNorthAndSouth = true,
		.guideCrossings = true,
		.commonLengths = true,
		.roundLengths = true,
	};

	// A wavy outline round `center`, so no two edges in a row run the same way.
	geometry::Ring wavyOutline(geometry::Vec2i64 center) {
		geometry::Ring ring;
		for (int index = 0; index < kPoints; ++index) {
			const double angle = 2.0 * std::numbers::pi * index / kPoints;
			const double radius = kRadiusMm + 2000.0 * std::sin(angle * 40.0);
			ring.push_back({center.x + std::llround(std::cos(angle) * radius), center.y + std::llround(std::sin(angle) * radius)});
		}
		return ring;
	}

	// Shapes evenly round the origin, each with its near side about 3 m from it.
	SnapShapes shapesRoundThePointer(std::int64_t count) {
		SnapShapes shapes{.frame = construction::test::drawing::landingFrame(), .shapes = {}};
		for (std::int64_t index = 0; index < count; ++index) {
			const double		 angle = 2.0 * std::numbers::pi * static_cast<double>(index) / static_cast<double>(count);
			const double		 away = kRadiusMm + 5000.0;
			const std::uint64_t	 number = static_cast<std::uint64_t>(index) + 1;
			const geometry::Ring outline = wavyOutline({std::llround(std::cos(angle) * away), std::llround(std::sin(angle) * away)});
			shapes.shapes.push_back(
				SnapShape{
					.key = {.kind = ShapeKind::Foundation, .id = number},
					.frame = shapes.frame,
					.own = {.outer = outline, .holes = {}},
					.moved = std::nullopt,
					.placementOrder = number,
				}
			);
		}
		return shapes;
	}

	Vec2 pointerAt(std::uint64_t step) {
		const float along = static_cast<float>(step % 100U) * 0.02F;
		return {1.0F + along, along * 0.5F};
	}

	void BM_PolygonPointBesideFullShapes(benchmark::State& state) {
		const SnapShapes			 shapes = shapesRoundThePointer(state.range(0));
		const assets::SnappingConfig snapping;
		const SnapEngine			 engine(snapping, shapes);
		const std::vector<Vec2>		 points{{-1.0F, -1.0F}, {1.0F, -1.0F}};
		const SnapInput				 input{.aids = kEveryAid};
		std::uint64_t				 step = 0;
		for (auto _ : state) {
			benchmark::DoNotOptimize(engine.snap(points, pointerAt(step++), input));
		}
	}

	void BM_RectangleCornerBesideFullShapes(benchmark::State& state) {
		const SnapShapes			 shapes = shapesRoundThePointer(state.range(0));
		const assets::SnappingConfig snapping;
		std::uint64_t				 step = 0;
		for (auto _ : state) {
			benchmark::DoNotOptimize(
				snapRectangleCorner(shapes, snapping, kEveryAid, pointerAt(step++), geometry::Vec2i64{-1000, -1000}, false)
			);
		}
	}

} // namespace

BENCHMARK(BM_PolygonPointBesideFullShapes)->Arg(1)->Arg(4)->Arg(16)->Unit(benchmark::kMicrosecond);
BENCHMARK(BM_RectangleCornerBesideFullShapes)->Arg(1)->Arg(4)->Arg(16)->Unit(benchmark::kMicrosecond);
