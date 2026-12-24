#pragma once

#include "GlobeLattice.h"
#include "ShorePicture.h"

#include <globe/Frame.h>
#include <world/generation/GroveField.h>
#include <world/globe/ChunkGround.h>
#include <world/globe/GroundChunks.h>
#include <worldgen/globe/PlanetBiomes.h>

#include <glm/ext/vector_float4.hpp>
#include <glm/ext/vector_uint4_sized.hpp>
#include <glm/vec2.hpp>
#include <glm/vec3.hpp>

#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

// Everything a chunk's ground is drawn from, ready for the graphics card, made on any thread from the chunk's ground.
// It is in the chunk's flat frame: metres from its middle, x east and y south.

namespace worldview::globe {

	// About how large the cells are that the ground's textures are mixed by.
	inline constexpr double kGroundCellMeters = 4.0;

	struct ChunkPicture {
		world::globe::ChunkName name;

		// The frame's axes, on the planet's.
		glm::dvec3 up{0.0, 0.0, 1.0};
		glm::dvec3 east{1.0, 0.0, 0.0};
		glm::dvec3 south{0.0, 1.0, 0.0};
		double	   radiusMeters = 0.0;
		double	   reachMeters = 0.0; // from the frame's origin to the chunk's furthest point

		// The chunk as triangles. Its border goes through every mesh point that its neighbours' borders do.
		struct Corner {
			glm::vec2 flat{0.0F};
			glm::vec2 outward{0.0F}; // a unit vector on the border, nothing inside
		};
		std::vector<Corner>		   corners;
		std::vector<std::uint16_t> triangles;

		std::vector<GlobeLattice::Face> faces;
		std::int32_t					latticeSteps = 0;

		// Each mesh point's two nearest grounds, by packGround, a row of the mesh to a row from the south. Every row has the
		// point nearest the frame's meridian in the middle, so that points above each other are nearly always in one column.
		glm::i32vec2			   pointsSize{0};
		std::vector<std::uint16_t> points;
		// For each row and the one north of it: the column at the frame's meridian and columns for each radian east of it,
		// below 0 in a row that is a pole.
		std::vector<glm::vec4> rows;
		float				   originRow = 0.0F; // the frame's origin, in rows from the first
		float				   firstStripMeters = 1.0F;
		float				   lastStripMeters = 1.0F;

		// What is in each square of 2 m, by packSquare, so that most of the ground takes one read to know.
		FlatSquares				  mask;
		std::vector<std::uint8_t> squares;

		// The large-scale colour at the squares' corners, as today's GroundMacro has it: dry to lush, two values, and how much
		// forest floor.
		std::vector<glm::u8vec4> tints;

		ShorePicture shore;

		std::size_t bytes() const; // on the graphics card
	};

	// A chunk's border and the triangles that fill it, none of them turned over.
	struct ChunkOutline {
		std::vector<glm::dvec2>			  border; // every mesh point of it
		std::vector<ChunkPicture::Corner> corners;
		std::vector<std::uint16_t>		  triangles;
	};
	ChunkOutline outlineOf(const world::globe::GroundChunks& chunks, world::globe::ChunkName name);

	// How near an edge its look and its wobble reach, in metres.
	inline constexpr float kEdgeReachMeters = 1.9F;

	// A mesh point's two nearest grounds and how far it is into the first, which is as far as it is from the second:
	// numbers in world::globe::kGroundSurfaces and an amount from 128 up, nothing lost.
	std::uint16_t packGround(std::size_t here, std::size_t other, std::uint8_t amount);

	// In place of a ground, an edge that may be near.
	inline constexpr std::uint8_t kEdgeNear = 15;
	constexpr std::uint8_t		  packSquare(std::uint8_t ground, ShorePicture::Water water) {
		   return static_cast<std::uint8_t>(ground | static_cast<std::uint8_t>(water) << 4U);
	}

	struct ChunkPictureArgs {
		const world::globe::GroundChunks&				  chunks;
		const worldgen::globe::PlanetBiomes&			  planet;
		const world::globe::ChunkGround&				  ground;
		std::span<const world::globe::ChunkGround* const> neighbours; // see ShorePictureArgs
		std::span<const RiverCourse>					  rivers;
		const world::grove::CanopyCover&				  canopy;
	};
	ChunkPicture makeChunkPicture(const ChunkPictureArgs& args);

} // namespace worldview::globe
