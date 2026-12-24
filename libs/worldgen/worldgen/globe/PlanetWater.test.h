#pragma once

#include "PlanetWater.h"

#include "worldgen/data/GeneratedWorld.h"
#include "worldgen/data/PlanetParams.h"
#include "worldgen/data/WorldData.h"
#include "worldgen/sampling/RiverWorld.test.h"

#include <globe/Frame.h>
#include <globe/Place.h>

#include <glm/geometric.hpp>
#include <glm/vec2.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <functional>
#include <memory>
#include <numbers>
#include <queue>
#include <tuple>
#include <vector>

// Small planets with rivers, for the tests of water and landing.

namespace worldgen::globe::testing {

	using geometry::globe::Place;
	using geometry::globe::Planet;

	inline constexpr double kEarthMeters = 6'371'000.0;

	inline glm::dvec3 toward(double latitude, double longitude) {
		const Vec3d direction = SphereGrid::unitVectorFromLatLon(latitude, longitude);
		return {direction.x, direction.y, direction.z};
	}

	inline glm::dvec3 middleOf(const GeneratedWorld& world, TileId tile) {
		const Vec3d middle = world.grid->tileCenter(tile);
		return {middle.x, middle.y, middle.z};
	}

	inline TileId tileAt(const GeneratedWorld& world, double latitude, double longitude) {
		return world.grid->fromLatLon(latitude, longitude);
	}

	inline TileId downstreamOf(const GeneratedWorld& world, TileId tile) {
		std::array<TileId, 6> around{};
		const std::uint32_t	  count = world.grid->neighbors(tile, around);
		return world.data.downhill[tile] < count ? around[world.data.downhill[tile]] : kInvalidTile;
	}

	inline bool isRiver(const GeneratedWorld& world, TileId tile) {
		return (world.data.flags[tile] & kFlagRiver) != 0;
	}

	// Grassland all over, and mild. A radius no real planet has gives small tiles without many of them.
	inline std::shared_ptr<GeneratedWorld> makeGrassland(double radiusMeters, std::uint32_t subdivision) {
		auto world = test_support::grasslandWorld({.subdivision = subdivision, .landLatDeg = 91.0, .landLonDeg = 181.0});
		world->derived.planetRadiusMeters = radiusMeters;
		return world;
	}

	// Rivers of one width that meet nothing: along 0, 45, 60, and 80 degrees, over longitude 180, and past both poles.
	inline std::shared_ptr<GeneratedWorld> makeCrossings(double radiusMeters, float flow) {
		auto world = makeGrassland(radiusMeters, 48);
		for (const double latitude : {0.0, 45.0, 60.0}) {
			test_support::carveRiver(*world, tileAt(*world, latitude, 10.0), tileAt(*world, latitude, 50.0));
		}
		test_support::carveRiver(*world, tileAt(*world, 80.0, 100.0), tileAt(*world, 68.0, 100.0));
		test_support::carveRiver(*world, tileAt(*world, 20.0, 165.0), tileAt(*world, 20.0, -165.0));
		test_support::carveRiver(*world, tileAt(*world, 82.0, -40.0), world->grid->northPole());
		test_support::carveRiver(*world, world->grid->northPole(), tileAt(*world, 66.0, 140.0));
		test_support::carveRiver(*world, tileAt(*world, -82.0, 40.0), world->grid->southPole());
		test_support::carveRiver(*world, world->grid->southPole(), tileAt(*world, -66.0, -80.0));
		for (TileId tile = 0; tile < world->grid->tileCount(); ++tile) {
			world->data.flowAccum[tile] = flow;
		}
		return world;
	}

	// All of the ground drains to a few seas and lakes, by ways that wind and join.
	inline std::shared_ptr<GeneratedWorld> makeDrained(double radiusMeters, std::uint32_t subdivision) {
		auto			  world = makeGrassland(radiusMeters, subdivision);
		const SphereGrid& grid = *world->grid;
		WorldData&		  data = world->data;

		using Step = std::tuple<double, TileId, TileId>; // how far, from which tile, and to which
		std::priority_queue<Step, std::vector<Step>, std::greater<>> waiting;
		for (const auto& [latitude, longitude, flag] :
			 {std::tuple(20.0, 175.0, kFlagOcean),
			  std::tuple(-50.0, 30.0, kFlagOcean),
			  std::tuple(75.0, -60.0, kFlagLake),
			  std::tuple(5.0, -80.0, kFlagLake),
			  std::tuple(-85.0, -120.0, kFlagOcean)}) {
			waiting.emplace(0.0, grid.fromLatLon(latitude, longitude), kInvalidTile);
			const TileId tile = grid.fromLatLon(latitude, longitude);
			data.flags[tile] = flag;
			data.biome[tile] = static_cast<std::uint8_t>(flag == kFlagLake ? Biome::Lake : Biome::Ocean);
			data.elevation[tile] = flag == kFlagLake ? 100.0F : -100.0F;
		}
		std::vector<bool>	isDone(grid.tileCount(), false);
		std::vector<TileId> order;
		while (!waiting.empty()) {
			const auto [far, tile, to] = waiting.top();
			waiting.pop();
			if (isDone[tile]) {
				continue;
			}
			isDone[tile] = true;
			order.push_back(tile);
			std::array<TileId, 6> around{};
			const std::uint32_t	  count = grid.neighbors(tile, around);
			for (std::uint32_t i = 0; i < count; ++i) {
				if (around[i] == to) {
					data.downhill[tile] = static_cast<std::uint8_t>(i);
				}
				if (!isDone[around[i]]) {
					waiting.emplace(far + 1.0 + static_cast<double>((around[i] * 2'654'435'761U + tile) >> 20U) / 1024.0, around[i], tile);
				}
			}
			if (to != kInvalidTile) {
				data.elevation[tile] = 200.0F + static_cast<float>(far);
			}
		}
		std::ranges::fill(data.flowAccum, 4.0F);
		for (std::size_t i = order.size(); i-- > 0;) {
			const TileId tile = order[i];
			if (const TileId to = downstreamOf(*world, tile); to != kInvalidTile) {
				data.flowAccum[to] += data.flowAccum[tile];
			}
			if (data.flowAccum[tile] >= 60.0F && (data.flags[tile] & (kFlagOcean | kFlagLake)) == 0) {
				data.flags[tile] |= kFlagRiver;
			}
		}
		return world;
	}

	// Tiles of 1.4 km, about as many metres as the game's planets have.
	inline std::shared_ptr<GeneratedWorld> makeSmallTiles() {
		return makeDrained(40'000.0, 32);
	}

	// As wide as rivers get, on tiles of 175 m, the smallest a planet's file may have.
	inline std::shared_ptr<GeneratedWorld> makeWideOnTinyTiles() {
		auto world = makeDrained(4'650.0, 32);
		std::ranges::fill(world->data.flowAccum, 10'000.0F);
		return world;
	}

	// On the way of makeCrossings' river from the north pole, 51 km from it.
	inline glm::dvec3 spotNearThePole(const GeneratedWorld& world) {
		const TileId	 poleTile = world.grid->northPole();
		const glm::dvec3 pole = middleOf(world, poleTile);
		const double	 edge = std::cos(51'000.0 / world.derived.planetRadiusMeters);
		TileId			 last = poleTile;
		while (glm::dot(middleOf(world, downstreamOf(world, last)), pole) > edge) {
			last = downstreamOf(world, last);
		}
		glm::dvec3 inside = middleOf(world, last);
		glm::dvec3 outside = middleOf(world, downstreamOf(world, last));
		for (int halving = 0; halving < 40; ++halving) {
			const glm::dvec3 middle = glm::normalize(inside + outside);
			(glm::dot(middle, pole) > edge ? inside : outside) = middle;
		}
		return inside;
	}

	inline double cross(const glm::dvec2& a, const glm::dvec2& b) {
		return a.x * b.y - a.y * b.x;
	}

	inline bool isCrossed(const glm::dvec2& a, const glm::dvec2& b, const glm::dvec2& c, const glm::dvec2& d) {
		return cross(b - a, c - a) * cross(b - a, d - a) < 0.0 && cross(d - c, a - c) * cross(d - c, b - c) < 0.0;
	}

	// How many rivers run into a tile.
	inline int arrivalsAt(const GeneratedWorld& world, TileId tile) {
		std::array<TileId, 6> around{};
		const std::uint32_t	  count = world.grid->neighbors(tile, around);
		return static_cast<int>(std::count_if(around.begin(), around.begin() + count, [&](TileId other) {
			return isRiver(world, other) && downstreamOf(world, other) == tile;
		}));
	}

} // namespace worldgen::globe::testing
