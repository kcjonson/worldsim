#include "SeaPatch.h"

#include "EdgeTrace.h"
#include "MeshStrips.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <unordered_map>
#include <utility>

namespace world::globe {

	using geometry::globe::GroundPatch;
	using geometry::globe::Place;

	GroundPatch seaPatch(const GroundMesh& mesh, const MeshWindow& window, const std::vector<float>& meters) {
		constexpr double		  kFlatMeters = 0.004;
		constexpr std::uint8_t	  kLand = 0;
		constexpr std::uint8_t	  kSea = 1;
		std::vector<std::uint8_t> here(window.size());
		std::vector<float>		  toEdge(window.size());
		for (std::size_t number = 0; number < window.size(); ++number) {
			here[number] = meters[number] >= 0.0F ? kSea : kLand;
			toEdge[number] = std::abs(meters[number]);
		}
		const std::vector<GroundMesh::StripArgs> strips = stripsOf(window);
		const EdgeTrace							 trace =
			traceEdges({.mesh = mesh, .window = window, .strips = strips, .here = here, .toEdge = toEdge, .flatMeters = kFlatMeters});

		std::vector<std::pair<Place, Place>> links;
		const auto							 add = [&](const Place& from, const Place& to) {
			  if (from != to) {
				  links.emplace_back(from, to);
			  }
		};
		const auto placeOf = [&](const glm::dvec3& spot) {
			return placeToward(mesh.planet(), spot);
		};
		for (const EdgeTrace::Piece& piece : trace.pieces) {
			trace.eachLink(piece, [&](const glm::dvec3& from, const glm::dvec3& to) { add(placeOf(from), placeOf(to)); });
		}

		std::unordered_map<std::uint64_t, std::uint32_t> crossings;
		for (std::uint32_t i = 0; i < trace.crossings.size(); ++i) {
			crossings.emplace((std::uint64_t{trace.crossings[i].low} << 32U) | trace.crossings[i].high, i);
		}
		std::vector<MeshPoint> points;
		points.reserve(window.size());
		for (std::int64_t row = window.firstRow(); row <= window.lastRow(); ++row) {
			window.eachIn(row, [&](std::int64_t index, double, std::size_t) { points.push_back({.row = row, .index = index}); });
		}
		for (const auto& [from, to] : outlineOf(window, strips)) {
			if (here[from] == kLand && here[to] == kLand) {
				continue;
			}
			if (here[from] == here[to]) {
				add(mesh.place(points[from]), mesh.place(points[to]));
				continue;
			}
			const std::uint64_t edge = (std::uint64_t{std::min(from, to)} << 32U) | std::max(from, to);
			const Place			shore = placeOf(trace.crossings[crossings.at(edge)].spot);
			if (here[from] == kSea) {
				add(mesh.place(points[from]), shore);
			} else {
				add(shore, mesh.place(points[to]));
			}
		}

		// As many links arrive at a place as leave it, so any walk along them ends where it began.
		std::unordered_multimap<Place, std::size_t> leaving;
		for (std::size_t i = 0; i < links.size(); ++i) {
			leaving.emplace(links[i].first, i);
		}
		GroundPatch out;
		while (!leaving.empty()) {
			std::vector<Place> loop;
			auto			   next = leaving.begin();
			const Place		   start = next->first;
			do {
				loop.push_back(next->first);
				const Place to = links[next->second].second;
				leaving.erase(next);
				next = to == start ? leaving.end() : leaving.find(to);
			} while (next != leaving.end());
			out.loops.push_back(std::move(loop));
		}
		return out;
	}

} // namespace world::globe
