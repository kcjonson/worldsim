#pragma once

#include <globe/Frame.h>
#include <globe/Place.h>
#include <world/globe/ChunkGround.h>
#include <world/globe/GroundChunks.h>
#include <worldgen/globe/PlanetBiomes.h>

#include <glm/ext/vector_int2_sized.hpp>
#include <glm/ext/vector_int4_sized.hpp>
#include <glm/ext/vector_uint4_sized.hpp>
#include <glm/vec2.hpp>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <vector>

// What a chunk's water is drawn from: the distance to the shore, how the shore looks, and how a river runs, all kept only in
// the squares of ground that show any of it.

namespace worldview::globe {

	// A river's middle line, for its deep channel and its riffles. Nothing in a chunk's ground tells it.
	struct RiverCourse {
		struct Point {
			geometry::globe::Place place{0, 0, 0};
			double				   halfWidthMeters = 0.0;
		};
		std::vector<Point> points; // downstream, a few metres apart
	};

	// Squares in a chunk's flat frame, the first one's corner at `origin`, rows running south.
	struct FlatSquares {
		glm::dvec2	 origin{0.0};
		double		 metersPerSquare = 1.0;
		glm::i32vec2 count{0};

		std::size_t size() const { return static_cast<std::size_t>(count.x) * static_cast<std::size_t>(count.y); }
		std::size_t at(int column, int row) const {
			return static_cast<std::size_t>(row) * static_cast<std::size_t>(count.x) + static_cast<std::size_t>(column);
		}
	};

	// One of the eight squares round another that is covered.
	std::optional<std::size_t> coveredBeside(const FlatSquares& squares, const std::vector<bool>& covered, int column, int row);

	// Square tiles side by side in one picture, as the graphics card takes it.
	template <typename Texel>
	struct TileSheet {
		int				   side = 1; // of a tile
		int				   columns = 1;
		glm::i32vec2	   size{0};
		std::vector<Texel> texels;

		// The numbers of columns to choose from, so that few places are left over in the last row.
		static constexpr int kFewestColumns = 16;
		static constexpr int kMostColumns = 64;

		TileSheet() = default;
		TileSheet(int side, int tiles)
			: side(side) {
			const auto leftOver = [&](int wide) {
				return (tiles + wide - 1) / wide * wide - tiles;
			};
			columns = std::clamp(tiles, 1, kFewestColumns);
			for (int wide = columns + 1; wide <= std::min(tiles, kMostColumns); ++wide) {
				columns = leftOver(wide) < leftOver(columns) ? wide : columns;
			}
			size = glm::i32vec2(columns, (tiles + columns - 1) / columns) * side;
			texels.resize(static_cast<std::size_t>(size.x) * static_cast<std::size_t>(size.y));
		}

		std::size_t at(int tile, int column, int row) const {
			return static_cast<std::size_t>(tile / columns * side + row) * static_cast<std::size_t>(size.x) +
				   static_cast<std::size_t>(tile % columns * side + column);
		}
		void put(int tile, std::span<const Texel> from) {
			for (int row = 0; row < side; ++row) {
				const auto first = from.begin() + static_cast<std::ptrdiff_t>(row) * side;
				std::copy(first, first + side, texels.begin() + static_cast<std::ptrdiff_t>(at(tile, 0, row)));
			}
		}
		std::size_t bytes() const { return texels.size() * sizeof(Texel); }
	};

	struct ShorePicture {
		static constexpr int	kTileMeters = 8;
		static constexpr int	kDistancesPerMeter = 4;
		static constexpr int	kDistanceSide = kTileMeters * kDistancesPerMeter + 2; // half a step past the tile on every side
		static constexpr int	kLookMeters = 2;
		static constexpr int	kLookSide = kTileMeters / kLookMeters + 2;
		static constexpr int	kChannelSide = kTileMeters + 2; // a metre apart
		static constexpr double kDistanceRange = 16.0;			// metres, either way
		static constexpr double kArcRange = 48.0;
		static constexpr double kArcLap = 64.0; // riffles repeat a whole number of times in it
		static constexpr double kFarFromChannel = 2.0;
		// The channels' points can't show the middle of a river narrower than this either side, so there it is as broad as this,
		// and the shader narrows it by the distance to the shore. No river's half width is told beyond kWidestHalf.
		static constexpr double kLeastHalf = 2.1;
		static constexpr double kWidestHalf = 4.0;

		// How far from the shore anything of it shows, on the water's side and on the land's. The water goes by the slope: past
		// this it is as deep as it gets.
		static constexpr double kWaterMeters = 8.6;
		static constexpr double kLandMeters = 3.6;

		static constexpr std::uint16_t kNoTile = 0xFFFF;

		enum class Water : std::uint8_t { None = 0, Near = 1, Open = 2 };

		FlatSquares				   tiles;
		std::vector<std::uint16_t> tileAt; // the number of each square's tile, or kNoTile

		// Tiles with a river and no shore near come first, then those with both, and last those with a shore alone. So the
		// shores' sheets start with tile `firstShore`, and the channels' has the first `channelCount`.
		int tileCount = 0;
		int firstShore = 0;
		int channelCount = 0;

		// Metres to the shore over kDistanceRange, below 0 in the water.
		TileSheet<std::int16_t> distances;
		// The shore's slope, how open to the sea it is, its sand, its mud.
		TileSheet<glm::u8vec4> looks;
		// Metres along the river over kArcRange; the distance from its middle in half widths over kFarFromChannel; how much it
		// ripples as in a riffle, or below 0 lies still as in a pool; its half width over kWidestHalf.
		TileSheet<glm::i16vec4> channels;

		// Over squares of the mask.
		std::vector<Water> water;

		std::size_t bytes() const; // on the graphics card
	};

	struct ShorePictureArgs {
		const world::globe::GroundChunks&	 chunks;
		const worldgen::globe::PlanetBiomes& planet;
		const world::globe::ChunkGround&	 ground;
		// Those of its neighbours that have any shore. A shore over the border is as near as one inside, and a chunk's own
		// outline leaves it out.
		std::span<const world::globe::ChunkGround* const> neighbours;
		std::span<const RiverCourse>					  rivers;
		const geometry::globe::Frame&					  frame;
		const FlatSquares&								  mask;
		const std::vector<bool>&						  covered; // the squares of the mask whose middles are in the chunk
	};
	ShorePicture makeShorePicture(const ShorePictureArgs& args);

} // namespace worldview::globe
