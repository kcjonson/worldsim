// snapRounded at the sizes walls join at: bands meeting at one point, one of every three nearly
// along the one before it. The argument is how many edges there are, four to a band. Every draw is made before the timing.

#include "boolean/RingBoolean.h"

#include <benchmark/benchmark.h>

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <numbers>
#include <random>
#include <utility>
#include <vector>

namespace {

	using geometry::Ring;
	using geometry::Vec2i64;

	// A wall 150 mm thick and 4 m long from the origin.
	Ring bandAt(double radians) {
		const double alongX = std::cos(radians);
		const double alongY = std::sin(radians);
		Ring		 ring;
		for (const auto& [along, across] : {std::pair{0.0, -75.0}, std::pair{4000.0, -75.0}, std::pair{4000.0, 75.0}, std::pair{0.0, 75.0}}) {
			ring.push_back({std::llround(along * alongX - across * alongY), std::llround(along * alongY + across * alongX)});
		}
		return ring;
	}

	std::vector<std::vector<Ring>> joint(std::int64_t edges, std::mt19937& random) {
		std::vector<std::vector<Ring>> bands;
		double						   radians = 0.0;
		for (std::int64_t band = 0; band < edges / 4; ++band) {
			const double turn = static_cast<double>(random() % 1000) / 1000.0;
			radians = band % 3 == 1 ? radians + turn * 0.002 : turn * 2.0 * std::numbers::pi;
			bands.push_back({bandAt(radians)});
		}
		return bands;
	}

	void BM_SnapRounded(benchmark::State& state) {
		std::mt19937								random(1886);
		std::vector<std::vector<std::vector<Ring>>> joints;
		for (int draw = 0; draw < 256; ++draw) {
			joints.push_back(joint(state.range(0), random));
		}
		std::size_t next = 0;
		for (auto _ : state) {
			benchmark::DoNotOptimize(geometry::snapRounded(joints[next]));
			next = (next + 1) % joints.size();
		}
	}

} // namespace

BENCHMARK(BM_SnapRounded)->ArgName("edges")->Arg(8)->Arg(16)->Arg(40)->Unit(benchmark::kMicrosecond);
