#pragma once

#include "GroundMesh.h"
#include "MeshWindow.h"

#include <globe/Frame.h>
#include <globe/Place.h>

#include <compare>
#include <cstdint>
#include <functional>
#include <set>
#include <vector>

// How the mesh is shared out between chunks (docs/technical/world-coordinates.md section 2.2).
//
// A band is kBandRows rows, cut by evenly spaced meridians into its own number of chunks. A side follows its meridian
// from row to row by the nearest mesh points, along the mesh's own edges. A pole's band is cut into at least three.

namespace world::globe {

	inline constexpr std::int64_t kBandRows = 512;

	struct ChunkName {
		std::int32_t band = 0;	 // north from the equator
		std::int32_t number = 0; // east from longitude 0

		auto operator<=>(const ChunkName&) const = default;
	};

	class GroundChunks {
	  public:
		explicit GroundChunks(const geometry::globe::Planet& planet);

		const GroundMesh& mesh() const { return groundMesh; }

		std::int32_t firstBand() const { return southBand; }
		std::int32_t lastBand() const { return northBand; }
		std::int32_t chunksIn(std::int32_t band) const { return counts[static_cast<std::size_t>(band - southBand)]; }

		// The chunk's south and north rows. A pole counts as a row.
		std::int64_t firstRow(std::int32_t band) const;
		std::int64_t lastRow(std::int32_t band) const;

		Meridian westSide(ChunkName name) const;
		Meridian eastSide(ChunkName name) const;

		// The one chunk a place is in. A border belongs to the chunk north or east of it, and a pole to number 0. Exact.
		ChunkName chunkAt(const geometry::globe::Place& place) const;

		// Every other chunk with a mesh point in common, sorted.
		std::vector<ChunkName> neighbours(ChunkName name) const;

		// These chunks, and all that one gets to from them by going from neighbour to neighbour through chunks that `goesOn`.
		std::set<ChunkName> reachedFrom(std::set<ChunkName> chunks, const std::function<bool(ChunkName)>& goesOn) const;

		// The mesh points round it, counter-clockwise seen from above, each once and by the index inside its row.
		// Neighbours have the same points along what they share, and each has the corners of the other.
		std::vector<MeshPoint> border(ChunkName name) const;

		// The chunk's points and all others within `marginMeters` of them, and a few more.
		MeshWindow window(ChunkName name, std::int64_t marginMeters = 0) const;

		// Its middle is the mesh point in the middle of the chunk.
		geometry::globe::Frame frame(ChunkName name) const;

	  private:
		std::int32_t bandOfRow(std::int64_t row) const;

		GroundMesh	 groundMesh;
		std::int32_t southBand;
		std::int32_t northBand;

		std::vector<std::int32_t> counts; // of chunks by band. 40,000 of them on an Earth.
	};

} // namespace world::globe
