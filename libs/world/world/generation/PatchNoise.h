#pragma once

// The generators' patch noise: gradient fBm (salal HashNoise) over a chunk's tiles. Hashed value
// noise, which this replaced, draws straight axis-aligned runs wherever two corners of a lattice cell
// hash alike; gradient noise has no such bias. Each octave's lattice corners are hashed once for the
// chunk (NoiseOctaveGrid), since a gradient octave read cold costs four hashes a tile.

#include "world/chunk/ChunkCoordinate.h"
#include "world/chunk/NoiseLattice.h"
#include "world/coordinates/WorldGrid.h"

#include <array>
#include <cstdint>
#include <optional>

namespace world::generation {

	/// The fields the generators read, one seed each.
	enum class PatchField : uint8_t {
		Moisture,	  ///< grass variants (grassland, forest)
		Outcrop,	  ///< rock outcrops, forest dirt and mountain snow
		Dirt,		  ///< grassland's exposed soil
		Fertility,	  ///< grassland meadows
		MarshIslands, ///< wetland grass
		Count
	};

	inline constexpr size_t kPatchFieldCount = static_cast<size_t>(PatchField::Count);

	// The rules of a field, which the globe's ground (world/globe) reads too.

	/// The first octave's lattice spacing, meters, per field; the second's is half, so each is even.
	/// Gradient noise's patches run about 1.7 times smaller than those of the value noise this
	/// replaced at the same spacing, so these are 1.7 to 1.9 times its wavelengths: patch sizes stay,
	/// and the grass family's patch edges cover no more ground than before (tiles within 3 of another
	/// surface: 73% of grassland against 75%, 28% of forest against 31%), which is what the land
	/// field's cost follows.
	inline constexpr std::array<int32_t, kPatchFieldCount> kPatchWavelengthsM = {22, 12, 10, 16, 14};

	/// The second octave's height, the first's being 1. A field is their sum over the sum of the heights.
	inline constexpr float kPatchSecondOctave = 0.5F;
	inline constexpr float kPatchOctavesTotal = 1.0F + kPatchSecondOctave;

	/// The first octave's seed; the second's is one more. A field may be numbered past PatchField's.
	inline uint32_t patchSeed(uint64_t worldSeed, int32_t field) {
		return noiseFieldSeed(0x9A7C0001U, worldSeed, field);
	}

	/// The patch fields over one chunk's tiles, each built on first use. A value depends only on the
	/// world tile and seed, never on the chunk that reads it. One per chunk per generation call: not
	/// thread-safe.
	class PatchNoise {
	  public:
		PatchNoise(const WorldGrid& grid, ChunkCoordinate coord, uint64_t worldSeed);

		/// `field` at the center of local tile (localX, localY): two octaves, the second half the
		/// wavelength and half as strong. Within [-1, 1], centered on 0; a threshold is a share of
		/// tiles, not a fraction of the range (each generator notes its shares).
		[[nodiscard]] float at(PatchField field, uint16_t localX, uint16_t localY) const {
			std::optional<Octaves>& octaves = fields[static_cast<size_t>(field)];
			if (!octaves) {
				octaves.emplace(build(field));
			}
			return (octaves->first.at(localX, localY) + kPatchSecondOctave * octaves->second.at(localX, localY)) / kPatchOctavesTotal;
		}

	  private:
		struct Octaves {
			NoiseOctaveGrid first;
			NoiseOctaveGrid second;
		};

		[[nodiscard]] Octaves build(PatchField field) const;

		WorldGrid													 grid;
		ChunkCoordinate												 coord;
		uint64_t													 worldSeed;
		mutable std::array<std::optional<Octaves>, kPatchFieldCount> fields;
	};

} // namespace world::generation
