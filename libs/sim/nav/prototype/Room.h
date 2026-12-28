#pragma once

#include "KindMesh.h"
#include "Solids.h"

#include <globe/PlainVector.h>
#include <globe/SpaceGrid.h>

#include <cstdint>
#include <span>
#include <vector>

// Whether a walker has room where the path search doesn't ask. It tests no widths in the triangles a way begins and ends in,
// which is no matter for a mover who stands there already, but a way that is put together of legs begins and ends one at every
// gate. And no mesh has a width between a tree and water where the tree is on one mesh and the water on the other.

namespace prototype {

	// Whether a disc at a spot touches nothing that can't be walked on in a mesh, nor the mesh's edge.
	bool isClearOf(
		const geometry::globe::KindMesh&	 mesh,
		const geometry::globe::PlainVector3& spot,
		double								 radiusMillimeters,
		std::int64_t&						 looked
	);

	// Whether nothing that can't be walked on in a mesh, nor the mesh's edge, is so near to a line. Then the line is the shortest way
	// between its ends for a disc of that width.
	bool isOpenAlong(const geometry::globe::KindMesh& mesh, const geometry::globe::SpotLine& line, double reach, std::int64_t& looked);

	struct RoomArgs {
		const geometry::globe::KindMesh& sparse; // which has the water, also where detailed ground has ended
		const geometry::globe::KindMesh* detailed = nullptr; // for a way over that. Without, the sparse mesh's edge counts as solid too
		const Solids&					 solids;
		std::span<const geometry::globe::PlainVector3> way;
		double										   radiusMillimeters = 0.0;
		std::span<const geometry::globe::SpaceBox>	   untested; // where the search that found the way tested no widths
		std::span<const geometry::globe::PlainVector3> ends;	 // where a walker is or wants to be, however tight it is there
	};
	// Whether a way goes nowhere through a gap narrower than its walker, from one side of it to the other, between two things that are
	// solid or water. It is asked where a way was found without widths, and where something is that the mesh it was found on hasn't
	// got: beside any solid on sparse ground, and by the edge of detailed ground.
	bool hasRoom(const RoomArgs& args, std::int64_t& looked);

} // namespace prototype
