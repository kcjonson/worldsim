#pragma once

#include "../core/PagedVector.h"
#include "../core/Shared.h"
#include "../core/Uncopied.h"
#include "../nav/MeshComponents.h"
#include "../nav/NavMesh.h"
#include "ConstrainedDelaunay.h"
#include "Cutting.h"
#include "IdsByHash.h"
#include "Place.h"
#include "PlacePredicates.h"
#include "SnappedOutline.h"
#include "SpaceGrid.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <span>
#include <string>
#include <utility>
#include <vector>

// The ground of a round planet as a nav mesh that grows by patches.
//
// What the mesh holds depends only on the outlines in it, not on the order they came in:
//   - Every outline's edges are cut against each other in one pass, by cutLines.
//   - Ground is what is inside any outline that isn't blocked. Its edge is where that changes, and there is nothing in the
//     mesh where one piece of ground runs on into the next.
//   - The mesh's fixed edges are the links that are ground's edge, and those of a blocked outline with ground on either
//     side. Its vertices are their ends. The rest is triangles.
// Only four places exactly on one circle leave a diagonal to the order.
//
// A patch never cuts what was cut before. It cuts the drawn outlines' edges again, those that come near a changed one. That
// finds every spot near the changed one where edges cross or end, so each edge takes what it runs through there from this
// cut, and what it runs through further off stays.
//
// A mesh that only grows (PatchableMeshArgs::onlyGrows) goes by the edge its ground has and not by the outlines that made
// it. Once there is ground on both sides of all of a line, no later patch reads the line again: the walls of a street gather
// an edge from every look that ends on them, and cutting them all at every look costs more with each.
//
// Corridor widths, component labels, and door tags are nav/NavMesh.h's and nav/MeshComponents.h's.
//
// All of it is in small pages that copies of a mesh share (core/PagedVector.h). So a copy costs little, and a patch copies
// the pages it changes. Any number of threads may read a mesh and copy it while none patches that one, and a copy may be
// patched meanwhile.

namespace geometry::globe {

	using NavOutline = nav::NavPolygon<Place>;
	using DoorPortal = nav::DoorPortalOn<Place>;

	struct OutlineMove {
		nav::RingId		   ring = nav::kNoRing;
		std::vector<Place> corners;
	};

	struct PatchEdits {
		std::vector<NavOutline>	 adds;
		std::vector<nav::RingId> removes;
		std::vector<OutlineMove> moves;
		std::vector<DoorPortal>	 doorAdds;
		std::vector<nav::DoorId> doorRemoves;

		bool isEmpty() const { return adds.empty() && removes.empty() && moves.empty() && doorAdds.empty() && doorRemoves.empty(); }
	};

	struct PatchReport {
		std::vector<nav::RingId>		  added;	  // ids of the adds, in order; kNoRing for one refused
		std::vector<nav::DoorId>		  doorsAdded; // ids of the doors, in order
		std::vector<nav::ChangedTriangle> changes;	  // every id touched, ascending, each once
		// Where: each triangle in `changes` that went or came has its corners in one of these, and each that stayed at least two of them.
		std::vector<SpaceBox>	 changedGround;
		std::int32_t			 refused = 0; // edits that were not made
		std::vector<nav::RingId> kept;		  // the outlines whose remove or move was refused, as they were before
		std::int64_t			 linesCut = 0;
		// The patch may have opened a way for some mover and belief: anything but water and obstacles arriving.
		bool		 opens = false;
		std::int64_t			 boxesCompared = 0; // to find which edits touch each other
	};

	struct PatchableMeshArgs {
		// Corridor widths are exact below this, and read nav::kUnconstrainedWidth at or above it.
		std::int64_t maxClearanceMillimeters = nav::kDefaultMaxClearanceMm;
		// Ground is all that ever comes, and none goes: applyPatch throws std::invalid_argument for anything else. A new line
		// isn't cut where it is deep in ground already, nor any line that is an edge nowhere. So the mesh depends on the order
		// the outlines came in, by a millimetre or two: along its edge, and in whether a crack that wide is there.
		bool onlyGrows = false;
	};

	struct NavView;

	class PatchableMesh {
	  public:
		explicit PatchableMesh(const Planet& planet, const PatchableMeshArgs& args = {});

		// Edits that touch each other are made in one hole, and others one after another, so they may lie anywhere. An
		// outline edited twice takes the first edit, removes before moves, and one that isn't there takes none.
		//
		// A hole can't be wider than the ground a Frame can see. Edits that together would need a wider one are made one at
		// a time. One that still would, or whose outline SnappedOutline::canHold turns down, is refused and leaves the mesh as
		// it was.
		//
		// A door tags the triangle edge between its ends, or the pieces it is in where it crosses an edge of the cube, with its
		// opening and clear width wherever that edge exists, through every later patch. The lowest id tags an edge two doors
		// name. The triangles beside it count as changed, by kTriangleWidths. Doors come and go once the outlines have.
		//
		// A corner or a door's end that isn't a place on this planet throws std::invalid_argument, and nothing is changed. A hole that
		// can't be filled throws std::logic_error and leaves the mesh unfit for use; no input is known to do it.
		PatchReport applyPatch(const PatchEdits& edits);

		// Triangle and vertex ids are stable: a patch reuses those it frees, and leaves the rest as they were. Triangles run
		// counter-clockwise seen from above. A patch leaves their corridor widths to refreshWidths.
		const PagedVector<Place>&			 vertices() const { return places; }
		const PagedVector<nav::NavTriangle>& triangles() const { return tris; }
		bool								 triangleLive(std::int32_t triangle) const { return live[index(triangle)] != 0; }
		std::int32_t						 liveTriangleCount() const { return liveTriangles; }

		// The outline edges a triangle's edge lies on, ascending; none for an edge that isn't fixed. An outline's edge where
		// ground runs on across it is not among them.
		std::vector<nav::EdgeSource> edgeSources(std::int32_t triangle, int edge) const;

		// The blocked outlines a triangle is inside, ascending, after kGroundToken.
		const std::vector<nav::RingId>& cover(std::int32_t triangle) const { return covers[index(coverIds[index(triangle)])].rings; }

		// What a triangle would be tagged if the blocked outlines over it that `isLeftOut` names weren't there.
		nav::FaceTags tagsWithout(std::int32_t triangle, const std::function<bool(nav::RingId)>& isLeftOut) const;

		const NavOutline& outline(nav::RingId ring) const { return outlines[index(ring)]->drawn; }

		// The live triangle that holds a place, its edges and corners included, and of several the one whose corners sort first,
		// whatever ids they have. -1 off the mesh.
		std::int32_t locate(const Place& place) const;

		// Live triangles near a box, and maybe some that aren't, ascending.
		std::vector<std::int32_t> trianglesNear(const SpaceBox& box) const { return triangleGrid.idsIn(box); }

		// Holds a live triangle, and all the ground in it.
		const SpaceBox& boxOf(std::int32_t triangle) const { return triangleGrid.boxOf(triangle); }

		// Whether an outline is ground already, so that adding it as ground would be no use. A strip along its edge up to
		// kCoverSlackMillimeters wide may be missing: cutting moves an edge about that much. False for one canHold turns down.
		static constexpr double kCoverSlackMillimeters = 4.0;
		bool					groundCovers(const std::vector<Place>& corners) const;

		// The mesh's own edge, where ground ends, near a box: each link whose own box meets it, once, with the ground on its
		// left. A long link's box is wide, so some may pass the box by.
		std::vector<Segment> meshEdgesNear(const SpaceBox& box) const;

		// Brings every corridor width up to date, once for all the patches since the last call. The report lists the triangles
		// whose widths changed. A corner more than a quarter of the way round the planet from another of its triangle is
		// not supported.
		PatchReport refreshWidths();
		bool		widthsCurrent() const { return freshWidthTriangles.empty(); }

		// What path queries read (PathQuery.h).
		NavView view() const;

		// Brought up to date by every patch.
		const nav::MeshComponents& components() const { return labels; }

		// The blockers a group's tag stands for (nav::NavPolygon::blockerGroup); null when no outline carries it.
		const std::vector<std::int64_t>* blockerGroup(std::int64_t tag) const;

		const Planet& globe() const { return planet; }

		// Moves on every patch, to a value no mesh has had before.
		std::uint64_t epoch() const { return patchEpoch; }

		// Checks all of it; the first thing wrong, or nothing.
		std::string validate() const;

	  private:
		class Patch;
		struct Change;

		struct Outline {
			NavOutline				  drawn;
			SnappedOutline			  snapped;
			SpaceBox				  box;
			std::vector<std::int32_t> lines; // per edge
		};

		// An outline's edge, whole, as it was drawn.
		struct Line {
			nav::RingId	 ring = nav::kNoRing;
			std::int32_t edge = 0;
			std::int32_t openLinks = 0; // how many of its links have a side that isn't ground
		};

		// A piece of the cut, in the mesh or not.
		struct Link {
			Place						from; // the lesser of its two
			Place						to;
			std::vector<LinkSource>		sources;			// by line id
			bool						groundLeft = false; // in a mesh that only grows, both are true when neither is
			bool						groundRight = false;
			bool						fixed = false; // an edge of the mesh
			std::array<std::int32_t, 2> halfEdges{-1, -1}; // the triangle edges on its left and right, as triangle * 3 + edge
		};

		// What a patch notes about a link while it runs. Apart from the links, as it looks at many more than it changes.
		struct LinkNote {
			std::int32_t touchedAt = -1;   // where the patch keeps how it was
			bool		 isWalled = false; // whether it is in the filling
		};

		struct Cover {
			std::vector<nav::RingId> rings;
			nav::FaceTags			 tags;
			std::int32_t			 uses = 0;
		};

		struct Workspace {
			CdtWorkspace	 triangulation;
			nav::WidthSearch widths;
		};

		using LinkEnds = std::pair<Place, Place>;
		// A link's key is near its first end's.
		static std::uint64_t keyOfEnds(const LinkEnds& ends) {
			return keyNear(neighbourhoodOf(ends.first), std::hash<Place>{}(ends.first) * 31 + std::hash<Place>{}(ends.second));
		}
		static std::uint64_t keyOfRings(const std::vector<nav::RingId>& rings);
		static std::uint64_t keyOfGroup(std::int64_t tag) { return mixOf(static_cast<std::uint64_t>(tag), 0, 0); }

		struct DoorBook {
			std::vector<std::optional<DoorPortal>>		 doors;
			std::vector<nav::DoorId>					 freeDoors;
			std::map<LinkEnds, std::vector<nav::DoorId>> at; // ascending ids
		};

		static std::size_t index(std::int32_t id) { return static_cast<std::size_t>(id); }
		static int		   next3(int at) { return at == 2 ? 0 : at + 1; }

		bool blocked(const LinkSource& source) const {
			return outlines[index(lines[index(static_cast<std::int32_t>(source.line))].ring)]->drawn.blocked;
		}
		// -1 for none.
		std::int32_t linkWith(const LinkEnds& ends) const;
		std::int32_t coverWith(const std::vector<nav::RingId>& rings) const;
		// The outline that carries a blocker group, by the group's tag.
		nav::RingId	 groupOutline(std::int64_t tag) const;
		std::int32_t vertexAt(const Place& place) const;

		// Whether these changes can be made in one hole.
		bool fits(std::span<const Change* const> changes) const;
		// Which of the changes touch, each group in order.
		static std::vector<std::vector<Change*>> touching(std::vector<Change>& changes, PatchReport& report);
		// Makes one that is too wide to be made with others, unless it is too wide alone.
		bool applyAlone(Change& change, PatchReport& report);

		// Whether a link's sources and ground make it an edge of the mesh.
		bool		 belongs(const Link& link) const;
		SpaceBox	 triangleBox(std::int32_t triangle) const;
		// The links the ground ends along whose own boxes meet a box, ascending.
		std::vector<std::int32_t> edgeLinksNear(const SpaceBox& box) const;
		const Place& corner(std::int32_t triangle, int at) const { return places[tris[index(triangle)].v[static_cast<std::size_t>(at)]]; }

		bool groundBeside(const Place& from, const Place& to, Side side) const;
		// For a triangle no fixed edge enters.
		bool					 groundIn(std::int32_t triangle) const;
		std::vector<nav::RingId> coverBeside(const Place& from, const Place& to, Side side) const;

		std::int32_t  useCover(const std::vector<nav::RingId>& rings);
		void		  dropCover(std::int32_t cover);
		nav::FaceTags tagsOf(const std::vector<nav::RingId>& rings) const;

		// Which of a link's half edges a triangle's edge is.
		std::size_t sideOnLink(const Link& link, std::int32_t triangle, int edge) const {
			return corner(triangle, edge) == link.from ? 0 : 1;
		}
		void setEdge(std::int32_t triangle, int edge, std::int32_t neighbor, std::int32_t link);
		void legalize(std::vector<std::pair<std::int32_t, int>>& stack, std::vector<std::int32_t>& flipped);
		void flip(std::int32_t triangle, int edge);

		nav::TriangleTable triangleTable() const;
		// The end of a patch: what it changed is in `report`.
		void settle(PatchReport& report);
		// Adds the corners, as triangle * 3 + corner, of triangles older than the fresh ones whose widths may have changed.
		void findStaleCorners(std::vector<std::int32_t>& stale);
		// Whether it changed any.
		bool applyDoorTags(std::int32_t triangle);
		void editDoors(const PatchEdits& edits, PatchReport& report);
		// The edges a door's line runs along: one, or two or more where it crosses an edge of the cube and is split.
		std::vector<LinkEnds> edgesOf(const DoorPortal& door) const;
		// Of what validate checks: widths, labels, doors, and groups.
		std::string validateReads() const;

		Planet planet;

		PagedVector<Shared<Outline>> outlines; // none for an id nothing has. Each by itself, as a shore can have thousands of corners.
		PagedVector<nav::RingId>	 freeOutlines;
		SpaceGrid					 outlineGrid;

		PagedVector<Line>		  lines;
		PagedVector<std::int32_t> freeLines;
		SpaceGrid				  lineGrid;

		PagedVector<Link>		  links;
		PagedVector<LinkNote>	  linkNotes;
		PagedVector<std::int32_t> freeLinks;
		SpaceGrid				  groundEdges{8'000}; // the links the ground ends along
		IdsByHash				  linkAt;			  // by keyOfEnds

		PagedVector<Place>		   places;
		PagedVector<std::int32_t>  placeUses;	 // corners of live triangles
		PagedVector<std::int32_t>  fixedLinksAt; // how many end there
		PagedVector<std::int32_t>  scratchAt;	 // while a patch runs: which place of the filling it is, or -1; refreshWidths' too
		PagedVector<std::uint32_t> freePlaces;
		IdsByHash				   placeAt; // by keyOf

		PagedVector<nav::NavTriangle>			 tris;
		PagedVector<std::array<std::int32_t, 3>> edgeLinks; // -1 for an edge that isn't fixed
		PagedVector<std::int32_t>				 coverIds;	// -1 for a triangle that isn't live
		PagedVector<std::uint8_t>				 marks;		// a patch's, or refreshWidths', and zero between them
		PagedVector<std::int32_t>				 freeTriangles;
		std::int32_t							 liveTriangles = 0;
		SpaceGrid								 triangleGrid;

		PagedVector<Cover>		  covers;
		PagedVector<std::int32_t> freeCovers;
		IdsByHash				  coverOf; // by keyOfRings

		Uncopied<Workspace> workspace;
		std::uint64_t		patchEpoch = nav::nextMeshGeneration();

		// What routes, widths, and labels need.
		std::int64_t			  maxClearance;
		bool					  onlyGrows;
		PagedVector<std::uint8_t> live; // 1 for a live triangle, by id
		nav::MeshComponents		  labels;

		IdsByHash		 blockerGroupOutlines; // by keyOfGroup of the tag each carries
		Shared<DoorBook> doorBook = Shared<DoorBook>::of();

		std::vector<std::int32_t> freshWidthTriangles; // made since refreshWidths
	};

	// The mesh as path queries and width searches read it, good until the next patch; resolved() is good now.
	struct NavView : nav::TriangleTable {
		using Point = Place;

		const PatchableMesh* mesh = nullptr;
		const Place* const*	 placePages = nullptr; // vertices()', held here so that a search reads them in as many steps as triangles

		const Place& vertex(std::uint32_t id) const {
			using Pages = PagedVector<Place>;
			return placePages[id >> Pages::kPageShift][id & Pages::kPageMask];
		}
		NavView							 resolved() const { return mesh->view(); }
		std::int32_t					 locate(const Place& place) const { return mesh->locate(place); }
		const nav::MeshComponents*		 components() const { return &mesh->components(); }
		bool							 widthsCurrent() const { return mesh->widthsCurrent(); }
		std::uint64_t					 epoch() const { return mesh->epoch(); }
		const std::vector<std::int64_t>* blockerGroup(std::int64_t tag) const { return mesh->blockerGroup(tag); }
	};

} // namespace geometry::globe
