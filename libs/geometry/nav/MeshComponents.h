#pragma once

#include "../core/PagedVector.h"
#include "../core/ScratchArray.h"
#include "../core/Uncopied.h"
#include "NavMesh.h"

#include <cstdint>
#include <span>
#include <vector>

// Connected components of a mesh's ground, one label per triangle, kept up to
// date by every patch. Two triangles share a label when a disc of zero width can walk
// from one to the other over the mesh with every wall read open, so a different label
// means no mover of any size or belief can cross between them on meshed ground.
//
// Which ground a label reads as open is terrainTraversable's answer: floor and any
// belief-gated face (tag > 0, a blocker's own or a blocker group's). A negative tag
// (water, placed obstacles) blocks.

namespace geometry::nav {

	using ComponentLabel					= std::int32_t;
	constexpr ComponentLabel kNoComponent	= -1;

	// What one update did, counted.
	struct ComponentUpkeep {
		std::int32_t splits		= 0; // pieces cut off a component and given a label of their own
		std::int32_t merges		= 0; // components joined into another
		std::int32_t fresh		= 0; // labels taken for ground joined to no labelled ground
		std::int32_t emptied	= 0; // components whose last triangle went
		std::int64_t visited	= 0; // triangles read by the split check and relabelling
		std::int64_t relabelled = 0; // kept triangles whose label changed
	};

	// What an update works in.
	struct ComponentScratch {
		struct Attachment {
			ComponentLabel label = kNoComponent;
			std::int32_t   group = -1;
			std::int32_t   tri	 = -1;
		};
		// A label's kept ground that ends up in one group class: either listed (a piece the
		// split check flooded to its end) or the rest of the label, never enumerated. A rest
		// can be several parts of kept ground joined only through new triangles; every
		// part touches the patch, so its meeting triangles reach them all.
		struct Piece {
			ComponentLabel label  = kNoComponent;
			std::int32_t   group  = -1;
			std::int32_t   begin  = 0; // listed: into pieceTris; else into attachments
			std::int32_t   end	  = 0;
			std::int32_t   size	  = 0;
			bool		   rest	  = false;
			bool		   listed = false;
		};
		struct Side {
			std::int32_t			  group = -1;
			std::vector<std::int32_t> queue; // every triangle it visited, in order
			std::size_t				  head	= 0;
		};

		ScratchArray<std::uint64_t> marks; // per triangle: stamp << 32 | value
		std::uint32_t				markStamp = 0;
		std::vector<std::uint8_t>	lost;	   // per label: lost triangles this update
		std::vector<ComponentLabel> lostLabels;
		std::vector<std::int32_t>	groupTris; // new triangles, by group
		std::vector<std::int32_t>	groupBegin;
		std::vector<std::int32_t>	groupParent;
		std::vector<Attachment>		attachments;
		std::vector<Piece>			pieces;
		std::vector<std::int32_t>	pieceTris;
		std::vector<Side>			sides;
		std::vector<std::int32_t>	flood;
		std::vector<std::int32_t>	sideParent;
		std::vector<std::int32_t>	openMembers;
		std::vector<std::pair<std::int32_t, std::int32_t>> byRoot;
	};

	// A copy costs the lists of its pages (PagedVector).
	class MeshComponents : private Uncopied<ComponentScratch> {
	  public:
		// Brings the labels up to date with a patch: the report's freed, new, and border
		// triangles, read from the mesh the view shows after it.
		template <typename Report> void update(const TriangleTable& mesh, const Report& report) { update(mesh, report.changes, report.opens); }
		void update(const TriangleTable& mesh, std::span<const ChangedTriangle> changes, bool opens);

		ComponentLabel label(std::int32_t t) const;
		// False when either id is off the mesh or on ground that blocks.
		bool		   sameComponent(std::int32_t a, std::int32_t b) const;
		std::int32_t   componentSize(ComponentLabel label) const { return sizes[static_cast<std::size_t>(label)]; }

		// Moves when labels join, split, or are taken for new ground, and on any patch that
		// may open a way for some mover and belief inside a label (PatchReport::opens of globe/PatchableMesh.h). A
		// patch that only closes ground and splits nothing leaves it, unless it re-derived a
		// whole component (that takes a fresh label or empties one). Values never repeat
		// (nextMeshGeneration).
		std::uint64_t epoch() const { return connectivityEpoch; }
		const ComponentUpkeep& lastUpkeep() const { return upkeep; }

	  private:
		std::int32_t   markOf(std::int32_t t) const;
		void		   setMark(std::int32_t t, std::int32_t value);
		std::int32_t   findGroup(std::int32_t g);
		void		   uniteGroups(std::int32_t a, std::int32_t b);
		ComponentLabel takeLabel();
		void		   dropTriangles(ComponentLabel label, std::int32_t count);
		void		   checkSplit(const TriangleTable& view, ComponentLabel label, std::size_t begin, std::size_t end);
		std::int32_t   relabelRest(const TriangleTable& view, const Piece& rest, std::int32_t root, ComponentLabel to);

		PagedVector<ComponentLabel> labels; // per triangle slot
		PagedVector<std::int32_t>	sizes;	// triangles per label, 0 when free
		PagedVector<ComponentLabel> freeLabels;
		std::uint64_t				connectivityEpoch = nextMeshGeneration();
		ComponentUpkeep				upkeep;
	};

} // namespace geometry::nav
