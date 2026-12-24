#include "NavOutlines.h"

#include "../NavInputBuilder.h"

#include <core/Vec2i64.h>
#include <globe/Frame.h>
#include <globe/WaterOutline.h>
#include <nav/LimitPolygon.h>

#include <algorithm>
#include <cmath>
#include <utility>

namespace nav::globe {

	using geometry::globe::NavOutline;
	using geometry::globe::PatchableMesh;
	using geometry::globe::Place;
	using geometry::globe::ShoreLink;
	using geometry::globe::WaterOutline;

	namespace {

		constexpr auto kMillimeters = static_cast<double>(geometry::kMillimetersPerMeter);

		std::int64_t millimetersOf(double meters) {
			return std::llround(meters * kMillimeters);
		}

		// The outline's links end to end. As many arrive at a place as leave it, so any walk along them ends where it began.
		std::vector<std::vector<Place>> ringsOf(const WaterOutline& water) {
			std::vector<ShoreLink> links = water.shores;
			links.insert(links.end(), water.coveredBorder.begin(), water.coveredBorder.end());
			std::ranges::sort(links);
			std::vector<bool> isUsed(links.size(), false);
			const auto		  nextFrom = [&](const Place& place) {
				   auto at = static_cast<std::size_t>(std::ranges::lower_bound(links, place, {}, &ShoreLink::from) - links.begin());
				   while (at < links.size() && links[at].from == place && isUsed[at]) {
					   ++at;
				   }
				   return at < links.size() && links[at].from == place ? at : links.size();
			};
			std::vector<std::vector<Place>> rings;
			for (std::size_t first = 0; first < links.size(); ++first) {
				if (isUsed[first]) {
					continue;
				}
				std::vector<Place> ring;
				for (std::size_t at = first; at < links.size(); at = nextFrom(links[at].to)) {
					isUsed[at] = true;
					ring.push_back(links[at].from);
					if (links[at].to == links[first].from) {
						break;
					}
				}
				// Two shores back to back have nothing between them.
				if (ring.size() > 2) {
					rings.push_back(std::move(ring));
				}
			}
			return rings;
		}

	} // namespace

	void appendChunkWater(const world::globe::ChunkGround& ground, std::vector<NavOutline>& out) {
		const bool canWade = !ground.wadedWater.shores.empty() || !ground.wadedWater.coveredBorder.empty();
		for (std::vector<Place>& ring : ringsOf(canWade ? ground.deepWater : ground.water)) {
			out.push_back({.ring = std::move(ring), .blocked = true, .provenanceId = kProvenanceWater, .holeCapable = true});
		}
		for (std::vector<Place>& ring : ringsOf(ground.wadedWater)) {
			out.push_back({.ring = std::move(ring), .blocked = true, .provenanceId = kProvenanceFord, .coverOnly = true});
		}
	}

	bool isInFord(const PatchableMesh& mesh, std::int32_t triangle) {
		return std::ranges::count_if(
				   mesh.cover(triangle),
				   [&](geometry::nav::RingId ring) {
					   return ring != geometry::nav::kGroundToken && mesh.outline(ring).provenanceId == kProvenanceFord;
				   }
			   ) % 2 ==
			   1;
	}

	NavOutline groundRound(const geometry::globe::Planet& planet, const Place& centre, double meters) {
		const geometry::globe::Frame frame(planet, centre);
		NavOutline					 out{.ring = {}, .blocked = false, .provenanceId = kProvenanceBorder};
		for (const geometry::Vec2i64& corner : geometry::nav::limitPolygon({0, 0}, millimetersOf(meters))) {
			out.ring.push_back(frame.toPlace(corner));
		}
		return out;
	}

	double reachOfGroundRound(double meters) {
		return static_cast<double>(geometry::nav::limitCircumradius(millimetersOf(meters))) / kMillimeters;
	}

} // namespace nav::globe
