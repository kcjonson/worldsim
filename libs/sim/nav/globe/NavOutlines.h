#pragma once

#include <globe/PatchableMesh.h>
#include <globe/Place.h>
#include <world/globe/ChunkGround.h>

#include <cstdint>
#include <vector>

// What the round planet's nav mesh is made of, with the tags NavInputBuilder.h gives them on the flat one.

namespace nav::globe {

	// A chunk's water, all inside the chunk: what blocks as kProvenanceWater, and what can be waded as kProvenanceFord, which
	// is only in the cover. Rings of either are told inside from out by how many of them a spot is in, so an island needs no
	// ring of its own kind. Along the chunk's border they have the corners the neighbour's have.
	void appendChunkWater(const world::globe::ChunkGround& ground, std::vector<geometry::globe::NavOutline>& out);

	// Whether a triangle is in water that can be waded, which nothing is built on.
	bool isInFord(const geometry::globe::PatchableMesh& mesh, std::int32_t triangle);

	// The ground a mover brings into the mesh: the disc of `meters` round a place, inside a shape of sixteen sides.
	geometry::globe::NavOutline groundRound(const geometry::globe::Planet& planet, const geometry::globe::Place& centre, double meters);

	// How far the farthest corner of that is from its middle.
	double reachOfGroundRound(double meters);

} // namespace nav::globe
