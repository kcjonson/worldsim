#include "Pens.h"

#include "CountryMap.h"

#include <glm/geometric.hpp>
#include <glm/vec2.hpp>

#include <algorithm>
#include <array>
#include <random>
#include <utility>

namespace prototype {

	using geometry::globe::Frame;
	using geometry::globe::Place;
	using nav::globe::Obstacle;

	namespace {

		struct Wall {
			glm::dvec2 middle;
			glm::dvec2 half;
		};
		// 1.6 m across inside, with a slit of 0.4 m to the west.
		constexpr std::array<Wall, 5> kWalls{{
			{{0.0, 0.95}, {1.1, 0.15}},
			{{0.0, -0.95}, {1.1, 0.15}},
			{{0.95, 0.0}, {0.15, 0.85}},
			{{-0.95, 0.525}, {0.15, 0.325}},
			{{-0.95, -0.525}, {0.15, 0.325}},
		}};
		constexpr double kReachMeters = 1.2;

	} // namespace

	void addPens(Country& country) {
		std::vector<glm::dvec2> sites;
		{
			const CountryMap map(country);
			std::mt19937	 random(60);
			const auto		 within = [&random](double meters) { return (random() * 0x1.0p-32 * 2.0 - 1.0) * meters; };
			constexpr double kApart = 60.0;
			const int		 across = static_cast<int>(country.walkMeters / kApart);
			for (int y = -across; y <= across; ++y) {
				for (int x = -across; x <= across; ++x) {
					for (int tries = 0; tries < 20; ++tries) {
						const glm::dvec2   site = glm::dvec2(x, y) * kApart + glm::dvec2(within(25.0), within(25.0));
						const std::int32_t chunk = map.chunkAt(map.frame().toPlace(site));
						if (glm::length(site) < country.walkMeters && chunk >= 0 && country.chunks[static_cast<std::size_t>(chunk)].hasObstacles &&
							map.isClear(site, 2.0)) {
							sites.push_back(site);
							break;
						}
					}
				}
			}
		}

		// Any plant's outline, for what else it says of itself.
		const auto			 planted = std::ranges::find_if(country.chunks, [](const CountryChunk& each) { return !each.obstacles.empty(); });
		const Obstacle		 pattern = planted->obstacles.front();
		const Frame			 frame(country.planet, country.centre);
		std::vector<std::vector<Obstacle>> added(country.chunks.size());
		{
			const CountryMap map(country);
			for (const glm::dvec2& site : sites) {
				country.pens.push_back(frame.toPlace(site));
				for (const Wall& wall : kWalls) {
					Obstacle piece = pattern;
					piece.key.place = frame.toPlace(site + wall.middle);
					piece.outline.ring.clear();
					for (const glm::dvec2& corner : {glm::dvec2(-1.0, -1.0), glm::dvec2(1.0, -1.0), glm::dvec2(1.0, 1.0), glm::dvec2(-1.0, 1.0)}) {
						piece.outline.ring.push_back(frame.toPlace(site + wall.middle + corner * wall.half));
					}
					added[static_cast<std::size_t>(map.chunkAt(piece.key.place))].push_back(std::move(piece));
				}
			}
		}
		for (std::size_t chunk = 0; chunk < added.size(); ++chunk) {
			std::vector<Obstacle>& all = country.chunks[chunk].obstacles;
			std::ranges::move(added[chunk], std::back_inserter(all));
			std::ranges::sort(all, {}, &Obstacle::key);
		}
		country.obstacleReachMeters = std::max(country.obstacleReachMeters, kReachMeters);
	}

} // namespace prototype
