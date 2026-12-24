#include "PlanetBiomes.h"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <stdexcept>
#include <utility>

namespace worldgen::globe {

	namespace {

		// Each side of a line between two tiles, as PlanetSampler has it.
		constexpr double kBlendMeters = 500.0;

		// Of the distance between tiles. Past this a tile beyond the neighbours would have a share too.
		constexpr double kWidestBlend = 0.25;

		constexpr std::array<std::pair<int, int>, 6> kAround = {{{1, 0}, {-1, 0}, {0, 1}, {0, -1}, {1, -1}, {-1, 1}}};

	} // namespace

	void BiomeShares::add(Biome biome, float share) {
		for (std::size_t i = 0; i < count; ++i) {
			if (shares[i].biome == biome) {
				shares[i].share += share;
				return;
			}
		}
		shares[count++] = {.biome = biome, .share = share};
	}

	void BiomeShares::scale(float factor) {
		for (std::size_t i = 0; i < count; ++i) {
			shares[i].share *= factor;
		}
	}

	float BiomeShares::of(Biome biome) const {
		for (const BiomeShare& entry : all()) {
			if (entry.biome == biome) {
				return entry.share;
			}
		}
		return 0.0F;
	}

	PlanetBiomes::PlanetBiomes(std::shared_ptr<const GeneratedWorld> world)
		: planet(std::move(world)) {
		constexpr auto kNeeded = static_cast<std::uint32_t>(WorldField::Elevation) | static_cast<std::uint32_t>(WorldField::Biome) |
								 static_cast<std::uint32_t>(WorldField::Flags);
		if (planet == nullptr || planet->grid == nullptr || (planet->validFields & kNeeded) != kNeeded) {
			throw std::invalid_argument("PlanetBiomes: the planet has no biomes yet");
		}
		const double radius = planet->derived.planetRadiusMeters;
		// Between the middles of neighbours, were all tiles the same regular hexagon. One number for all of them keeps the
		// shares continuous where three meet.
		const double tileArea = 4.0 * std::numbers::pi / static_cast<double>(planet->grid->tileCount());
		const double apart = std::sqrt(tileArea * 2.0 / std::numbers::sqrt3);
		blendsPerTile = 1.0 / std::min(kBlendMeters / (apart * radius), kWidestBlend);
	}

	Biome PlanetBiomes::biomeOf(TileId tile) const {
		const WorldData& data = planet->data;
		if ((data.flags[tile] & kFlagOcean) != 0) {
			return Biome::Ocean;
		}
		if ((data.flags[tile] & kFlagLake) != 0) {
			return Biome::Lake;
		}
		return data.elevation[tile] < planet->seaLevelMeters ? Biome::Ocean : static_cast<Biome>(data.biome[tile]);
	}

	// Distances are the grid's own, flat on the face of the icosahedron, so the lines between tiles are the ones the globe
	// shows and PlanetSampler has. On the sphere itself they would lie up to a tenth of a tile away.
	BiomeShares PlanetBiomes::at(const glm::dvec3& direction) const {
		const SphereGrid& grid = *planet->grid;
		std::uint32_t	  rhombus = 0;
		double			  u = 0.0;
		double			  v = 0.0;
		grid.locateRhombusUV({direction.x, direction.y, direction.z}, rhombus, u, v);
		const double across = u * grid.subdivision();
		const double along = v * grid.subdivision();

		// Squared, in tiles, the two axes at 60 degrees.
		const auto apart = [&](int i, int j) {
			const double x = across - i;
			const double y = along - j;
			return x * x + y * y + x * y;
		};
		const int west = static_cast<int>(std::floor(across));
		const int south = static_cast<int>(std::floor(along));
		int		  i = west;
		int		  j = south;
		for (const auto& [x, y] : {std::pair(west + 1, south), std::pair(west, south + 1), std::pair(west + 1, south + 1)}) {
			if (apart(x, y) < apart(i, j)) {
				i = x;
				j = y;
			}
		}

		const double nearest = apart(i, j);
		BiomeShares	 out;
		out.add(biomeOf(grid.canonicalTile(rhombus, i, j)), 1.0F);
		float total = 1.0F;
		for (const auto& [x, y] : kAround) {
			// How far the line between the two is, in blends. Two tiles then share as (1 + away) / 2 and the rest.
			const double away = (apart(i + x, j + y) - nearest) / 2.0 * blendsPerTile;
			if (away >= 1.0) {
				continue;
			}
			const TileId tile = grid.canonicalTile(rhombus, i + x, j + y);
			if (tile != kInvalidTile) {
				const auto share = static_cast<float>((1.0 - away) / (1.0 + away));
				out.add(biomeOf(tile), share);
				total += share;
			}
		}
		out.scale(1.0F / total);
		return out;
	}

} // namespace worldgen::globe
