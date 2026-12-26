// The route queue: colonists who all ask at once within 70 m of each other, as in
// NavigationSystem.bench.cpp's BM_OrderToFirstStep, on the running game's ground (nav/NavMeshDumpRings.test.h), three
// tiles by three. A row's time is all the queue's work from the first request to the last answer, ticks between left out.

#include "RouteQueue.h"

#include <globe/Frame.h>
#include <globe/PatchableMesh.h>
#include <nav/NavMeshDumpRings.test.h>

#include <benchmark/benchmark.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <optional>
#include <random>
#include <vector>

namespace {

	namespace globe = geometry::globe;
	using geometry::Vec2i64;

	constexpr std::int64_t kTile = 128'000;
	constexpr std::int64_t kTiles = 3;
	constexpr std::int64_t kRadius = 300;

	std::vector<geometry::nav::NavInputPolygon> country() {
		const auto& dump = geometry::nav::testdata::controlDump();
		Vec2i64		corner = dump.front().ring.front();
		for (const Vec2i64& at : dump.front().ring) {
			corner = {std::min(corner.x, at.x), std::min(corner.y, at.y)};
		}
		const std::int64_t				   side = kTile * kTiles;
		std::vector<geometry::nav::NavInputPolygon> out{{.ring = {{0, 0}, {side, 0}, {side, side}, {0, side}}, .provenanceId = -3}};
		for (std::int64_t tile = 0; tile < kTiles * kTiles; ++tile) {
			const Vec2i64 by = Vec2i64{tile % kTiles * kTile, tile / kTiles * kTile} - corner;
			for (std::size_t at = 1; at < dump.size(); ++at) {
				const auto& ring = dump[at];
				out.push_back(
					{.ring = ring.ring, .blocked = ring.blocked, .provenanceId = ring.provenanceId, .holeCapable = ring.holeCapable}
				);
				for (Vec2i64& place : out.back().ring) {
					place = place + by;
				}
			}
		}
		return out;
	}

	struct MeshedCountry {
		globe::Planet		   planet{6'371'000'000};
		globe::Frame		   frame{planet, globe::placeAtLatitudeLongitude(planet, 45.0, 10.0)};
		globe::PatchableMesh   mesh{planet};
		::nav::globe::RouteQueue queue;

		MeshedCountry() {
			globe::PatchEdits edits;
			for (const geometry::nav::NavInputPolygon& written : country()) {
				globe::NavOutline outline{
					.ring = {}, .blocked = written.blocked, .provenanceId = written.provenanceId, .holeCapable = written.holeCapable
				};
				for (const Vec2i64& corner : written.ring) {
					outline.ring.push_back(frame.toPlace(corner));
				}
				edits.adds.push_back(std::move(outline));
			}
			mesh.applyPatch(edits);
			mesh.refreshWidths();
		}
		nav::RouteTicket ask(const Vec2i64& from, const Vec2i64& to) {
			const std::array goal{frame.toPlace(to)};
			return queue.request(
				mesh, {.start = frame.toPlace(from), .goals = goal, .radiusMillimeters = kRadius}, [](const globe::Place&) { return false; }
			);
		}
		void tick() {
			if (queue.admit()) {
				queue.runSlice(mesh.view());
			}
		}
		std::optional<double> take(nav::RouteTicket ticket) {
			const auto answer = queue.take(ticket);
			return answer ? std::optional(answer->lengthMeters) : std::nullopt;
		}
	};

	struct Trip {
		Vec2i64 from;
		Vec2i64 to;
	};

	// Each with a route.
	const std::vector<Trip>& trips() {
		static const std::vector<Trip> found = [] {
			MeshedCountry	  country;
			std::mt19937	  random(7);
			std::vector<Trip> out;
			const auto		  spot = [&] {
				   const std::int64_t x = static_cast<std::int64_t>(random() % 70'000U) + kTile * kTiles / 2 - 35'000;
				   return Vec2i64{x, static_cast<std::int64_t>(random() % 70'000U) + kTile * kTiles / 2 - 35'000};
			};
			while (out.size() < 400) {
				Trip trip{.from = spot(), .to = {}};
				trip.to = spot();
				const nav::RouteTicket ticket = country.ask(trip.from, trip.to);
				std::optional<double>  meters = country.take(ticket);
				while (!meters) {
					country.tick();
					meters = country.take(ticket);
				}
				if (*meters > 0.0) {
					out.push_back(trip);
				}
			}
			return out;
		}();
		return found;
	}

	void BM_AskedAtOnce(benchmark::State& state) {
		static MeshedCountry country;
		const auto	asked = static_cast<std::size_t>(state.range(0));
		std::size_t next = 0;
		double		ticks = 0.0;
		double		meters = 0.0;
		for (auto _ : state) {
			const auto					  start = std::chrono::steady_clock::now();
			std::vector<nav::RouteTicket> open;
			for (std::size_t at = 0; at < asked; ++at) {
				const Trip& trip = trips()[next++ % trips().size()];
				open.push_back(country.ask(trip.from, trip.to));
			}
			while (!open.empty()) {
				country.tick();
				++ticks;
				std::erase_if(open, [&](nav::RouteTicket ticket) {
					const std::optional<double> length = country.take(ticket);
					meters += length.value_or(0.0);
					return length.has_value();
				});
			}
			state.SetIterationTime(std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count());
		}
		state.counters["ticks"] = ticks / static_cast<double>(state.iterations());
		state.counters["metersEach"] = meters / static_cast<double>(state.iterations()) / static_cast<double>(asked);
	}

} // namespace

BENCHMARK(BM_AskedAtOnce)->Arg(1)->Arg(20)->Iterations(400)->UseManualTime()->Unit(benchmark::kMicrosecond);
