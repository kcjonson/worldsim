#include "Walls.h"

#include "CountryMap.h"

#include <glm/geometric.hpp>
#include <glm/vec2.hpp>

#include <algorithm>
#include <cmath>
#include <optional>
#include <stdexcept>
#include <utility>
#include <vector>

namespace prototype {

	using geometry::globe::NavOutline;
	using nav::globe::Obstacle;

	namespace {

		constexpr double kHalfWay = 70.0; // from where the chunks meet to each end of the way

		struct MovingWall {
			double							 along;	  // from where the chunks meet
			double							 side;	  // the one its short end is on
			std::array<double, kWallStages> reaches; // of the short end, by stage
		};
		// Chosen by trying many, for the lengths they give to be 2 m apart at least.
		constexpr std::array<MovingWall, 2> kWalls{{{-45.0, -1.0, {11.0, 26.0, 21.0, 9.0}}, {25.0, 1.0, {26.0, 20.0, 11.0, 16.0}}}};
		constexpr double					kLongerMeters = 10.0; // the other end
		constexpr double					kHalfThickMeters = 0.15;
		constexpr double					kPostsApartMeters = 3.0;
		constexpr double					kPostsReachMeters = 33.0;
		constexpr double					kPostHalfMeters = 0.1;

		// Where the way from one chunk's middle to another's leaves the first.
		std::optional<glm::dvec2> meeting(const CountryMap& map, std::int32_t from, std::int32_t to) {
			const auto middleOf = [&](std::int32_t chunk) { return map.frame().toMeters(map.country().chunks[static_cast<std::size_t>(chunk)].middle); };
			const glm::dvec2 begin = middleOf(from);
			const glm::dvec2 way = middleOf(to) - begin;
			constexpr int	 kSteps = 2000;
			for (int step = 0; step <= kSteps; ++step) {
				const glm::dvec2   at = begin + way * (static_cast<double>(step) / kSteps);
				const std::int32_t chunk = map.chunkAt(map.frame().toPlace(at));
				if (chunk != from) {
					return chunk == to ? std::optional(at) : std::nullopt;
				}
			}
			return std::nullopt;
		}

	} // namespace

	void addWalls(Country& country) {
		country.buildings.clear();
		const auto		 planted = std::ranges::find_if(country.chunks, [](const CountryChunk& each) { return !each.obstacles.empty(); });
		const Obstacle	 pattern = planted->obstacles.front(); // for what else a plant's outline says of itself
		const CountryMap map(country);
		std::vector<std::pair<std::int32_t, Obstacle>> posts; // with their chunks
		const auto		 count = static_cast<std::int32_t>(country.chunks.size());
		for (std::int32_t from = 0; from < count; ++from) {
			for (std::int32_t to = 0; to < count; ++to) {
				const auto middle = from == to ? std::nullopt : meeting(map, from, to);
				if (!middle || glm::length(*middle) > country.walkMeters - kHalfWay - kLongerMeters) {
					continue;
				}
				const auto middleOf = [&](std::int32_t chunk) { return map.frame().toMeters(country.chunks[static_cast<std::size_t>(chunk)].middle); };
				const glm::dvec2 along = glm::normalize(middleOf(to) - middleOf(from));
				const glm::dvec2 across(-along.y, along.x);
				const glm::dvec2 start = *middle - along * kHalfWay;
				const glm::dvec2 goal = *middle + along * kHalfWay;
				if (!map.isClear(start, 1.0) || !map.isClear(goal, 1.0) || map.chunkAt(map.frame().toPlace(start)) != from ||
					map.chunkAt(map.frame().toPlace(goal)) != to) {
					continue;
				}
				std::vector<Building> buildings;
				std::int64_t		  nextWall = 900'001;
				for (const MovingWall& wall : kWalls) {
					const glm::dvec2 at = *middle + along * wall.along;
					Building		 building{.middle = map.frame().toPlace(at)};
					// All that any stage of it would stand on.
					map.eachObstacleNear(at, 40.0, [&](const Obstacle& each) {
						const glm::dvec2 gap = map.frame().toMeters(each.key.place) - at;
						if (std::abs(glm::dot(gap, along)) < 1.5 && std::abs(glm::dot(gap, across)) < 34.0) {
							building.cleared.push_back(each.key);
						}
					});
					for (const double reach : wall.reaches) {
						NavOutline outline{.ring = {}, .blocked = true, .provenanceId = nextWall++};
						const double shortEnd = wall.side * reach;
						const double longEnd = -wall.side * (reach + kLongerMeters);
						for (const auto& [end, thick] : {std::pair{shortEnd, -1.0}, std::pair{longEnd, -1.0}, std::pair{longEnd, 1.0}, std::pair{shortEnd, 1.0}}) {
							outline.ring.push_back(map.frame().toPlace(at + across * end + along * (thick * kHalfThickMeters)));
						}
						building.stages.push_back({.walls = {std::move(outline)}, .doors = {}});
					}
					for (double off = -kPostsReachMeters; off <= kPostsReachMeters; off += kPostsApartMeters) {
						const glm::dvec2 spot = at + across * off;
						Obstacle		 post = pattern;
						post.key.place = map.frame().toPlace(spot);
						post.outline.ring.clear();
						for (const glm::dvec2& corner : {glm::dvec2(-1.0, -1.0), glm::dvec2(1.0, -1.0), glm::dvec2(1.0, 1.0), glm::dvec2(-1.0, 1.0)}) {
							post.outline.ring.push_back(map.frame().toPlace(spot + corner * kPostHalfMeters));
						}
						building.cleared.push_back(post.key);
						posts.emplace_back(map.chunkAt(post.key.place), std::move(post));
					}
					buildings.push_back(std::move(building));
				}
				for (auto& [chunk, post] : posts) {
					country.chunks[static_cast<std::size_t>(chunk)].obstacles.push_back(std::move(post));
				}
				for (CountryChunk& chunk : country.chunks) {
					std::ranges::sort(chunk.obstacles, {}, &Obstacle::key);
				}
				country.crossing = {map.frame().toPlace(start), map.frame().toPlace(goal)};
				country.buildings = std::move(buildings);
				return;
			}
		}
		throw std::runtime_error("no room for the walls");
	}

} // namespace prototype
