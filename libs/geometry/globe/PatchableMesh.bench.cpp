// The round planet's nav mesh against today's flat one, on the same outlines and the same questions
// (docs/technical/world-coordinates.md section 13.1, steps 3 and 6). Every row comes twice, `today` and `round`.
//
// The outlines are controlDump (nav/NavMeshDumpRings.test.h), 128 m of the running game with its water and 639 placed
// obstacles, laid side by side where a case needs more ground. The flat mesh gets them on the Earth's sheet, as the game
// does. The round one gets the same millimetres as places, through a Frame at 45 degrees north.
//
// A patch's time is that of applyPatch and refreshWidths, which is what the game's worker does before anyone may walk.

#include "PatchableMesh.h"
#include "Arrangement.h"
#include "ConstrainedDelaunay.h"
#include "Frame.h"
#include "PathQuery.h"

#include "../arrangement/Arrangement.h"
#include "../nav/LimitPolygon.h"
#include "../nav/NavMeshDumpRings.test.h"
#include "../nav/PatchableMesh.h"
#include "../nav/PathQuery.h"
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

	struct Today {
		using Mesh = geometry::nav::PatchableMesh;
		using Edits = geometry::nav::PatchEdits;
		using Point = Vec2i64;

		static constexpr std::int64_t kEarthPeriodMm = std::int64_t{55'296} * 512'000;
		static constexpr Vec2i64	  kShift{1'000'000'000, 1'000'000'000}; // clear of the sheet's seam

		static Mesh			   mesh() { return Mesh({.periodMm = kEarthPeriodMm}); }
		static Vec2i64		   point(const Vec2i64& at) { return at + kShift; }
		static NavInputPolygon outline(NavInputPolygon written) {
			for (Vec2i64& corner : written.ring) {
				corner = point(corner);
			}
			return written;
		}
		static bool refused(const geometry::nav::PatchReport& report) { return report.refusedRings != 0; }
	};

	struct Round {
		using Mesh = geometry::globe::PatchableMesh;
		using Edits = geometry::globe::PatchEdits;
		using Point = geometry::globe::Place;

		static const geometry::globe::Planet& planet() {
			static const auto earth = geometry::globe::Planet::ofRadiusMeters(6'371'000.0);
			return earth;
		}
		static Mesh	 mesh() { return Mesh(planet()); }
		static Point point(const Vec2i64& at) {
			static const geometry::globe::Frame frame(planet(), geometry::globe::placeAtLatitudeLongitude(planet(), 45.0, 10.0));
			return frame.toPlace(at);
		}
		static geometry::globe::NavOutline outline(const NavInputPolygon& written) {
			geometry::globe::NavOutline out{
				.ring = {},
				.blocked = written.blocked,
				.provenanceId = written.provenanceId,
				.openingId = written.openingId,
				.holeCapable = written.holeCapable,
			};
			for (const Vec2i64& corner : written.ring) {
				out.ring.push_back(point(corner));
			}
			return out;
		}
		static bool refused(const geometry::globe::PatchReport& report) { return report.refused != 0; }
	};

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

	template <typename Side>
	typename Side::Edits adding(const std::vector<NavInputPolygon>& outlines) {
		typename Side::Edits out;
		for (const NavInputPolygon& outline : outlines) {
			out.adds.push_back(Side::outline(outline));
		}
		return out;
	}

	// Seconds for a patch and its widths. A patch that was refused or changed nothing fails the row.
	template <typename Side>
	double
	patch(benchmark::State& state, typename Side::Mesh& mesh, const typename Side::Edits& edits, std::vector<RingId>* added = nullptr) {
		bool		 isDone = true;
		const double seconds = secondsOf([&] {
			auto report = mesh.applyPatch(edits);
			mesh.refreshWidths();
			isDone = !Side::refused(report) && !report.changes.empty();
			if (added != nullptr) {
				*added = std::move(report.added);
			}
		});
		if (!isDone) {
			state.SkipWithError("a patch was refused or changed nothing");
		}
		return seconds;
	}

	template <typename Side>
	struct Built {
		typename Side::Mesh mesh = Side::mesh();
		std::vector<RingId> obstacles; // the ids of the country's
	};

	template <typename Side>
	Built<Side> build(benchmark::State& state, const Country& country) {
		std::vector<NavInputPolygon> all{country.ground};
		all.insert(all.end(), country.water.begin(), country.water.end());
		const auto first = static_cast<std::ptrdiff_t>(all.size());
		all.insert(all.end(), country.obstacles.begin(), country.obstacles.end());
		Built<Side>			out;
		std::vector<RingId> added;
		patch<Side>(state, out.mesh, adding<Side>(all), &added);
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

	void BM_CutAndTriangulate_today(benchmark::State& state, bool withObstacles) {
		std::vector<geometry::InputSegment> lines;
		for (const NavInputPolygon& written : controlOutlines(withObstacles)) {
			const NavInputPolygon outline = Today::outline(written);
			for (std::size_t i = 0; i < outline.ring.size(); ++i) {
				lines.push_back({outline.ring[i], outline.ring[(i + 1) % outline.ring.size()], outline.provenanceId});
			}
		}
		std::size_t vertices = 0;
		std::size_t triangles = 0;
		for (auto _ : state) {
			const geometry::Arrangement			cut = geometry::buildArrangement(lines);
			const geometry::ConstrainedDelaunay out = geometry::buildConstrainedDelaunay(cut.vertices, constraintsOf(cut.edges));
			vertices = cut.vertices.size();
			triangles = out.triangles.size();
			benchmark::DoNotOptimize(out.triangles.data());
		}
		reportCut(state, vertices, triangles);
	}

	void BM_CutAndTriangulate_round(benchmark::State& state, bool withObstacles) {
		std::vector<geometry::globe::GroundLine> lines;
		for (const NavInputPolygon& written : controlOutlines(withObstacles)) {
			const geometry::globe::NavOutline outline = Round::outline(written);
			for (std::size_t i = 0; i < outline.ring.size(); ++i) {
				lines.push_back({outline.ring[i], outline.ring[(i + 1) % outline.ring.size()], outline.provenanceId});
			}
		}
		std::size_t vertices = 0;
		std::size_t triangles = 0;
		for (auto _ : state) {
			const geometry::globe::Arrangement	cut = geometry::globe::buildArrangement(Round::planet(), lines);
			geometry::CdtWorkspace				workspace;
			geometry::globe::PlaceTriangulation out;
			geometry::globe::buildConstrainedDelaunay(Round::planet(), cut.vertices, constraintsOf(cut.edges), workspace, out);
			vertices = cut.vertices.size();
			triangles = out.triangles.size();
			benchmark::DoNotOptimize(out.triangles.data());
		}
		reportCut(state, vertices, triangles);
	}

	// ---- Step 6 ----

	// 128 m of ground in one patch.
	template <typename Side>
	void BM_MeshBuild(benchmark::State& state) {
		const auto	 edits = adding<Side>(controlOutlines(true));
		std::int32_t triangles = 0;
		for (auto _ : state) {
			auto mesh = Side::mesh();
			state.SetIterationTime(patch<Side>(state, mesh, edits));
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
	template <typename Side>
	Built<Side> meshWalked(benchmark::State& state, const Country& country, const Walk& walk, std::vector<double>* times = nullptr) {
		std::vector<typename Side::Edits> edits;
		for (const std::vector<NavInputPolygon>& step : walk.steps) {
			edits.push_back(adding<Side>(step));
		}
		Built<Side> out;
		out.mesh.applyPatch(adding<Side>(country.water));
		for (const typename Side::Edits& step : edits) {
			std::vector<RingId> added;
			const double		seconds = patch<Side>(state, out.mesh, step, &added);
			out.obstacles.insert(out.obstacles.end(), added.begin(), added.end() - 1);
			if (times != nullptr && &step != &edits.front()) {
				times->push_back(seconds);
			}
		}
		return out;
	}

	template <typename Side>
	void BM_MeshGrows(benchmark::State& state) {
		const Country		country = countryOf(3);
		const Walk			walk = walkThrough(country);
		std::vector<double> all;
		std::int32_t		triangles = 0;
		for (auto _ : state) {
			std::vector<double> times;
			triangles = meshWalked<Side>(state, country, walk, &times).mesh.liveTriangleCount();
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
	template <typename Side>
	void timeEdits(
		benchmark::State&					state,
		typename Side::Mesh&				mesh,
		const std::vector<NavInputPolygon>& outlines,
		std::vector<RingId>					ids,
		Edit								timed
	) {
		std::vector<typename Side::Edits> adds;
		for (const NavInputPolygon& outline : outlines) {
			adds.push_back(adding<Side>({outline}));
		}
		const bool startsIn = !ids.empty();
		ids.resize(outlines.size(), geometry::nav::kNoRing);
		for (auto _ : state) {
			double seconds = 0.0;
			for (std::size_t i = 0; i < outlines.size(); ++i) {
				const auto add = [&] {
					std::vector<RingId> added;
					const double		taken = patch<Side>(state, mesh, adds[i], &added);
					ids[i] = added.front();
					return taken;
				};
				const auto remove = [&] {
					typename Side::Edits edits;
					edits.removes.push_back(ids[i]);
					return patch<Side>(state, mesh, edits);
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
	template <typename Side>
	void BM_PatchObstacle(benchmark::State& state, Ground ground, Edit timed) {
		const Country country = countryOf(3);
		const Walk	  walk = walkThrough(country);
		Built<Side>	  built = ground == Ground::Walked ? meshWalked<Side>(state, country, walk) : build<Side>(state, country);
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
		timeEdits<Side>(state, built.mesh, chosen, std::move(ids), timed);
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

	template <typename Side>
	void BM_PatchWall(benchmark::State& state, Ground ground, Edit timed) {
		const Country country = countryOf(3);
		Built<Side> built = ground == Ground::Walked ? meshWalked<Side>(state, country, walkThrough(country)) : build<Side>(state, country);
		timeEdits<Side>(state, built.mesh, wallsIn(country), {}, timed);
	}

	// Pairs of spots a given way apart that today's mesh has a route between.
	struct Trip {
		Vec2i64 from;
		Vec2i64 to;
		double	cost = 0.0;
	};
	const std::vector<Trip>& tripsOf(benchmark::State& state, const Country& country, std::int64_t fewestMeters, std::int64_t mostMeters) {
		static std::vector<std::pair<std::int64_t, std::vector<Trip>>> known;
		for (const auto& [meters, trips] : known) {
			if (meters == fewestMeters) {
				return trips;
			}
		}
		const Built<Today> built = build<Today>(state, country);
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
			const auto route = pathThrough(built.mesh.view(), Today::point(from), Today::point(to), kAgentRadiusMm);
			if (route.reachable) {
				trips.push_back({.from = from, .to = to, .cost = route.cost});
			}
		}
		return known.emplace_back(fewestMeters, std::move(trips)).second;
	}

	template <typename Side>
	void BM_Route(benchmark::State& state, std::int64_t fewestMeters, std::int64_t mostMeters) {
		const Country													   country = countryOf(4);
		const std::vector<Trip>&										   trips = tripsOf(state, country, fewestMeters, mostMeters);
		const Built<Side>												   built = build<Side>(state, country);
		const auto														   view = built.mesh.view();
		std::vector<std::pair<typename Side::Point, typename Side::Point>> ends;
		double															   furthestOff = 0.0;
		std::int64_t													   nodes = 0;
		for (const Trip& trip : trips) {
			ends.emplace_back(Side::point(trip.from), Side::point(trip.to));
			const auto route = pathThrough(view, ends.back().first, ends.back().second, kAgentRadiusMm);
			if (!route.reachable) {
				state.SkipWithError("no route where today's mesh has one");
				return;
			}
			nodes += route.nodesExpanded;
			furthestOff = std::max(furthestOff, std::abs(route.cost / trip.cost - 1.0));
		}
		if (furthestOff > 0.01) {
			state.SkipWithError("a route is over 1% longer or shorter than today's");
			return;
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
		state.counters["furthestOffPercent"] = furthestOff * 100.0;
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
	template <typename Side>
	void BM_ObstacleMemory(benchmark::State& state) {
		constexpr std::size_t			  kBatch = 32;
		const Country					  country = countryOf(4);
		std::vector<typename Side::Edits> batches;
		for (std::size_t from = 0; from < country.obstacles.size(); from += kBatch) {
			const auto first = country.obstacles.begin() + static_cast<std::ptrdiff_t>(from);
			const auto count = static_cast<std::ptrdiff_t>(std::min(kBatch, country.obstacles.size() - from));
			batches.push_back(adding<Side>({first, first + count}));
		}
		std::vector<NavInputPolygon> base{country.ground};
		base.insert(base.end(), country.water.begin(), country.water.end());
		const auto baseEdits = adding<Side>(base);
		for (auto _ : state) {
			auto mesh = Side::mesh();
			patch<Side>(state, mesh, baseEdits);
			const std::int32_t				  trianglesBefore = mesh.liveTriangleCount();
			const std::optional<std::int64_t> before = heapBytes();
			for (const auto& batch : batches) {
				patch<Side>(state, mesh, batch);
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

BENCHMARK_CAPTURE(BM_CutAndTriangulate_today, full, true)->Unit(benchmark::kMillisecond);
BENCHMARK_CAPTURE(BM_CutAndTriangulate_round, full, true)->Unit(benchmark::kMillisecond);
BENCHMARK_CAPTURE(BM_CutAndTriangulate_today, terrainOnly, false)->Unit(benchmark::kMillisecond);
BENCHMARK_CAPTURE(BM_CutAndTriangulate_round, terrainOnly, false)->Unit(benchmark::kMillisecond);

BENCHMARK(BM_MeshBuild<Today>)->Name("BM_MeshBuild_today")->UseManualTime()->Unit(benchmark::kMillisecond);
BENCHMARK(BM_MeshBuild<Round>)->Name("BM_MeshBuild_round")->UseManualTime()->Unit(benchmark::kMillisecond);
BENCHMARK(BM_MeshGrows<Today>)->Name("BM_MeshGrows_today")->UseManualTime()->Iterations(2)->Unit(benchmark::kMicrosecond);
BENCHMARK(BM_MeshGrows<Round>)->Name("BM_MeshGrows_round")->UseManualTime()->Iterations(2)->Unit(benchmark::kMicrosecond);

#define SIDES(bench, row, ...)                                                                                                             \
	BENCHMARK_CAPTURE(bench<Today>, row, __VA_ARGS__)                                                                                      \
		->Name(#bench "_" #row "_today")                                                                                                   \
		->UseManualTime()                                                                                                                  \
		->MinTime(0.05)                                                                                                                    \
		->Unit(benchmark::kMicrosecond);                                                                                                   \
	BENCHMARK_CAPTURE(bench<Round>, row, __VA_ARGS__)                                                                                      \
		->Name(#bench "_" #row "_round")                                                                                                   \
		->UseManualTime()                                                                                                                  \
		->MinTime(0.05)                                                                                                                    \
		->Unit(benchmark::kMicrosecond)
SIDES(BM_PatchObstacle, add, Ground::Walked, Edit::Add);
SIDES(BM_PatchObstacle, remove, Ground::Walked, Edit::Remove);
SIDES(BM_PatchObstacle, squareAdd, Ground::Square, Edit::Add);
SIDES(BM_PatchObstacle, squareRemove, Ground::Square, Edit::Remove);
SIDES(BM_PatchWall, add, Ground::Walked, Edit::Add);
SIDES(BM_PatchWall, remove, Ground::Walked, Edit::Remove);
SIDES(BM_Route, near, 20, 100);
SIDES(BM_Route, far, 300, 450);
#undef SIDES

BENCHMARK(BM_ObstacleMemory<Today>)->Name("BM_ObstacleMemory_today")->Iterations(1)->Unit(benchmark::kMillisecond);
BENCHMARK(BM_ObstacleMemory<Round>)->Name("BM_ObstacleMemory_round")->Iterations(1)->Unit(benchmark::kMillisecond);
