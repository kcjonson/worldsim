// The round planet's nav mesh (docs/technical/world-coordinates.md section 13.1, steps 3 and 6).
//
// The outlines are controlDump (nav/NavMeshDumpRings.test.h), 128 m of the running game with its water and 639 placed
// obstacles, laid side by side where a case needs more ground, through a Frame at 45 degrees north.
//
// A patch's time is that of applyPatch and refreshWidths, which is what the game's worker does before anyone may walk.

#include "PatchableMesh.h"
#include "Arrangement.h"
#include "ConstrainedDelaunay.h"
#include "Frame.h"
#include "PathQuery.h"

#include "../nav/LimitPolygon.h"
#include "../nav/NavMeshDumpRings.test.h"
#include "../predicates/Predicates.h"
#include "../triangulation/ConstrainedDelaunay.h"

#include <benchmark/benchmark.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <numeric>
#include <optional>
#include <random>
#include <string>
#include <utility>
#include <vector>

#ifdef _WIN32
#include <malloc.h>
#endif

namespace {

	using geometry::Vec2i64;
	using geometry::globe::NavOutline;
	using geometry::globe::PatchableMesh;
	using geometry::globe::PatchEdits;
	using geometry::globe::Place;
	using geometry::globe::Planet;
	using geometry::nav::NavInputPolygon;
	using geometry::nav::RingId;

	constexpr std::int64_t kPlaced = -2;
	constexpr std::int64_t kBorder = -3;
	constexpr std::int64_t kWall = 40;
	constexpr std::int64_t kTileMm = 128'000;
	constexpr std::int64_t kAgentRadiusMm = 300;
	constexpr std::int64_t kSightAndBufferMm = 46'000;
	constexpr std::int64_t kStepMm = 4'000;
	constexpr std::int64_t kWellInsideMm = 38'000;

	const Planet& earth() {
		static const Planet made = Planet::ofRadiusMeters(6'371'000.0);
		return made;
	}

	Place placeOf(const Vec2i64& at) {
		static const geometry::globe::Frame frame(earth(), geometry::globe::placeAtLatitudeLongitude(earth(), 45.0, 10.0));
		return frame.toPlace(at);
	}

	NavOutline outlineOf(const NavInputPolygon& written) {
		NavOutline out{
			.ring = {},
			.blocked = written.blocked,
			.provenanceId = written.provenanceId,
			.openingId = written.openingId,
			.holeCapable = written.holeCapable,
		};
		for (const Vec2i64& corner : written.ring) {
			out.ring.push_back(placeOf(corner));
		}
		return out;
	}

	struct Box {
		Vec2i64 low;
		Vec2i64 high;

		bool isNear(const Box& other, std::int64_t margin) const {
			return low.x - margin <= other.high.x && other.low.x <= high.x + margin && low.y - margin <= other.high.y &&
				   other.low.y <= high.y + margin;
		}
	};

	Box boxOf(const std::vector<Vec2i64>& ring) {
		Box out{.low = ring.front(), .high = ring.front()};
		for (const Vec2i64& corner : ring) {
			out.low = {std::min(out.low.x, corner.x), std::min(out.low.y, corner.y)};
			out.high = {std::max(out.high.x, corner.x), std::max(out.high.y, corner.y)};
		}
		return out;
	}

	std::vector<Vec2i64> rectangle(const Vec2i64& low, const Vec2i64& high) {
		return {low, {high.x, low.y}, high, {low.x, high.y}};
	}

	// `tiles` by `tiles` of controlDump round the middle, in millimetres from it.
	struct Country {
		NavInputPolygon				 ground; // all of it
		std::vector<NavInputPolygon> water;
		std::vector<NavInputPolygon> obstacles;
		std::vector<Box>			 obstacleBoxes;
		std::int64_t				 half = 0;
	};

	Country countryOf(std::int64_t tiles) {
		Country out;
		out.half = tiles * kTileMm / 2;
		out.ground = {rectangle({-out.half, -out.half}, {out.half, out.half}), false, kBorder};
		const auto&	  dump = geometry::nav::testdata::controlDump();
		const Vec2i64 corner = boxOf(dump.front().ring).low;
		for (std::int64_t row = 0; row < tiles; ++row) {
			for (std::int64_t column = 0; column < tiles; ++column) {
				const Vec2i64 by{column * kTileMm - out.half - corner.x, row * kTileMm - out.half - corner.y};
				for (const auto& ring : dump) {
					if (ring.provenanceId == kBorder) {
						continue;
					}
					NavInputPolygon moved{ring.ring, ring.blocked, ring.provenanceId, geometry::nav::kNoOpening, ring.holeCapable};
					for (Vec2i64& at : moved.ring) {
						at = at + by;
					}
					if (ring.provenanceId == kPlaced) {
						out.obstacleBoxes.push_back(boxOf(moved.ring));
						out.obstacles.push_back(std::move(moved));
					} else {
						out.water.push_back(std::move(moved));
					}
				}
			}
		}
		return out;
	}

	template <typename Work>
	double secondsOf(const Work& work) {
		const auto start = std::chrono::steady_clock::now();
		work();
		return std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
	}

	PatchEdits adding(const std::vector<NavInputPolygon>& outlines) {
		PatchEdits out;
		for (const NavInputPolygon& outline : outlines) {
			out.adds.push_back(outlineOf(outline));
		}
		return out;
	}

	// Seconds for a patch and its widths. A patch that was refused or changed nothing fails the row.
	double
	patch(benchmark::State& state, PatchableMesh& mesh, const PatchEdits& edits, std::vector<RingId>* added = nullptr) {
		bool		 isDone = true;
		const double seconds = secondsOf([&] {
			auto report = mesh.applyPatch(edits);
			mesh.refreshWidths();
			isDone = report.refused == 0 && !report.changes.empty();
			if (added != nullptr) {
				*added = std::move(report.added);
			}
		});
		if (!isDone) {
			state.SkipWithError("a patch was refused or changed nothing");
		}
		return seconds;
	}

	struct Built {
		PatchableMesh mesh{earth()};
		std::vector<RingId> obstacles; // the ids of the country's
	};

	Built build(benchmark::State& state, const Country& country) {
		std::vector<NavInputPolygon> all{country.ground};
		all.insert(all.end(), country.water.begin(), country.water.end());
		const auto first = static_cast<std::ptrdiff_t>(all.size());
		all.insert(all.end(), country.obstacles.begin(), country.obstacles.end());
		Built			out;
		std::vector<RingId> added;
		patch(state, out.mesh, adding(all), &added);
		out.obstacles.assign(added.begin() + first, added.end());
		return out;
	}

	// ---- Step 3: cutting and triangulating, the work of BM_ControlStageArrangementCdt ----

	std::vector<NavInputPolygon> controlOutlines(bool withObstacles) {
		const Country				 country = countryOf(1);
		std::vector<NavInputPolygon> out{country.ground};
		out.insert(out.end(), country.water.begin(), country.water.end());
		if (withObstacles) {
			out.insert(out.end(), country.obstacles.begin(), country.obstacles.end());
		}
		return out;
	}

	template <typename Edges>
	std::vector<std::array<std::uint32_t, 2>> constraintsOf(const Edges& edges) {
		std::vector<std::array<std::uint32_t, 2>> out;
		out.reserve(edges.size());
		for (const auto& edge : edges) {
			out.push_back({static_cast<std::uint32_t>(edge.from), static_cast<std::uint32_t>(edge.to)});
		}
		return out;
	}

	void reportCut(benchmark::State& state, std::size_t vertices, std::size_t triangles) {
		state.counters["vertices"] = static_cast<double>(vertices);
		state.counters["triangles"] = static_cast<double>(triangles);
	}

	void BM_CutAndTriangulate(benchmark::State& state, bool withObstacles) {
		std::vector<geometry::globe::GroundLine> lines;
		for (const NavInputPolygon& written : controlOutlines(withObstacles)) {
			const NavOutline outline = outlineOf(written);
			for (std::size_t i = 0; i < outline.ring.size(); ++i) {
				lines.push_back({outline.ring[i], outline.ring[(i + 1) % outline.ring.size()], outline.provenanceId});
			}
		}
		std::size_t vertices = 0;
		std::size_t triangles = 0;
		for (auto _ : state) {
			const geometry::globe::Arrangement	cut = geometry::globe::buildArrangement(earth(), lines);
			geometry::CdtWorkspace				workspace;
			geometry::globe::PlaceTriangulation out;
			geometry::globe::buildConstrainedDelaunay(earth(), cut.vertices, constraintsOf(cut.edges), workspace, out);
			vertices = cut.vertices.size();
			triangles = out.triangles.size();
			benchmark::DoNotOptimize(out.triangles.data());
		}
		reportCut(state, vertices, triangles);
	}

	// ---- Step 6 ----

	// 128 m of ground in one patch.
	void BM_MeshBuild(benchmark::State& state) {
		const auto	 edits = adding(controlOutlines(true));
		std::int32_t triangles = 0;
		for (auto _ : state) {
			PatchableMesh mesh(earth());
			state.SetIterationTime(patch(state, mesh, edits));
			triangles = mesh.liveTriangleCount();
		}
		state.counters["triangles"] = triangles;
	}

	// A walk of 240 m through the middle of 384 m of country, by a colonist who sees 30: every 4 m a disc of 46 m goes in, in
	// one patch with the obstacles it is the first to reach, as both the game and NavFeed do it.
	struct Walk {
		static constexpr int kSteps = 60;

		std::vector<std::vector<NavInputPolygon>> steps; // each one's obstacles, and its disc last
		std::vector<std::size_t>				  taken; // the country's obstacles in the order they go in
	};
	Walk walkThrough(const Country& country) {
		const std::int64_t reach = geometry::nav::limitCircumradius(kSightAndBufferMm);
		std::vector<bool>  isIn(country.obstacles.size(), false);
		Walk			   out;
		for (int step = 0; step <= Walk::kSteps; ++step) {
			const Vec2i64				  at{(step - Walk::kSteps / 2) * kStepMm, 0};
			std::vector<NavInputPolygon>& adds = out.steps.emplace_back();
			for (std::size_t i = 0; i < country.obstacles.size(); ++i) {
				const Box&		   box = country.obstacleBoxes[i];
				const std::int64_t x = std::max({box.low.x - at.x, std::int64_t{0}, at.x - box.high.x});
				const std::int64_t y = std::max({box.low.y - at.y, std::int64_t{0}, at.y - box.high.y});
				if (!isIn[i] && x * x + y * y <= reach * reach) {
					isIn[i] = true;
					out.taken.push_back(i);
					adds.push_back(country.obstacles[i]);
				}
			}
			adds.push_back({geometry::nav::limitPolygon(at, kSightAndBufferMm), false, kBorder});
		}
		return out;
	}

	// The mesh he leaves behind him. `times` takes the seconds of every step but the first.
	Built meshWalked(benchmark::State& state, const Country& country, const Walk& walk, std::vector<double>* times = nullptr) {
		std::vector<PatchEdits> edits;
		for (const std::vector<NavInputPolygon>& step : walk.steps) {
			edits.push_back(adding(step));
		}
		Built out;
		out.mesh.applyPatch(adding(country.water));
		for (const PatchEdits& step : edits) {
			std::vector<RingId> added;
			const double		seconds = patch(state, out.mesh, step, &added);
			out.obstacles.insert(out.obstacles.end(), added.begin(), added.end() - 1);
			if (times != nullptr && &step != &edits.front()) {
				times->push_back(seconds);
			}
		}
		return out;
	}

	void BM_MeshGrows(benchmark::State& state) {
		const Country		country = countryOf(3);
		const Walk			walk = walkThrough(country);
		std::vector<double> all;
		std::int32_t		triangles = 0;
		for (auto _ : state) {
			std::vector<double> times;
			triangles = meshWalked(state, country, walk, &times).mesh.liveTriangleCount();
			state.SetIterationTime(std::accumulate(times.begin(), times.end(), 0.0) / static_cast<double>(times.size()));
			all.insert(all.end(), times.begin(), times.end());
		}
		std::ranges::sort(all);
		state.counters["step99Us"] = all[all.size() * 99 / 100] * 1e6;
		state.counters["obstacles"] = static_cast<double>(walk.taken.size() - walk.steps.front().size() + 1);
		state.counters["triangles"] = triangles;
	}

	enum class Edit { Add, Remove };

	// Times one half of putting outlines in and out in turn: `ids` says which are in, or none.
	void timeEdits(
		benchmark::State&					state,
		PatchableMesh&				mesh,
		const std::vector<NavInputPolygon>& outlines,
		std::vector<RingId>					ids,
		Edit								timed
	) {
		std::vector<PatchEdits> adds;
		for (const NavInputPolygon& outline : outlines) {
			adds.push_back(adding({outline}));
		}
		const bool startsIn = !ids.empty();
		ids.resize(outlines.size(), geometry::nav::kNoRing);
		for (auto _ : state) {
			double seconds = 0.0;
			for (std::size_t i = 0; i < outlines.size(); ++i) {
				const auto add = [&] {
					std::vector<RingId> added;
					const double		taken = patch(state, mesh, adds[i], &added);
					ids[i] = added.front();
					return taken;
				};
				const auto remove = [&] {
					PatchEdits edits;
					edits.removes.push_back(ids[i]);
					return patch(state, mesh, edits);
				};
				const double first = startsIn ? remove() : add();
				const double second = startsIn ? add() : remove();
				seconds += startsIn == (timed == Edit::Remove) ? first : second;
			}
			state.SetIterationTime(seconds / static_cast<double>(outlines.size()));
		}
		state.counters["edits"] = static_cast<double>(outlines.size());
	}

	// Whether the ground an edit is made on came in as a colonist walked, in 61 discs one over the other, or as one square.
	enum class Ground { Walked, Square };

	// One obstacle, a felled tree or a crate put down.
	void BM_PatchObstacle(benchmark::State& state, Ground ground, Edit timed) {
		const Country country = countryOf(3);
		const Walk	  walk = walkThrough(country);
		Built	  built = ground == Ground::Walked ? meshWalked(state, country, walk) : build(state, country);
		std::vector<NavInputPolygon> chosen;
		std::vector<RingId>			 ids;
		for (std::size_t i = 0; i < walk.taken.size(); i += 29) {
			// Well inside the ground, however it came.
			const std::size_t which = walk.taken[i];
			if (std::abs(country.obstacleBoxes[which].low.y) < kWellInsideMm &&
				std::abs(country.obstacleBoxes[which].low.x) < 2 * kWellInsideMm) {
				chosen.push_back(country.obstacles[which]);
				ids.push_back(built.obstacles[ground == Ground::Walked ? i : which]);
			}
		}
		timeEdits(state, built.mesh, chosen, std::move(ids), timed);
	}

	// A wall of 8 m by 0.2 clear of every obstacle and shore.
	std::vector<NavInputPolygon> wallsIn(const Country& country) {
		std::vector<Box> shores;
		for (const NavInputPolygon& water : country.water) {
			for (std::size_t i = 0; i < water.ring.size(); ++i) {
				shores.push_back(boxOf({water.ring[i], water.ring[(i + 1) % water.ring.size()]}));
			}
		}
		std::mt19937				 random(7);
		std::vector<NavInputPolygon> out;
		while (out.size() < 24) {
			const auto within = [&](std::int64_t reach) {
				return static_cast<std::int64_t>(random() % static_cast<std::uint32_t>(2 * reach)) - reach;
			};
			const std::int64_t	  x = within(2 * kWellInsideMm);
			const std::int64_t	  y = within(kWellInsideMm);
			const NavInputPolygon wall{rectangle({x, y}, {x + 8'000, y + 200}), true, kWall};
			const Box			  box = boxOf(wall.ring);
			const auto			  isNear = [&](const Box& other) {
				   return box.isNear(other, 200);
			};
			if (std::ranges::none_of(country.obstacleBoxes, isNear) && std::ranges::none_of(shores, isNear)) {
				out.push_back(wall);
			}
		}
		return out;
	}

	void BM_PatchWall(benchmark::State& state, Ground ground, Edit timed) {
		const Country country = countryOf(3);
		Built built = ground == Ground::Walked ? meshWalked(state, country, walkThrough(country)) : build(state, country);
		timeEdits(state, built.mesh, wallsIn(country), {}, timed);
	}

	// Pairs of spots a given way apart with a route between them.
	struct Trip {
		Vec2i64 from;
		Vec2i64 to;
	};
	const std::vector<Trip>& tripsOf(benchmark::State& state, const Country& country, std::int64_t fewestMeters, std::int64_t mostMeters) {
		static std::vector<std::pair<std::int64_t, std::vector<Trip>>> known;
		for (const auto& [meters, trips] : known) {
			if (meters == fewestMeters) {
				return trips;
			}
		}
		const Built built = build(state, country);
		std::mt19937	   random(91);
		const auto		   spot = [&] {
			const auto along = [&] {
				return static_cast<std::int64_t>(random() % static_cast<std::uint32_t>(country.half * 2)) - country.half;
			};
			const std::int64_t x = along();
			return Vec2i64{x, along()};
		};
		std::vector<Trip> trips;
		while (trips.size() < 64) {
			const Vec2i64 from = spot();
			const Vec2i64 to = spot();
			const double  far = std::hypot(static_cast<double>(to.x - from.x), static_cast<double>(to.y - from.y)) / 1000.0;
			if (far < static_cast<double>(fewestMeters) || far > static_cast<double>(mostMeters)) {
				continue;
			}
			const auto route = pathThrough(built.mesh.view(), placeOf(from), placeOf(to), kAgentRadiusMm);
			if (route.reachable) {
				trips.push_back({.from = from, .to = to});
			}
		}
		return known.emplace_back(fewestMeters, std::move(trips)).second;
	}

	void BM_Route(benchmark::State& state, std::int64_t fewestMeters, std::int64_t mostMeters) {
		const Country													   country = countryOf(4);
		const std::vector<Trip>&										   trips = tripsOf(state, country, fewestMeters, mostMeters);
		const Built												   built = build(state, country);
		const auto														   view = built.mesh.view();
		std::vector<std::pair<Place, Place>> ends;
		std::int64_t													   nodes = 0;
		for (const Trip& trip : trips) {
			ends.emplace_back(placeOf(trip.from), placeOf(trip.to));
			const auto route = pathThrough(view, ends.back().first, ends.back().second, kAgentRadiusMm);
			nodes += route.nodesExpanded;
		}
		for (auto _ : state) {
			const double seconds = secondsOf([&] {
				for (const auto& [from, to] : ends) {
					benchmark::DoNotOptimize(pathThrough(view, from, to, kAgentRadiusMm));
				}
			});
			state.SetIterationTime(seconds / static_cast<double>(ends.size()));
		}
		state.counters["nodes"] = static_cast<double>(nodes) / static_cast<double>(ends.size());
	}

	// Bytes in use on the program's heap, its blocks' own overhead left out.
	std::optional<std::int64_t> heapBytes() {
#ifdef _WIN32
		_HEAPINFO	 entry{};
		std::int64_t out = 0;
		int			 status = _heapwalk(&entry);
		for (; status == _HEAPOK; status = _heapwalk(&entry)) {
			out += entry._useflag == _USEDENTRY ? static_cast<std::int64_t>(entry._size) : 0;
		}
		return status == _HEAPEND ? std::optional(out) : std::nullopt;
#else
		return std::nullopt;
#endif
	}

	// What 10,000 placed obstacles add to a mesh that has the ground and water they stand on, 32 to a patch, the most the game
	// puts in at a time.
	void BM_ObstacleMemory(benchmark::State& state) {
		constexpr std::size_t			  kBatch = 32;
		const Country					  country = countryOf(4);
		std::vector<PatchEdits> batches;
		for (std::size_t from = 0; from < country.obstacles.size(); from += kBatch) {
			const auto first = country.obstacles.begin() + static_cast<std::ptrdiff_t>(from);
			const auto count = static_cast<std::ptrdiff_t>(std::min(kBatch, country.obstacles.size() - from));
			batches.push_back(adding({first, first + count}));
		}
		std::vector<NavInputPolygon> base{country.ground};
		base.insert(base.end(), country.water.begin(), country.water.end());
		const auto baseEdits = adding(base);
		for (auto _ : state) {
			PatchableMesh mesh(earth());
			patch(state, mesh, baseEdits);
			const std::int32_t				  trianglesBefore = mesh.liveTriangleCount();
			const std::optional<std::int64_t> before = heapBytes();
			for (const auto& batch : batches) {
				patch(state, mesh, batch);
			}
			const std::optional<std::int64_t> after = heapBytes();
			if (!before || !after) {
				state.SkipWithMessage("the heap can't be read here");
				return;
			}
			const auto count = static_cast<double>(country.obstacles.size());
			state.counters["obstacles"] = count;
			state.counters["bytesPerObstacle"] = static_cast<double>(*after - *before) / count;
			state.counters["trianglesPerObstacle"] = static_cast<double>(mesh.liveTriangleCount() - trianglesBefore) / count;
		}
	}

} // namespace

BENCHMARK_CAPTURE(BM_CutAndTriangulate, full, true)->Unit(benchmark::kMillisecond);
BENCHMARK_CAPTURE(BM_CutAndTriangulate, terrainOnly, false)->Unit(benchmark::kMillisecond);

BENCHMARK(BM_MeshBuild)->UseManualTime()->Unit(benchmark::kMillisecond);
BENCHMARK(BM_MeshGrows)->UseManualTime()->Iterations(2)->Unit(benchmark::kMicrosecond);

#define ROW(bench, row, ...) \
	BENCHMARK_CAPTURE(bench, row, __VA_ARGS__)->UseManualTime()->MinTime(0.05)->Unit(benchmark::kMicrosecond)
ROW(BM_PatchObstacle, add, Ground::Walked, Edit::Add);
ROW(BM_PatchObstacle, remove, Ground::Walked, Edit::Remove);
ROW(BM_PatchObstacle, squareAdd, Ground::Square, Edit::Add);
ROW(BM_PatchObstacle, squareRemove, Ground::Square, Edit::Remove);
ROW(BM_PatchWall, add, Ground::Walked, Edit::Add);
ROW(BM_PatchWall, remove, Ground::Walked, Edit::Remove);
ROW(BM_Route, near, 20, 100);
ROW(BM_Route, far, 300, 450);
#undef ROW

BENCHMARK(BM_ObstacleMemory)->Iterations(1)->Unit(benchmark::kMillisecond);
