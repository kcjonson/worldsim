// What a change to a patch of worked ground costs the thread that makes its mesh again. The arguments are the patch's size
// in square metres, whether every strip of it stopped somewhere along its length, and whether it has stubble. The label
// gives the vertices that go to the GPU.

#include "world/rendering/TilledGroundMesh.h"

#include <core/Vec2i64.h>
#include <polygon/Region.h>

#include <benchmark/benchmark.h>

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace {

	constexpr std::int64_t kStripWidthMm = 1000;
	constexpr std::int64_t kStripLengthMm = 10'000;

	// A square of whole strips. Strips that stopped join those of the bands beside them into columns with a stepped side.
	std::vector<geometry::RegionPolygon> patchOf(std::int64_t squareMeters, bool strips) {
		const auto side = std::llround(1000.0 * std::sqrt(static_cast<double>(squareMeters)));
		if (!strips) {
			const geometry::Ring square{{0, 0}, {side, 0}, {side, side}, {0, side}};
			return {{square, {}}};
		}
		const std::int64_t					 bands = side / kStripWidthMm;
		std::vector<geometry::RegionPolygon> ground;
		for (std::int64_t west = 0; west + kStripLengthMm <= side; west += kStripLengthMm) {
			geometry::Ring column{{west, 0}};
			for (std::int64_t band = 0; band < bands; ++band) {
				const std::int64_t stop = west + 3000 + (band % 7) * 500;
				column.push_back({stop, band * kStripWidthMm});
				column.push_back({stop, (band + 1) * kStripWidthMm});
			}
			column.push_back({west, bands * kStripWidthMm});
			ground.push_back({std::move(column), {}});
		}
		return ground;
	}

	void BM_TilledGroundMesh(benchmark::State& state) {
		const std::vector<geometry::RegionPolygon> ground = patchOf(state.range(0), state.range(1) == 1);
		const std::optional<worldview::Stubble>	   stubble =
			   state.range(2) == 1 ? std::optional(worldview::Stubble{.rowMm = 1000, .strawsPerSquareMeter = 18.0F}) : std::nullopt;
		std::size_t vertices = 0;
		for (auto _ : state) {
			const worldview::TilledGroundMesh mesh = worldview::buildTilledGroundMesh(ground, stubble).value();
			vertices = 0;
			for (const std::vector<cedar::TessellatedMesh>* chunks : {&mesh.soil, &mesh.furrows, &mesh.straws}) {
				for (const cedar::TessellatedMesh& chunk : *chunks) {
					vertices += chunk.vertices.size();
				}
			}
			benchmark::DoNotOptimize(vertices);
		}
		state.SetLabel(std::to_string(vertices) + " vertices");
	}
	BENCHMARK(BM_TilledGroundMesh)->ArgsProduct({{1000, 10'000, 50'000}, {0, 1}, {0, 1}})->Unit(benchmark::kMillisecond);

} // namespace
