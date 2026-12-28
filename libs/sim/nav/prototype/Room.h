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
		const geometry::globe::KindMesh& mesh;
		// For a way over the sparse mesh, which hasn't got them. With them its edge counts as solid too. None for the detailed mesh:
		// where that ends, ground goes on.
		const Solids*								   solids = nullptr;
		std::span<const geometry::globe::PlainVector3> way;
		double										   radiusMillimeters = 0.0;
		std::span<const geometry::globe::SpaceBox>	   untested; // where the search that found the way tested no widths
		// Where a walker is or wants to be, however tight it is there. Within his width of these it is asked only that he doesn't go
		// through a gap narrower than he is, from one side of it to the other, as the path search asks wherever a way goes on from the
		// triangle it begins in.
		std::span<const geometry::globe::PlainVector3> granted;
	};
	// Whether there is nowhere along a way that solid things on both sides of it leave less than a disc's width between them.
	bool hasRoom(const RoomArgs& args, std::int64_t& looked);

} // namespace prototype
