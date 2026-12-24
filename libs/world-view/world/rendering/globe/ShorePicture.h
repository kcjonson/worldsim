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

#include <array>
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
		glm::dvec2 middle(int column, int row) const { return origin + glm::dvec2{column + 0.5, row + 0.5} * metersPerSquare; }
	};

	// One of the eight squares round another that is covered.
	std::optional<std::size_t> coveredBeside(const FlatSquares& squares, const std::vector<bool>& covered, int column, int row);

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

		// How far from the shore anything of it shows, on the water's side and on the land's.
		static constexpr double kWaterMeters = 8.6;
		static constexpr double kLandMeters = 3.6;

		static constexpr std::uint16_t kNoTile = 0xFFFF;

		enum class Water : std::uint8_t { None = 0, Near = 1, Open = 2 };

		FlatSquares				   tiles;
		std::vector<std::uint16_t> tileAt; // the number of each square's tile, or kNoTile
		std::size_t				   tileCount = 0;

		// Tile after tile. Metres to the shore over kDistanceRange, below 0 in the water.
		std::vector<std::int16_t> distances;
		// The shore's slope, how open to the sea it is, its sand, its mud.
		std::vector<glm::u8vec4> looks;
		// Metres along the river over kArcRange; the distance from its middle in half widths over kFarFromChannel; its width
		// over the mean one, halved; its bend, in half widths. Empty where there is no river.
		std::vector<glm::i16vec4> channels;

		// Over squares of the mask.
		std::vector<Water> water;

		bool		any() const { return tileCount > 0; }
		std::size_t bytes() const;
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
