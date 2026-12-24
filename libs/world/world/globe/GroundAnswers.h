#pragma once

#include "ChunkGround.h"
#include "GroundChunks.h"
#include "GroundWobble.h"
#include "MeshTriangle.h"
#include "WaterIndex.h"

#include "world/chunk/SurfaceField.h"
#include "world/chunk/TerrainSpeeds.h"

#include <globe/Frame.h>
#include <globe/Place.h>

#include <cstddef>
#include <optional>
#include <vector>

namespace world::globe {

	// What a chunk's ground is at a place in it. An answer comes from the place alone, and is what the ground's shader draws
	// there. Making one goes through the chunk's water once. Reading is for any thread. An answer is empty where the chunk
	// doesn't keep what it takes.
	class GroundAnswers {
	  public:
		// The chunks and the ground have to outlast it.
		GroundAnswers(const GroundChunks& chunks, const ChunkGround& ground, const SurfaceFieldParams& field);

		// The land that is painted there. Under water it is the bed, so it is never Water. Every place of the chunk has one, its
		// border included. From 2 m past the border it is empty, and nearer than that it may be either.
		std::optional<Surface> surfaceAt(const geometry::globe::Place& place) const;

		// As the nearest point of the mesh has it. Beside a sea that can be the sea's, up to half a metre from the shore. Every
		// place up to kBiomesBeyondMeters past the border has one, the same as the chunk there gives. Further off it may be
		// either, and from 100 m past it is empty.
		std::optional<Biome> biomeAt(const geometry::globe::Place& place) const;

		bool isInsideWater(const geometry::globe::Place& place) const;

		// 0 in water, and infinity when none is within `searchMeters`. Water in other chunks counts up to kShoresBeyondMeters
		// past the border.
		double metersToWater(const geometry::globe::Place& place, double searchMeters) const;

		// Where one can stand to drink within so many metres, at the shores in this chunk. See ShorePoints.h. A spot may lie up to
		// kShorePointOffsetMeters past the border, so pick chunks that much wider than the reach.
		std::vector<geometry::globe::Place> shorePointsNear(const geometry::globe::Place& place, double meters) const;

		// How fast one walks there: `wading` in water, and elsewhere what `land` has for the ground, or empty where surfaceAt is.
		std::optional<float> speedModifierAt(const geometry::globe::Place& place, const SurfaceSpeedModifiers& land, float wading) const;

		std::size_t bytes() const { return water.bytes() + shorePoints.capacity() * sizeof(geometry::globe::Place); }

	  private:
		// The triangle's points that are the chunk's. Rounding can take a place on the border into the triangle past it.
		template <typename Visit>
		void eachPoint(const MeshTriangle& triangle, const Visit& visit) const;

		const GroundMesh&	   mesh;
		const ChunkGround&	   ground;
		geometry::globe::Frame frame;
		GroundWobble		   wobble;
		WaterIndex			   water;

		std::vector<geometry::globe::Place> shorePoints; // from north to south in the frame
	};

} // namespace world::globe
